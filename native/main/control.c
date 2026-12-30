#include "control.h"
#include <string.h>

static uint8_t lower_ascii(uint8_t x) { return x >= 'A' && x <= 'Z' ? (uint8_t)(x + 32) : x; }
static int16_t le16s(const uint8_t *a) { return (int16_t)(a[0] | ((uint16_t)a[1] << 8)); }
static uint16_t le16u(const uint8_t *a) { return (uint16_t)(a[0] | ((uint16_t)a[1] << 8)); }
static void put16u(uint8_t *a, uint16_t v) { a[0] = (uint8_t)(v & 0xffu); a[1] = (uint8_t)(v >> 8); }
static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void sanitize_name(char *buf, size_t cap, const char *fallback) {
    buf[cap - 1] = '\0';
    size_t n = 0;
    while (n < cap - 1 && buf[n]) {
        unsigned char ch = (unsigned char)buf[n];
        if (ch < 32 || ch > 126) break;
        n++;
    }
    buf[n] = '\0';
    if (!n) {
        size_t fl = strlen(fallback);
        if (fl >= cap) fl = cap - 1;
        memcpy(buf, fallback, fl);
        buf[fl] = '\0';
    }
}

void config_defaults(xxpro_config_t *c) {
    memset(c, 0, sizeof(*c));
    c->ctrl_mode = CTRL_MODE_EP1;
    c->limit_action = LIMIT_REJECT;
    c->sys_flags = SYS_FLAG_AUTO_RECONNECT | SYS_FLAG_MERGE_DUPS;
    c->led_level = 26;
    c->power_max = POWER_MAX;
    c->grade_limit = GRADE_LIMIT;
    c->stale_timeout_ms = 5000;
    c->sim.mode = SIM_PASSTHROUGH;
    c->sim.scope = 0x07;
    c->sim.flags = SIM_FLAG_AUTO_SPEED;
    c->sim.synth_power_w = 150;
    c->sim.synth_cadence_rpm = 85;
    c->sim.synth_speed_100 = 3000;
    c->sim.synth_hr_bpm = 0;
    c->sim.power_scale_pct = 100;
    c->sim.power_offset_w = 0;
    c->sim.cadence_scale_pct = 100;
    c->sim.speed_scale_pct = 100;
    memcpy(c->trainer_name, "Think XX01-1004014", 19);
    memcpy(c->ctrl_name, "XXPRO-CTRL", 11);
    c->hr_out_flags = HR_OUT_PAUSE_WHEN_ZERO;
    memcpy(c->hr_adv_name, "XXPRO-HR", 9);
    c->tacx_flags = 0;
    c->tacx_model = TACX_MODEL_NEO_2T;
    memcpy(c->tacx_name, "Tacx Neo 2T 04014", 18);
    c->ctrl_prio[0] = EP_FTMS;
    c->ctrl_prio[1] = EP_TACX;
    c->ctrl_prio[2] = EP_ZHIQI;
}

void config_sanitize(xxpro_config_t *c) {
    if (c->ctrl_mode == CTRL_MODE_EP0) {
        c->ctrl_mode = CTRL_MODE_PRIO;
        c->ctrl_prio[0] = EP_ZHIQI;
        c->ctrl_prio[1] = EP_FTMS;
        c->ctrl_prio[2] = EP_TACX;
    } else if (c->ctrl_mode == CTRL_MODE_EP4) {
        c->ctrl_mode = CTRL_MODE_PRIO;
        c->ctrl_prio[0] = EP_TACX;
        c->ctrl_prio[1] = EP_FTMS;
        c->ctrl_prio[2] = EP_ZHIQI;
    } else if (c->ctrl_mode == CTRL_MODE_AUTO || c->ctrl_mode > CTRL_MODE_LOCKED) {
        c->ctrl_mode = CTRL_MODE_PRIO;
    }
    uint8_t seen = 0;
    bool prio_ok = true;
    for (int i = 0; i < 3; i++) {
        uint8_t v = c->ctrl_prio[i];
        if (v < EP_ZHIQI || v > EP_TACX || (seen & (1u << v))) {
            prio_ok = false;
            break;
        }
        seen |= (uint8_t)(1u << v);
    }
    if (!prio_ok) {
        c->ctrl_prio[0] = EP_FTMS;
        c->ctrl_prio[1] = EP_TACX;
        c->ctrl_prio[2] = EP_ZHIQI;
    }
    if (c->limit_action > LIMIT_CLAMP) c->limit_action = LIMIT_REJECT;
    c->sys_flags &= (SYS_FLAG_AUTO_RECONNECT | SYS_FLAG_MERGE_DUPS | SYS_FLAG_PERSIST_SIM |
                     SYS_FLAG_EXPOSE_HRS | SYS_FLAG_EP0_DISABLE | SYS_FLAG_EP1_DISABLE |
                     SYS_FLAG_DEBUG_LOG);
    c->power_max = (uint16_t)clamp_int(c->power_max, 50, 2000);
    c->grade_limit = (uint16_t)clamp_int(c->grade_limit, 50, 2000);
    c->stale_timeout_ms = (uint16_t)clamp_int(c->stale_timeout_ms, 2000, 30000);
    if (c->sim.mode > SIM_SYNTHETIC) c->sim.mode = SIM_PASSTHROUGH;
    c->sim.scope &= 0x07u;
    c->sim.flags &= (SIM_FLAG_JITTER | SIM_FLAG_AUTO_SPEED | SIM_FLAG_ERG_REV_SCALE | SIM_FLAG_OFFLINE_ALLOW);
    c->sim.synth_power_w = (uint16_t)clamp_int(c->sim.synth_power_w, 0, 2000);
    c->sim.synth_cadence_rpm = (uint16_t)clamp_int(c->sim.synth_cadence_rpm, 0, 200);
    c->sim.synth_speed_100 = (uint16_t)clamp_int(c->sim.synth_speed_100, 0, 10000);
    if (c->sim.synth_hr_bpm > 220) c->sim.synth_hr_bpm = 220;
    if (c->sim.synth_hr_bpm > 0 && c->sim.synth_hr_bpm < 50) c->sim.synth_hr_bpm = 50;
    if (c->sim.synth_hr_bpm >= 50) c->sys_flags &= (uint8_t)~SYS_FLAG_EXPOSE_HRS;
    if (c->sim.power_smooth_s > 10) c->sim.power_smooth_s = 10;
    c->sim.power_scale_pct = (uint16_t)clamp_int(c->sim.power_scale_pct, 25, 300);
    c->sim.power_offset_w = (int16_t)clamp_int(c->sim.power_offset_w, -200, 200);
    c->sim.cadence_scale_pct = (uint16_t)clamp_int(c->sim.cadence_scale_pct, 50, 200);
    c->sim.speed_scale_pct = (uint16_t)clamp_int(c->sim.speed_scale_pct, 50, 200);
    sanitize_name(c->trainer_name, TRAINER_NAME_MAX, "Think XX01-1004014");
    sanitize_name(c->ctrl_name, CTRL_NAME_MAX, "XXPRO-CTRL");
    c->hr_name[HR_NAME_MAX - 1] = '\0';
    size_t hn = 0;
    while (hn < HR_NAME_MAX - 1 && c->hr_name[hn]) {
        unsigned char ch = (unsigned char)c->hr_name[hn];
        if (ch < 32 || ch > 126) break;
        hn++;
    }
    c->hr_name[hn] = '\0';
    c->ep0_name[EP0_NAME_MAX - 1] = '\0';
    size_t en = 0;
    while (en < EP0_NAME_MAX - 1 && c->ep0_name[en]) {
        unsigned char ch = (unsigned char)c->ep0_name[en];
        if (ch < 32 || ch > 126) break;
        en++;
    }
    c->ep0_name[en] = '\0';
    c->hr_out_flags &= (HR_OUT_BLE_ADV | HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1 | HR_OUT_PAUSE_WHEN_ZERO);
    sanitize_name(c->hr_adv_name, HR_ADV_NAME_MAX, "XXPRO-HR");
    c->tacx_flags &= (TACX_FLAG_ENABLE | TACX_FLAG_EMBED_HR);
    if (!(c->sys_flags & SYS_FLAG_EXPOSE_HRS) && c->sim.synth_hr_bpm < 50) {
        c->hr_out_flags &= (uint8_t)~(HR_OUT_BLE_ADV | HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1);
        c->tacx_flags &= (uint8_t)~TACX_FLAG_EMBED_HR;
    }
    if (c->tacx_model > TACX_MODEL_NEO_3M) c->tacx_model = TACX_MODEL_NEO_2T;
    sanitize_name(c->tacx_name, TACX_NAME_MAX, "Tacx Neo 2T 04014");
}

void config_encode(const xxpro_config_t *c, uint8_t out[ADMIN_CONFIG_LEN]) {
    memset(out, 0, ADMIN_CONFIG_LEN);
    out[0] = ADMIN_PROTO_VER;
    out[1] = c->ctrl_mode;
    out[2] = c->limit_action;
    out[3] = c->sys_flags;
    put16u(out + 4, c->power_max);
    put16u(out + 6, c->grade_limit);
    put16u(out + 8, c->stale_timeout_ms);
    out[10] = c->led_level;
    out[11] = c->sim.mode;
    out[12] = c->sim.scope;
    out[13] = c->sim.flags;
    put16u(out + 14, c->sim.synth_power_w);
    put16u(out + 16, c->sim.synth_cadence_rpm);
    put16u(out + 18, c->sim.synth_speed_100);
    out[20] = c->sim.synth_hr_bpm;
    out[21] = c->sim.power_smooth_s;
    put16u(out + 22, c->sim.power_scale_pct);
    put16u(out + 24, (uint16_t)c->sim.power_offset_w);
    put16u(out + 26, c->sim.cadence_scale_pct);
    put16u(out + 28, c->sim.speed_scale_pct);
    memcpy(out + 30, c->trainer_name, TRAINER_NAME_MAX);
    memcpy(out + 54, c->ctrl_name, CTRL_NAME_MAX);
    memcpy(out + 76, c->hr_name, HR_NAME_MAX);
    memcpy(out + 100, c->ep0_name, EP0_NAME_MAX);
    out[124] = c->hr_out_flags;
    memcpy(out + 125, c->hr_adv_name, HR_ADV_NAME_MAX);
    out[144] = c->tacx_flags;
    out[145] = c->tacx_model;
    memcpy(out + 146, c->tacx_name, TACX_NAME_MAX);
    out[166] = c->ctrl_prio[0];
    out[167] = c->ctrl_prio[1];
    out[168] = c->ctrl_prio[2];
}

bool config_decode(const uint8_t in[ADMIN_CONFIG_LEN], xxpro_config_t *out) {
    if (!in || !out || in[0] != ADMIN_PROTO_VER) return false;
    memset(out, 0, sizeof(*out));
    out->ctrl_mode = in[1];
    out->limit_action = in[2];
    out->sys_flags = in[3];
    out->power_max = le16u(in + 4);
    out->grade_limit = le16u(in + 6);
    out->stale_timeout_ms = le16u(in + 8);
    out->led_level = in[10];
    out->sim.mode = in[11];
    out->sim.scope = in[12];
    out->sim.flags = in[13];
    out->sim.synth_power_w = le16u(in + 14);
    out->sim.synth_cadence_rpm = le16u(in + 16);
    out->sim.synth_speed_100 = le16u(in + 18);
    out->sim.synth_hr_bpm = in[20];
    out->sim.power_smooth_s = in[21];
    out->sim.power_scale_pct = le16u(in + 22);
    out->sim.power_offset_w = le16s(in + 24);
    out->sim.cadence_scale_pct = le16u(in + 26);
    out->sim.speed_scale_pct = le16u(in + 28);
    memcpy(out->trainer_name, in + 30, TRAINER_NAME_MAX);
    memcpy(out->ctrl_name, in + 54, CTRL_NAME_MAX);
    memcpy(out->hr_name, in + 76, HR_NAME_MAX);
    memcpy(out->ep0_name, in + 100, EP0_NAME_MAX);
    out->hr_out_flags = in[124];
    memcpy(out->hr_adv_name, in + 125, HR_ADV_NAME_MAX);
    out->tacx_flags = in[144];
    out->tacx_model = in[145];
    memcpy(out->tacx_name, in + 146, TACX_NAME_MAX);
    out->ctrl_prio[0] = in[166];
    out->ctrl_prio[1] = in[167];
    out->ctrl_prio[2] = in[168];
    config_sanitize(out);
    return true;
}

static bool wildcard_match_ci(const char *pat, const uint8_t *txt, size_t txt_len) {
    size_t p = 0, t = 0, star = (size_t)-1, match = 0;
    while (t < txt_len) {
        if (pat[p] == '*') {
            star = p++;
            match = t;
        } else if (pat[p] == '?' || lower_ascii((uint8_t)pat[p]) == lower_ascii(txt[t])) {
            p++;
            t++;
        } else if (star != (size_t)-1) {
            p = star + 1;
            t = ++match;
        } else {
            return false;
        }
    }
    while (pat[p] == '*') p++;
    return pat[p] == '\0';
}

bool name_has_wildcard(const char *s) {
    if (!s) return false;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '*' || s[i] == '?') return true;
    }
    return false;
}

bool trainer_name_match(const uint8_t *a, size_t n, const char *expected) {
    if (!expected || !expected[0]) return false;
    while (n && a[0] && a[0] < n) {
        size_t len = a[0];
        if ((a[1] == 8 || a[1] == 9) && len > 1) {
            if (wildcard_match_ci(expected, a + 2, len - 1)) return true;
        }
        n -= len + 1;
        a += len + 1;
    }
    return false;
}

bool trainer_name(const uint8_t *a, size_t n) {
    return trainer_name_match(a, n, "Think XX01-1004014");
}

bool adv_extract_info(const uint8_t *a, size_t n, char *name_out, size_t name_cap, uint8_t *svc_flags) {
    if (svc_flags) *svc_flags = 0;
    if (name_out && name_cap) name_out[0] = '\0';
    bool got_name = false;
    while (n && a[0] && a[0] < n) {
        size_t len = a[0];
        uint8_t type = a[1];
        if ((type == 0x08 || type == 0x09) && len > 1 && name_out && name_cap > 1) {
            size_t copy = len - 1;
            if (copy >= name_cap) copy = name_cap - 1;
            size_t out_i = 0;
            for (size_t i = 0; i < copy; i++) {
                uint8_t ch = a[2 + i];
                if (ch >= 32 && ch <= 126) name_out[out_i++] = (char)ch;
            }
            name_out[out_i] = '\0';
            if (out_i > 0) got_name = true;
        } else if ((type == 0x02 || type == 0x03) && len >= 3 && svc_flags) {
            for (size_t i = 2; i + 1 <= len; i += 2) {
                if (a[i] == 0x26 && a[i + 1] == 0x18) *svc_flags |= ADV_SVC_FTMS;
                if (a[i] == 0x0d && a[i + 1] == 0x18) *svc_flags |= ADV_SVC_HRS;
            }
        } else if (type == 0x16 && len >= 3 && svc_flags) {
            if (a[2] == 0x26 && a[3] == 0x18) *svc_flags |= ADV_SVC_FTMS;
            if (a[2] == 0x0d && a[3] == 0x18) *svc_flags |= ADV_SVC_HRS;
        }
        n -= len + 1;
        a += len + 1;
    }
    return got_name;
}

uint8_t parse_hrs_measurement(const uint8_t *raw, size_t n) {
    if (!raw || n < 2) return 0;
    if ((raw[0] & 0x01u) == 0) {
        return raw[1];
    }
    if (n < 3) return 0;
    uint16_t bpm = le16u(raw + 1);
    return (uint8_t)(bpm > 250u ? 250u : bpm);
}

static bool str_eq_ci(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] && b[i]) {
        if (lower_ascii((uint8_t)a[i]) != lower_ascii((uint8_t)b[i])) return false;
        i++;
    }
    return a[i] == '\0' && b[i] == '\0';
}

void hr_hist_record(hr_history_t *h, const char *name) {
    if (!h || !name || !name[0] || name_has_wildcard(name)) return;
    char clean[HR_NAME_MAX];
    size_t len = 0;
    while (len < HR_NAME_MAX - 1 && name[len]) {
        unsigned char ch = (unsigned char)name[len];
        if (ch < 32 || ch > 126) break;
        clean[len] = (char)ch;
        len++;
    }
    clean[len] = '\0';
    if (!len) return;

    int found = -1;
    for (int i = 0; i < HR_HIST_MAX; i++) {
        if (h->names[i][0] && str_eq_ci(h->names[i], clean)) {
            found = i;
            break;
        }
    }
    int shift_end = (found >= 0) ? found : (HR_HIST_MAX - 1);
    for (int i = shift_end; i > 0; i--) {
        for (size_t k = 0; k < HR_NAME_MAX; k++) h->names[i][k] = h->names[i - 1][k];
    }
    for (size_t k = 0; k < HR_NAME_MAX; k++) h->names[0][k] = (k <= len) ? clean[k] : '\0';
}

int hr_hist_match_rank(const hr_history_t *h, const char *preferred, const uint8_t *adv, size_t n) {
    if (!adv || !n) return -1;
    if (preferred && preferred[0] && trainer_name_match(adv, n, preferred)) return 0;
    if (!h) return -1;
    for (int i = 0; i < HR_HIST_MAX; i++) {
        if (h->names[i][0] && trainer_name_match(adv, n, h->names[i])) {
            return (preferred && preferred[0]) ? (i + 1) : i;
        }
    }
    return -1;
}

bool endpoint_can_control(const xxpro_config_t *cfg, enum endpoint ep) {
    if (!cfg) return false;
    if (ep == EP_ZHIQI || ep == EP_FTMS || ep == EP_TACX) {
        return cfg->ctrl_mode == CTRL_MODE_PRIO;
    }
    return false;
}

bool ctrl_log_enabled(const xxpro_config_t *cfg, enum endpoint ep, enum endpoint active_ctrl_ep) {
    if (cfg && (cfg->sys_flags & SYS_FLAG_DEBUG_LOG)) return true;
    return active_ctrl_ep != EP_UNKNOWN && ep == active_ctrl_ep;
}

bool rej_log_allow(rej_log_state_t *st, enum endpoint id, int64_t now_ms, uint16_t *out_sup) {
    if (!st || (unsigned)id >= 5u) {
        if (out_sup) *out_sup = 0;
        return false;
    }
    if (st->last_ms[id] && (now_ms - st->last_ms[id] < 3000)) {
        if (st->sup_cnt[id] < 65535u) st->sup_cnt[id]++;
        return false;
    }
    if (out_sup) *out_sup = st->sup_cnt[id];
    st->sup_cnt[id] = 0;
    st->last_ms[id] = now_ms;
    return true;
}

void rej_log_reset(rej_log_state_t *st, enum endpoint id) {
    if (!st || (unsigned)id >= 5u) return;
    st->last_ms[id] = 0;
    st->sup_cnt[id] = 0;
}

void rej_log_reset_all(rej_log_state_t *st) {
    if (!st) return;
    for (int i = 0; i < 5; i++) {
        st->last_ms[i] = 0;
        st->sup_cnt[i] = 0;
    }
}

bool hr_endpoint_embed_enabled(const xxpro_config_t *cfg, enum endpoint ep) {
    if (!cfg) return false;
    if (ep == EP_ZHIQI) return (cfg->hr_out_flags & HR_OUT_FTMS_EP0) != 0;
    if (ep == EP_FTMS) return (cfg->hr_out_flags & HR_OUT_FTMS_EP1) != 0;
    if (ep == EP_TACX) return (cfg->tacx_flags & TACX_FLAG_EMBED_HR) != 0;
    return false;
}

uint8_t endpoint_to_owner(enum endpoint ep) {
    if (ep == EP_ZHIQI) return OWNER_EP1;
    if (ep == EP_FTMS) return OWNER_EP2;
    if (ep == EP_TACX) return OWNER_EP3;
    if (ep == EP_ADMIN) return OWNER_ADMIN;
    return OWNER_NONE;
}

enum endpoint resolve_ctrl_ep(const xxpro_config_t *cfg, uint8_t conn_mask, bool trainer_live) {
    if (!cfg) return EP_UNKNOWN;
    if (cfg->ctrl_mode == CTRL_MODE_LOCKED) return EP_UNKNOWN;
    if (cfg->ctrl_mode == CTRL_MODE_WEB) return EP_ADMIN;
    if (cfg->sim.mode == SIM_SYNTHETIC && trainer_live) return EP_ADMIN;
    for (int i = 0; i < 3; i++) {
        uint8_t e = cfg->ctrl_prio[i];
        if ((e == EP_ZHIQI || e == EP_FTMS || e == EP_TACX) && (conn_mask & (1u << e))) {
            return (enum endpoint)e;
        }
    }
    return EP_UNKNOWN;
}

bool parse_ftms_bike_data(const uint8_t *raw, size_t n, bike_sample_t *out) {
    if (!raw || !out || n < 2) return false;
    uint16_t flags = le16u(raw);
    if ((flags & 0x0001u) && !(flags & 0x0044u)) return false;
    size_t pos = 2;
    bike_sample_t s = {0};

    if (!(flags & 0x0001u)) { // Instantaneous Speed present (bit 0 == 0)
        if (pos + 2 > n) return false;
        s.speed100 = le16u(raw + pos);
        pos += 2;
    }
    if (flags & 0x0002u) { // Average Speed
        if (pos + 2 > n) return false;
        pos += 2;
    }
    if (flags & 0x0004u) { // Instantaneous Cadence (0.5 rpm)
        if (pos + 2 > n) return false;
        s.rpm2 = le16u(raw + pos);
        pos += 2;
    }
    if (flags & 0x0008u) { // Average Cadence
        if (pos + 2 > n) return false;
        pos += 2;
    }
    if (flags & 0x0010u) { // Total Distance (uint24)
        if (pos + 3 > n) return false;
        pos += 3;
    }
    if (flags & 0x0020u) { // Resistance Level (sint16)
        if (pos + 2 > n) return false;
        pos += 2;
    }
    if (flags & 0x0040u) { // Instantaneous Power (sint16)
        if (pos + 2 > n) return false;
        s.watts = le16s(raw + pos);
        pos += 2;
    }
    if (flags & 0x0080u) { // Average Power
        if (pos + 2 > n) return false;
        pos += 2;
    }
    if (flags & 0x0100u) { // Expended Energy (Total 2B + Per Hr 2B + Per Min 1B)
        if (pos + 5 > n) return false;
        pos += 5;
    }
    if (flags & 0x0200u) { // Heart Rate (uint8)
        if (pos + 1 > n) return false;
        s.hr_bpm = raw[pos];
        pos += 1;
    }
    if (flags & 0x0400u) { // Metabolic Equivalent
        if (pos + 1 > n) return false;
        pos += 1;
    }
    if (flags & 0x0800u) { // Elapsed Time
        if (pos + 2 > n) return false;
        pos += 2;
    }
    if (flags & 0x1000u) { // Remaining Time
        if (pos + 2 > n) return false;
        pos += 2;
    }
    *out = s;
    return true;
}

uint8_t process_control_cmd(const policy_t *p, const xxpro_config_t *cfg, enum endpoint ep,
                            const uint8_t *in, size_t n, uint8_t out[7], bool *clamped) {
    if (clamped) *clamped = false;
    if (!p || !cfg || !in || !out) return 3;
    if (!n || n > 7) return 3;
    memcpy(out, in, n);

    if (ep == EP_UNKNOWN || ep == EP_HR) return 5;
    if (ep == EP_ZHIQI || ep == EP_FTMS || ep == EP_TACX) {
        if (!endpoint_can_control(cfg, ep)) return 5;
        if (p->owner != OWNER_NONE && p->owner != endpoint_to_owner(ep)) {
            return 5;
        }
    } else if (ep == EP_ADMIN) {
        if (cfg->ctrl_mode != CTRL_MODE_WEB && out[0] != 0x00 && out[0] != 0x01 && out[0] != 0x08) return 5;
    }

    if (out[0] && !p->granted) return 5;

    switch (out[0]) {
        case 0: case 1: case 7:
            return n == 1 ? 0 : 3;
        case 8:
            return n == 2 && (out[1] == 1 || out[1] == 2) ? 0 : 3;
        case 4:
            if (!(p->capabilities & 0x0004u)) return 2;
            return n == 2 ? 0 : 3;
        case 5: {
            if (!(p->capabilities & 0x0008u)) return 2;
            if (n != 3) return 3;
            int w = le16s(out + 1);
            if ((ep == CONTROL || ep == VIEW || ep == TACX_EP) && cfg->sim.mode == SIM_SCALE &&
                (cfg->sim.flags & SIM_FLAG_ERG_REV_SCALE) && cfg->sim.power_scale_pct >= 25) {
                int adj = ((w - cfg->sim.power_offset_w) * 100 + (int)cfg->sim.power_scale_pct / 2) /
                          (int)cfg->sim.power_scale_pct;
                w = adj < 0 ? 0 : adj;
                put16u(out + 1, (uint16_t)w);
            }
            int hi = (p->hi && p->hi < cfg->power_max) ? (int)p->hi : (int)cfg->power_max;
            int lo = (int)p->lo;
            if (lo > hi) lo = hi;
            bool out_of_range = (w < lo || w > hi);
            bool bad_step = (p->step && ((w - lo) % (int)p->step != 0));
            if (out_of_range || bad_step) {
                if (cfg->limit_action == LIMIT_CLAMP) {
                    int cw = clamp_int(w, lo, hi);
                    if (p->step) cw = lo + ((cw - lo) / (int)p->step) * (int)p->step;
                    put16u(out + 1, (uint16_t)cw);
                    if (clamped) *clamped = true;
                    return 0;
                }
                return 3;
            }
            return 0;
        }
        case 17: {
            if (!(p->capabilities & 0x2000u)) return 2;
            if (n != 7) return 3;
            int wind = le16s(out + 1);
            int grade = le16s(out + 3);
            int crr = out[5], cw = out[6];
            int gl = (int)cfg->grade_limit;
            bool oob = (wind < -5000 || wind > 5000 || grade < -gl || grade > gl || crr > 100 || cw > 100);
            if (oob) {
                if (cfg->limit_action == LIMIT_CLAMP) {
                    int nwind = clamp_int(wind, -5000, 5000);
                    int ngrade = clamp_int(grade, -gl, gl);
                    int ncrr = clamp_int(crr, 0, 100);
                    int ncw = clamp_int(cw, 0, 100);
                    put16u(out + 1, (uint16_t)(int16_t)nwind);
                    put16u(out + 3, (uint16_t)(int16_t)ngrade);
                    out[5] = (uint8_t)ncrr;
                    out[6] = (uint8_t)ncw;
                    if (clamped) *clamped = true;
                    return 0;
                }
                return 3;
            }
            return 0;
        }
        default:
            return 2;
    }
}

uint8_t validate(const policy_t *p, enum endpoint ep, const uint8_t *b, size_t n) {
    xxpro_config_t def;
    config_defaults(&def);
    uint8_t tmp[7];
    return process_control_cmd(p, &def, ep, b, n, tmp, NULL);
}

uint16_t estimate_speed100(int watts) {
    if (watts <= 0) return 0;
    static const uint16_t w_pts[] = { 0, 50, 100, 150, 200, 250, 300, 400, 500, 800, 1500 };
    static const uint16_t s_pts[] = { 0, 1850, 2480, 2900, 3240, 3530, 3790, 4220, 4600, 5450, 6800 };
    const size_t cnt = sizeof(w_pts) / sizeof(w_pts[0]);
    if (watts >= (int)w_pts[cnt - 1]) return s_pts[cnt - 1];
    for (size_t i = 1; i < cnt; i++) {
        if (watts <= (int)w_pts[i]) {
            int dw = w_pts[i] - w_pts[i - 1];
            int ds = s_pts[i] - s_pts[i - 1];
            return (uint16_t)(s_pts[i - 1] + ((watts - w_pts[i - 1]) * ds + dw / 2) / dw);
        }
    }
    return 0;
}

size_t transform_bike_data(const xxpro_config_t *cfg, enum endpoint ep,
                           const bike_sample_t *raw, uint32_t seq,
                           bike_sample_t *out, uint8_t pkt[9]) {
    bike_sample_t s = raw ? *raw : (bike_sample_t){0};
    bool apply = (ep == EP_ZHIQI && (cfg->sim.scope & 0x01u)) ||
                 (ep == EP_FTMS && (cfg->sim.scope & 0x02u)) ||
                 (ep == EP_TACX && (cfg->sim.scope & 0x04u));

    if (apply && cfg->sim.mode == SIM_SYNTHETIC) {
        int w = (int)cfg->sim.synth_power_w;
        int rpm = (int)cfg->sim.synth_cadence_rpm;
        int spd = (int)cfg->sim.synth_speed_100;
        if (cfg->sim.flags & SIM_FLAG_JITTER) {
            static const int8_t jw[8] = { 0, 2, 3, 1, -1, -3, -2, 1 };
            static const int8_t jc[8] = { 0, 1, 1, 0, -1, -1, -2, 1 };
            if (w > 5) w += jw[seq & 7u];
            if (rpm > 5) rpm += jc[(seq >> 1) & 7u];
        }
        w = clamp_int(w, 0, 2000);
        rpm = clamp_int(rpm, 0, 200);
        if (cfg->sim.flags & SIM_FLAG_AUTO_SPEED) {
            spd = estimate_speed100(w);
        }
        s.watts = (int16_t)w;
        s.rpm2 = (uint16_t)(rpm * 2);
        s.speed100 = (uint16_t)clamp_int(spd, 0, 10000);
    } else if (apply && cfg->sim.mode == SIM_SCALE) {
        int w = (int)s.watts;
        if (w > 0 || cfg->sim.power_offset_w > 0) {
            w = (w * (int)cfg->sim.power_scale_pct + 50) / 100 + cfg->sim.power_offset_w;
        }
        w = clamp_int(w, 0, 2000);
        int rpm2 = ((int)s.rpm2 * (int)cfg->sim.cadence_scale_pct + 50) / 100;
        int spd = (cfg->sim.flags & SIM_FLAG_AUTO_SPEED)
                      ? (int)estimate_speed100(w)
                      : (((int)s.speed100 * (int)cfg->sim.speed_scale_pct + 50) / 100);
        s.watts = (int16_t)w;
        s.rpm2 = (uint16_t)clamp_int(rpm2, 0, 400);
        s.speed100 = (uint16_t)clamp_int(spd, 0, 10000);
    }

    if (!hr_endpoint_embed_enabled(cfg, ep)) {
        s.hr_bpm = 0;
    } else if (apply && cfg->sim.synth_hr_bpm >= 50) {
        s.hr_bpm = cfg->sim.synth_hr_bpm;
    }

    if (out) *out = s;

    pkt[0] = 0x44;
    pkt[1] = s.hr_bpm ? 0x02 : 0x00;
    put16u(pkt + 2, s.speed100);
    put16u(pkt + 4, s.rpm2);
    put16u(pkt + 6, (uint16_t)s.watts);
    if (s.hr_bpm) {
        pkt[8] = s.hr_bpm;
        return 9;
    }
    return 8;
}

button_event_t button_step(button_state_t *b, bool pressed, int64_t now_ms) {
    if (!b) return BTN_NONE;
    if (pressed) {
        if (!b->down) {
            b->down = true;
            b->pressed_at = now_ms;
            b->long_fired = false;
        } else if (!b->long_fired && (now_ms - b->pressed_at >= 5000)) {
            b->long_fired = true;
            b->clicks = 0;
            return BTN_LONG;
        }
        return BTN_NONE;
    }
    if (b->down) {
        b->down = false;
        int64_t held = now_ms - b->pressed_at;
        if (!b->long_fired && held >= 40) {
            b->clicks++;
            b->released_at = now_ms;
            if (b->clicks >= 2) {
                b->clicks = 0;
                return BTN_DOUBLE;
            }
        }
        return BTN_NONE;
    }
    if (b->clicks == 1 && (now_ms - b->released_at >= 450)) {
        b->clicks = 0;
        return BTN_SHORT;
    }
    return BTN_NONE;
}

size_t pack_cps_measurement(cps_state_t *st, int16_t watts, uint16_t rpm2, uint32_t dt_ms, uint8_t pkt[8]) {
    if (st && rpm2 > 0 && dt_ms > 0) {
        uint64_t delta_q16 = ((uint64_t)rpm2 * (uint64_t)dt_ms * 65536ULL) / 120000ULL;
        uint64_t acc = (uint64_t)st->rev_q16 + delta_q16;
        uint32_t whole = (uint32_t)(acc >> 16);
        st->rev_q16 = (uint32_t)(acc & 0xffffULL);
        if (whole > 0) {
            st->crank_revs = (uint16_t)(st->crank_revs + whole);
            uint32_t ticks = (uint32_t)(((uint64_t)whole * 122880ULL + (uint64_t)(rpm2 / 2u)) / (uint64_t)rpm2);
            st->last_event_1024 = (uint16_t)(st->last_event_1024 + ticks);
        }
    }
    put16u(pkt + 0, 0x0020u); // Crank Revolution Data Present
    put16u(pkt + 2, (uint16_t)watts);
    put16u(pkt + 4, st ? st->crank_revs : 0u);
    put16u(pkt + 6, st ? st->last_event_1024 : 0u);
    return 8;
}

size_t pack_csc_measurement(csc_state_t *st, uint16_t speed100, uint16_t rpm2, uint32_t dt_ms, uint8_t pkt[11]) {
    // 700x25c wheel circumference = 2105 mm -> 1 rev = 2.105 m
    // speed_mm_per_s = speed100 * 1000 / 360 = speed100 * 25 / 9
    // delta_revs = (speed100 * 25 * dt_ms) / (9 * 2105 * 1000) = (speed100 * dt_ms) / 757800
    if (st && dt_ms > 0) {
        if (speed100 > 0) {
            uint64_t w_q16 = ((uint64_t)speed100 * (uint64_t)dt_ms * 65536ULL) / 757800ULL;
            uint64_t acc = (uint64_t)st->wheel_q16 + w_q16;
            uint32_t whole = (uint32_t)(acc >> 16);
            st->wheel_q16 = (uint32_t)(acc & 0xffffULL);
            if (whole > 0) {
                st->wheel_revs += whole;
                // ticks (1/1024s) = whole * 757800 * 1024 / (speed100 * 1000) = whole * 775987.2 / speed100
                uint32_t ticks = (uint32_t)(((uint64_t)whole * 775987ULL + (uint64_t)(speed100 / 2u)) / (uint64_t)speed100);
                st->last_wheel_1024 = (uint16_t)(st->last_wheel_1024 + ticks);
            }
        }
        if (rpm2 > 0) {
            uint64_t c_q16 = ((uint64_t)rpm2 * (uint64_t)dt_ms * 65536ULL) / 120000ULL;
            uint64_t acc = (uint64_t)st->crank_q16 + c_q16;
            uint32_t whole = (uint32_t)(acc >> 16);
            st->crank_q16 = (uint32_t)(acc & 0xffffULL);
            if (whole > 0) {
                st->crank_revs = (uint16_t)(st->crank_revs + whole);
                uint32_t ticks = (uint32_t)(((uint64_t)whole * 122880ULL + (uint64_t)(rpm2 / 2u)) / (uint64_t)rpm2);
                st->last_crank_1024 = (uint16_t)(st->last_crank_1024 + ticks);
            }
        }
    }
    pkt[0] = 0x03; // Wheel Revolution Data Present (bit 0) | Crank Revolution Data Present (bit 1)
    uint32_t wr = st ? st->wheel_revs : 0u;
    pkt[1] = (uint8_t)(wr & 0xffu);
    pkt[2] = (uint8_t)((wr >> 8) & 0xffu);
    pkt[3] = (uint8_t)((wr >> 16) & 0xffu);
    pkt[4] = (uint8_t)((wr >> 24) & 0xffu);
    put16u(pkt + 5, st ? st->last_wheel_1024 : 0u);
    put16u(pkt + 7, st ? st->crank_revs : 0u);
    put16u(pkt + 9, st ? st->last_crank_1024 : 0u);
    return 11;
}

void power_smooth_reset(power_smoother_t *s) {
    if (!s) return;
    s->head = 0;
    s->count = 0;
    s->sum = 0;
}

int16_t power_smooth_push(power_smoother_t *s, int16_t watts, uint8_t smooth_s) {
    if (!s || smooth_s == 0) return watts;
    uint8_t win = (uint8_t)(smooth_s * 4u); // 4 Hz FTMS telemetry
    if (win > POWER_SMOOTH_MAX) win = POWER_SMOOTH_MAX;
    if (s->count > win) {
        // Window shrank: reset cleanly to avoid stale sum
        power_smooth_reset(s);
    }
    if (s->count == win) {
        s->sum -= s->buf[s->head];
    } else {
        s->count++;
    }
    s->buf[s->head] = watts;
    s->sum += watts;
    s->head = (uint8_t)((s->head + 1u) % win);
    int32_t avg = (s->sum >= 0) ? ((s->sum + s->count / 2) / s->count) : ((s->sum - s->count / 2) / s->count);
    return (int16_t)clamp_int(avg, 0, 2000);
}
