#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define NO_LINK UINT16_MAX
#define POWER_MAX 500
#define GRADE_LIMIT 300

#define ADMIN_PROTO_VER 1
#define ADMIN_STATE_LEN 82
#define ADMIN_CONFIG_LEN 169
#define ADMIN_FW_MINOR 10
#define TRAINER_NAME_MAX 24
#define CTRL_NAME_MAX 20
#define HR_NAME_MAX 24
#define HR_HIST_MAX 3
#define EP0_NAME_MAX 24
#define HR_ADV_NAME_MAX 19
#define TACX_NAME_MAX 20

#define TACX_FLAG_ENABLE   0x01u
#define TACX_FLAG_EMBED_HR 0x02u

#define TACX_MODEL_NEO_2T  0u
#define TACX_MODEL_FLUX_2  1u
#define TACX_MODEL_NEO_3M  2u

#define ADV_SVC_FTMS 0x01u
#define ADV_SVC_HRS  0x02u

enum endpoint {
    EP_ADMIN   = 0, /* EP0: 控制台 (XXPRO-CFG) */
    EP_ZHIQI   = 1, /* EP1: 智骑规范 / 透传 (Think XX01-...) */
    EP_FTMS    = 2, /* EP2: FTMS 规范 (XXPRO-CTRL) */
    EP_TACX    = 3, /* EP3: Tacx 规范 (6E40FEC1) */
    EP_HR      = 4, /* EP4: 独立心率 (XXPRO-HR) */
    EP_UNKNOWN = 5,
    /* Compatibility aliases */
    ADMIN   = 0,
    VIEW    = 1,
    CONTROL = 2,
    TACX_EP = 3,
    HR_EP   = 4,
    UNKNOWN = 5
};
enum ctrl_mode {
    CTRL_MODE_PRIO   = 0, /* 按 ctrl_prio 自上而下分配控阻权 */
    CTRL_MODE_EP1    = 0, /* legacy alias */
    CTRL_MODE_AUTO   = 1, /* legacy alias -> priority mode */
    CTRL_MODE_WEB    = 2, /* 控制台手动直控接管 (6s 看门狗) */
    CTRL_MODE_LOCKED = 3, /* 全部只读锁定 */
    CTRL_MODE_EP0    = 4, /* legacy migrate -> EP1 智骑优先 */
    CTRL_MODE_EP4    = 5  /* legacy migrate -> EP3 Tacx 优先 */
};
enum ctrl_owner {
    OWNER_NONE  = 0,
    OWNER_EP1   = 1, /* EP1 智骑规范 */
    OWNER_EP2   = 2, /* EP2 FTMS 规范 */
    OWNER_EP3   = 3, /* EP3 Tacx 规范 */
    OWNER_ADMIN = 4, /* EP0 控制台 (纯模拟 / 手动直控) */
    OWNER_WEB   = 4  /* alias */
};
enum limit_action { LIMIT_REJECT = 0, LIMIT_CLAMP = 1 };
enum sim_mode { SIM_PASSTHROUGH = 0, SIM_SCALE = 1, SIM_SYNTHETIC = 2 };

#define SYS_FLAG_AUTO_RECONNECT 0x01u
#define SYS_FLAG_MERGE_DUPS     0x02u
#define SYS_FLAG_PERSIST_SIM    0x04u
#define SYS_FLAG_EXPOSE_HRS     0x08u
#define SYS_FLAG_EP0_DISABLE    0x10u
#define SYS_FLAG_EP1_DISABLE    0x20u
#define SYS_FLAG_DEBUG_LOG      0x40u

#define HR_OUT_BLE_ADV          0x01u
#define HR_OUT_FTMS_EP0         0x02u
#define HR_OUT_FTMS_EP1         0x04u
#define HR_OUT_PAUSE_WHEN_ZERO  0x08u

#define SIM_FLAG_JITTER         0x01u
#define SIM_FLAG_AUTO_SPEED     0x02u
#define SIM_FLAG_ERG_REV_SCALE  0x04u
#define SIM_FLAG_OFFLINE_ALLOW  0x08u

typedef struct {
    uint16_t capabilities, lo, hi, step;
    bool granted;
    uint8_t owner;
} policy_t;

typedef struct {
    uint8_t mode;
    uint8_t scope;
    uint8_t flags;
    uint8_t synth_hr_bpm;
    uint8_t power_smooth_s;
    uint16_t synth_power_w;
    uint16_t synth_cadence_rpm;
    uint16_t synth_speed_100;
    uint16_t power_scale_pct;
    int16_t power_offset_w;
    uint16_t cadence_scale_pct;
    uint16_t speed_scale_pct;
} sim_config_t;

typedef struct {
    uint8_t ctrl_mode;
    uint8_t limit_action;
    uint8_t sys_flags;
    uint8_t led_level;
    uint16_t power_max;
    uint16_t grade_limit;
    uint16_t stale_timeout_ms;
    sim_config_t sim;
    char trainer_name[TRAINER_NAME_MAX];
    char ctrl_name[CTRL_NAME_MAX];
    char hr_name[HR_NAME_MAX];
    char ep0_name[EP0_NAME_MAX];
    uint8_t hr_out_flags;
    char hr_adv_name[HR_ADV_NAME_MAX];
    uint8_t tacx_flags;
    uint8_t tacx_model;
    char tacx_name[TACX_NAME_MAX];
    uint8_t ctrl_prio[3]; /* permutation of { EP_ZHIQI(1), EP_FTMS(2), EP_TACX(3) } */
} xxpro_config_t;

typedef struct {
    char names[HR_HIST_MAX][HR_NAME_MAX];
} hr_history_t;

typedef struct {
    uint16_t speed100;
    uint16_t rpm2;
    int16_t watts;
    uint8_t hr_bpm;
} bike_sample_t;

typedef enum { BTN_NONE = 0, BTN_SHORT = 1, BTN_DOUBLE = 2, BTN_LONG = 3 } button_event_t;

typedef struct {
    bool down;
    bool long_fired;
    uint8_t clicks;
    int64_t pressed_at;
    int64_t released_at;
} button_state_t;

typedef struct {
    uint32_t rev_q16;
    uint16_t crank_revs;
    uint16_t last_event_1024;
} cps_state_t;

typedef struct {
    uint32_t wheel_q16;
    uint32_t wheel_revs;
    uint16_t last_wheel_1024;
    uint32_t crank_q16;
    uint16_t crank_revs;
    uint16_t last_crank_1024;
} csc_state_t;

#define POWER_SMOOTH_MAX 40
typedef struct {
    int16_t buf[POWER_SMOOTH_MAX];
    uint8_t head;
    uint8_t count;
    int32_t sum;
} power_smoother_t;

typedef struct {
    int64_t last_ms[5];
    uint16_t sup_cnt[5];
} rej_log_state_t;

void config_defaults(xxpro_config_t *c);
void config_sanitize(xxpro_config_t *c);
void config_encode(const xxpro_config_t *c, uint8_t out[ADMIN_CONFIG_LEN]);
bool config_decode(const uint8_t in[ADMIN_CONFIG_LEN], xxpro_config_t *out);

bool name_has_wildcard(const char *s);
bool trainer_name_match(const uint8_t *raw, size_t n, const char *expected);
bool trainer_name(const uint8_t *raw, size_t n);
bool adv_extract_info(const uint8_t *raw, size_t n, char *name_out, size_t name_cap, uint8_t *svc_flags);
uint8_t parse_hrs_measurement(const uint8_t *raw, size_t n);
void hr_hist_record(hr_history_t *h, const char *name);
int hr_hist_match_rank(const hr_history_t *h, const char *preferred, const uint8_t *adv, size_t n);

bool endpoint_can_control(const xxpro_config_t *cfg, enum endpoint ep);
bool ctrl_log_enabled(const xxpro_config_t *cfg, enum endpoint ep, enum endpoint active_ctrl_ep);
bool rej_log_allow(rej_log_state_t *st, enum endpoint id, int64_t now_ms, uint16_t *out_sup);
void rej_log_reset(rej_log_state_t *st, enum endpoint id);
void rej_log_reset_all(rej_log_state_t *st);
bool hr_endpoint_embed_enabled(const xxpro_config_t *cfg, enum endpoint ep);
uint8_t endpoint_to_owner(enum endpoint ep);
enum endpoint resolve_ctrl_ep(const xxpro_config_t *cfg, uint8_t conn_mask, bool trainer_live);
bool parse_ftms_bike_data(const uint8_t *raw, size_t n, bike_sample_t *out);
uint8_t validate(const policy_t *p, enum endpoint ep, const uint8_t *cmd, size_t n);
uint8_t process_control_cmd(const policy_t *p, const xxpro_config_t *cfg, enum endpoint ep,
                            const uint8_t *in, size_t n, uint8_t out[7], bool *clamped);

uint16_t estimate_speed100(int watts);
size_t transform_bike_data(const xxpro_config_t *cfg, enum endpoint ep,
                           const bike_sample_t *raw, uint32_t seq,
                           bike_sample_t *out, uint8_t pkt[9]);

button_event_t button_step(button_state_t *b, bool pressed, int64_t now_ms);
size_t pack_cps_measurement(cps_state_t *st, int16_t watts, uint16_t rpm2, uint32_t dt_ms, uint8_t pkt[8]);
size_t pack_csc_measurement(csc_state_t *st, uint16_t speed100, uint16_t rpm2, uint32_t dt_ms, uint8_t pkt[11]);
int16_t power_smooth_push(power_smoother_t *s, int16_t watts, uint8_t smooth_s);
void power_smooth_reset(power_smoother_t *s);
