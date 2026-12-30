#pragma once
#include "control.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define TACX_ANT_MFG_ID 89u

#define TACX_MODEL_NEO_2T 0u
#define TACX_MODEL_FLUX_2 1u
#define TACX_MODEL_NEO_3M 2u

#define TACX_FEC_FRAME_LEN 13u

typedef enum {
    TACX_RX_INVALID = 0,
    TACX_RX_NONE = 1,
    TACX_RX_FTMS_CMD = 2,
    TACX_RX_SEND_PAGE = 3,
    TACX_RX_UNKNOWN = 4
} tacx_rx_kind_t;

typedef struct {
    uint32_t elapsed_ms_rem;
    uint8_t elapsed_qsec;
    uint32_t dist_mm_rem;
    uint8_t dist_m;
    uint8_t event_cnt;
    uint16_t accum_power;
    uint32_t tx_seq;
    uint8_t last_cmd_id;
    uint8_t last_cmd_seq;
    uint8_t last_cmd_status;
    uint8_t last_cmd_data[4];
    int16_t wind_speed_1000;
    uint8_t wind_cw;
    uint32_t serial_num;
} tacx_fec_state_t;

uint16_t tacx_model_ant_id(uint8_t model);
const char *tacx_model_dis_str(uint8_t model);
const char *tacx_model_default_name(uint8_t model);

void tacx_fec_reset(tacx_fec_state_t *st, uint32_t serial_num);
uint8_t tacx_fec_checksum(const uint8_t *buf, size_t n);
size_t tacx_fec_wrap(const uint8_t page[8], uint8_t out[TACX_FEC_FRAME_LEN]);
void tacx_fec_step(tacx_fec_state_t *st, const bike_sample_t *s, uint32_t dt_ms);

size_t tacx_fec_build_page16(const tacx_fec_state_t *st, const bike_sample_t *s, uint8_t out[TACX_FEC_FRAME_LEN]);
size_t tacx_fec_build_page25(const tacx_fec_state_t *st, const bike_sample_t *s, uint8_t out[TACX_FEC_FRAME_LEN]);
size_t tacx_fec_build_page54(bool can_ctrl, uint16_t max_res_n, uint8_t out[TACX_FEC_FRAME_LEN]);
size_t tacx_fec_build_page71(const tacx_fec_state_t *st, uint8_t out[TACX_FEC_FRAME_LEN]);
size_t tacx_fec_build_page80(uint8_t model, uint8_t out[TACX_FEC_FRAME_LEN]);
size_t tacx_fec_build_page81(uint32_t serial_num, uint8_t out[TACX_FEC_FRAME_LEN]);
size_t tacx_fec_build_next_tx(tacx_fec_state_t *st, const bike_sample_t *s, uint8_t model, uint8_t out[TACX_FEC_FRAME_LEN]);

tacx_rx_kind_t tacx_fec_handle_rx(tacx_fec_state_t *st, const uint8_t *in, size_t n,
                                  uint8_t model, bool can_ctrl,
                                  uint8_t ftms_out[7], uint8_t *ftms_len,
                                  uint8_t reply_frame[TACX_FEC_FRAME_LEN],
                                  uint8_t *page_out);
