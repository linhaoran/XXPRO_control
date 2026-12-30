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
    policy_t p = { 0x200c, 0, 500, 1, false, OWNER_NONE };
    uint8_t cmd[] = { 5, 0xf4, 1 }, req[] = { 0 }, sim[] = { 17, 0, 0, 44, 1, 40, 51 };
    uint8_t name[] = "\x13\x09Think XX01-1004014";
    assert(trainer_name(name, sizeof(name) - 1));
    assert(!trainer_name(name, sizeof(name) - 2));
    assert(trainer_name_match(name, sizeof(name) - 1, "think xx01-1004014"));
    name[19] = '5';
    assert(!trainer_name(name, sizeof(name) - 1));
    assert(trainer_name_match(name, sizeof(name) - 1, "Think XX01-1004015"));
    assert(!name_has_wildcard("Think XX01-1004015"));
    assert(name_has_wildcard("Think*"));
    assert(name_has_wildcard("Think XX01-100401?"));
    assert(trainer_name_match(name, sizeof(name) - 1, "think*"));
    assert(trainer_name_match(name, sizeof(name) - 1, "*1004015"));
    assert(trainer_name_match(name, sizeof(name) - 1, "Think XX01-100401?"));
    assert(!trainer_name_match(name, sizeof(name) - 1, "KICKR*"));
    assert(!trainer_name_match(name, sizeof(name) - 1, "Think XX01-100401"));

    assert(validate(&p, EP_ZHIQI, req, 1) == 0);
    assert(validate(&p, EP_UNKNOWN, req, 1) == 5);
    assert(validate(&p, EP_HR, req, 1) == 5);
    assert(validate(&p, EP_FTMS, req, 1) == 0);
    assert(validate(&p, EP_FTMS, cmd, 3) == 5);
    p.granted = true;
    assert(validate(&p, EP_ZHIQI, cmd, 3) == 0);
    assert(validate(&p, EP_FTMS, cmd, 3) == 0);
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

    // Scale 120% + 10W offset + independent sim HR 145 (channel 2 enabled on EP1 only)
    cfg.sim.mode = SIM_SCALE;
    cfg.sim.power_scale_pct = 120;
    cfg.sim.power_offset_w = 10;
    cfg.sim.synth_hr_bpm = 145;
    cfg.sim.flags = 0; // keep scaled speed
    cfg.sim.scope = 0x02; // CONTROL only
    cfg.hr_out_flags = HR_OUT_FTMS_EP1;
    assert(transform_bike_data(&cfg, CONTROL, &raw, 0, &s_out, pkt) == 9);
    assert(pkt[0] == 0x44 && pkt[1] == 0x02 && pkt[8] == 145);
    assert(s_out.watts == 250 && s_out.hr_bpm == 145);
    // Out-of-scope endpoint with channel 2 off on EP0 outputs 8 bytes (hr_bpm=0)
    assert(transform_bike_data(&cfg, VIEW, &raw, 0, &s_out, pkt) == 8);
    assert(pkt[1] == 0x00 && s_out.hr_bpm == 0);
    cfg.sim.scope = 0x03;
    cfg.sys_flags |= SYS_FLAG_EXPOSE_HRS;
    assert(transform_bike_data(&cfg, CONTROL, &raw, 0, &s_out, pkt) == 9);
    assert(pkt[0] == 0x44 && pkt[1] == 0x02 && pkt[8] == 145);
    assert(s_out.watts == 250);

    // Real HR strap passthrough when channel 2 enabled on EP1 and synth_hr_bpm=0
    cfg.sim.mode = SIM_PASSTHROUGH;
    cfg.sim.synth_hr_bpm = 0;
    bike_sample_t raw_hr = { 3000, 170, 200, 136 };
    assert(transform_bike_data(&cfg, CONTROL, &raw_hr, 0, &s_out, pkt) == 9);
    assert(pkt[1] == 0x02 && pkt[8] == 136 && s_out.hr_bpm == 136);
    cfg.hr_out_flags = 0; // Channel 2 off -> drops back to 8-byte packet
    assert(transform_bike_data(&cfg, CONTROL, &raw_hr, 0, &s_out, pkt) == 8);
    assert(pkt[1] == 0x00 && s_out.hr_bpm == 0);

    // Synthetic mode with auto_speed
    cfg.sys_flags |= SYS_FLAG_EXPOSE_HRS;
    cfg.sim.mode = SIM_SYNTHETIC;
    cfg.sim.synth_power_w = 200;
    cfg.sim.synth_cadence_rpm = 90;
    cfg.sim.synth_hr_bpm = 152;
    cfg.sim.flags = SIM_FLAG_AUTO_SPEED;
    cfg.hr_out_flags = HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1;
    assert(transform_bike_data(&cfg, VIEW, NULL, 1, &s_out, pkt) == 9);
    assert(s_out.watts == 200 && s_out.rpm2 == 180 && s_out.speed100 == 3240 && s_out.hr_bpm == 152);

    // Channel 2 gating: disable EP0 HR embed -> drops back to 8-byte packet even with synth_hr_bpm set
    cfg.hr_out_flags = HR_OUT_FTMS_EP1;
    assert(transform_bike_data(&cfg, VIEW, NULL, 1, &s_out, pkt) == 8);
    assert(s_out.watts == 200 && s_out.hr_bpm == 0);
    assert(transform_bike_data(&cfg, CONTROL, NULL, 1, &s_out, pkt) == 9);
    assert(s_out.hr_bpm == 152);
    // Restore EP0+EP1 for subsequent tests
    cfg.hr_out_flags = HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1;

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

    // 6. Physical BOOT button state machine (bounce, short, double, 5s long)
    button_state_t btn = {0};
    // Bounce (< 40ms) ignored
    assert(button_step(&btn, true, 100) == BTN_NONE);
    assert(button_step(&btn, false, 120) == BTN_NONE);
    assert(button_step(&btn, false, 700) == BTN_NONE);
    // Single short press -> fires after 450ms release window
    assert(button_step(&btn, true, 1000) == BTN_NONE);
    assert(button_step(&btn, false, 1120) == BTN_NONE);
    assert(button_step(&btn, false, 1400) == BTN_NONE);
    assert(button_step(&btn, false, 1580) == BTN_SHORT);
    // Double click within 450ms -> fires immediately on 2nd release
    assert(button_step(&btn, true, 2000) == BTN_NONE);
    assert(button_step(&btn, false, 2080) == BTN_NONE);
    assert(button_step(&btn, true, 2200) == BTN_NONE);
    assert(button_step(&btn, false, 2280) == BTN_DOUBLE);
    // 5s long press -> fires at +5000ms and does not fire again on release
    assert(button_step(&btn, true, 5000) == BTN_NONE);
    assert(button_step(&btn, true, 9999) == BTN_NONE);
    assert(button_step(&btn, true, 10000) == BTN_LONG);
    assert(button_step(&btn, false, 10500) == BTN_NONE);
    assert(button_step(&btn, false, 12000) == BTN_NONE);

    // 7. BLE Cycling Power Service (0x1818 / 0x2A63) crank integration
    cps_state_t cps = {0};
    uint8_t cps_pkt[8];
    // 90 rpm (rpm2 = 180) for 2 x 1000ms -> exact 3 revs and 2048 ticks (2.000s => 90.0 rpm)
    assert(pack_cps_measurement(&cps, 225, 180, 1000, cps_pkt) == 8);
    assert((cps_pkt[0] | (cps_pkt[1] << 8)) == 0x0020);
    assert((int16_t)(cps_pkt[2] | (cps_pkt[3] << 8)) == 225);
    assert(pack_cps_measurement(&cps, 225, 180, 1000, cps_pkt) == 8);
    assert(cps.crank_revs == 3);
    assert(cps.last_event_1024 == 2048);
    // Coasting (0 rpm) leaves revs and last event time unchanged
    assert(pack_cps_measurement(&cps, 0, 0, 1000, cps_pkt) == 8);
    assert(cps.crank_revs == 3 && cps.last_event_1024 == 2048);

    // 8. ADV scanner info extraction (name + FTMS/HRS UUID16 detection)
    uint8_t adv_ftms[] = { 2, 1, 6, 3, 3, 0x26, 0x18, 11, 9, 'X', 'X', 'P', 'R', 'O', '-', 'C', 'T', 'R', 'L' };
    char scanned[24];
    uint8_t svc_mask = 0;
    assert(adv_extract_info(adv_ftms, sizeof(adv_ftms), scanned, sizeof(scanned), &svc_mask));
    assert((svc_mask & ADV_SVC_FTMS) && !(svc_mask & ADV_SVC_HRS) && strcmp(scanned, "XXPRO-CTRL") == 0);
    uint8_t adv_hrs[] = { 2, 1, 6, 3, 3, 0x0d, 0x18, 7, 9, 'X', '2', '-', 'P', 'R', 'O' };
    assert(adv_extract_info(adv_hrs, sizeof(adv_hrs), scanned, sizeof(scanned), &svc_mask));
    assert(!(svc_mask & ADV_SVC_FTMS) && (svc_mask & ADV_SVC_HRS) && strcmp(scanned, "X2-PRO") == 0);
    uint8_t adv_other[] = { 2, 1, 6, 6, 9, 'F', 'R', '2', '5', '5' };
    assert(adv_extract_info(adv_other, sizeof(adv_other), scanned, sizeof(scanned), &svc_mask));
    assert(svc_mask == 0 && strcmp(scanned, "FR255") == 0);

    // 8b. BLE Heart Rate Measurement (0x2A37) parser (8-bit & 16-bit)
    uint8_t hrm8[] = { 0x06, 142 };
    uint8_t hrm16[] = { 0x01, 210, 0x00 };
    uint8_t hrm_hi[] = { 0x01, 0x2C, 0x01 }; // 300 -> clamped to 250
    uint8_t hrm_bad[] = { 0x01, 120 };
    assert(parse_hrs_measurement(hrm8, sizeof(hrm8)) == 142);
    assert(parse_hrs_measurement(hrm16, sizeof(hrm16)) == 210);
    assert(parse_hrs_measurement(hrm_hi, sizeof(hrm_hi)) == 250);
    assert(parse_hrs_measurement(hrm_bad, sizeof(hrm_bad)) == 0);

    // 9. Power smoothing window (4 Hz moving average + window shrink reset)
    power_smoother_t sm = {0};
    assert(power_smooth_push(&sm, 180, 0) == 180);
    assert(power_smooth_push(&sm, 100, 1) == 100);
    assert(power_smooth_push(&sm, 200, 1) == 150);
    assert(power_smooth_push(&sm, 100, 1) == 133);
    assert(power_smooth_push(&sm, 200, 1) == 150);
    // 5th sample evicts 100 -> window [200,100,200,300] avg = 200
    assert(power_smooth_push(&sm, 300, 1) == 200);
    // Config encode/decode preserves power_smooth_s and clamps > 10
    cfg.sim.power_smooth_s = 15;
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.sim.power_smooth_s == 10);

    // 10. General FTMS 0x2AD2 Indoor Bike Data parser (8B XX-Pro, 9B HR, full multi-field, truncated)
    bike_sample_t parsed = {0};
    // XX-Pro standard 8B: flags=0x0044 (speed + cadence + power)
    uint8_t xxpro8[] = { 0x44, 0x00, 0x88, 0x13, 0xB4, 0x00, 0xC8, 0x00 }; // 50.00 km/h, 90.0 rpm, 200 W
    assert(parse_ftms_bike_data(xxpro8, sizeof(xxpro8), &parsed));
    assert(parsed.speed100 == 5000 && parsed.rpm2 == 180 && parsed.watts == 200 && parsed.hr_bpm == 0);
    // 9B with HR: flags=0x0244
    uint8_t hr9[] = { 0x44, 0x02, 0xB8, 0x0B, 0xA0, 0x00, 0x96, 0x00, 148 };
    assert(parse_ftms_bike_data(hr9, sizeof(hr9), &parsed));
    assert(parsed.speed100 == 3000 && parsed.rpm2 == 160 && parsed.watts == 150 && parsed.hr_bpm == 148);
    // Multi-field third-party FTMS: flags=0x0B76 (speed + avg_spd + cad + dist3 + res + power + energy5 + hr + elapsed = 25B)
    uint8_t full25[] = {
        0x76, 0x0B,
        0x60, 0x09, // speed = 24.00 km/h
        0x00, 0x00, // avg speed
        0xAA, 0x00, // cad = 85.0 rpm (170)
        0x10, 0x20, 0x00, // distance 3B
        0x0A, 0x00, // resistance level
        0xFA, 0x00, // watts = 250
        1, 0, 2, 0, 3, // energy 5B
        162, // HR = 162 bpm
        0x3C, 0x00 // elapsed = 60s
    };
    assert(parse_ftms_bike_data(full25, sizeof(full25), &parsed));
    assert(parsed.speed100 == 2400 && parsed.rpm2 == 170 && parsed.watts == 250 && parsed.hr_bpm == 162);
    // Truncated packet must fail
    assert(!parse_ftms_bike_data(full25, sizeof(full25) - 1, &parsed));
    assert(!parse_ftms_bike_data(xxpro8, 1, &parsed));

    // 11. Priority-based control arbitration (EP1 Zhiqi / EP2 FTMS / EP3 Tacx) & legacy migration
    config_defaults(&cfg);
    policy_t ap = { 0x200c, 0, 500, 1, true, OWNER_NONE };
    assert(cfg.ctrl_mode == CTRL_MODE_PRIO);
    assert(cfg.ctrl_prio[0] == EP_FTMS && cfg.ctrl_prio[1] == EP_TACX && cfg.ctrl_prio[2] == EP_ZHIQI);
    assert(endpoint_can_control(&cfg, EP_ZHIQI));
    assert(endpoint_can_control(&cfg, EP_FTMS));
    assert(endpoint_can_control(&cfg, EP_TACX));
    assert(!endpoint_can_control(&cfg, EP_ADMIN));
    assert(!endpoint_can_control(&cfg, EP_HR));

    // resolve_ctrl_ep: top-to-bottom first enabled+connected wins
    uint8_t all_conn = (1u << EP_ZHIQI) | (1u << EP_FTMS) | (1u << EP_TACX);
    assert(resolve_ctrl_ep(&cfg, all_conn, true) == EP_FTMS);
    assert(resolve_ctrl_ep(&cfg, (1u << EP_ZHIQI) | (1u << EP_TACX), true) == EP_TACX);
    assert(resolve_ctrl_ep(&cfg, (1u << EP_ZHIQI), true) == EP_ZHIQI);
    assert(resolve_ctrl_ep(&cfg, 0, true) == EP_UNKNOWN);

    // Pure synthetic mode with real trainer live -> console takes over
    cfg.sim.mode = SIM_SYNTHETIC;
    assert(resolve_ctrl_ep(&cfg, all_conn, true) == EP_ADMIN);
    // Offline synthetic (no real trainer) -> highest-priority App can still test locally
    assert(resolve_ctrl_ep(&cfg, all_conn, false) == EP_FTMS);
    cfg.sim.mode = SIM_PASSTHROUGH;

    // Locked mode -> nobody controls
    cfg.ctrl_mode = CTRL_MODE_LOCKED;
    assert(resolve_ctrl_ep(&cfg, all_conn, true) == EP_UNKNOWN);
    cfg.ctrl_mode = CTRL_MODE_PRIO;

    // Once EP1 owns control, EP2 is blocked with 0x05
    ap.owner = OWNER_EP1;
    assert(process_control_cmd(&ap, &cfg, EP_ZHIQI, erg200, 3, out, &clamped) == 0);
    assert(process_control_cmd(&ap, &cfg, EP_FTMS, erg200, 3, out, &clamped) == 5);
    ap.owner = OWNER_EP2;
    assert(process_control_cmd(&ap, &cfg, EP_FTMS, erg200, 3, out, &clamped) == 0);
    assert(process_control_cmd(&ap, &cfg, EP_TACX, erg200, 3, out, &clamped) == 5);

    // 12. BLE Cycling Speed & Cadence Service (0x1816 / 0x2A5B) wheel + crank integration
    csc_state_t csc = {0};
    uint8_t csc_pkt[11];
    // 36.00 km/h (10.0 m/s -> ~4.75 rev/s on 2.105m wheel) & 90 rpm (1.5 rev/s) over 2 x 1000ms
    assert(pack_csc_measurement(&csc, 3600, 180, 1000, csc_pkt) == 11);
    assert(csc_pkt[0] == 0x03);
    assert(pack_csc_measurement(&csc, 3600, 180, 1000, csc_pkt) == 11);
    assert(csc.wheel_revs == 9);
    assert(csc.crank_revs == 3 && csc.last_crank_1024 == 2048);
    uint32_t wr_wire = (uint32_t)csc_pkt[1] | ((uint32_t)csc_pkt[2] << 8) |
                       ((uint32_t)csc_pkt[3] << 16) | ((uint32_t)csc_pkt[4] << 24);
    assert(wr_wire == 9);
    // Coasting (0 speed, 0 rpm) keeps wheel & crank counters unchanged
    assert(pack_csc_measurement(&csc, 0, 0, 1000, csc_pkt) == 11);
    assert(csc.wheel_revs == 9 && csc.crank_revs == 3);

    // 13. v3.8.2 sys_flags, hr_name round-trip, 50-220 sim HR clamping & mutual exclusion
    config_defaults(&cfg);
    assert((cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) == 0);
    assert((cfg.sys_flags & SYS_FLAG_EP0_DISABLE) == 0);
    assert((cfg.sys_flags & SYS_FLAG_EP1_DISABLE) == 0);
    cfg.sys_flags = 0xFF;
    cfg.sim.synth_hr_bpm = 30; // clamps to 50 and clears SYS_FLAG_EXPOSE_HRS (0x08)
    memcpy(cfg.hr_name, "XOSS-X2PRO", 11);
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.sys_flags == 0x77);
    assert(dec.sim.synth_hr_bpm == 50);
    assert(strcmp(dec.hr_name, "XOSS-X2PRO") == 0);
    cfg.sys_flags = 0xFF;
    cfg.sim.synth_hr_bpm = 240; // clamps to 220 and clears SYS_FLAG_EXPOSE_HRS
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.sys_flags == 0x77);
    assert(dec.sim.synth_hr_bpm == 220);
    cfg.sys_flags = 0xFF;
    cfg.sim.synth_hr_bpm = 0; // simulation off preserves SYS_FLAG_EXPOSE_HRS
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.sys_flags == 0x7F);
    assert(dec.sim.synth_hr_bpm == 0);

    // 14. v3.8.3 EP0 custom broadcast name (default empty = follow upstream)
    config_defaults(&cfg);
    assert(cfg.ep0_name[0] == '\0');
    memcpy(cfg.ep0_name, "XXPRO-GARMIN", 13);
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(strcmp(dec.ep0_name, "XXPRO-GARMIN") == 0);

    // 15. v3.9.0 HR Relay dual-channel flags & standalone EP3 broadcast name
    config_defaults(&cfg);
    assert(cfg.hr_out_flags == HR_OUT_PAUSE_WHEN_ZERO);
    assert(strcmp(cfg.hr_adv_name, "XXPRO-HR") == 0);
    // When both upstream HR and simulated HR are off, channel 1/2 and Tacx embed HR bits are forced off (keep PAUSE_WHEN_ZERO)
    cfg.hr_out_flags = 0xFF;
    cfg.tacx_flags = TACX_FLAG_ENABLE | TACX_FLAG_EMBED_HR;
    memcpy(cfg.hr_adv_name, "MY-HR-BELT", 11);
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.hr_out_flags == HR_OUT_PAUSE_WHEN_ZERO);
    assert(dec.tacx_flags == TACX_FLAG_ENABLE);
    assert(strcmp(dec.hr_adv_name, "MY-HR-BELT") == 0);
    // With an HR source enabled, channel 1/2 and Tacx embed HR flags are preserved (masked to 0x0F)
    cfg.sys_flags |= SYS_FLAG_EXPOSE_HRS;
    cfg.hr_out_flags = 0xFF;
    cfg.tacx_flags = TACX_FLAG_ENABLE | TACX_FLAG_EMBED_HR;
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.hr_out_flags == 0x0F);
    assert(dec.tacx_flags == (TACX_FLAG_ENABLE | TACX_FLAG_EMBED_HR));
    assert(strcmp(dec.hr_adv_name, "MY-HR-BELT") == 0);
    // Zero bpm always falls back to 8-byte packet even when channel 2 enabled
    bike_sample_t zero_hr = { 3000, 170, 180, 0 };
    assert(transform_bike_data(&dec, VIEW, &zero_hr, 1, &s_out, pkt) == 8);
    assert(s_out.hr_bpm == 0 && pkt[1] == 0x00);
    // Non-zero real HR embedded only on enabled endpoints
    bike_sample_t real_hr = { 3000, 170, 180, 149 };
    dec.hr_out_flags = HR_OUT_FTMS_EP0;
    assert(transform_bike_data(&dec, VIEW, &real_hr, 1, &s_out, pkt) == 9);
    assert(s_out.hr_bpm == 149 && pkt[1] == 0x02 && pkt[8] == 149);
    assert(transform_bike_data(&dec, CONTROL, &real_hr, 1, &s_out, pkt) == 8);
    assert(s_out.hr_bpm == 0 && pkt[1] == 0x00);

    // 16. v3.9.3 MRU HR history (dedup, max 3, wildcard ignored, priority rank)
    hr_history_t hh = {0};
    hr_hist_record(&hh, "Forerunner");
    hr_hist_record(&hh, "XOSS*"); // wildcard ignored
    hr_hist_record(&hh, "Polar-H10");
    hr_hist_record(&hh, "Magene-H64");
    assert(strcmp(hh.names[0], "Magene-H64") == 0);
    assert(strcmp(hh.names[1], "Polar-H10") == 0);
    assert(strcmp(hh.names[2], "Forerunner") == 0);
    // Recording 4th evicts oldest ("Forerunner")
    hr_hist_record(&hh, "Coospo-HW9");
    assert(strcmp(hh.names[0], "Coospo-HW9") == 0);
    assert(strcmp(hh.names[1], "Magene-H64") == 0);
    assert(strcmp(hh.names[2], "Polar-H10") == 0);
    // Case-insensitive dedup moves existing item to top
    hr_hist_record(&hh, "polar-h10");
    assert(strcmp(hh.names[0], "polar-h10") == 0);
    assert(strcmp(hh.names[1], "Coospo-HW9") == 0);
    assert(strcmp(hh.names[2], "Magene-H64") == 0);
    uint8_t adv_p[] = { 2, 1, 6, 10, 9, 'P', 'o', 'l', 'a', 'r', '-', 'H', '1', '0' };
    uint8_t adv_m[] = { 2, 1, 6, 11, 9, 'M', 'a', 'g', 'e', 'n', 'e', '-', 'H', '6', '4' };
    assert(hr_hist_match_rank(&hh, "", adv_p, sizeof(adv_p)) == 0);
    assert(hr_hist_match_rank(&hh, "", adv_m, sizeof(adv_m)) == 2);
    assert(hr_hist_match_rank(&hh, "Magene-H64", adv_m, sizeof(adv_m)) == 0);
    assert(hr_hist_match_rank(&hh, "Magene-H64", adv_p, sizeof(adv_p)) == 1);

    // 17. v3.10.1 EP3 Tacx config, priority list round-trip, invalid sanitize & HR embed isolation
    config_defaults(&cfg);
    assert(cfg.sim.scope == 0x07);
    assert(cfg.tacx_flags == 0 && cfg.tacx_model == TACX_MODEL_NEO_2T);
    assert(strcmp(cfg.tacx_name, "Tacx Neo 2T 04014") == 0);
    cfg.tacx_flags = 0xFF;
    cfg.tacx_model = 99;
    memcpy(cfg.tacx_name, "Tacx Flux 2 Test", 17);
    cfg.ctrl_prio[0] = EP_TACX;
    cfg.ctrl_prio[1] = EP_ZHIQI;
    cfg.ctrl_prio[2] = EP_FTMS;
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.tacx_flags == TACX_FLAG_ENABLE); // EMBED_HR cleared when both HR sources off
    cfg.sys_flags |= SYS_FLAG_EXPOSE_HRS;
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert(dec.tacx_flags == 0x03);
    assert(dec.tacx_model == TACX_MODEL_NEO_2T);
    assert(strcmp(dec.tacx_name, "Tacx Flux 2 Test") == 0);
    assert(dec.ctrl_prio[0] == EP_TACX && dec.ctrl_prio[1] == EP_ZHIQI && dec.ctrl_prio[2] == EP_FTMS);
    // Duplicate / invalid priority resets safely to default { EP_FTMS, EP_TACX, EP_ZHIQI }
    blob[166] = EP_FTMS; blob[167] = EP_FTMS; blob[168] = EP_ZHIQI;
    assert(config_decode(blob, &dec));
    assert(dec.ctrl_prio[0] == EP_FTMS && dec.ctrl_prio[1] == EP_TACX && dec.ctrl_prio[2] == EP_ZHIQI);
    // Legacy CTRL_MODE_EP4 migrates to CTRL_MODE_PRIO with EP_TACX first
    blob[1] = CTRL_MODE_EP4;
    assert(config_decode(blob, &dec));
    assert(dec.ctrl_mode == CTRL_MODE_PRIO && dec.ctrl_prio[0] == EP_TACX);
    // Priority arbitration with OWNER_EP3 (Tacx)
    assert(endpoint_to_owner(EP_TACX) == OWNER_EP3);
    ap.owner = OWNER_EP3;
    assert(process_control_cmd(&ap, &dec, EP_TACX, erg200, 3, out, &clamped) == 0);
    assert(process_control_cmd(&ap, &dec, EP_FTMS, erg200, 3, out, &clamped) == 5);
    // EP3 Tacx HR embed controlled solely by TACX_FLAG_EMBED_HR
    dec.tacx_flags = TACX_FLAG_ENABLE;
    dec.sim.mode = SIM_PASSTHROUGH;
    dec.sim.synth_hr_bpm = 0;
    assert(transform_bike_data(&dec, EP_TACX, &real_hr, 1, &s_out, pkt) == 8);
    dec.tacx_flags = TACX_FLAG_ENABLE | TACX_FLAG_EMBED_HR;
    assert(transform_bike_data(&dec, EP_TACX, &real_hr, 1, &s_out, pkt) == 9);
    assert(s_out.hr_bpm == 149);

    // 18. v3.10.3 Debug log mode filtering (active controller only vs all endpoints)
    config_defaults(&cfg);
    assert((cfg.sys_flags & SYS_FLAG_DEBUG_LOG) == 0);
    assert(ctrl_log_enabled(&cfg, EP_FTMS, EP_FTMS) == true);
    assert(ctrl_log_enabled(&cfg, EP_ZHIQI, EP_FTMS) == false);
    assert(ctrl_log_enabled(&cfg, EP_ZHIQI, EP_UNKNOWN) == false);
    cfg.sys_flags |= SYS_FLAG_DEBUG_LOG;
    config_encode(&cfg, blob);
    assert(config_decode(blob, &dec));
    assert((dec.sys_flags & SYS_FLAG_DEBUG_LOG) != 0);
    assert(ctrl_log_enabled(&dec, EP_ZHIQI, EP_FTMS) == true);
    assert(ctrl_log_enabled(&dec, EP_TACX, EP_UNKNOWN) == true);

    // 19. v3.10.4 rej_log_allow 3s rate-limiting & reset semantics
    rej_log_state_t rs = {0};
    uint16_t sup = 99;
    assert(rej_log_allow(&rs, EP_ZHIQI, 1000, &sup) == true && sup == 0);
    assert(rej_log_allow(&rs, EP_ZHIQI, 1200, &sup) == false);
    assert(rej_log_allow(&rs, EP_ZHIQI, 3999, &sup) == false);
    assert(rej_log_allow(&rs, EP_FTMS, 1200, &sup) == true && sup == 0); // independent per endpoint
    assert(rej_log_allow(&rs, EP_ZHIQI, 4000, &sup) == true && sup == 2);
    assert(rej_log_allow(&rs, EP_UNKNOWN, 5000, &sup) == false && sup == 0); // out-of-bounds rejected
    assert(rej_log_allow(&rs, EP_ZHIQI, 4100, &sup) == false);
    rej_log_reset(&rs, EP_ZHIQI);
    assert(rej_log_allow(&rs, EP_ZHIQI, 4200, &sup) == true && sup == 0); // reset clears last_ms & sup_cnt
    assert(rej_log_allow(&rs, EP_ZHIQI, 4300, &sup) == false);
    rej_log_reset_all(&rs);
    assert(rej_log_allow(&rs, EP_ZHIQI, 4350, &sup) == true && sup == 0);

    p.capabilities = 0;
    assert(validate(&p, CONTROL, cmd, 3) == 2);
    puts("PASS: policy, clamp, modes, EP0/AUTO, reverse-ERG, FTMS-2AD2, sim/scale, HR, NVS, button, CPS, CSC, scan, smooth");
    return 0;
}
