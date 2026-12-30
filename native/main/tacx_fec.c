#include "tacx_fec.h"
#include <string.h>

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void put16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)(v >> 8);
}

static void put32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint16_t get16_le(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

uint16_t tacx_model_ant_id(uint8_t model) {
    switch (model) {
        case TACX_MODEL_FLUX_2: return 2980u;
        case TACX_MODEL_NEO_3M: return 2890u;
        case TACX_MODEL_NEO_2T:
        default: return 2875u;
    }
}

const char *tacx_model_dis_str(uint8_t model) {
    switch (model) {
        case TACX_MODEL_FLUX_2: return "T2980";
        case TACX_MODEL_NEO_3M: return "T8000";
        case TACX_MODEL_NEO_2T:
        default: return "T2875";
    }
}

const char *tacx_model_default_name(uint8_t model) {
    switch (model) {
        case TACX_MODEL_FLUX_2: return "Tacx Flux 2 04014";
        case TACX_MODEL_NEO_3M: return "Tacx Neo 3M 04014";
        case TACX_MODEL_NEO_2T:
        default: return "Tacx Neo 2T 04014";
    }
}

void tacx_fec_reset(tacx_fec_state_t *st, uint32_t serial_num) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->wind_cw = 51u;
    st->last_cmd_id = 0xffu;
    st->last_cmd_seq = 0xffu;
    st->last_cmd_status = 0x04u; // Uninitialized
    memset(st->last_cmd_data, 0xff, sizeof(st->last_cmd_data));
    st->serial_num = serial_num;
}

uint8_t tacx_fec_checksum(const uint8_t *buf, size_t n) {
    uint8_t chk = 0;
    if (!buf) return 0;
    for (size_t i = 0; i < n; i++) chk ^= buf[i];
    return chk;
}

size_t tacx_fec_wrap(const uint8_t page[8], uint8_t out[TACX_FEC_FRAME_LEN]) {
    if (!page || !out) return 0;
    out[0] = 0xA4u;
    out[1] = 0x09u;
    out[2] = 0x4Eu;
    out[3] = 0x05u;
    for (size_t i = 0; i < 8; i++) out[4 + i] = page[i];
    out[12] = tacx_fec_checksum(out, 12);
    return TACX_FEC_FRAME_LEN;
}

void tacx_fec_step(tacx_fec_state_t *st, const bike_sample_t *s, uint32_t dt_ms) {
    if (!st || !s) return;
    st->elapsed_ms_rem += dt_ms;
    st->elapsed_qsec = (uint8_t)(st->elapsed_qsec + (st->elapsed_ms_rem / 250u));
    st->elapsed_ms_rem %= 250u;

    uint32_t speed_mm_s = ((uint32_t)s->speed100 * 25u) / 9u;
    st->dist_mm_rem += (speed_mm_s * dt_ms) / 1000u;
    st->dist_m = (uint8_t)(st->dist_m + (st->dist_mm_rem / 1000u));
    st->dist_mm_rem %= 1000u;

    st->event_cnt = (uint8_t)(st->event_cnt + 1u);
    if (s->watts > 0) {
        st->accum_power = (uint16_t)(st->accum_power + (uint16_t)s->watts);
    }
}

size_t tacx_fec_build_page16(const tacx_fec_state_t *st, const bike_sample_t *s, uint8_t out[TACX_FEC_FRAME_LEN]) {
    uint8_t p[8];
    uint16_t spd_mm_s = 0;
    uint8_t hr = 0xffu;
    bool in_use = false;
    if (s) {
        uint32_t raw_spd = ((uint32_t)s->speed100 * 25u + 4u) / 9u;
        spd_mm_s = (uint16_t)(raw_spd > 65534u ? 65534u : raw_spd);
        hr = s->hr_bpm ? s->hr_bpm : 0xffu;
        in_use = (s->watts > 0 || s->rpm2 > 0 || s->speed100 > 0);
    }
    p[0] = 0x10u; // Page 16: General FE Data
    p[1] = 0x19u; // Equipment Type: Trainer / Stationary Bike (25)
    p[2] = st ? st->elapsed_qsec : 0u;
    p[3] = st ? st->dist_m : 0u;
    put16_le(p + 4, spd_mm_s);
    p[6] = hr;
    // Capabilities bit 2 (0x04): Distance Traveled Enabled; FE State bits 6..4: 0x3=IN_USE, 0x2=READY
    p[7] = in_use ? 0x34u : 0x24u;
    return tacx_fec_wrap(p, out);
}

size_t tacx_fec_build_page25(const tacx_fec_state_t *st, const bike_sample_t *s, uint8_t out[TACX_FEC_FRAME_LEN]) {
    uint8_t p[8];
    uint8_t cad = 0u;
    int32_t pw = 0;
    bool in_use = false;
    if (s) {
        uint16_t c = (uint16_t)(s->rpm2 / 2u);
        cad = (uint8_t)(c > 254u ? 254u : c);
        pw = clamp_i32((int32_t)s->watts, 0, 4094);
        in_use = (pw > 0 || s->rpm2 > 0);
    }
    p[0] = 0x19u; // Page 25: Specific Trainer Data
    p[1] = st ? st->event_cnt : 0u;
    p[2] = cad;
    put16_le(p + 3, st ? st->accum_power : 0u);
    p[5] = (uint8_t)(pw & 0xffu);
    p[6] = (uint8_t)((pw >> 8) & 0x0fu);
    p[7] = in_use ? 0x30u : 0x20u;
    return tacx_fec_wrap(p, out);
}

size_t tacx_fec_build_page54(bool can_ctrl, uint16_t max_res_n, uint8_t out[TACX_FEC_FRAME_LEN]) {
    uint8_t p[8];
    p[0] = 0x36u; // Page 54: FE Capabilities
    p[1] = 0xffu;
    p[2] = 0xffu;
    p[3] = 0xffu;
    p[4] = 0xffu;
    put16_le(p + 5, max_res_n);
    // Bit 0: Basic resistance, Bit 1: Target power, Bit 2: Simulation mode
    p[7] = can_ctrl ? 0x07u : 0x00u;
    return tacx_fec_wrap(p, out);
}

size_t tacx_fec_build_page71(const tacx_fec_state_t *st, uint8_t out[TACX_FEC_FRAME_LEN]) {
    uint8_t p[8];
    p[0] = 0x47u; // Page 71: Command Status
    if (st) {
        p[1] = st->last_cmd_id;
        p[2] = st->last_cmd_seq;
        p[3] = st->last_cmd_status;
        for (size_t i = 0; i < 4; i++) p[4 + i] = st->last_cmd_data[i];
    } else {
        p[1] = 0xffu;
        p[2] = 0xffu;
        p[3] = 0x04u;
        p[4] = p[5] = p[6] = p[7] = 0xffu;
    }
    return tacx_fec_wrap(p, out);
}

size_t tacx_fec_build_page80(uint8_t model, uint8_t out[TACX_FEC_FRAME_LEN]) {
    uint8_t p[8];
    p[0] = 0x50u; // Page 80: Manufacturer's Identification
    p[1] = 0xffu;
    p[2] = 0xffu;
    p[3] = 0x01u; // HW Revision
    put16_le(p + 4, TACX_ANT_MFG_ID);
    put16_le(p + 6, tacx_model_ant_id(model));
    return tacx_fec_wrap(p, out);
}

size_t tacx_fec_build_page81(uint32_t serial_num, uint8_t out[TACX_FEC_FRAME_LEN]) {
    uint8_t p[8];
    p[0] = 0x51u; // Page 81: Product Information
    p[1] = 0xffu;
    p[2] = 0x00u; // SW Revision Supplemental
    p[3] = 0x01u; // SW Revision Main
    put32_le(p + 4, serial_num);
    return tacx_fec_wrap(p, out);
}

size_t tacx_fec_build_next_tx(tacx_fec_state_t *st, const bike_sample_t *s, uint8_t model, uint8_t out[TACX_FEC_FRAME_LEN]) {
    if (!st) return tacx_fec_build_page16(NULL, s, out);
    uint32_t slot = st->tx_seq % 66u;
    st->tx_seq++;
    if (slot == 64u) return tacx_fec_build_page80(model, out);
    if (slot == 65u) return tacx_fec_build_page81(st->serial_num, out);
    if ((slot & 1u) == 0u) return tacx_fec_build_page16(st, s, out);
    return tacx_fec_build_page25(st, s, out);
}

static void record_cmd(tacx_fec_state_t *st, uint8_t id, uint8_t status, const uint8_t d[4]) {
    st->last_cmd_id = id;
    st->last_cmd_seq = (uint8_t)(st->last_cmd_seq + 1u);
    st->last_cmd_status = status;
    for (size_t i = 0; i < 4; i++) st->last_cmd_data[i] = d ? d[i] : 0xffu;
}

tacx_rx_kind_t tacx_fec_handle_rx(tacx_fec_state_t *st, const uint8_t *in, size_t n,
                                  uint8_t model, bool can_ctrl,
                                  uint8_t ftms_out[7], uint8_t *ftms_len,
                                  uint8_t reply_frame[TACX_FEC_FRAME_LEN],
                                  uint8_t *page_out) {
    if (ftms_len) *ftms_len = 0;
    if (page_out) *page_out = 0;
    if (!st || !in || n < TACX_FEC_FRAME_LEN) return TACX_RX_INVALID;
    if (in[0] != 0xA4u || in[1] != 0x09u) return TACX_RX_INVALID;
    if (in[12] != tacx_fec_checksum(in, 12)) return TACX_RX_INVALID;

    const uint8_t *p = in + 4;
    uint8_t page = p[0];
    if (page_out) *page_out = page;

    switch (page) {
        case 0x30u: { // Page 48: Basic Resistance
            uint8_t level = (uint8_t)(p[7] / 2u);
            uint8_t d[4] = { 0xffu, 0xffu, 0xffu, p[7] };
            record_cmd(st, page, can_ctrl ? 0x00u : 0x01u, d);
            if (!ftms_out || !ftms_len) return TACX_RX_NONE;
            ftms_out[0] = 0x04u;
            ftms_out[1] = level;
            *ftms_len = 2u;
            return TACX_RX_FTMS_CMD;
        }
        case 0x31u: { // Page 49: Target Power (0.25 W/unit)
            uint16_t raw = get16_le(p + 6);
            uint16_t watts = (uint16_t)((raw + 2u) / 4u);
            uint8_t d[4] = { 0xffu, 0xffu, p[6], p[7] };
            record_cmd(st, page, can_ctrl ? 0x00u : 0x01u, d);
            if (!ftms_out || !ftms_len) return TACX_RX_NONE;
            ftms_out[0] = 0x05u;
            put16_le(ftms_out + 1, watts);
            *ftms_len = 3u;
            return TACX_RX_FTMS_CMD;
        }
        case 0x32u: { // Page 50: Wind Resistance
            st->wind_cw = (p[5] == 0xffu) ? 51u : p[5];
            if (p[6] == 0xffu) {
                st->wind_speed_1000 = 0;
            } else {
                int32_t ws = ((int32_t)p[6] - 127) * 278; // km/h -> 0.001 m/s
                st->wind_speed_1000 = (int16_t)clamp_i32(ws, -5000, 5000);
            }
            uint8_t d[4] = { 0xffu, p[5], p[6], p[7] };
            record_cmd(st, page, 0x00u, d);
            return TACX_RX_NONE;
        }
        case 0x33u: { // Page 51: Track Resistance
            uint16_t raw_g = get16_le(p + 5);
            int32_t grade100 = (raw_g == 0xffffu) ? 0 : clamp_i32((int32_t)raw_g - 20000, -20000, 20000);
            uint8_t crr = (p[7] == 0xffu) ? 40u : (uint8_t)(p[7] / 2u);
            uint8_t d[4] = { 0xffu, p[5], p[6], p[7] };
            record_cmd(st, page, can_ctrl ? 0x00u : 0x01u, d);
            if (!ftms_out || !ftms_len) return TACX_RX_NONE;
            ftms_out[0] = 0x11u;
            put16_le(ftms_out + 1, (uint16_t)st->wind_speed_1000);
            put16_le(ftms_out + 3, (uint16_t)(int16_t)grade100);
            ftms_out[5] = crr;
            ftms_out[6] = st->wind_cw;
            *ftms_len = 7u;
            return TACX_RX_FTMS_CMD;
        }
        case 0x37u: { // Page 55: User Configuration
            uint8_t d[4] = { p[4], p[5], p[6], p[7] };
            record_cmd(st, page, 0x00u, d);
            return TACX_RX_NONE;
        }
        case 0x46u: { // Page 70: Request Data Page
            if (!reply_frame) return TACX_RX_NONE;
            uint8_t req_page = p[6];
            if (req_page == 0x36u) {
                tacx_fec_build_page54(can_ctrl, 1000u, reply_frame);
                return TACX_RX_SEND_PAGE;
            }
            if (req_page == 0x47u) {
                tacx_fec_build_page71(st, reply_frame);
                return TACX_RX_SEND_PAGE;
            }
            if (req_page == 0x50u) {
                tacx_fec_build_page80(model, reply_frame);
                return TACX_RX_SEND_PAGE;
            }
            if (req_page == 0x51u) {
                tacx_fec_build_page81(st->serial_num, reply_frame);
                return TACX_RX_SEND_PAGE;
            }
            if (req_page == 0xFAu || req_page == 0xFCu) {
                // Tacx NeoVersion1 / NeoTraining proprietary queries: ignore quietly
                return TACX_RX_NONE;
            }
            return TACX_RX_UNKNOWN;
        }
        default:
            return TACX_RX_UNKNOWN;
    }
}
