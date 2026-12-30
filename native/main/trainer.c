#include "bridge.h"
#define TAG "trainer"

enum { DATA, STATUS, CP, FEATURE, RANGE, NUM };
static const uint16_t ids[NUM] = { 0x2ad2, 0x2ada, 0x2ad9, 0x2acc, 0x2ad8 };
static uint16_t link_id = NO_LINK, svc_start, svc_end, h[NUM], end[3], cccd[3];
static int sub;
static bool scanning, connecting, live, closing;
static int64_t deadline, last_bad_fmt, hr_scan_next, hr_search_start_ms;
static int8_t last_rssi = -127;
static char live_name[TRAINER_NAME_MAX];

#define DISCOVERY_MAX 16
static bool disc_mode;
static uint8_t disc_seen[DISCOVERY_MAX][6];
static unsigned disc_cnt;

static int gap_cb(struct ble_gap_event *, void *);
static int read_cb(uint16_t, const struct ble_gatt_error *, struct ble_gatt_attr *, void *);
static int desc_cb(uint16_t, const struct ble_gatt_error *, uint16_t, const struct ble_gatt_dsc *, void *);
static int write_cb(uint16_t, const struct ble_gatt_error *, struct ble_gatt_attr *, void *);

static int fail(int rc) {
    ESP_LOGE(TAG, "GATT failed rc=%d", rc);
    bridge_log("TRAINER gatt_err=%d", rc);
    trainer_close();
    return 0;
}
static int checked(int rc) { return rc ? fail(rc) : 0; }

void trainer_reset(void) {
    link_id = NO_LINK;
    scanning = connecting = live = closing = disc_mode = false;
    deadline = millis() + 1500;
    last_rssi = -127;
    live_name[0] = '\0';
    policy = (policy_t){0};
}

void trainer_close(void) {
    if (link_id == NO_LINK || closing) return;
    closing = true;
    live = false;
    bridge_offline();
    int rc = ble_gap_terminate(link_id, BLE_ERR_REM_USER_CONN_TERM);
    if (rc) {
        ESP_LOGE(TAG, "terminate %d", rc);
        closing = false;
        deadline = millis() + 500;
    }
}

static int subscribe_next(void) {
    if (sub < 0) {
        ESP_LOGI(TAG, "Waiting for real bike data");
        bridge_log("TRAINER subscribed, waiting data");
        return 0;
    }
    if (end[sub] <= h[sub]) return fail(-1);
    return checked(ble_gattc_disc_all_dscs(link_id, h[sub], end[sub], desc_cb, NULL));
}

static int write_cb(uint16_t c, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg) {
    if (c != link_id || closing) return 0;
    if (err->status) return fail(err->status);
    if (arg) return 0;
    --sub;
    return subscribe_next();
}

int trainer_write(const uint8_t *data, size_t len) {
    if (!live || closing) return -1;
    return ble_gattc_write_flat(link_id, h[CP], data, len, write_cb, &h[CP]);
}

static int desc_cb(uint16_t c, const struct ble_gatt_error *err, uint16_t val,
                   const struct ble_gatt_dsc *d, void *arg) {
    if (c != link_id || closing || sub < 0) return 0;
    if (!err->status) {
        if (ble_uuid_u16(&d->uuid.u) == 0x2902 && d->handle > h[sub] && d->handle <= end[sub]) {
            if (cccd[sub]) return fail(-2);
            cccd[sub] = d->handle;
        }
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !cccd[sub]) return fail(err->status);
    uint16_t v = sub == CP ? 2 : 1;
    ESP_LOGI(TAG, "subscribe %04x at %u", ids[sub], cccd[sub]);
    return checked(ble_gattc_write_flat(c, cccd[sub], &v, 2, write_cb, NULL));
}

static int read_cb(uint16_t c, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg) {
    if (c != link_id || closing) return 0;
    if (err->status) return fail(err->status);
    uint16_t v[4] = {0};
    int bytes = attr->handle == h[FEATURE] ? 8 : 6;
    if (OS_MBUF_PKTLEN(attr->om) != bytes || os_mbuf_copydata(attr->om, 0, bytes, v)) return fail(-3);
    if (bytes == 8) {
        policy.capabilities = v[2] & 0x200cu;
        if (h[RANGE]) return checked(ble_gattc_read(c, h[RANGE], read_cb, NULL));
        policy.lo = 0;
        policy.hi = cfg.power_max;
        policy.step = 1;
        sub = CP;
        return subscribe_next();
    }
    policy.lo = (int16_t)v[0] < 0 ? 0 : v[0];
    policy.hi = v[1];
    policy.step = v[2];
    if ((int16_t)v[1] < 0 || policy.lo > policy.hi) return fail(-4);
    sub = CP;
    return subscribe_next();
}

static int chr_cb(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg) {
    if (c != link_id || closing) return 0;
    if (!err->status) {
        for (int i = 0; i < 3; i++)
            if (h[i] && chr->def_handle > h[i] && chr->def_handle <= end[i]) end[i] = chr->def_handle - 1;
        for (int i = 0; i < NUM; i++) if (ble_uuid_u16(&chr->uuid.u) == ids[i]) h[i] = chr->val_handle;
        return 0;
    }
    if (err->status != BLE_HS_EDONE) return fail(err->status);
    for (int i = 0; i < RANGE; i++) if (!h[i]) return fail(-5);
    return checked(ble_gattc_read(c, h[FEATURE], read_cb, NULL));
}

static int svc_cb(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg) {
    if (c != link_id || closing) return 0;
    if (!err->status) { svc_start = svc->start_handle; svc_end = svc->end_handle; return 0; }
    if (err->status != BLE_HS_EDONE || !svc_start) return fail(err->status);
    for (int i = 0; i < 3; i++) end[i] = svc_end;
    return checked(ble_gattc_disc_all_chrs(c, svc_start, svc_end, chr_cb, NULL));
}

static void report_discovered(const ble_addr_t *a, int8_t rssi, const uint8_t *raw, size_t n) {
    if (!disc_mode || disc_cnt >= DISCOVERY_MAX) return;
    char nm[24];
    uint8_t svc_mask = 0;
    if (!adv_extract_info(raw, n, nm, sizeof(nm), &svc_mask)) return;
    for (unsigned i = 0; i < disc_cnt; i++) {
        if (!memcmp(disc_seen[i], a->val, 6)) return;
    }
    memcpy(disc_seen[disc_cnt++], a->val, 6);
    bridge_log("SCAN %d %u %s", (int)rssi, (unsigned)svc_mask, nm);
}

static void found(const ble_addr_t *a, int8_t rssi, const uint8_t *raw, size_t n) {
    if (disc_mode) {
        report_discovered(a, rssi, raw, n);
        return;
    }
    if (!scanning || connecting || hr_client_connecting()) return;
    if (link_id == NO_LINK && trainer_name_match(raw, n, cfg.trainer_name)) {
        adv_extract_info(raw, n, live_name, sizeof(live_name), NULL);
        ble_addr_t peer = *a;
        scanning = false;
        if (ble_gap_disc_cancel()) { trainer_reset(); return; }
        connecting = true;
        int rc = ble_gap_connect(BLE_OWN_ADDR_PUBLIC, &peer, 10000, NULL, gap_cb, NULL);
        if (rc) { ESP_LOGW(TAG, "connect %d", rc); trainer_reset(); }
        return;
    }
    bool want_hr = (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) && hr_has_target() && cfg.sim.synth_hr_bpm < 50 && !hr_client_joining();
    if (want_hr) {
        int64_t now = millis();
        if (!hr_search_start_ms) hr_search_start_ms = now;
        int64_t elapsed = now - hr_search_start_ms;
        int max_rank = (elapsed < 6000) ? 0 : ((elapsed < 12000) ? 1 : HR_HIST_MAX);
        int rank = hr_hist_match_rank(&hr_hist, cfg.hr_name, raw, n);
        if (rank >= 0 && rank <= max_rank) {
            char hr_nm[HR_NAME_MAX];
            uint8_t svc_mask = 0;
            adv_extract_info(raw, n, hr_nm, sizeof(hr_nm), &svc_mask);
            if (rank == 0 && name_has_wildcard(cfg.hr_name) && !(svc_mask & ADV_SVC_HRS)) {
                return;
            }
            ble_addr_t peer = *a;
            scanning = false;
            hr_search_start_ms = 0;
            if (ble_gap_disc_cancel()) return;
            hr_client_connect(&peer, hr_nm);
        }
    }
}

static int gap_cb(struct ble_gap_event *e, void *arg) {
    switch (e->type) {
    case BLE_GAP_EVENT_DISC:
        found(&e->disc.addr, e->disc.rssi, e->disc.data, e->disc.length_data);
        break;
#if MYNEWT_VAL(BLE_EXT_ADV)
    case BLE_GAP_EVENT_EXT_DISC:
        found(&e->ext_disc.addr, e->ext_disc.rssi, e->ext_disc.data, e->ext_disc.length_data);
        break;
#endif
    case BLE_GAP_EVENT_DISC_COMPLETE:
        scanning = false;
        if (disc_mode) {
            disc_mode = false;
            bridge_log("SCAN DONE %u", disc_cnt);
        }
        break;
    case BLE_GAP_EVENT_CONNECT:
        connecting = false;
        if (e->connect.status) {
            bridge_log("TRAINER conn_err=%d", e->connect.status);
            trainer_reset();
            break;
        }
        link_id = e->connect.conn_handle;
        deadline = millis() + 15000;
        memset(h, 0, sizeof(h));
        memset(cccd, 0, sizeof(cccd));
        svc_start = 0;
        bridge_log("TRAINER linked handle=%u", link_id);
        checked(ble_gattc_disc_svc_by_uuid(link_id, BLE_UUID16_DECLARE(0x1826), svc_cb, NULL));
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (e->disconnect.conn.conn_handle == link_id) {
            ESP_LOGW(TAG, "Trainer disconnected reason=%d", e->disconnect.reason);
            bridge_log("TRAINER disc r=%d", e->disconnect.reason);
            trainer_reset();
            bridge_offline();
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (closing || e->notify_rx.conn_handle != link_id) break;
        uint8_t raw[20];
        uint16_t id = e->notify_rx.attr_handle;
        int n = OS_MBUF_PKTLEN(e->notify_rx.om);
        if (!n || n > (int)sizeof(raw) || os_mbuf_copydata(e->notify_rx.om, 0, n, raw)) break;
        if (id == h[DATA] && sub < 0) {
            bike_sample_t parsed;
            if (parse_ftms_bike_data(raw, (size_t)n, &parsed)) {
                deadline = millis() + (int64_t)cfg.stale_timeout_ms;
                if (!live) {
                    live = true;
                    bridge_online();
                }
                bridge_bike_data(&parsed);
            } else if (!last_bad_fmt || millis() - last_bad_fmt >= 5000) {
                last_bad_fmt = millis();
                bridge_log("WARN 2AD2 len=%d f=%02x%02x", n, n > 0 ? raw[0] : 0, n > 1 ? raw[1] : 0);
            }
        } else if (id == h[STATUS]) {
            if (raw[0] == 1 || raw[0] == 255) {
                policy.granted = false;
                policy.owner = OWNER_NONE;
            }
            bridge_notify(true, raw, (size_t)n);
        } else if (id == h[CP] && e->notify_rx.indication) {
            bridge_reply(raw, (size_t)n);
        }
        break;
    }
    }
    return 0;
}

void trainer_scan(void) {
    bool want_trainer = (link_id == NO_LINK);
    bool want_hr = (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) && hr_has_target() && cfg.sim.synth_hr_bpm < 50 && !hr_client_joining();
    if (scanning || disc_mode || connecting || hr_client_connecting() || (!want_trainer && !want_hr)) return;
    struct ble_gap_disc_params p = { .itvl = 96, .window = 72, .passive = 0, .filter_duplicates = 0 };
    scanning = true;
    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, 10000, &p, gap_cb, NULL);
    if (rc) { scanning = false; ESP_LOGW(TAG, "scan %d", rc); }
    if (want_trainer) deadline = millis() + 1500;
    else hr_scan_next = millis() + 2500;
}

void trainer_discovery_start(void) {
    if (connecting || hr_client_connecting()) return;
    if (scanning) ble_gap_disc_cancel();
    disc_mode = true;
    disc_cnt = 0;
    struct ble_gap_disc_params p = { .itvl = 96, .window = 72, .passive = 0, .filter_duplicates = 0 };
    scanning = true;
    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, 5000, &p, gap_cb, NULL);
    if (rc) {
        scanning = false;
        disc_mode = false;
        bridge_log("SCAN ERR %d", rc);
    } else {
        bridge_log("SCAN START 5s");
    }
}

void trainer_tick(void) {
    int64_t now = millis();
    bool want_hr = (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) && hr_has_target() && cfg.sim.synth_hr_bpm < 50 && !hr_client_joining();
    if (!want_hr) hr_search_start_ms = 0;
    else if (!hr_search_start_ms) hr_search_start_ms = now;
    if (link_id == NO_LINK) {
        if (now >= deadline && (cfg.sys_flags & SYS_FLAG_AUTO_RECONNECT)) {
            trainer_scan();
        } else if (want_hr && now >= hr_scan_next && !scanning && !disc_mode) {
            hr_scan_next = now + 2500;
            trainer_scan();
        } else if (now >= deadline) {
            deadline = now + 1500;
        }
    } else {
        if (now >= deadline) {
            bridge_log("TRAINER stale timeout");
            trainer_close();
            return;
        }
        if (want_hr && now >= hr_scan_next && !scanning && !disc_mode) {
            hr_scan_next = now + 2500;
            trainer_scan();
        }
    }
}

bool trainer_joining(void) { return connecting || link_id != NO_LINK; }
bool trainer_is_live(void) { return live; }
const char *trainer_live_name(void) { return live_name; }
int8_t trainer_rssi(void) {
    if (link_id == NO_LINK) return -127;
    int8_t r = -127;
    if (ble_gap_conn_rssi(link_id, &r) == 0) last_rssi = r;
    return last_rssi;
}
