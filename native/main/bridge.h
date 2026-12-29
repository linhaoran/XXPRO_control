#pragma once
#include "control.h"
#include "host/ble_hs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static inline int64_t millis(void) { return esp_timer_get_time() / 1000; }

extern policy_t policy;
extern xxpro_config_t cfg;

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

void bridge_online(void);
void bridge_offline(void);
void bridge_bike_data(const bike_sample_t *sample);
void bridge_notify(bool status, const uint8_t *data, size_t len);
void bridge_reply(const uint8_t *data, size_t len);
void bridge_log(const char *fmt, ...);
