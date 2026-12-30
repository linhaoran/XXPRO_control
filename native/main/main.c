#include "bridge.h"
#include "tacx_fec.h"
#include "light_driver.h"
#include "log_store.h"
#include "usb_cli.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "host/ble_att.h"
#include "host/util/util.h"
#include "os/os_mbuf.h"
#include <stdarg.h>
#include <stdio.h>

#define TAG "XXPRO"
#if !MYNEWT_VAL(BLE_EXT_ADV)
#error "Enable NimBLE extended advertising"
#endif

// Admin Service UUID: f0debc9a-7856-3412-7856-341278560000 (little-endian for NimBLE)
#define ADMIN_UUID128(tail) \
    BLE_UUID128_DECLARE((tail), 0x00, 0x56, 0x78, 0x12, 0x34, 0x56, 0x78, \
                        0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0)

// Tacx FE-C over BLE UUID: 6E40FEC1/2/3-B5A3-F393-E0A9-E50E24DCCA9E (little-endian for NimBLE)
#define TACX_FEC_UUID128(b12) \
    BLE_UUID128_DECLARE(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, \
                        0x93, 0xf3, 0xa3, 0xb5, (b12), 0xfe, 0x40, 0x6e)

#if CONFIG_IDF_TARGET_ESP32S3
#define BOOT_BTN_PIN GPIO_NUM_0
#elif CONFIG_IDF_TARGET_ESP32C3
#define BOOT_BTN_PIN GPIO_NUM_9
#else
#define BOOT_BTN_PIN -1
#endif

policy_t policy;
xxpro_config_t cfg;
hr_history_t hr_hist;

static struct ble_npl_callout timer;
static uint16_t data_h, status_h, ctrl_h, cps_h, csc_h, hr_h, hrs_svc_h, fec_svc_h;
static uint16_t fec_rx_h, fec_tx_h;
static uint16_t admin_state_h, admin_cfg_h, admin_cmd_h, admin_log_h;

static struct endpoint_state {
    uint16_t conn;
    bool configured, notify, status, indicate, cps_notify, csc_notify, hr_notify, fec_notify;
    bool admin_state, admin_cmd, admin_log;
    ble_addr_t addr;
} ep[5];

static bool online;
static bool web_manual_active;
static int64_t admin_hb_ms;
static int64_t reboot_at_ms;
static uint32_t sim_seq;
static uint8_t boot_reset_reason;
static uint8_t btn_event_count;
static button_state_t boot_btn;
static cps_state_t cps_state;
static csc_state_t csc_state;
static power_smoother_t pwr_smooth;

#define LOG_RING_CAP 24
#define LOG_LINE_CAP 112
static char log_ring[LOG_RING_CAP][LOG_LINE_CAP];
static unsigned log_head, log_count;
static unsigned replay_pos, replay_rem;
static log_store_iter_t ble_dump_iter;
static bool ble_dump_active;
static uint16_t ble_dump_seq;
static uint32_t ble_dump_sent;
static uint32_t ble_dump_crc;
static uint8_t ble_dump_pending[224];
static uint16_t ble_dump_pending_len;
static uint16_t ble_dump_chunk_cap = 220;
static int8_t cached_rssi[3] = { -127, -127, -127 }; // [0]=trainer, [1]=ep0, [2]=ep1
static int8_t cached_hr_rssi = -127;
static int8_t cached_ep3_rssi = -127;
static int8_t cached_ep4_rssi = -127;
static tacx_fec_state_t tacx_fec;

static struct command {
    uint8_t raw[7];
    uint8_t n;
    uint8_t src;
    int64_t ts;
} active, queue[10];
static unsigned queued;
static int64_t sent, indicating;
static enum endpoint indicating_ep = UNKNOWN;

static struct {
    unsigned frames, tx[2], tx_ep4, drops, requests, ok, errors, merged, disconnects;
    bike_sample_t raw, out;
    unsigned mode, target, res_level, last_rtt_ms;
    int grade;
    int64_t last, next, last_warn;
} stats;

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v & 0xffu); p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu); p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu); p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static bool offline_sim_enabled(void) {
    return cfg.sim.mode == SIM_SYNTHETIC && (cfg.sim.flags & SIM_FLAG_OFFLINE_ALLOW);
}

static enum endpoint role(uint16_t c) {
    if (c == NO_LINK) return EP_UNKNOWN;
    if (ep[EP_ADMIN].conn == c) return EP_ADMIN;
    if (ep[EP_ZHIQI].conn == c) return EP_ZHIQI;
    if (ep[EP_FTMS].conn == c) return EP_FTMS;
    if (ep[EP_TACX].conn == c) return EP_TACX;
    if (ep[EP_HR].conn == c) return EP_HR;
    return EP_UNKNOWN;
}

static bool ep_enabled(int i);

static uint8_t active_conn_mask(void) {
    uint8_t mask = 0;
    static const int ctrl_eps[3] = { EP_ZHIQI, EP_FTMS, EP_TACX };
    for (int k = 0; k < 3; k++) {
        int e = ctrl_eps[k];
        if (ep_enabled(e) && ep[e].conn != NO_LINK) mask |= (uint8_t)(1u << e);
    }
    return mask;
}

static enum endpoint current_ctrl_ep(void) {
    return resolve_ctrl_ep(&cfg, active_conn_mask(), trainer_is_live());
}

static rej_log_state_t ctrl_rej_st, fec_rej_st;

static uint8_t effective_hr_bpm(void) {
    if (cfg.sim.synth_hr_bpm >= 50) return cfg.sim.synth_hr_bpm;
    if (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) return hr_client_bpm();
    return 0;
}

void bridge_log(const char *fmt, ...) {
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (len <= 0) return;
    if (len >= (int)sizeof(buf)) len = (int)sizeof(buf) - 1;
    uint32_t up_s = (uint32_t)(millis() / 1000);
    ESP_LOGI(TAG, "%s", buf);
    log_store_append_event(up_s, buf);

    // Store in ring buffer with uptime prefix for post-connect replay
    snprintf(log_ring[log_head], LOG_LINE_CAP, "[%us] %s", (unsigned)up_s, buf);
    log_head = (log_head + 1u) % LOG_RING_CAP;
    if (log_count < LOG_RING_CAP) log_count++;

    if (ep[ADMIN].conn != NO_LINK && ep[ADMIN].admin_log) {
        struct os_mbuf *m = ble_hs_mbuf_from_flat(buf, (uint16_t)len);
        if (m) ble_gatts_notify_custom(ep[ADMIN].conn, admin_log_h, m);
    }
}

static void fmt_hex(const uint8_t *d, size_t n, char *out, size_t cap) {
    size_t pos = 0;
    for (size_t i = 0; i < n && pos + 2 < cap; i++) {
        pos += (size_t)snprintf(out + pos, cap - pos, "%02x", d[i]);
    }
    out[pos] = '\0';
}

static void summary(void) {
    uint32_t up_s = (uint32_t)(millis() / 1000);
    unsigned sub0 = (ep[EP_ZHIQI].conn != NO_LINK && ep[EP_ZHIQI].notify) ? 1u : 0u;
    unsigned sub1 = (ep[EP_FTMS].conn != NO_LINK && ep[EP_FTMS].notify) ? 1u : 0u;
    unsigned fheap = (unsigned)esp_get_free_heap_size();
    unsigned mheap = (unsigned)esp_get_minimum_free_heap_size();
    ESP_LOGI(TAG,
        "STAT up=%us live=%d sub=%u/%u rx=%u tx=%u/%u drop=%u speed100=%u rpm2=%u W=%d "
        "mode=%02x ergW=%u grade100=%d ok/req=%u/%u err=%u merged=%u q=%u lost=%u heap=%u min=%u",
        (unsigned)up_s, trainer_is_live(), sub0, sub1,
        stats.frames, stats.tx[0], stats.tx[1], stats.drops,
        stats.raw.speed100, stats.raw.rpm2, stats.raw.watts,
        stats.mode, stats.target, stats.grade,
        stats.ok, stats.requests, stats.errors, stats.merged, queued, stats.disconnects,
        fheap, mheap);
    char sbuf[96];
    snprintf(sbuf, sizeof(sbuf),
        "STAT live=%d sub=%u/%u rx=%u tx=%u/%u drp=%u ok=%u/%u err=%u lst=%u hp=%u/%u",
        trainer_is_live(), sub0, sub1, stats.frames, stats.tx[0], stats.tx[1],
        stats.drops, stats.ok, stats.requests, stats.errors, stats.disconnects,
        fheap / 1024u, mheap / 1024u);
    log_store_append_event(up_s, sbuf);
}

bool hr_has_target(void) {
    if (cfg.hr_name[0]) return true;
    for (int i = 0; i < HR_HIST_MAX; i++) {
        if (hr_hist.names[i][0]) return true;
    }
    return false;
}

static void log_hr_history(void) {
    bridge_log("HR HIST %s|%s|%s",
               hr_hist.names[0], hr_hist.names[1], hr_hist.names[2]);
}

static bool hr_hist_save_nvs(void) {
    nvs_handle_t nh;
    if (nvs_open("xxpro", NVS_READWRITE, &nh) != ESP_OK) return false;
    esp_err_t rc = nvs_set_blob(nh, "hr_hist", &hr_hist, sizeof(hr_hist));
    if (rc == ESP_OK) rc = nvs_commit(nh);
    nvs_close(nh);
    return rc == ESP_OK;
}

static void config_prepare_nvs(const xxpro_config_t *src, uint8_t out[ADMIN_CONFIG_LEN]) {
    xxpro_config_t to_save = *src;
    if (!(to_save.sys_flags & SYS_FLAG_PERSIST_SIM)) {
        xxpro_config_t def;
        config_defaults(&def);
        uint8_t smooth_s = to_save.sim.power_smooth_s;
        to_save.sim = def.sim;
        to_save.sim.power_smooth_s = smooth_s;
    }
    if (to_save.ctrl_mode == CTRL_MODE_WEB) to_save.ctrl_mode = CTRL_MODE_EP1;
    to_save.sys_flags &= (uint8_t)~SYS_FLAG_DEBUG_LOG;
    config_encode(&to_save, out);
}

static void config_load_nvs(void) {
    config_defaults(&cfg);
    memset(&hr_hist, 0, sizeof(hr_hist));
    nvs_handle_t nh;
    if (nvs_open("xxpro", NVS_READONLY, &nh) != ESP_OK) return;
    size_t hsz = sizeof(hr_hist);
    if (nvs_get_blob(nh, "hr_hist", &hr_hist, &hsz) == ESP_OK && hsz == sizeof(hr_hist)) {
        for (int i = 0; i < HR_HIST_MAX; i++) hr_hist.names[i][HR_NAME_MAX - 1] = '\0';
    } else {
        memset(&hr_hist, 0, sizeof(hr_hist));
    }
    uint8_t blob[ADMIN_CONFIG_LEN];
    memset(blob, 0, sizeof(blob));
    size_t sz = sizeof(blob);
    if (nvs_get_blob(nh, "cfg", blob, &sz) == ESP_OK &&
        (sz == ADMIN_CONFIG_LEN || sz == 166u || sz == 144u || sz == 124u || sz == 100u || sz == 76u)) {
        if (sz < 144u) {
            memcpy(blob + 125, "XXPRO-HR", 9);
            if (blob[3] & SYS_FLAG_EXPOSE_HRS) {
                blob[124] = (uint8_t)(HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1);
            }
        }
        if (sz < 166u) {
            blob[12] |= 0x04u;
            blob[144] = 0;
            blob[145] = TACX_MODEL_NEO_2T;
            memcpy(blob + 146, "Tacx Neo 2T 04014", 18);
        }
        if (sz < ADMIN_CONFIG_LEN) {
            blob[166] = EP_FTMS;
            blob[167] = EP_TACX;
            blob[168] = EP_ZHIQI;
        }
        xxpro_config_t loaded;
        if (config_decode(blob, &loaded)) {
            cfg = loaded;
            if (!(cfg.sys_flags & SYS_FLAG_PERSIST_SIM)) {
                xxpro_config_t def;
                config_defaults(&def);
                uint8_t smooth_s = cfg.sim.power_smooth_s;
                cfg.sim = def.sim;
                cfg.sim.power_smooth_s = smooth_s;
            }
            if (cfg.ctrl_mode == CTRL_MODE_WEB) cfg.ctrl_mode = CTRL_MODE_EP1;
            cfg.sys_flags &= (uint8_t)~SYS_FLAG_DEBUG_LOG;
        }
    }
    if (!cfg.hr_name[0] && hr_hist.names[0][0]) {
        memcpy(cfg.hr_name, hr_hist.names[0], HR_NAME_MAX);
    }
    nvs_close(nh);
}

static bool config_save_nvs(void) {
    nvs_handle_t nh;
    if (nvs_open("xxpro", NVS_READWRITE, &nh) != ESP_OK) return false;
    uint8_t blob[ADMIN_CONFIG_LEN];
    config_prepare_nvs(&cfg, blob);
    esp_err_t rc = nvs_set_blob(nh, "cfg", blob, sizeof(blob));
    if (rc == ESP_OK) rc = nvs_set_blob(nh, "hr_hist", &hr_hist, sizeof(hr_hist));
    if (rc == ESP_OK) rc = nvs_commit(nh);
    nvs_close(nh);
    return rc == ESP_OK;
}

static bool config_erase_nvs(void) {
    nvs_handle_t nh;
    if (nvs_open("xxpro", NVS_READWRITE, &nh) != ESP_OK) return false;
    esp_err_t rc = nvs_erase_key(nh, "cfg");
    if (rc == ESP_ERR_NVS_NOT_FOUND) rc = ESP_OK;
    esp_err_t rc2 = nvs_erase_key(nh, "hr_hist");
    if (rc2 == ESP_ERR_NVS_NOT_FOUND) rc2 = ESP_OK;
    if (rc == ESP_OK && rc2 == ESP_OK) rc = nvs_commit(nh);
    nvs_close(nh);
    return rc == ESP_OK && rc2 == ESP_OK;
}

void bridge_hr_live(const char *name) {
    if (!name || !name[0] || name_has_wildcard(name)) return;
    hr_hist_record(&hr_hist, name);
    bool cfg_chg = strcmp(cfg.hr_name, hr_hist.names[0]) != 0;
    if (cfg_chg) {
        memcpy(cfg.hr_name, hr_hist.names[0], HR_NAME_MAX);
        config_save_nvs();
    } else {
        hr_hist_save_nvs();
    }
    log_hr_history();
}

static void encode_admin_state(uint8_t out[ADMIN_STATE_LEN]) {
    memset(out, 0, ADMIN_STATE_LEN);
    int64_t now = millis();
    bool live = trainer_is_live();
    bool stale = live && stats.last && (now - stats.last >= 1500);
    out[0] = ADMIN_PROTO_VER;
#if CONFIG_IDF_TARGET_ESP32S3
    out[1] = 1;
#elif CONFIG_IDF_TARGET_ESP32C3
    out[1] = 2;
#else
    out[1] = 0;
#endif
    uint8_t f1 = 0;
    if (online) f1 |= 0x01;
    if (live) f1 |= 0x02;
    if (trainer_joining()) f1 |= 0x04;
    if (policy.granted) f1 |= 0x08;
    if (ep[EP_ZHIQI].conn != NO_LINK) f1 |= 0x10;
    if (ep[EP_ZHIQI].conn != NO_LINK && ep[EP_ZHIQI].notify) f1 |= 0x20;
    if (ep[EP_FTMS].conn != NO_LINK) f1 |= 0x40;
    if (ep[EP_FTMS].conn != NO_LINK && ep[EP_FTMS].notify) f1 |= 0x80;
    out[2] = f1;

    uint8_t f2 = 0;
    if (offline_sim_enabled() && !live) f2 |= 0x01;
    if (web_manual_active) f2 |= 0x02;
    if (stale) f2 |= 0x04;
    if (policy.capabilities & 0x0008u) f2 |= 0x08;
    if (policy.capabilities & 0x2000u) f2 |= 0x10;
    if (policy.capabilities & 0x0004u) f2 |= 0x20;
    if ((ep[EP_ZHIQI].conn != NO_LINK && ep[EP_ZHIQI].hr_notify) ||
        (ep[EP_FTMS].conn != NO_LINK && ep[EP_FTMS].hr_notify) ||
        (ep[EP_HR].conn != NO_LINK && ep[EP_HR].hr_notify)) f2 |= 0x40;
    if ((ep[EP_ZHIQI].conn != NO_LINK && (ep[EP_ZHIQI].cps_notify || ep[EP_ZHIQI].csc_notify)) ||
        (ep[EP_FTMS].conn != NO_LINK && (ep[EP_FTMS].cps_notify || ep[EP_FTMS].csc_notify))) f2 |= 0x80;
    out[3] = f2;

    put32(out + 4, (uint32_t)(now / 1000));
    put16(out + 8, stats.raw.speed100);
    put16(out + 10, stats.raw.rpm2);
    put16(out + 12, (uint16_t)stats.raw.watts);
    put16(out + 14, stats.out.speed100);
    put16(out + 16, stats.out.rpm2);
    put16(out + 18, (uint16_t)stats.out.watts);
    uint8_t eff_hr = effective_hr_bpm();
    bool any_hr_out = (cfg.hr_out_flags & (HR_OUT_BLE_ADV | HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1)) != 0 ||
                      (cfg.tacx_flags & TACX_FLAG_EMBED_HR) != 0;
    out[20] = stats.out.hr_bpm ? stats.out.hr_bpm : (any_hr_out ? eff_hr : 0);
    out[21] = (uint8_t)stats.mode;
    put16(out + 22, (uint16_t)stats.target);
    put16(out + 24, (uint16_t)(int16_t)stats.grade);
    out[26] = (uint8_t)stats.res_level;
    out[27] = endpoint_to_owner(current_ctrl_ep());
    put32(out + 28, stats.frames);
    put32(out + 32, stats.tx[0]);
    put32(out + 36, stats.tx[1]);
    put16(out + 40, (uint16_t)(stats.drops > 65535 ? 65535 : stats.drops));
    put16(out + 42, (uint16_t)(stats.ok > 65535 ? 65535 : stats.ok));
    put16(out + 44, (uint16_t)(stats.requests > 65535 ? 65535 : stats.requests));
    put16(out + 46, (uint16_t)(stats.errors > 65535 ? 65535 : stats.errors));
    put16(out + 48, (uint16_t)(stats.merged > 65535 ? 65535 : stats.merged));
    out[50] = (uint8_t)queued;
    out[51] = (uint8_t)(stats.disconnects > 255 ? 255 : stats.disconnects);
    put32(out + 52, (uint32_t)esp_get_free_heap_size());
    put32(out + 56, (uint32_t)esp_get_minimum_free_heap_size());
    put16(out + 60, policy.lo);
    put16(out + 62, policy.hi);
    out[64] = (uint8_t)cached_rssi[0];
    out[65] = (uint8_t)cached_rssi[1];
    out[66] = (uint8_t)cached_rssi[2];
    out[67] = ADMIN_FW_MINOR;
    put16(out + 68, (uint16_t)(stats.last_rtt_ms > 65535 ? 65535 : stats.last_rtt_ms));
    out[70] = boot_reset_reason;
    out[71] = btn_event_count;
    uint8_t f3 = 0;
    if (hr_client_is_live()) f3 |= 0x01;
    if (hr_client_joining()) f3 |= 0x02;
    if (ep[HR_EP].configured && ble_gap_ext_adv_active(HR_EP)) f3 |= 0x04;
    if (ep[HR_EP].conn != NO_LINK) f3 |= 0x08;
    if (ep[HR_EP].conn != NO_LINK && ep[HR_EP].hr_notify) f3 |= 0x10;
    if (ep[EP_ZHIQI].configured && ble_gap_ext_adv_active(EP_ZHIQI)) f3 |= 0x20;
    if (ep[EP_FTMS].configured && ble_gap_ext_adv_active(EP_FTMS)) f3 |= 0x40;
    if (hr_client_is_stale()) f3 |= 0x80;
    out[72] = f3;
    out[73] = (uint8_t)cached_hr_rssi;
    out[74] = hr_client_bpm();
    out[75] = (uint8_t)cached_ep3_rssi;
    uint8_t f4 = 0;
    if (ep[TACX_EP].configured && ble_gap_ext_adv_active(TACX_EP)) f4 |= 0x01;
    if (ep[TACX_EP].conn != NO_LINK) f4 |= 0x02;
    if (ep[TACX_EP].conn != NO_LINK && ep[TACX_EP].notify) f4 |= 0x04;
    if (ep[TACX_EP].conn != NO_LINK && ep[TACX_EP].fec_notify) f4 |= 0x08;
    out[76] = f4;
    out[77] = (uint8_t)cached_ep4_rssi;
    put32(out + 78, stats.tx_ep4);
}

static void admin_cmd_ack(uint8_t cmd, uint8_t rc) {
    if (ep[ADMIN].conn == NO_LINK || !ep[ADMIN].admin_cmd) return;
    uint8_t v[3] = { 0x80, cmd, rc };
    struct os_mbuf *m = ble_hs_mbuf_from_flat(v, sizeof(v));
    if (m) ble_gatts_notify_custom(ep[ADMIN].conn, admin_cmd_h, m);
}

static void clear_control(void) {
    queued = 0;
    active.n = 0;
    indicating = 0;
    indicating_ep = UNKNOWN;
    policy.granted = false;
    policy.owner = OWNER_NONE;
}

static bool enqueue_cmd(uint8_t src, const uint8_t *raw, uint8_t len) {
    if (!len || len > 7) return false;
    int64_t now = millis();
    if ((cfg.sys_flags & SYS_FLAG_MERGE_DUPS) && (raw[0] == 5 || raw[0] == 17)) {
        if (!queued && active.n == len && active.src == src && !memcmp(active.raw, raw, len)) {
            stats.merged++;
            return true;
        }
        if (queued > 0 && queue[queued - 1].src == src && queue[queued - 1].raw[0] == raw[0]) {
            memcpy(queue[queued - 1].raw, raw, len);
            queue[queued - 1].n = len;
            queue[queued - 1].ts = now;
            stats.merged++;
            return true;
        }
    }
    if (queued >= 10) {
        stats.errors++;
        bridge_log("CTRL queue full");
        return false;
    }
    memcpy(queue[queued].raw, raw, len);
    queue[queued].n = len;
    queue[queued].src = src;
    queue[queued].ts = now;
    queued++;
    return true;
}

static void release_adv(int i) {
    if (i < 0 || i > 4 || !ep[i].configured) return;
    if (ble_gap_ext_adv_active(i)) ble_gap_ext_adv_stop(i);
    ble_gap_ext_adv_remove(i);
    ep[i].configured = false;
}

static bool ep_enabled(int i) {
    if (i == EP_ADMIN) return true;
    if (i == EP_ZHIQI) return !(cfg.sys_flags & SYS_FLAG_EP0_DISABLE);
    if (i == EP_FTMS) return !(cfg.sys_flags & SYS_FLAG_EP1_DISABLE);
    if (i == EP_TACX) return (cfg.tacx_flags & TACX_FLAG_ENABLE) != 0;
    if (i == EP_HR) return (cfg.hr_out_flags & HR_OUT_BLE_ADV) != 0;
    return true;
}

static void sync_ep_enable_state(void) {
    static const int zf_eps[2] = { EP_ZHIQI, EP_FTMS };
    for (int k = 0; k < 2; k++) {
        int i = zf_eps[k];
        if (!ep_enabled(i)) {
            release_adv(i);
            if (ep[i].conn != NO_LINK) ble_gap_terminate(ep[i].conn, BLE_ERR_REM_USER_CONN_TERM);
        }
    }
    bool en_tacx = ep_enabled(EP_TACX);
    if (fec_svc_h) {
        ble_gatts_svc_set_visibility(fec_svc_h, en_tacx ? 1 : 0);
    }
    if (!en_tacx) {
        release_adv(EP_TACX);
        if (ep[EP_TACX].conn != NO_LINK) ble_gap_terminate(ep[EP_TACX].conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}

static bool ep_hr_service_allowed(enum endpoint id) {
    if (id == HR_EP) return (cfg.hr_out_flags & HR_OUT_BLE_ADV) != 0;
    if (id == VIEW) return (cfg.hr_out_flags & HR_OUT_FTMS_EP0) != 0;
    if (id == CONTROL) return (cfg.hr_out_flags & HR_OUT_FTMS_EP1) != 0;
    if (id == TACX_EP) return (cfg.tacx_flags & TACX_FLAG_EMBED_HR) != 0;
    return false;
}

static void sync_hrs_state(void) {
    bool any_hr = (cfg.hr_out_flags & (HR_OUT_BLE_ADV | HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1)) != 0 ||
                  (cfg.tacx_flags & TACX_FLAG_EMBED_HR) != 0;
    bool en_ep3 = (cfg.hr_out_flags & HR_OUT_BLE_ADV) != 0;
    if (hrs_svc_h) {
        ble_gatts_svc_set_visibility(hrs_svc_h, any_hr ? 1 : 0);
    }
    if (!en_ep3) {
        release_adv(HR_EP);
        if (ep[HR_EP].conn != NO_LINK) ble_gap_terminate(ep[HR_EP].conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}

static int gap_cb(struct ble_gap_event *, void *);

static int configure(unsigned i) {
    struct endpoint_state *p = &ep[i];
    if (p->configured && ble_gap_ext_adv_active(i)) ble_gap_ext_adv_stop(i);
    struct ble_gap_ext_adv_params par = {
        .legacy_pdu = 1, .connectable = 1, .scannable = 1,
        .own_addr_type = (i == EP_TACX) ? BLE_OWN_ADDR_PUBLIC : BLE_OWN_ADDR_RANDOM,
        .itvl_min = 240, .itvl_max = 256, .primary_phy = BLE_HCI_LE_PHY_1M, .secondary_phy = BLE_HCI_LE_PHY_1M
    };
    if (i == EP_ZHIQI) par.itvl_min = par.itvl_max = 200; // 125 ms
    if (i == EP_ADMIN || i == EP_HR) { par.itvl_min = 320; par.itvl_max = 400; } // 200..250 ms for Admin / HR
    if (i == EP_TACX) { par.itvl_min = 240; par.itvl_max = 320; } // 150..200 ms for Tacx EP3
    int rc = ble_gap_ext_adv_configure(i, &par, NULL, gap_cb, p);
    if (rc) return rc;
    if (par.own_addr_type == BLE_OWN_ADDR_RANDOM) {
        rc = ble_gap_ext_adv_set_addr(i, &p->addr);
        if (rc) return rc;
    }

    uint8_t adv[31];
    uint8_t rsp_buf[31];
    const uint8_t *response = rsp_buf;
    size_t adv_len = 0, response_len = 0;

    if (i == EP_ADMIN) {
        // EP0 Admin endpoint: Flags(3) + UUID128(18) + Short Name "XXPRO"(7) = 28 bytes
        static const uint8_t admin_adv[28] = {
            2, 0x01, 0x06,
            17, 0x07,
            0x00, 0x00, 0x56, 0x78, 0x12, 0x34, 0x56, 0x78,
            0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0,
            6, 0x08, 'X', 'X', 'P', 'R', 'O'
        };
        static const uint8_t admin_rsp[11] = {
            10, 0x09, 'X', 'X', 'P', 'R', 'O', '-', 'C', 'F', 'G'
        };
        memcpy(adv, admin_adv, sizeof(admin_adv));
        adv_len = sizeof(admin_adv);
        response = admin_rsp;
        response_len = sizeof(admin_rsp);
    } else if (i == EP_HR) {
        // EP4 Standalone HR endpoint: Flags(3) + UUID16 0x180D(4) + Appearance 0x0341(4) + Name
        const char *hname = cfg.hr_adv_name[0] ? cfg.hr_adv_name : "XXPRO-HR";
        size_t hlen = strlen(hname);
        if (hlen > 18) hlen = 18;
        static const uint8_t hr_hdr[11] = {
            2, 0x01, 0x06,
            3, 0x03, 0x0d, 0x18,
            3, 0x19, 0x41, 0x03
        };
        static const uint8_t hr_rsp[4] = { 3, 0x03, 0x0d, 0x18 };
        memcpy(adv, hr_hdr, sizeof(hr_hdr));
        adv[11] = (uint8_t)(hlen + 1);
        adv[12] = 0x09;
        memcpy(adv + 13, hname, hlen);
        adv_len = 13 + hlen;
        response = hr_rsp;
        response_len = sizeof(hr_rsp);
    } else if (i == EP_TACX) {
        // EP3 Standalone Tacx endpoint: match OevreFlataeker/ftms_emu proven NEO 2T ADV layout
        // Primary ADV (<=31B): Flags(3) + UUID16 0x1816/0x180A(6) + Appearance 0x0480(4) + Mfg 0x0689 + 0x00(5) + Name(<=11)
        static const uint8_t tacx_hdr[18] = {
            2, 0x01, 0x06,
            5, 0x03, 0x16, 0x18, 0x0a, 0x18,
            3, 0x19, 0x80, 0x04,
            4, 0xff, 0x89, 0x06, 0x00
        };
        // Scan Response (25B): Complete UUID128 6E40FEC1(18) + FTMS Service Data(7)
        static const uint8_t tacx_rsp[25] = {
            0x11, 0x07, 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
            0xa3, 0xb5, 0xc1, 0xfe, 0x40, 0x6e,
            6, 0x16, 0x26, 0x18, 1, 0x20, 0
        };
        const char *tname = cfg.tacx_name[0] ? cfg.tacx_name : "Tacx Neo 2T 04014";
        size_t tlen = strlen(tname);
        if (tlen > 11) tlen = 11;
        memcpy(adv, tacx_hdr, sizeof(tacx_hdr));
        adv[18] = (uint8_t)(tlen + 1);
        adv[19] = 0x09;
        memcpy(adv + 20, tname, tlen);
        adv_len = 20 + tlen;
        response = tacx_rsp;
        response_len = sizeof(tacx_rsp);
    } else {
        const char *name = (i == EP_ZHIQI)
            ? (cfg.ep0_name[0]
                ? cfg.ep0_name
                : (name_has_wildcard(cfg.trainer_name)
                    ? (trainer_live_name()[0] ? trainer_live_name() : "XXPRO-VIEW")
                    : cfg.trainer_name))
            : cfg.ctrl_name;
        size_t len = strlen(name);
        uint8_t base_adv[9] = { 2, 1, 6, 3, 3, 0x26, 0x18, 0, 9 };
        if (len > 22) len = 22;
        memcpy(adv, base_adv, 9);
        adv[7] = (uint8_t)(len + 1);
        memcpy(adv + 9, name, len);
        adv_len = 9 + len;

        static const uint8_t ctrl_rsp[] = { 6, 0x16, 0x26, 0x18, 1, 0x20, 0 };
        response = ctrl_rsp;
        response_len = sizeof(ctrl_rsp);

        if (i == EP_ZHIQI) {
            static const uint8_t original_rsp[] = {
                0x11, 0x07, 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                0xa3, 0xb5, 0xc1, 0xfe, 0x40, 0x6e, 6, 0x16, 0x26, 0x18, 1, 0x20, 0
            };
            if (adv_len + 4 <= sizeof(adv)) {
                memmove(adv + 11, adv + 7, len + 2);
                adv[3] = 7;
                adv[7] = 0x16; adv[8] = 0x18; adv[9] = 0x18; adv[10] = 0x18;
                adv_len += 4;
            }
            response = original_rsp;
            response_len = sizeof(original_rsp);
        }
    }

    struct os_mbuf *m = ble_hs_mbuf_from_flat(adv, (uint16_t)adv_len);
    if (!m) return BLE_HS_ENOMEM;
    rc = ble_gap_ext_adv_set_data(i, m);
    if (rc) return rc;
    m = ble_hs_mbuf_from_flat(response, (uint16_t)response_len);
    if (!m) return BLE_HS_ENOMEM;
    rc = ble_gap_ext_adv_rsp_set_data(i, m);
    if (!rc) p->configured = true;
    return rc;
}

static void advertise(void) {
    for (int i = 0; i < 5; i++) {
        bool want = false;
        if (i == EP_ADMIN) {
            want = (ep[i].conn == NO_LINK);
        } else if (i == EP_ZHIQI || i == EP_FTMS || i == EP_TACX) {
            want = online && ep_enabled(i) && (ep[i].conn == NO_LINK);
        } else if (i == EP_HR) {
            bool pause_zero = ((cfg.hr_out_flags & HR_OUT_PAUSE_WHEN_ZERO) != 0) && (effective_hr_bpm() == 0);
            want = ep_enabled(i) && !pause_zero && (ep[i].conn == NO_LINK);
        }
        if (!want) {
            release_adv(i);
            continue;
        }
        if (ep[i].configured && ble_gap_ext_adv_active(i)) continue;
        if (!ep[i].configured) {
            int crc = configure(i);
            if (crc) {
                ESP_LOGW(TAG, "ADV CFG %d rc=%d", i, crc);
                continue;
            }
        }
        int rc = ble_gap_ext_adv_start(i, 0, 0);
        const char *nm = i == EP_ADMIN ? "XXPRO-CFG"
                       : (i == EP_ZHIQI ? (cfg.ep0_name[0] ? cfg.ep0_name : cfg.trainer_name)
                       : (i == EP_FTMS ? cfg.ctrl_name
                       : (i == EP_TACX ? cfg.tacx_name : cfg.hr_adv_name)));
        ESP_LOGI(TAG, "ADV %d %s rc=%d", i, nm, rc);
    }
}

static void disconnect_downstream(void) {
    static const int ds_eps[3] = { EP_ZHIQI, EP_FTMS, EP_TACX };
    for (int k = 0; k < 3; k++) {
        int i = ds_eps[k];
        if (ep[i].conn != NO_LINK) ble_gap_terminate(ep[i].conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}

static void stop_bridge_eps(void) {
    online = false;
    clear_control();
    power_smooth_reset(&pwr_smooth);
    memset(&stats.raw, 0, sizeof(stats.raw));
    memset(&stats.out, 0, sizeof(stats.out));
    static const int ds_eps[3] = { EP_ZHIQI, EP_FTMS, EP_TACX };
    for (int k = 0; k < 3; k++) {
        int i = ds_eps[k];
        release_adv(i);
        if (ep[i].conn != NO_LINK) ble_gap_terminate(ep[i].conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}

static void ensure_online_state(void) {
    bool want_online = trainer_is_live() || offline_sim_enabled();
    if (want_online && !online) {
        led.sim = false;
        led.pulse = 0;
        online = true;
        stats.next = millis() + 30000;
        if (!trainer_is_live()) {
            bridge_log("ONLINE offline-sim");
        }
        advertise();
    } else if (!want_online && online) {
        stop_bridge_eps();
        bridge_log("OFFLINE bridge stopped");
    }
}

static void safety_unload_web_manual(const char *reason, bool force) {
    if (!web_manual_active && !force) return;
    web_manual_active = false;
    if (cfg.ctrl_mode == CTRL_MODE_WEB) cfg.ctrl_mode = CTRL_MODE_EP1;
    queued = 0;
    bridge_log("MANUAL %s", reason);
    if (trainer_is_live()) {
        if (!policy.granted) {
            uint8_t req0[1] = { 0x00 };
            enqueue_cmd(ADMIN, req0, 1);
        }
        uint8_t stop_cmd[2] = { 0x08, 0x01 };
        uint8_t rst_cmd[1] = { 0x01 };
        enqueue_cmd(ADMIN, stop_cmd, 2);
        enqueue_cmd(ADMIN, rst_cmd, 1);
    }
}

static int ftms_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    enum endpoint id = role(c);
    if ((id != VIEW && id != CONTROL && id != TACX_EP) || !online) return BLE_ATT_ERR_UNLIKELY;
    if (ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint16_t uuid = ble_uuid_u16(ctx->chr->uuid);
        uint16_t caps = trainer_is_live() ? policy.capabilities : 0x2008u;
        if (cfg.ctrl_mode == CTRL_MODE_LOCKED) caps = 0;
        bool can_ctrl = endpoint_can_control(&cfg, id);
        uint32_t features[2] = { 0x4002u, can_ctrl ? caps : 0u };
        uint16_t lo = trainer_is_live() ? policy.lo : 0u;
        uint16_t hi = (trainer_is_live() && policy.hi < cfg.power_max) ? policy.hi : cfg.power_max;
        uint16_t step = (trainer_is_live() && policy.step) ? policy.step : 1u;
        uint16_t limits[3] = { lo, hi, step };
        if (uuid == 0x2acc) {
            if (ctrl_log_enabled(&cfg, id, current_ctrl_ep())) {
                bridge_log("FTMS RD ep=%d 2acc caps=%04x", (int)id, (unsigned)(can_ctrl ? caps : 0u));
            }
            return os_mbuf_append(ctx->om, features, sizeof(features)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
        }
        if (uuid == 0x2ad8 && can_ctrl) return os_mbuf_append(ctx->om, limits, sizeof(limits)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
#ifdef CONFIG_XXPRO_RADIO_TEST
    return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
#endif
    if (!endpoint_can_control(&cfg, id) || handle != ctrl_h || !ep[id].indicate) {
        if (ctrl_log_enabled(&cfg, id, current_ctrl_ep())) {
            uint16_t sup = 0;
            if (rej_log_allow(&ctrl_rej_st, id, millis(), &sup)) {
                if (sup) {
                    bridge_log("CTRL PRE_REJ ep=%d can=%d ind=%d sup=%u", (int)id,
                               endpoint_can_control(&cfg, id) ? 1 : 0, ep[id].indicate ? 1 : 0, (unsigned)sup);
                } else {
                    bridge_log("CTRL PRE_REJ ep=%d can=%d ind=%d", (int)id,
                               endpoint_can_control(&cfg, id) ? 1 : 0, ep[id].indicate ? 1 : 0);
                }
            }
        }
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
    unsigned len = OS_MBUF_PKTLEN(ctx->om);
    if (!len || len > 7) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t raw[7];
    if (os_mbuf_copydata(ctx->om, 0, len, raw)) return BLE_ATT_ERR_UNLIKELY;
    if (!enqueue_cmd((uint8_t)id, raw, (uint8_t)len)) return BLE_ATT_ERR_INSUFFICIENT_RES;
    return 0;
}

static int cps_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (ctx->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    uint16_t uuid = ble_uuid_u16(ctx->chr->uuid);
    if (uuid == 0x2a65) {
        uint32_t feat = 0x00000008u; // Crank Revolution Data Supported
        return os_mbuf_append(ctx->om, &feat, sizeof(feat)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (uuid == 0x2a5d) {
        uint8_t loc = 13; // Rear Hub
        return os_mbuf_append(ctx->om, &loc, sizeof(loc)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

static int csc_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (ctx->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    uint16_t uuid = ble_uuid_u16(ctx->chr->uuid);
    if (uuid == 0x2a5c) {
        uint16_t feat = 0x0003u; // Wheel + Crank Revolution Data Supported
        return os_mbuf_append(ctx->om, &feat, sizeof(feat)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (uuid == 0x2a5d) {
        uint8_t loc = 13; // Rear Hub
        return os_mbuf_append(ctx->om, &loc, sizeof(loc)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

static int dis_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (ctx->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    uint16_t uuid = ble_uuid_u16(ctx->chr->uuid);
    enum endpoint id = role(c);
    const char *s = NULL;
    if (id == TACX_EP) {
        if (uuid == 0x2a29) s = "Tacx";
        else if (uuid == 0x2a24) {
            const char *m = tacx_model_dis_str(cfg.tacx_model);
            s = (m && m[0] == 'T') ? (m + 1) : m; // "2875" / "2980" / "8000"
        }
        else if (uuid == 0x2a25) s = "000001";
        else if (uuid == 0x2a27) s = "2.0";
        else if (uuid == 0x2a26) s = "4.10.0";
    } else {
        if (uuid == 0x2a29) s = "ThinkRider / XXPRO";
#if CONFIG_IDF_TARGET_ESP32S3
        else if (uuid == 0x2a24) s = "XXPRO-S3";
#elif CONFIG_IDF_TARGET_ESP32C3
        else if (uuid == 0x2a24) s = "XXPRO-C3";
#else
        else if (uuid == 0x2a24) s = "XXPRO";
#endif
        else if (uuid == 0x2a25) s = "000001";
        else if (uuid == 0x2a27) s = "1.0";
        else if (uuid == 0x2a26) s = "3.10.4";
    }
    if (!s) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    return os_mbuf_append(ctx->om, s, (uint16_t)strlen(s)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

static void handle_admin_cmd(const uint8_t *buf, size_t len) {
    if (!len) return;
    uint8_t cmd = buf[0];
    admin_hb_ms = millis();

    if (cmd == 0x01) {
        bool ok = config_save_nvs();
        bridge_log("NVS save %s", ok ? "ok" : "fail");
        admin_cmd_ack(cmd, ok ? 0 : 1);
        return;
    }
    if (cmd == 0x02) {
        bool ok = config_erase_nvs();
        config_defaults(&cfg);
        memset(&hr_hist, 0, sizeof(hr_hist));
        safety_unload_web_manual("reset defaults", false);
        hr_client_close();
        sync_ep_enable_state();
        sync_hrs_state();
        release_adv(EP_ZHIQI);
        release_adv(EP_FTMS);
        release_adv(EP_TACX);
        release_adv(EP_HR);
        ensure_online_state();
        advertise();
        bridge_log("CFG factory reset");
        admin_cmd_ack(cmd, ok ? 0 : 1);
        return;
    }
    if (cmd == 0x03) {
        bridge_log("SYS rebooting");
        admin_cmd_ack(cmd, 0);
        reboot_at_ms = millis() + 300;
        return;
    }
    if (cmd == 0x04) {
        disconnect_downstream();
        bridge_log("EP downstream reset");
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x05) {
        bridge_log("TRAINER manual reconnect");
        if (trainer_is_live() || trainer_joining()) trainer_close();
        else trainer_scan();
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x06) {
        // Start paced replay of buffered boot/event logs to ADMIN_LOG
        if (log_count) {
            replay_pos = (log_head + LOG_RING_CAP - log_count) % LOG_RING_CAP;
            replay_rem = log_count;
        } else {
            replay_rem = 0;
        }
        admin_cmd_ack(cmd, 0);
        log_hr_history();
        return;
    }
    if (cmd == 0x07) {
        trainer_discovery_start();
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x08) {
        stats.frames = stats.tx[0] = stats.tx[1] = stats.tx_ep4 = 0;
        stats.drops = stats.requests = stats.ok = stats.errors = stats.merged = stats.disconnects = 0;
        stats.last_rtt_ms = 0;
        btn_event_count = 0;
        bridge_log("STAT counters cleared");
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x09) {
        bridge_log("HR manual reconnect");
        if (hr_client_joining()) hr_client_close();
        trainer_scan();
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x10) {
        // Keepalive heartbeat
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x1F) {
        safety_unload_web_manual("EMERGENCY UNLOAD", true);
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x20) {
        // Query onboard Flash log usage info
        log_store_info_t info;
        log_store_get_info(&info);
        if (ep[ADMIN].conn != NO_LINK && ep[ADMIN].admin_cmd) {
            uint8_t rsp[15];
            rsp[0] = 0x80;
            rsp[1] = 0x20;
            rsp[2] = info.enabled ? 0 : 1;
            put16(rsp + 3, info.used_sectors);
            put16(rsp + 5, info.total_sectors);
            put32(rsp + 7, info.used_bytes);
            put32(rsp + 11, info.boot_id);
            struct os_mbuf *m = ble_hs_mbuf_from_flat(rsp, sizeof(rsp));
            if (m) ble_gatts_notify_custom(ep[ADMIN].conn, admin_cmd_h, m);
        }
        return;
    }
    if (cmd == 0x21 && len == 5) {
        // Wall-clock time sync (uint32_t unix_sec LE)
        uint32_t unix_s = (uint32_t)buf[1] | ((uint32_t)buf[2] << 8) |
                          ((uint32_t)buf[3] << 16) | ((uint32_t)buf[4] << 24);
        log_store_append_time_sync((uint32_t)(millis() / 1000), (uint64_t)unix_s * 1000ULL);
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x22 && len >= 2) {
        // Start chunked binary Flash log dump over ADMIN_LOG
        uint8_t scope = buf[1];
        uint16_t minutes = (len >= 4) ? (uint16_t)(buf[2] | ((uint16_t)buf[3] << 8)) : 60u;
        if (ble_dump_active) {
            log_store_iter_close(&ble_dump_iter);
            ble_dump_active = false;
            ble_dump_pending_len = 0;
        }
        log_store_flush_sync(300);
        if (!log_store_iter_open(&ble_dump_iter, scope, minutes)) {
            admin_cmd_ack(cmd, 1);
            return;
        }
        admin_cmd_ack(cmd, 0);
        ble_dump_seq = 0;
        ble_dump_sent = 0;
        ble_dump_crc = 0xFFFFFFFFu;
        ble_dump_pending_len = 0;
        uint16_t mtu = (ep[ADMIN].conn != NO_LINK) ? ble_att_mtu(ep[ADMIN].conn) : 23u;
        uint16_t cap = (mtu > 11u) ? (uint16_t)(mtu - 7u) : 16u;
        if (cap > 220u) cap = 220u;
        ble_dump_chunk_cap = cap;
        uint32_t total_bytes = log_store_iter_total_bytes(&ble_dump_iter);
        uint32_t total_chunks = (total_bytes + cap - 1u) / cap;
        if (ep[ADMIN].conn != NO_LINK && ep[ADMIN].admin_log) {
            uint8_t hdr[14];
            hdr[0] = 0xFF;
            hdr[1] = 0x01;
            put32(hdr + 2, total_bytes);
            put32(hdr + 6, total_chunks);
            put32(hdr + 10, ble_dump_iter.boot_id);
            struct os_mbuf *m = ble_hs_mbuf_from_flat(hdr, sizeof(hdr));
            if (m) ble_gatts_notify_custom(ep[ADMIN].conn, admin_log_h, m);
        }
        ble_dump_active = true;
        return;
    }
    if (cmd == 0x23) {
        if (ble_dump_active) {
            log_store_iter_close(&ble_dump_iter);
            ble_dump_active = false;
            ble_dump_pending_len = 0;
        }
        admin_cmd_ack(cmd, 0);
        return;
    }
    if (cmd == 0x24) {
        if (ble_dump_active) {
            log_store_iter_close(&ble_dump_iter);
            ble_dump_active = false;
            ble_dump_pending_len = 0;
        }
        log_store_clear_async();
        admin_cmd_ack(cmd, 0);
        return;
    }

    // Manual trainer control commands (0x11..0x14)
    if (cmd >= 0x11 && cmd <= 0x14) {
        if (!trainer_is_live()) {
            bridge_log("MANUAL err trainer offline");
            admin_cmd_ack(cmd, 4);
            return;
        }
        uint8_t ftms[7];
        uint8_t flen = 0;
        if (cmd == 0x11 && len == 3) {
            ftms[0] = 0x05; ftms[1] = buf[1]; ftms[2] = buf[2]; flen = 3;
        } else if (cmd == 0x12 && len == 7) {
            ftms[0] = 0x11; memcpy(ftms + 1, buf + 1, 6); flen = 7;
        } else if (cmd == 0x13 && len == 2) {
            ftms[0] = 0x04; ftms[1] = buf[1]; flen = 2;
        } else if (cmd == 0x14 && len >= 2 && len <= 3) {
            memcpy(ftms, buf + 1, len - 1); flen = (uint8_t)(len - 1);
        } else {
            admin_cmd_ack(cmd, 3);
            return;
        }

        if (cfg.ctrl_mode != CTRL_MODE_WEB) {
            cfg.ctrl_mode = CTRL_MODE_WEB;
            queued = 0;
        }
        web_manual_active = true;

        if (!policy.granted && ftms[0] != 0x00) {
            uint8_t req0[1] = { 0x00 };
            enqueue_cmd(ADMIN, req0, 1);
        }
        if (!enqueue_cmd(ADMIN, ftms, flen)) {
            admin_cmd_ack(cmd, 5);
            return;
        }
        char hx[16];
        fmt_hex(ftms, flen, hx, sizeof(hx));
        bridge_log("MANUAL tx %s", hx);
        admin_cmd_ack(cmd, 0);
        return;
    }

    admin_cmd_ack(cmd, 2);
}

static int admin_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (role(c) != ADMIN) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    admin_hb_ms = millis();

    if (handle == admin_state_h && ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t st[ADMIN_STATE_LEN];
        encode_admin_state(st);
        return os_mbuf_append(ctx->om, st, sizeof(st)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (handle == admin_cfg_h) {
        if (ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
            uint8_t raw[ADMIN_CONFIG_LEN];
            config_encode(&cfg, raw);
            return os_mbuf_append(ctx->om, raw, sizeof(raw)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
        }
        if (ctx->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
            unsigned plen = OS_MBUF_PKTLEN(ctx->om);
            if (plen != ADMIN_CONFIG_LEN && plen != 166u && plen != 144u && plen != 124u && plen != 100u && plen != 76u) {
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            }
            uint8_t raw[ADMIN_CONFIG_LEN];
            config_encode(&cfg, raw);
            if (os_mbuf_copydata(ctx->om, 0, plen, raw)) return BLE_ATT_ERR_UNLIKELY;
            if (plen < 144u) {
                if (raw[3] & SYS_FLAG_EXPOSE_HRS) raw[124] |= (uint8_t)(HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1);
                else raw[124] &= (uint8_t)~(HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1);
            }
            xxpro_config_t next;
            if (!config_decode(raw, &next)) return BLE_ATT_ERR_UNLIKELY;

            bool name0_chg = strcmp(cfg.trainer_name, next.trainer_name) != 0;
            bool ep0_name_chg = strcmp(cfg.ep0_name, next.ep0_name) != 0;
            bool name1_chg = strcmp(cfg.ctrl_name, next.ctrl_name) != 0;
            bool hr_name_chg = strcmp(cfg.hr_name, next.hr_name) != 0;
            bool hr_adv_chg = strcmp(cfg.hr_adv_name, next.hr_adv_name) != 0;
            bool tacx_name_chg = strcmp(cfg.tacx_name, next.tacx_name) != 0;
            bool tacx_en_chg = ((cfg.tacx_flags ^ next.tacx_flags) & TACX_FLAG_ENABLE) != 0;
            bool tacx_model_chg = (cfg.tacx_model != next.tacx_model);
            bool hr_out_chg = (cfg.hr_out_flags != next.hr_out_flags) ||
                              (((cfg.tacx_flags ^ next.tacx_flags) & TACX_FLAG_EMBED_HR) != 0);
            bool ch2_ep0_chg = ((cfg.hr_out_flags ^ next.hr_out_flags) & HR_OUT_FTMS_EP0) != 0;
            bool ch2_ep1_chg = ((cfg.hr_out_flags ^ next.hr_out_flags) & HR_OUT_FTMS_EP1) != 0;
            bool ep_en_chg = ((cfg.sys_flags ^ next.sys_flags) & (SYS_FLAG_EP0_DISABLE | SYS_FLAG_EP1_DISABLE)) != 0 || tacx_en_chg;
            bool leaving_web = (cfg.ctrl_mode == CTRL_MODE_WEB && next.ctrl_mode != CTRL_MODE_WEB);
            bool mode_chg = (cfg.ctrl_mode != next.ctrl_mode);
            bool sim_mode_chg = (cfg.sim.mode != next.sim.mode);

            bool dbg_off = ((cfg.sys_flags & SYS_FLAG_DEBUG_LOG) != 0) && ((next.sys_flags & SYS_FLAG_DEBUG_LOG) == 0);
            uint8_t prev_nvs[ADMIN_CONFIG_LEN], next_nvs[ADMIN_CONFIG_LEN];
            config_prepare_nvs(&cfg, prev_nvs);
            config_prepare_nvs(&next, next_nvs);

            cfg = next;
            if (dbg_off) {
                rej_log_reset_all(&ctrl_rej_st);
                rej_log_reset_all(&fec_rej_st);
            }
            if (hr_name_chg && cfg.hr_name[0] && !name_has_wildcard(cfg.hr_name)) {
                hr_hist_record(&hr_hist, cfg.hr_name);
            }
            if (memcmp(prev_nvs, next_nvs, ADMIN_CONFIG_LEN) != 0) {
                config_save_nvs();
            }
            if (cfg.sim.power_smooth_s == 0) power_smooth_reset(&pwr_smooth);
            if (leaving_web) safety_unload_web_manual("released to app", false);
            else if (cfg.ctrl_mode == CTRL_MODE_WEB) web_manual_active = true;
            else if (mode_chg || sim_mode_chg) clear_control();

            if (!(cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) || cfg.sim.synth_hr_bpm >= 50) hr_client_close();
            if (hr_name_chg) hr_client_close();
            if (ep_en_chg) sync_ep_enable_state();
            if (hr_out_chg) sync_hrs_state();
            // Force downstream reconnect when channel 2 HRS visibility toggles so App re-discovers & subscribes 0x2A37
            if (ch2_ep0_chg && ep[EP_ZHIQI].conn != NO_LINK) {
                bridge_log("EP1 reconnect for HRS rediscovery");
                ble_gap_terminate(ep[EP_ZHIQI].conn, BLE_ERR_REM_USER_CONN_TERM);
            }
            if ((ch2_ep1_chg || tacx_en_chg) && ep[EP_FTMS].conn != NO_LINK) {
                bridge_log("EP2 reconnect for GATT rediscovery");
                ble_gap_terminate(ep[EP_FTMS].conn, BLE_ERR_REM_USER_CONN_TERM);
            }
            if (name0_chg || ep0_name_chg) release_adv(EP_ZHIQI);
            if (name0_chg && (trainer_is_live() || trainer_joining())) trainer_close();
            if (name1_chg) release_adv(EP_FTMS);
            if (tacx_name_chg || tacx_model_chg) release_adv(EP_TACX);
            if (hr_adv_chg) release_adv(EP_HR);
            ensure_online_state();
            advertise();
            if ((cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) && hr_has_target() && cfg.sim.synth_hr_bpm < 50 && !hr_client_joining()) {
                trainer_scan();
            }
            if (hr_name_chg) log_hr_history();
            bridge_log("CFG mode=%u prio=%u>%u>%u ep1=%u ep2=%u ep3=%u ep4=%u sim=%u dbg=%u",
                       cfg.ctrl_mode,
                       cfg.ctrl_prio[0], cfg.ctrl_prio[1], cfg.ctrl_prio[2],
                       ep_enabled(EP_ZHIQI) ? 1u : 0u,
                       ep_enabled(EP_FTMS) ? 1u : 0u,
                       ep_enabled(EP_TACX) ? 1u : 0u,
                       ep_enabled(EP_HR) ? 1u : 0u,
                       cfg.sim.mode,
                       (cfg.sys_flags & SYS_FLAG_DEBUG_LOG) ? 1u : 0u);
            return 0;
        }
    }
    if (handle == admin_cmd_h && ctx->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t buf[20];
        unsigned len = OS_MBUF_PKTLEN(ctx->om);
        if (!len || len > sizeof(buf)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        if (os_mbuf_copydata(ctx->om, 0, len, buf)) return BLE_ATT_ERR_UNLIKELY;
        handle_admin_cmd(buf, len);
        return 0;
    }
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

#define CHR16(id, cb, perms, h) \
    { .uuid = BLE_UUID16_DECLARE(id), .access_cb = cb, .flags = perms, .val_handle = h }

static const struct ble_gatt_chr_def ftms_chars[] = {
    CHR16(0x2acc, ftms_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2ad2, ftms_access_cb, BLE_GATT_CHR_F_NOTIFY, &data_h),
    CHR16(0x2ad8, ftms_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2ad9, ftms_access_cb, BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_INDICATE, &ctrl_h),
    CHR16(0x2ada, ftms_access_cb, BLE_GATT_CHR_F_NOTIFY, &status_h),
    {0}
};

static const struct ble_gatt_chr_def cps_chars[] = {
    CHR16(0x2a63, cps_access_cb, BLE_GATT_CHR_F_NOTIFY, &cps_h),
    CHR16(0x2a65, cps_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2a5d, cps_access_cb, BLE_GATT_CHR_F_READ, NULL),
    {0}
};

static const struct ble_gatt_chr_def csc_chars[] = {
    CHR16(0x2a5b, csc_access_cb, BLE_GATT_CHR_F_NOTIFY, &csc_h),
    CHR16(0x2a5c, csc_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2a5d, csc_access_cb, BLE_GATT_CHR_F_READ, NULL),
    {0}
};

static const struct ble_gatt_chr_def dis_chars[] = {
    CHR16(0x2a29, dis_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2a24, dis_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2a25, dis_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2a27, dis_access_cb, BLE_GATT_CHR_F_READ, NULL),
    CHR16(0x2a26, dis_access_cb, BLE_GATT_CHR_F_READ, NULL),
    {0}
};

static const struct ble_gatt_chr_def admin_chars[] = {
    { .uuid = ADMIN_UUID128(0x01), .access_cb = admin_access_cb,
      .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &admin_state_h },
    { .uuid = ADMIN_UUID128(0x02), .access_cb = admin_access_cb,
      .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE, .val_handle = &admin_cfg_h },
    { .uuid = ADMIN_UUID128(0x03), .access_cb = admin_access_cb,
      .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY, .val_handle = &admin_cmd_h },
    { .uuid = ADMIN_UUID128(0x04), .access_cb = admin_access_cb,
      .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &admin_log_h },
    {0}
};

static int hrs_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (!ep_hr_service_allowed(role(c))) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    if (ctx->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    uint16_t uuid = ble_uuid_u16(ctx->chr->uuid);
    if (uuid == 0x2a38) {
        uint8_t loc = 1; // Chest
        return os_mbuf_append(ctx->om, &loc, sizeof(loc)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

static const struct ble_gatt_chr_def hrs_chars[] = {
    CHR16(0x2a37, hrs_access_cb, BLE_GATT_CHR_F_NOTIFY, &hr_h),
    CHR16(0x2a38, hrs_access_cb, BLE_GATT_CHR_F_READ, NULL),
    {0}
};

static int fec_access_cb(uint16_t c, uint16_t handle, struct ble_gatt_access_ctxt *ctx, void *arg) {
    (void)arg;
    enum endpoint id = role(c);
    if (id != TACX_EP || !online || !ep_enabled(TACX_EP)) {
        if (ctrl_log_enabled(&cfg, id, current_ctrl_ep())) {
            uint16_t sup = 0;
            if (rej_log_allow(&fec_rej_st, id, millis(), &sup)) {
                if (sup) {
                    bridge_log("FEC REJ ep=%d on=%d en=%d sup=%u", (int)id, online ? 1 : 0,
                               ep_enabled(TACX_EP) ? 1 : 0, (unsigned)sup);
                } else {
                    bridge_log("FEC REJ ep=%d on=%d en=%d", (int)id, online ? 1 : 0,
                               ep_enabled(TACX_EP) ? 1 : 0);
                }
            }
        }
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (handle != fec_tx_h || ctx->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;

    unsigned len = OS_MBUF_PKTLEN(ctx->om);
    if (!len || len > 20) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t raw[20];
    if (os_mbuf_copydata(ctx->om, 0, len, raw)) return BLE_ATT_ERR_UNLIKELY;

    bool log_fec = ctrl_log_enabled(&cfg, id, current_ctrl_ep());
    if (log_fec) {
        char hx[44];
        fmt_hex(raw, len, hx, sizeof(hx));
        bridge_log("FEC RX len=%u %s", len, hx);
    }

    uint8_t ftms_cmd[7];
    uint8_t ftms_len = 0;
    uint8_t reply[TACX_FEC_FRAME_LEN];
    uint8_t page = 0;
    bool can_ctrl = (current_ctrl_ep() == EP_TACX);
    tacx_rx_kind_t kind = tacx_fec_handle_rx(&tacx_fec, raw, len, cfg.tacx_model, can_ctrl,
                                             ftms_cmd, &ftms_len, reply, &page);
    if (kind == TACX_RX_SEND_PAGE) {
        if (ep[EP_TACX].conn != NO_LINK && ep[EP_TACX].fec_notify) {
            struct os_mbuf *m = ble_hs_mbuf_from_flat(reply, TACX_FEC_FRAME_LEN);
            if (m) ble_gatts_notify_custom(ep[EP_TACX].conn, fec_rx_h, m);
        }
        if (log_fec) bridge_log("FEC TX p=%02x", reply[4]);
    } else if (kind == TACX_RX_FTMS_CMD && ftms_len > 0) {
        if (can_ctrl) {
            if (!policy.granted && ftms_cmd[0] != 0x00) {
                uint8_t req0[1] = { 0x00 };
                enqueue_cmd(EP_TACX, req0, 1);
            }
            enqueue_cmd(EP_TACX, ftms_cmd, ftms_len);
        } else if (log_fec) {
            bridge_log("FEC IGN p=%02x (prio)", page);
        }
    } else if (kind == TACX_RX_UNKNOWN) {
        if (log_fec) bridge_log("FEC UNK p=%02x", page);
    } else if (kind == TACX_RX_INVALID) {
        if (log_fec) bridge_log("FEC BAD len=%u", len);
    }
    return 0;
}

static const struct ble_gatt_chr_def fec_chars[] = {
    { .uuid = TACX_FEC_UUID128(0xc2), .access_cb = fec_access_cb,
      .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &fec_rx_h },
    { .uuid = TACX_FEC_UUID128(0xc3), .access_cb = fec_access_cb,
      .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP, .val_handle = &fec_tx_h },
    {0}
};

static const struct ble_gatt_svc_def services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x1826), .characteristics = ftms_chars },
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x1818), .characteristics = cps_chars },
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x1816), .characteristics = csc_chars },
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x180d), .characteristics = hrs_chars },
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x180a), .characteristics = dis_chars },
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = TACX_FEC_UUID128(0xc1), .characteristics = fec_chars },
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = ADMIN_UUID128(0x00), .characteristics = admin_chars },
    {0}
};

static void bind_link(int i, uint16_t c) {
    if (i < 0 || i > 4 || c == NO_LINK) return;
    if ((i == EP_ZHIQI || i == EP_FTMS || i == EP_TACX) && (!online || !ep_enabled(i))) { ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM); return; }
    if (i == EP_HR && !ep_enabled(EP_HR)) { ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM); return; }
    if (ep[i].conn == c) return;
    if (ep[i].conn != NO_LINK || role(c) != EP_UNKNOWN) {
        ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM);
        return;
    }
    ep[i].conn = c;
    ep[i].notify = ep[i].status = ep[i].indicate = ep[i].cps_notify = ep[i].csc_notify = ep[i].hr_notify = ep[i].fec_notify = false;
    ep[i].admin_state = ep[i].admin_cmd = ep[i].admin_log = false;
    if (i == EP_ADMIN) admin_hb_ms = millis();
    bridge_log("LINK ep=%d h=%u", i, c);
}

static int gap_cb(struct ble_gap_event *e, void *arg) {
    struct endpoint_state *p = arg;
    int i = p == &ep[0] ? 0 : (p == &ep[1] ? 1 : (p == &ep[2] ? 2 : (p == &ep[3] ? 3 : (p == &ep[4] ? 4 : -1))));
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (!e->connect.status) {
            uint16_t c = e->connect.conn_handle;
            struct ble_gap_conn_desc desc;
            if (i < 0 || ((i == EP_ZHIQI || i == EP_FTMS || i == EP_TACX) && (!online || !ep_enabled(i))) || (i == EP_HR && !ep_enabled(EP_HR))) {
                ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM);
                break;
            }
            if (!ble_gap_conn_find(c, &desc)) {
                for (int j = 0; j < 5; j++) {
                    if (!memcmp(desc.our_ota_addr.val, ep[j].addr.val, 6)) {
                        if (i != j) { ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM); return 0; }
                        break;
                    }
                }
            }
            bind_link(i, c);
            if (ep[i].conn == c) release_adv(i);
        }
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (!e->adv_complete.reason && e->adv_complete.instance == i)
            ESP_LOGI(TAG, "Connected via advertising set %d", i);
        break;
    case BLE_GAP_EVENT_DISCONNECT: {
        enum endpoint id = role(e->disconnect.conn.conn_handle);
        if (id == UNKNOWN) break;
        ep[id].conn = NO_LINK;
        ep[id].notify = ep[id].status = ep[id].indicate = ep[id].cps_notify = ep[id].csc_notify = ep[id].hr_notify = ep[id].fec_notify = false;
        ep[id].admin_state = ep[id].admin_cmd = ep[id].admin_log = false;
        rej_log_reset(&ctrl_rej_st, id);
        rej_log_reset(&fec_rej_st, id);
        bridge_log("DISC ep=%d r=%d", id, e->disconnect.reason);
        if (id == EP_ZHIQI || id == EP_FTMS || id == EP_TACX) {
            uint8_t disc_owner = endpoint_to_owner(id);
            bool owned = !web_manual_active &&
                ((policy.granted && policy.owner == disc_owner) || (active.n && active.src == (uint8_t)id));
            if (owned) {
                clear_control();
            }
        } else if (id == EP_ADMIN) {
            replay_rem = 0;
            if (ble_dump_active) {
                log_store_iter_close(&ble_dump_iter);
                ble_dump_active = false;
                ble_dump_pending_len = 0;
            }
            safety_unload_web_manual("admin disconnected -> unload", false);
        }
        break;
    }
    case BLE_GAP_EVENT_SUBSCRIBE: {
        enum endpoint id = role(e->subscribe.conn_handle);
        if (id == UNKNOWN) break;
        uint16_t ah = e->subscribe.attr_handle;
        if (ah == data_h) {
            ep[id].notify = e->subscribe.cur_notify;
            bridge_log("SUB ep=%d data=%d", id, ep[id].notify);
        } else if (ah == status_h) {
            ep[id].status = e->subscribe.cur_notify;
            if (ctrl_log_enabled(&cfg, id, current_ctrl_ep())) bridge_log("SUB ep=%d st=%d", id, ep[id].status);
        } else if (ah == ctrl_h) {
            ep[id].indicate = e->subscribe.cur_indicate;
            if (ctrl_log_enabled(&cfg, id, current_ctrl_ep())) bridge_log("SUB ep=%d ctrl=%d", id, ep[id].indicate);
        } else if (ah == cps_h) {
            ep[id].cps_notify = e->subscribe.cur_notify;
            bridge_log("SUB ep=%d cps=%d", id, ep[id].cps_notify);
        } else if (ah == csc_h) {
            ep[id].csc_notify = e->subscribe.cur_notify;
            bridge_log("SUB ep=%d csc=%d", id, ep[id].csc_notify);
        } else if (ah == hr_h && ep_hr_service_allowed(id)) {
            ep[id].hr_notify = e->subscribe.cur_notify;
            bridge_log("SUB ep=%d hr=%d", id, ep[id].hr_notify);
        } else if (ah == fec_rx_h) {
            if (id == TACX_EP) ep[id].fec_notify = e->subscribe.cur_notify;
            if (ctrl_log_enabled(&cfg, id, current_ctrl_ep())) bridge_log("SUB ep=%d fec=%d", id, e->subscribe.cur_notify);
        }
        else if (ah == admin_state_h) ep[id].admin_state = e->subscribe.cur_notify;
        else if (ah == admin_cmd_h) ep[id].admin_cmd = e->subscribe.cur_notify;
        else if (ah == admin_log_h) ep[id].admin_log = e->subscribe.cur_notify;
        break;
    }
    case BLE_GAP_EVENT_NOTIFY_TX:
        if (e->notify_tx.indication && e->notify_tx.attr_handle == ctrl_h &&
            role(e->notify_tx.conn_handle) == indicating_ep && e->notify_tx.status) {
            if (e->notify_tx.status != BLE_HS_EDONE) {
                stats.errors++;
                bridge_log("WARN indication=%d", e->notify_tx.status);
            }
            indicating = 0;
            indicating_ep = UNKNOWN;
        }
        break;
    }
    return 0;
}

void bridge_online(void) {
    led.sim = false;
    led.pulse = 0;
    online = true;
    stats.next = millis() + 30000;
    stats.last = 0;
    stats.mode = stats.target = stats.res_level = 0;
    stats.grade = 0;
    bridge_log("LIVE FTMS caps=%04x lo=%u hi=%u", policy.capabilities, policy.lo, policy.hi);
    if (!cfg.ep0_name[0] && name_has_wildcard(cfg.trainer_name) && trainer_live_name()[0]) release_adv(EP_ZHIQI);
    advertise();
}

void bridge_offline(void) {
    if (online) {
        stats.disconnects++;
        summary();
        log_store_request_flush();
    }
    web_manual_active = false;
    if (cfg.ctrl_mode == CTRL_MODE_WEB) cfg.ctrl_mode = CTRL_MODE_EP1;
    clear_control();
    if (!offline_sim_enabled()) {
        stop_bridge_eps();
    }
}

static void send_ftms_data_to_ep(int i, const bike_sample_t *raw, uint32_t seq) {
    bike_sample_t out_s;
    uint8_t pkt[9];
    size_t plen = transform_bike_data(&cfg, (enum endpoint)i, raw, seq, &out_s, pkt);
    if (i == EP_FTMS || (i == EP_ZHIQI && !(cfg.sim.scope & 0x02u))) stats.out = out_s;
    if (ep[i].conn == NO_LINK || !ep[i].notify) return;
    struct os_mbuf *m = ble_hs_mbuf_from_flat(pkt, (uint16_t)plen);
    int rc = m ? ble_gatts_notify_custom(ep[i].conn, data_h, m) : BLE_HS_ENOMEM;
    if (rc) {
        stats.drops++;
        if (!stats.last_warn || millis() - stats.last_warn >= 5000) {
            stats.last_warn = millis();
            bridge_log("WARN notify ep=%d rc=%d", i, rc);
        }
    } else if (i == EP_ZHIQI) {
        stats.tx[0]++;
    } else if (i == EP_FTMS) {
        stats.tx[1]++;
    } else if (i == EP_TACX) {
        stats.tx_ep4++;
    }
}

void bridge_bike_data(const bike_sample_t *sample) {
    if (!online || !sample) return;
    int64_t now = millis();
    if (stats.last && now - stats.last >= 1500) bridge_log("WARN gap=%ums", (unsigned)(now - stats.last));
    stats.last = now;
    stats.frames++;
    stats.raw = *sample;
    if (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) {
        uint8_t strap_bpm = hr_client_bpm();
        if (strap_bpm > 0) stats.raw.hr_bpm = strap_bpm;
    }

    bike_sample_t smoothed = stats.raw;
    smoothed.watts = power_smooth_push(&pwr_smooth, stats.raw.watts, cfg.sim.power_smooth_s);

    static const int data_eps[3] = { VIEW, CONTROL, TACX_EP };
    for (int k = 0; k < 3; k++) {
        int i = data_eps[k];
        uint8_t scope_bit = (i == VIEW) ? 0x01u : (i == CONTROL ? 0x02u : 0x04u);
        bool is_synth = (cfg.sim.mode == SIM_SYNTHETIC) && ((cfg.sim.scope & scope_bit) != 0);
        if (is_synth) continue; // handled by 4 Hz synthetic generator
        if (i == TACX_EP && !ep_enabled(TACX_EP)) continue;
        send_ftms_data_to_ep(i, &smoothed, stats.frames);
    }
}

void bridge_notify(bool status, const uint8_t *raw, size_t len) {
    if (!online) return;
    if (!status) {
        bike_sample_t parsed;
        if (parse_ftms_bike_data(raw, len, &parsed)) bridge_bike_data(&parsed);
        return;
    }

    static const int st_eps[3] = { VIEW, CONTROL, TACX_EP };
    for (int k = 0; k < 3; k++) {
        int i = st_eps[k];
        if (ep[i].conn == NO_LINK || !ep[i].status) continue;
        struct os_mbuf *m = ble_hs_mbuf_from_flat(raw, (uint16_t)len);
        int rc = m ? ble_gatts_notify_custom(ep[i].conn, status_h, m) : BLE_HS_ENOMEM;
        if (rc) stats.drops++;
    }
}

static void respond_control_ep(enum endpoint ep_id, const uint8_t *v) {
    if (ep_id != VIEW && ep_id != CONTROL && ep_id != TACX_EP) return;
    if (ep[ep_id].conn == NO_LINK || !ep[ep_id].indicate) return;
    struct os_mbuf *m = ble_hs_mbuf_from_flat(v, 3);
    indicating = millis();
    indicating_ep = ep_id;
    if (!m || ble_gatts_indicate_custom(ep[ep_id].conn, ctrl_h, m)) {
        stats.errors++;
        bridge_log("ERR indication failed");
        indicating = 0;
        indicating_ep = UNKNOWN;
        if (trainer_is_live()) trainer_close();
    }
}

static void record_accepted_mode(const uint8_t *cmd) {
    if (cmd[0] == 5 || cmd[0] == 17) {
        if (stats.mode != cmd[0]) bridge_log("MODE %s", cmd[0] == 5 ? "ERG" : "SIM");
        int value = cmd[0] == 5
            ? (int)(cmd[1] | ((uint16_t)cmd[2] << 8))
            : (int)(int16_t)(cmd[3] | ((uint16_t)cmd[4] << 8));
        feedback(&led, millis(), cmd[0], value, stats.mode, stats.target);
        stats.mode = cmd[0];
        stats.target = cmd[0] == 5 ? (unsigned)(cmd[1] | ((uint16_t)cmd[2] << 8)) : 0;
        stats.grade = cmd[0] == 17 ? (int)(int16_t)(cmd[3] | ((uint16_t)cmd[4] << 8)) : 0;
    } else if (cmd[0] == 4) {
        stats.mode = 4;
        stats.res_level = cmd[1];
        bridge_log("MODE RES %u", stats.res_level);
    }
}

void bridge_reply(const uint8_t *raw, size_t n) {
    if (!online || !active.n || n != 3 || raw[0] != 128 || raw[1] != active.raw[0]) {
        stats.errors++;
        bridge_log("ERR unexpected reply");
        active.n = 0;
        return;
    }
    int64_t rtt = millis() - sent;
    if (rtt >= 0 && rtt < 60000) stats.last_rtt_ms = (unsigned)rtt;
    uint8_t src = active.src;
    if (raw[2] == 1) {
        stats.ok++;
        record_accepted_mode(active.raw);
        bridge_log("RX %02x%02x%02x ok %ums", raw[0], raw[1], raw[2], stats.last_rtt_ms);
    } else {
        stats.errors++;
        bridge_log("RX %02x%02x%02x rej %ums", raw[0], raw[1], raw[2], stats.last_rtt_ms);
    }
    if (raw[1] == 0) {
        policy.granted = (raw[2] == 1);
        policy.owner = policy.granted ? endpoint_to_owner((enum endpoint)src) : OWNER_NONE;
    }
    if (raw[2] == 5 || (raw[1] == 1 && raw[2] == 1)) {
        policy.granted = false;
        policy.owner = OWNER_NONE;
    }
    active.n = 0;
    if (src == VIEW || src == CONTROL || src == TACX_EP) respond_control_ep((enum endpoint)src, raw);
}

static void update_light(void) {
    static unsigned errors, drops;
    int64_t now = millis();
    if (errors != stats.errors || drops != stats.drops) {
        if (now >= led.alert) led.alert = now + 1000;
        errors = stats.errors;
        drops = stats.drops;
    }
    int64_t elapsed = now - led.boot;
    unsigned lvl = cfg.led_level;
#ifndef LIGHT_MONO
    if (elapsed < 2000 && now >= led.alert) {
        static const unsigned test[] = { 0x010101, 0x010000, 0x000100, 0x000001 };
        show(test[elapsed / 500] * lvl);
        return;
    }
#endif
    unsigned subs = 0;
    if (ep[EP_ZHIQI].conn != NO_LINK && ep[EP_ZHIQI].notify) subs |= 1u;
    if (ep[EP_FTMS].conn != NO_LINK && ep[EP_FTMS].notify) subs |= 2u;
    bool stale = trainer_is_live() && stats.last && now - stats.last >= 1500;
#ifdef LIGHT_MONO
    static int64_t next_log;
    bool joining = trainer_joining();
    if (now >= next_log) {
        ESP_LOGI(TAG, "HEARTBEAT uptime=%llds state=%s A=%u B=%u C=%u",
                 (long long)(elapsed / 1000),
                 online ? (stale ? "stale" : "online") : (joining ? "joining" : "search"),
                 subs & 1u, (subs >> 1) & 1u, ep[ADMIN].conn != NO_LINK ? 1u : 0u);
        next_log = now + 10000;
    }
    show(lvl ? mono_light(elapsed, now < led.alert || (online && stale), online, joining, subs) : 0);
#else
    bool moving = (stats.out.speed100 || stats.out.rpm2 || stats.out.watts > 0);
    static bool breathing;
    bool requested = available && online && subs == 3 && moving && !stale;
    if (requested != breathing) {
        breathing = requested;
        ESP_LOGI(TAG, "LED BREATH %s", breathing ? "ON" : "OFF");
    }
    show(render(&led, now, online, trainer_joining(), stats.frames != 0, subs, moving, stale, lvl));
#endif
}

static void poll_boot_button(int64_t now) {
#if BOOT_BTN_PIN >= 0
    bool pressed = (gpio_get_level(BOOT_BTN_PIN) == 0);
    button_event_t ev = button_step(&boot_btn, pressed, now);
    if (ev == BTN_NONE) return;
    btn_event_count++;
    if (ev == BTN_SHORT) {
        if (cfg.ctrl_mode == CTRL_MODE_LOCKED) cfg.ctrl_mode = CTRL_MODE_EP1;
        else {
            safety_unload_web_manual("btn lock", false);
            cfg.ctrl_mode = CTRL_MODE_LOCKED;
            clear_control();
        }
        led.color = (cfg.ctrl_mode == CTRL_MODE_LOCKED) ? YELLOW : WHITE;
        led.pulse = now + 250;
        bridge_log("BTN short -> mode=%u", cfg.ctrl_mode);
    } else if (ev == BTN_DOUBLE) {
        safety_unload_web_manual("BTN double unload", true);
        if (trainer_is_live() || trainer_joining()) trainer_close();
        else trainer_scan();
        led.color = CYAN;
        led.pulse = now + 350;
        bridge_log("BTN double -> unload & rescan");
    } else if (ev == BTN_LONG) {
        config_erase_nvs();
        config_defaults(&cfg);
        bridge_log("BTN long 5s -> factory reset");
        reboot_at_ms = now + 300;
    }
#else
    (void)now;
#endif
}

static void tick(struct ble_npl_event *event) {
    esp_task_wdt_reset();
    int64_t now = millis();
    if (reboot_at_ms && now >= reboot_at_ms) {
        log_store_flush_sync(500);
        esp_restart();
        return;
    }

    poll_boot_button(now);
    update_light();
#ifndef CONFIG_XXPRO_RADIO_TEST
    trainer_tick();
    hr_client_tick();
    if (online && now >= stats.next) {
        summary();
        stats.next = now + 30000;
    }
#endif

    // Web manual control disconnect / heartbeat watchdog (6s)
    if (web_manual_active && (ep[ADMIN].conn == NO_LINK || now - admin_hb_ms > 6000)) {
        safety_unload_web_manual("watchdog timeout -> unload", false);
    }

    // Periodically ensure all eligible advertising instances are active
    static int64_t next_adv;
    if (now >= next_adv) {
        advertise();
        next_adv = now + 1000;
    }

    // 4 Hz synthetic telemetry generator (when SIM_SYNTHETIC is active)
    static int64_t next_synth;
    if (online && cfg.sim.mode == SIM_SYNTHETIC && now >= next_synth) {
        next_synth = now + 250;
        sim_seq++;
        bike_sample_t base = stats.raw;
        if (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) {
            uint8_t strap_bpm = hr_client_bpm();
            if (strap_bpm > 0) base.hr_bpm = strap_bpm;
        }
        static const int synth_eps[3] = { VIEW, CONTROL, TACX_EP };
        for (int k = 0; k < 3; k++) {
            int i = synth_eps[k];
            uint8_t scope_bit = (i == VIEW) ? 0x01u : (i == CONTROL ? 0x02u : 0x04u);
            if ((cfg.sim.scope & scope_bit) != 0) {
                if (i == TACX_EP && !ep_enabled(TACX_EP)) continue;
                send_ftms_data_to_ep(i, &base, sim_seq);
            }
        }
    }

    // 4 Hz Tacx FE-C over BLE notify (EP4 only)
    static int64_t next_fec_4hz;
    if (online && ep_enabled(TACX_EP) && ep[TACX_EP].conn != NO_LINK && ep[TACX_EP].fec_notify && now >= next_fec_4hz) {
        next_fec_4hz = now + 250;
        bike_sample_t base = stats.raw;
        if (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) {
            uint8_t strap_bpm = hr_client_bpm();
            if (strap_bpm > 0) base.hr_bpm = strap_bpm;
        }
        bike_sample_t out_s;
        uint8_t dummy_pkt[9];
        transform_bike_data(&cfg, TACX_EP, &base, sim_seq, &out_s, dummy_pkt);
        tacx_fec_step(&tacx_fec, &out_s, 250u);
        uint8_t frame[TACX_FEC_FRAME_LEN];
        tacx_fec_build_next_tx(&tacx_fec, &out_s, cfg.tacx_model, frame);
        struct os_mbuf *m = ble_hs_mbuf_from_flat(frame, TACX_FEC_FRAME_LEN);
        int rc = m ? ble_gatts_notify_custom(ep[TACX_EP].conn, fec_rx_h, m) : BLE_HS_ENOMEM;
        if (rc) stats.drops++;
        else stats.tx_ep4++;
    }

    // 1 Hz BLE Heart Rate Service (0x180D / 0x2A37) notify to allowed endpoints (EP0, EP1, EP3, EP4)
    static int64_t next_hr_1hz;
    if (now >= next_hr_1hz) {
        next_hr_1hz = now + 1000;
        uint8_t bpm = effective_hr_bpm();
        if (bpm > 0) {
            static const int hr_eps[4] = { VIEW, CONTROL, HR_EP, TACX_EP };
            uint8_t hr_pkt[2] = { 0x06, bpm }; // Sensor contact supported & detected
            for (int k = 0; k < 4; k++) {
                int ei = hr_eps[k];
                if (ep_hr_service_allowed((enum endpoint)ei) && ep[ei].conn != NO_LINK && ep[ei].hr_notify) {
                    struct os_mbuf *m = ble_hs_mbuf_from_flat(hr_pkt, sizeof(hr_pkt));
                    if (m) ble_gatts_notify_custom(ep[ei].conn, hr_h, m);
                }
            }
        }
    }

    // 1 Hz BLE Cycling Power Service (0x1818) & CSC (0x1816) (EP0/EP1/EP4; 0x180D isolated)
    static int64_t next_1hz;
    if (online && now >= next_1hz) {
        next_1hz = now + 1000;
        static const int pwr_eps[3] = { VIEW, CONTROL, TACX_EP };
        bool any_cps = false;
        for (int k = 0; k < 3; k++) {
            if (ep[pwr_eps[k]].conn != NO_LINK && ep[pwr_eps[k]].cps_notify) any_cps = true;
        }
        if (any_cps) {
            uint8_t cps_pkt[8];
            pack_cps_measurement(&cps_state, stats.out.watts, stats.out.rpm2, 1000, cps_pkt);
            for (int k = 0; k < 3; k++) {
                int i = pwr_eps[k];
                if (ep[i].conn != NO_LINK && ep[i].cps_notify) {
                    struct os_mbuf *m = ble_hs_mbuf_from_flat(cps_pkt, sizeof(cps_pkt));
                    if (m) ble_gatts_notify_custom(ep[i].conn, cps_h, m);
                }
            }
        }
        bool any_csc = false;
        for (int k = 0; k < 3; k++) {
            if (ep[pwr_eps[k]].conn != NO_LINK && ep[pwr_eps[k]].csc_notify) any_csc = true;
        }
        if (any_csc) {
            uint8_t csc_pkt[11];
            pack_csc_measurement(&csc_state, stats.out.speed100, stats.out.rpm2, 1000, csc_pkt);
            for (int k = 0; k < 3; k++) {
                int i = pwr_eps[k];
                if (ep[i].conn != NO_LINK && ep[i].csc_notify) {
                    struct os_mbuf *m = ble_hs_mbuf_from_flat(csc_pkt, sizeof(csc_pkt));
                    if (m) ble_gatts_notify_custom(ep[i].conn, csc_h, m);
                }
            }
        }
        // 1 Hz compact binary Flash ride sample
        bool live = trainer_is_live();
        uint8_t mode_code = (stats.mode == 5) ? 1u : ((stats.mode == 17) ? 2u : ((stats.mode == 4) ? 3u : 0u));
        uint8_t sf = (uint8_t)(mode_code << LOG_SF_MODE_SHIFT);
        if (live) sf |= LOG_SF_LIVE;
        if (ep[EP_ZHIQI].conn != NO_LINK && ep[EP_ZHIQI].notify) sf |= LOG_SF_EP0_SUB;
        if (ep[EP_FTMS].conn != NO_LINK && ep[EP_FTMS].notify) sf |= LOG_SF_EP1_SUB;
        if (live && stats.last && (now - stats.last >= 1500)) sf |= LOG_SF_STALE;
        if (web_manual_active) sf |= LOG_SF_WEB_MANUAL;
        log_sample_t ls = {
            .uptime_s = (uint32_t)(now / 1000),
            .speed100 = stats.out.speed100,
            .rpm2 = stats.out.rpm2,
            .raw_watts = stats.raw.watts,
            .out_watts = stats.out.watts,
            .target_w = (uint16_t)(stats.mode == 5 ? stats.target : (stats.mode == 4 ? stats.res_level : 0)),
            .grade100 = (int16_t)stats.grade,
            .hr_bpm = stats.out.hr_bpm,
            .flags = sf,
        };
        log_store_append_sample(&ls);
    }

    // Chunked binary Flash log dump (up to 2 chunks per 40ms tick, with ENOMEM backpressure)
    if (ble_dump_active && ep[ADMIN].conn != NO_LINK && ep[ADMIN].admin_log) {
        for (int burst = 0; burst < 2 && ble_dump_active; burst++) {
            if (ble_dump_pending_len == 0) {
                uint8_t payload[220];
                size_t got = log_store_iter_read(&ble_dump_iter, payload, ble_dump_chunk_cap);
                if (got == 0) {
                    uint8_t endp[10];
                    endp[0] = 0xFF;
                    endp[1] = 0x03;
                    put32(endp + 2, ble_dump_sent);
                    put32(endp + 6, ble_dump_crc ^ 0xFFFFFFFFu);
                    struct os_mbuf *m = ble_hs_mbuf_from_flat(endp, sizeof(endp));
                    if (m && ble_gatts_notify_custom(ep[ADMIN].conn, admin_log_h, m) == 0) {
                        log_store_iter_close(&ble_dump_iter);
                        ble_dump_active = false;
                    }
                    break;
                }
                ble_dump_pending[0] = 0xFF;
                ble_dump_pending[1] = 0x02;
                put16(ble_dump_pending + 2, ble_dump_seq++);
                memcpy(ble_dump_pending + 4, payload, got);
                ble_dump_pending_len = (uint16_t)(4u + got);
                ble_dump_crc = log_store_crc32_update(ble_dump_crc, payload, got);
                ble_dump_sent += (uint32_t)got;
            }
            struct os_mbuf *m = ble_hs_mbuf_from_flat(ble_dump_pending, ble_dump_pending_len);
            if (!m) break;
            int rc = ble_gatts_notify_custom(ep[ADMIN].conn, admin_log_h, m);
            if (rc == 0) {
                ble_dump_pending_len = 0;
            } else {
                break;
            }
        }
    }

    // Paced history log replay (1 line per 40 ms tick)
    if (replay_rem && ep[ADMIN].conn != NO_LINK && ep[ADMIN].admin_log) {
        char hist[LOG_LINE_CAP + 8];
        int hlen = snprintf(hist, sizeof(hist), "HIST %s", log_ring[replay_pos]);
        if (hlen > 0) {
            if (hlen >= (int)sizeof(hist)) hlen = (int)sizeof(hist) - 1;
            struct os_mbuf *m = ble_hs_mbuf_from_flat(hist, (uint16_t)hlen);
            if (m) ble_gatts_notify_custom(ep[ADMIN].conn, admin_log_h, m);
        }
        replay_pos = (replay_pos + 1u) % LOG_RING_CAP;
        replay_rem--;
    }

    // Poll BLE RSSI every 2s for trainer and downstream endpoints
    static int64_t next_rssi;
    if (now >= next_rssi) {
        next_rssi = now + 2000;
        cached_rssi[0] = trainer_rssi();
        cached_hr_rssi = hr_client_rssi();
        {
            int8_t r1 = -127, r2 = -127;
            if (ep[EP_ZHIQI].conn != NO_LINK && ble_gap_conn_rssi(ep[EP_ZHIQI].conn, &r1) == 0) cached_rssi[1] = r1;
            else cached_rssi[1] = -127;
            if (ep[EP_FTMS].conn != NO_LINK && ble_gap_conn_rssi(ep[EP_FTMS].conn, &r2) == 0) cached_rssi[2] = r2;
            else cached_rssi[2] = -127;
            int8_t r3 = -127;
            if (ep[EP_HR].conn != NO_LINK && ble_gap_conn_rssi(ep[EP_HR].conn, &r3) == 0) cached_ep3_rssi = r3;
            else cached_ep3_rssi = -127;
            int8_t r4 = -127;
            if (ep[EP_TACX].conn != NO_LINK && ble_gap_conn_rssi(ep[EP_TACX].conn, &r4) == 0) cached_ep4_rssi = r4;
            else cached_ep4_rssi = -127;
        }
    }

    // 2 Hz Admin state push
    static int64_t next_admin;
    if (ep[ADMIN].conn != NO_LINK && ep[ADMIN].admin_state && now >= next_admin) {
        next_admin = now + 500;
        uint8_t st[ADMIN_STATE_LEN];
        encode_admin_state(st);
        struct os_mbuf *m = ble_hs_mbuf_from_flat(st, sizeof(st));
        if (m) ble_gatts_notify_custom(ep[ADMIN].conn, admin_state_h, m);
    }

    // Process FTMS control queue
    if (online) {
        if ((active.n && now - sent > 4000) || (indicating && now - indicating > 4000)) {
            stats.errors++;
            bridge_log("ERR ctrl timeout");
            active.n = 0;
            indicating = 0;
            indicating_ep = UNKNOWN;
            if (trainer_is_live()) trainer_close();
        } else if (!active.n && !indicating && queued) {
            active = queue[0];
            queued--;
            memmove(queue, queue + 1, queued * sizeof(queue[0]));

            // Drop expired (>3s) ERG/SIM setpoint commands so stale targets never apply late
            if ((active.raw[0] == 5 || active.raw[0] == 17) && active.ts && (now - active.ts > 3000)) {
                stats.errors++;
                if (ctrl_log_enabled(&cfg, (enum endpoint)active.src, current_ctrl_ep())) {
                    bridge_log("EXPIRED op=%02x age=%ums", active.raw[0], (unsigned)(now - active.ts));
                }
                uint8_t reply[3] = { 128, active.raw[0], 4 };
                uint8_t src = active.src;
                active.n = 0;
                if (src == VIEW || src == CONTROL || src == TACX_EP) respond_control_ep((enum endpoint)src, reply);
                ble_npl_callout_reset(&timer, ble_npl_time_ms_to_ticks32(40));
                return;
            }

            policy_t eff_pol = policy;
            eff_pol.owner = endpoint_to_owner(current_ctrl_ep());
            if (!trainer_is_live() && offline_sim_enabled()) {
                eff_pol.capabilities = 0x200cu;
                eff_pol.lo = 0;
                eff_pol.hi = cfg.power_max;
                eff_pol.step = 1;
            }

            uint8_t out_cmd[7];
            bool clamped = false;
            uint8_t err = process_control_cmd(&eff_pol, &cfg, (enum endpoint)active.src,
                                              active.raw, active.n, out_cmd, &clamped);
            char hx[16];
            fmt_hex(out_cmd, active.n, hx, sizeof(hx));
            if (err) {
                enum endpoint cur_ctrl = current_ctrl_ep();
                if (err != 5 || (enum endpoint)active.src == cur_ctrl) {
                    stats.errors++;
                }
                if (ctrl_log_enabled(&cfg, (enum endpoint)active.src, cur_ctrl)) {
                    bridge_log("REJECT ep=%u op=%02x r=%u", active.src, active.raw[0], err);
                }
                uint8_t reply[3] = { 128, active.raw[0], err };
                uint8_t src = active.src;
                active.n = 0;
                if (src == VIEW || src == CONTROL || src == TACX_EP) respond_control_ep((enum endpoint)src, reply);
            } else {
                memcpy(active.raw, out_cmd, active.n);
                if (clamped) bridge_log("CLAMP %s", hx);
                else bridge_log("TX %s", hx);
                stats.requests++;
                if (trainer_is_live()) {
                    sent = now;
                    if (trainer_write(active.raw, active.n)) {
                        stats.errors++;
                        bridge_log("ERR trainer_write");
                        active.n = 0;
                        trainer_close();
                    }
                } else {
                    // Offline synthetic simulation: acknowledge locally
                    uint8_t reply[3] = { 128, active.raw[0], 1 };
                    stats.ok++;
                    record_accepted_mode(active.raw);
                    if (active.raw[0] == 0) {
                        policy.granted = true;
                        policy.owner = endpoint_to_owner((enum endpoint)active.src);
                    }
                    if (active.raw[0] == 1) {
                        policy.granted = false;
                        policy.owner = OWNER_NONE;
                    }
                    uint8_t src = active.src;
                    active.n = 0;
                    if (src == VIEW || src == CONTROL || src == TACX_EP) respond_control_ep((enum endpoint)src, reply);
                }
            }
        }
    }

    ble_npl_callout_reset(&timer, ble_npl_time_ms_to_ticks32(40));
}

static void on_reset(int reason) {
    show(cfg.led_level << 16);
    ESP_LOGW(TAG, "Host reset %d", reason);
    ble_npl_callout_stop(&timer);
    online = false;
    web_manual_active = false;
    trainer_reset();
    hr_client_reset();
    clear_control();
}

static void on_sync(void) {
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_BT));
    memset(ep, 0, sizeof(ep));
    static const uint8_t xor_mask[5] = { 0x3c, 0x5a, 0xa6, 0x6d, 0x91 };
    for (int i = 0; i < 5; i++) {
        ep[i].conn = NO_LINK;
        for (int k = 0; k < 6; k++) ep[i].addr.val[k] = mac[5 - k];
        if (i == EP_TACX) {
            ep[i].addr.type = BLE_ADDR_PUBLIC;
        } else {
            ep[i].addr.type = BLE_ADDR_RANDOM;
            ep[i].addr.val[5] |= 0xc0;
            ep[i].addr.val[4] ^= xor_mask[i];
        }
    }
    uint32_t serial_num = ((uint32_t)mac[2] << 24) | ((uint32_t)mac[3] << 16) |
                          ((uint32_t)mac[4] << 8) | (uint32_t)mac[5];
    tacx_fec_reset(&tacx_fec, serial_num);
    ble_gatts_find_svc(BLE_UUID16_DECLARE(0x180d), &hrs_svc_h);
    ble_gatts_find_svc(TACX_FEC_UUID128(0xc1), &fec_svc_h);
    sync_hrs_state();
    sync_ep_enable_state();
    trainer_reset();
    hr_client_reset();
    advertise(); // Start ADMIN endpoint immediately on boot
#ifdef CONFIG_XXPRO_RADIO_TEST
    ESP_LOGW(TAG, "RADIO TEST: no trainer, no telemetry or control");
    bridge_online();
#else
    ensure_online_state();
    if (cfg.sys_flags & SYS_FLAG_AUTO_RECONNECT) trainer_scan();
#endif
    ble_npl_callout_reset(&timer, ble_npl_time_ms_to_ticks32(40));
}

static void host_task(void *arg) {
    esp_task_wdt_add(NULL);
    nimble_port_run();
    esp_task_wdt_delete(NULL);
    nimble_port_freertos_deinit();
}

void app_main(void) {
    boot_reset_reason = (uint8_t)esp_reset_reason();
    esp_err_t nvs_rc = nvs_flash_init();
    if (nvs_rc == ESP_ERR_NVS_NO_FREE_PAGES || nvs_rc == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_rc = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_rc);
    config_load_nvs();
#if CONFIG_IDF_TARGET_ESP32S3
    log_store_init(boot_reset_reason, 3, ADMIN_FW_MINOR, 1);
#elif CONFIG_IDF_TARGET_ESP32C3
    log_store_init(boot_reset_reason, 3, ADMIN_FW_MINOR, 2);
#else
    log_store_init(boot_reset_reason, 3, ADMIN_FW_MINOR, 0);
#endif
#if BOOT_BTN_PIN >= 0
    gpio_config_t btn_cfg = {
        .pin_bit_mask = 1ULL << BOOT_BTN_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&btn_cfg);
#endif
    light_init();
    usb_cli_start();
    esp_log_level_set("NimBLE", ESP_LOG_WARN);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_att_set_preferred_mtu(256);
    bridge_log("BOOT v3.10.4 rst=%u", boot_reset_reason);
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set("XXPRO"));
    ESP_ERROR_CHECK(ble_gatts_count_cfg(services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(services));
    ble_npl_callout_init(&timer, nimble_port_get_dflt_eventq(), tick, NULL);
    nimble_port_freertos_init(host_task);
}
