#pragma once
#include "control.h"
#include "host/ble_hs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static inline int64_t millis(void) { return esp_timer_get_time() / 1000; }

extern policy_t policy;
extern xxpro_config_t cfg;
extern hr_history_t hr_hist;

void trainer_scan(void);
void trainer_discovery_start(void);
void trainer_tick(void);
void trainer_reset(void);
void trainer_close(void);
int trainer_write(const uint8_t *data, size_t len);
bool trainer_joining(void);
bool trainer_is_live(void);
const char *trainer_live_name(void);
int8_t trainer_rssi(void);

void hr_client_reset(void);
void hr_client_close(void);
int hr_client_connect(const ble_addr_t *addr, const char *name);
void hr_client_tick(void);
bool hr_client_connecting(void);
bool hr_client_joining(void);
bool hr_client_is_live(void);
bool hr_client_is_stale(void);
uint8_t hr_client_bpm(void);
int8_t hr_client_rssi(void);

void bridge_online(void);
void bridge_offline(void);
void bridge_hr_live(const char *name);
bool hr_has_target(void);
void bridge_bike_data(const bike_sample_t *sample);
void bridge_notify(bool status, const uint8_t *data, size_t len);
void bridge_reply(const uint8_t *data, size_t len);
void bridge_log(const char *fmt, ...);
