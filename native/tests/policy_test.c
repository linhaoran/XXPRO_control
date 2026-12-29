#include "control.h"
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
    // 1. Legacy compatibility tests
    policy_t p = { 0x200c, 0, 500, 1, false };
    uint8_t cmd[] = { 5, 0xf4, 1 }, req[] = { 0 }, sim[] = { 17, 0, 0, 44, 1, 40, 51 };
    uint8_t name[] = "\x13\x09Think XX01-1004014";
    assert(trainer_name(name, sizeof(name) - 1));
    assert(!trainer_name(name, sizeof(name) - 2));
    assert(trainer_name_match(name, sizeof(name) - 1, "think xx01-1004014"));
    name[19] = '5';
    assert(!trainer_name(name, sizeof(name) - 1));
    assert(trainer_name_match(name, sizeof(name) - 1, "Think XX01-1004015"));

    assert(validate(&p, VIEW, req, 1) == 5);
    assert(validate(&p, UNKNOWN, req, 1) == 5);
    assert(validate(&p, CONTROL, req, 1) == 0);
    assert(validate(&p, CONTROL, cmd, 3) == 5);
    p.granted = true;
    assert(validate(&p, VIEW, cmd, 3) == 5);
    assert(validate(&p, CONTROL, cmd, 3) == 0);
    cmd[1]++;
    assert(validate(&p, CONTROL, cmd, 3) == 3);
    assert(validate(&p, CONTROL, sim, 7) == 0);
    sim[3]++;
    assert(validate(&p, CONTROL, sim, 7) == 3);
    sim[3] = 0xd4; sim[4] = 0xfe;
    assert(validate(&p, CONTROL, sim, 7) == 0);
    sim[3]--;
    assert(validate(&p, CONTROL, sim, 7) == 3);
    assert(validate(&p, CONTROL, cmd, 2) == 3);

    // 2. Clamp vs Reject & Control Modes
    xxpro_config_t cfg;
    config_defaults(&cfg);
    uint8_t out[7];
    bool clamped = false;

    // Clamping ERG power 600W -> 500W
    cfg.limit_action = LIMIT_CLAMP;
    uint8_t erg600[] = { 5, 0x58, 0x02 };
    assert(process_control_cmd(&p, &cfg, CONTROL, erg600, 3, out, &clamped) == 0);
    assert(clamped);
    assert((out[1] | (out[2] << 8)) == 500);

    // Clamping SIM grade +8.50% (850 = 0x0352) -> +3.00% (300 = 0x012c)
    uint8_t sim850[] = { 17, 0, 0, 0x52, 0x03, 40, 51 };
    assert(process_control_cmd(&p, &cfg, CONTROL, sim850, 7, out, &clamped) == 0);
    assert(clamped);
    assert((int16_t)(out[3] | (out[4] << 8)) == 300);

    // Web manual takeover blocks CONTROL, allows ADMIN
    cfg.ctrl_mode = CTRL_MODE_WEB;
    uint8_t erg200[] = { 5, 200, 0 };
    assert(process_control_cmd(&p, &cfg, CONTROL, erg200, 3, out, &clamped) == 5);
    assert(process_control_cmd(&p, &cfg, ADMIN, erg200, 3, out, &clamped) == 0);
    // Resistance level (0x04) allowed when capability bit 2 set
    uint8_t res50[] = { 4, 50 };
    assert(process_control_cmd(&p, &cfg, ADMIN, res50, 2, out, &clamped) == 0);

    // Safety request-control/stop/reset from ADMIN always allowed even after leaving CTRL_MODE_WEB
    cfg.ctrl_mode = CTRL_MODE_EP1;
    uint8_t req0[] = { 0 }, rst[] = { 1 }, stop[] = { 8, 1 };
    assert(process_control_cmd(&p, &cfg, ADMIN, req0, 1, out, &clamped) == 0);
    assert(process_control_cmd(&p, &cfg, ADMIN, rst, 1, out, &clamped) == 0);
    assert(process_control_cmd(&p, &cfg, ADMIN, stop, 2, out, &clamped) == 0);
    // Non-safety ADMIN write (ERG) rejected outside CTRL_MODE_WEB
    assert(process_control_cmd(&p, &cfg, ADMIN, erg200, 3, out, &clamped) == 5);

    // Locked mode rejects CONTROL
    cfg.ctrl_mode = CTRL_MODE_LOCKED;
    assert(process_control_cmd(&p, &cfg, CONTROL, erg200, 3, out, &clamped) == 5);

    // 3. Reverse ERG scaling test
    cfg.ctrl_mode = CTRL_MODE_EP1;
    cfg.sim.mode = SIM_SCALE;
    cfg.sim.power_scale_pct = 125; // +25% reported
    cfg.sim.flags |= SIM_FLAG_ERG_REV_SCALE;
    uint8_t erg250[] = { 5, 250, 0 };
    assert(process_control_cmd(&p, &cfg, CONTROL, erg250, 3, out, &clamped) == 0);
    assert((out[1] | (out[2] << 8)) == 200);

    // 4. Bike data transform: passthrough, scale, synthetic + HR
    bike_sample_t raw = { 3000, 170, 200, 0 }, s_out;
    uint8_t pkt[9];
    config_defaults(&cfg);
    assert(transform_bike_data(&cfg, CONTROL, &raw, 0, &s_out, pkt) == 8);
    assert(pkt[0] == 0x44 && pkt[1] == 0x00 && s_out.watts == 200);

    // Scale 120% + 10W offset + HR 145
    cfg.sim.mode = SIM_SCALE;
    cfg.sim.power_scale_pct = 120;
    cfg.sim.power_offset_w = 10;
    cfg.sim.synth_hr_bpm = 145;
    cfg.sim.flags = 0; // keep scaled speed
    assert(transform_bike_data(&cfg, CONTROL, &raw, 0, &s_out, pkt) == 9);
    assert(pkt[0] == 0x44 && pkt[1] == 0x02 && pkt[8] == 145);
    assert(s_out.watts == 250);

    // Synthetic mode with auto_speed
    cfg.sim.mode = SIM_SYNTHETIC;
    cfg.sim.synth_power_w = 200;
    cfg.sim.synth_cadence_rpm = 90;
    cfg.sim.synth_hr_bpm = 152;
    cfg.sim.flags = SIM_FLAG_AUTO_SPEED;
    assert(transform_bike_data(&cfg, VIEW, NULL, 1, &s_out, pkt) == 9);
    assert(s_out.watts == 200 && s_out.rpm2 == 180 && s_out.speed100 == 3240 && s_out.hr_bpm == 152);

    // Scope isolation: only EP1 simulated, EP0 stays passthrough
    cfg.sim.scope = 0x02;
    assert(transform_bike_data(&cfg, VIEW, &raw, 1, &s_out, pkt) == 8);
    assert(s_out.watts == 200 && s_out.hr_bpm == 0);

    // 5. Config encode/decode round-trip & sanitization
    uint8_t blob[ADMIN_CONFIG_LEN];
    xxpro_config_t dec;
    cfg.power_max = 9999; // should clamp to 2000 on decode
    cfg.grade_limit = 10; // should clamp to 50 on decode
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.power_max == 2000);
    assert(dec.grade_limit == 50);
    assert(strcmp(dec.trainer_name, "Think XX01-1004014") == 0);
    assert(strcmp(dec.ctrl_name, "XXPRO-CTRL") == 0);
    blob[0] = 99; // wrong protocol version
    assert(!config_decode(blob, &dec));

    p.capabilities = 0;
    assert(validate(&p, CONTROL, cmd, 3) == 2);
    puts("PASS: policy, clamp, modes, reverse-ERG, sim/scale, HR, NVS codec");
    return 0;
}
