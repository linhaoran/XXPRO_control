#include "tacx_fec.h"
#include <string.h>
#ifdef __wasm__
#define assert(x) do { if (!(x)) return __LINE__; } while (0)
#define puts(x) ((void)0)
#else
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#endif

int main(void) {
    tacx_fec_state_t st;
    tacx_fec_reset(&st, 0x12345678u);
    assert(st.wind_cw == 51u);
    assert(st.serial_num == 0x12345678u);

    // 1. Model presets
    assert(tacx_model_ant_id(TACX_MODEL_NEO_2T) == 2875u);
    assert(tacx_model_ant_id(TACX_MODEL_FLUX_2) == 2980u);
    assert(tacx_model_ant_id(TACX_MODEL_NEO_3M) == 2890u);
    assert(strcmp(tacx_model_dis_str(TACX_MODEL_NEO_2T), "T2875") == 0);
    assert(strcmp(tacx_model_dis_str(TACX_MODEL_FLUX_2), "T2980") == 0);
    assert(strcmp(tacx_model_dis_str(TACX_MODEL_NEO_3M), "T8000") == 0);

    // 2. Step integration & wraparound
    bike_sample_t s = { 3600, 180, 200, 145 }; // 36.00 km/h = 10 m/s, 90 rpm, 200 W, 145 bpm
    for (int i = 0; i < 4; i++) tacx_fec_step(&st, &s, 250u);
    assert(st.elapsed_qsec == 4u);
    assert(st.dist_m == 10u);
    assert(st.event_cnt == 4u);
    assert(st.accum_power == 800u);

    // 3. Page 16 (General FE Data)
    uint8_t f[TACX_FEC_FRAME_LEN];
    assert(tacx_fec_build_page16(&st, &s, f) == 13u);
    assert(f[0] == 0xA4u && f[1] == 0x09u && f[2] == 0x4Eu && f[3] == 0x05u);
    assert(f[4] == 0x10u && f[5] == 0x19u && f[6] == 4u && f[7] == 10u);
    assert((uint16_t)(f[8] | (f[9] << 8)) == 10000u); // 10.000 m/s
    assert(f[10] == 145u && f[11] == 0x34u);
    assert(f[12] == tacx_fec_checksum(f, 12));

    // Page 16 with hr=0 sets 0xFF
    bike_sample_t s0 = { 0, 0, 0, 0 };
    assert(tacx_fec_build_page16(&st, &s0, f) == 13u);
    assert(f[10] == 0xFFu && f[11] == 0x24u);
    assert(f[12] == tacx_fec_checksum(f, 12));

    // 4. Page 25 (Specific Trainer Data)
    assert(tacx_fec_build_page25(&st, &s, f) == 13u);
    assert(f[4] == 0x19u && f[5] == 4u && f[6] == 90u);
    assert((uint16_t)(f[7] | (f[8] << 8)) == 800u);
    assert((uint16_t)(f[9] | ((f[10] & 0x0fu) << 8)) == 200u);
    assert(f[11] == 0x30u);
    assert(f[12] == tacx_fec_checksum(f, 12));

    // 5. Page 80 & Page 81 (Manufacturer & Product Info)
    assert(tacx_fec_build_page80(TACX_MODEL_NEO_2T, f) == 13u);
    assert(f[4] == 0x50u && (uint16_t)(f[8] | (f[9] << 8)) == 89u);
    assert((uint16_t)(f[10] | (f[11] << 8)) == 2875u);
    assert(f[12] == tacx_fec_checksum(f, 12));

    assert(tacx_fec_build_page81(0x12345678u, f) == 13u);
    assert(f[4] == 0x51u && f[8] == 0x78u && f[9] == 0x56u && f[10] == 0x34u && f[11] == 0x12u);
    assert(f[12] == tacx_fec_checksum(f, 12));

    // 6. TX interleaving (66-slot cycle includes Page 80 at 64, Page 81 at 65)
    st.tx_seq = 0;
    tacx_fec_build_next_tx(&st, &s, TACX_MODEL_NEO_2T, f);
    assert(f[4] == 0x10u);
    tacx_fec_build_next_tx(&st, &s, TACX_MODEL_NEO_2T, f);
    assert(f[4] == 0x19u);
    st.tx_seq = 64u;
    tacx_fec_build_next_tx(&st, &s, TACX_MODEL_FLUX_2, f);
    assert(f[4] == 0x50u && (uint16_t)(f[10] | (f[11] << 8)) == 2980u);
    tacx_fec_build_next_tx(&st, &s, TACX_MODEL_FLUX_2, f);
    assert(f[4] == 0x51u);

    // 7. RX commands: invalid checksum rejected
    uint8_t bad[13] = { 0xA4, 0x09, 0x4F, 0x05, 0x31, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00 };
    uint8_t ftms[7], flen = 0, reply[13], page_out = 0;
    assert(tacx_fec_handle_rx(&st, bad, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_INVALID);

    // Page 48 (0x30): Basic Resistance 50% (100 * 0.5%) -> FTMS [0x04, 50]
    uint8_t p48[8] = { 0x30, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 100 };
    tacx_fec_wrap(p48, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_FTMS_CMD);
    assert(page_out == 0x30u && flen == 2u && ftms[0] == 0x04u && ftms[1] == 50u);

    // Page 49 (0x31): Target Power 200 W (800 * 0.25 W = 0x0320) -> FTMS [0x05, 0xC8, 0x00]
    uint8_t p49[8] = { 0x31, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x20, 0x03 };
    tacx_fec_wrap(p49, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_FTMS_CMD);
    assert(page_out == 0x31u && flen == 3u && ftms[0] == 0x05u && (uint16_t)(ftms[1] | (ftms[2] << 8)) == 200u);

    // Page 50 (0x32): Wind Resistance (cw=60, wind=137 -> +10 km/h ≈ +2780 mm/s)
    uint8_t p50[8] = { 0x32, 0xFF, 0xFF, 0xFF, 0xFF, 60, 137, 100 };
    tacx_fec_wrap(p50, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_NONE);
    assert(st.wind_cw == 60u && st.wind_speed_1000 == 2780);

    // Page 51 (0x33): Track Resistance (grade=+3.50% -> 20350 = 0x4F7E, crr=80 -> 40)
    uint8_t p51[8] = { 0x33, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x4F, 80 };
    tacx_fec_wrap(p51, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_FTMS_CMD);
    assert(flen == 7u && ftms[0] == 0x11u);
    assert((int16_t)(ftms[1] | (ftms[2] << 8)) == 2780);
    assert((int16_t)(ftms[3] | (ftms[4] << 8)) == 350);
    assert(ftms[5] == 40u && ftms[6] == 60u);

    // Page 55 (0x37): User Config -> Pass
    uint8_t p55[8] = { 0x37, 0x10, 0x1B, 0xFF, 0xFF, 0x50, 0x38, 0x10 };
    tacx_fec_wrap(p55, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_NONE);
    assert(st.last_cmd_id == 0x37u && st.last_cmd_status == 0x00u);

    // Page 70 (0x46): Request Page 80, Page 71, Page 54, Page 81
    uint8_t p70[8] = { 0x46, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x50, 0x01 };
    tacx_fec_wrap(p70, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_3M, true, ftms, &flen, reply, &page_out) == TACX_RX_SEND_PAGE);
    assert(reply[4] == 0x50u && (uint16_t)(reply[10] | (reply[11] << 8)) == 2890u);

    p70[6] = 0x47u;
    tacx_fec_wrap(p70, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_3M, true, ftms, &flen, reply, &page_out) == TACX_RX_SEND_PAGE);
    assert(reply[4] == 0x47u && reply[5] == 0x37u);

    p70[6] = 0x36u;
    tacx_fec_wrap(p70, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_3M, true, ftms, &flen, reply, &page_out) == TACX_RX_SEND_PAGE);
    assert(reply[4] == 0x36u && reply[11] == 0x07u);

    p70[6] = 0x51u;
    tacx_fec_wrap(p70, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_3M, true, ftms, &flen, reply, &page_out) == TACX_RX_SEND_PAGE);
    assert(reply[4] == 0x51u);

    // Proprietary NeoVersion1 (0xFA) / NeoTraining (0xFC) Page 70 requests -> silently ignored (TACX_RX_NONE)
    p70[6] = 0xFAu;
    tacx_fec_wrap(p70, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_NONE);
    p70[6] = 0xFCu;
    tacx_fec_wrap(p70, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_NONE);

    // Unknown page -> TACX_RX_UNKNOWN
    uint8_t pxx[8] = { 0xFC, 1, 2, 3, 4, 5, 6, 7 };
    tacx_fec_wrap(pxx, f);
    assert(tacx_fec_handle_rx(&st, f, 13, TACX_MODEL_NEO_2T, true, ftms, &flen, reply, &page_out) == TACX_RX_UNKNOWN);
    assert(page_out == 0xFCu);

    puts("PASS: tacx_fec_test.c");
    return 0;
}
