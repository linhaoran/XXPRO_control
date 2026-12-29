#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define LOG_SECTOR_SIZE     4096u
#define LOG_SECTOR_MAGIC    0x474F4C58u  /* "XLOG" LE */
#define LOG_FORMAT_VER      1u
#define LOG_PARTITION_TYPE  0x01u  /* ESP_PARTITION_TYPE_DATA */
#define LOG_PARTITION_SUB   0x82u
#define LOG_PARTITION_LABEL "logbuf"

#define LOG_REC_SAMPLE      0x01u
#define LOG_REC_EVENT       0x02u
#define LOG_REC_TIME_SYNC   0x03u
#define LOG_REC_BOOT        0x04u

#define LOG_SCOPE_LAST      0u
#define LOG_SCOPE_ALL       1u
#define LOG_SCOPE_MINUTES   2u

#define LOG_EVENT_TEXT_MAX  96u

/* log_sample_t flags */
#define LOG_SF_LIVE         0x01u
#define LOG_SF_EP0_SUB      0x02u
#define LOG_SF_EP1_SUB      0x04u
#define LOG_SF_MODE_SHIFT   3u
#define LOG_SF_MODE_MASK    0x38u  /* 0=none, 1=ERG, 2=SIM, 3=RES */
#define LOG_SF_STALE        0x40u
#define LOG_SF_WEB_MANUAL   0x80u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t seq;
    uint32_t boot_id;
    uint16_t used_bytes;
    uint8_t  ver;
    uint8_t  flags;
} log_sector_hdr_t;

typedef struct __attribute__((packed)) {
    uint32_t uptime_s;
    uint16_t speed100;
    uint16_t rpm2;
    int16_t  raw_watts;
    int16_t  out_watts;
    uint16_t target_w;
    int16_t  grade100;
    uint8_t  hr_bpm;
    uint8_t  flags;
} log_sample_t;

typedef struct __attribute__((packed)) {
    uint32_t uptime_s;
    uint64_t unix_ms;
} log_time_sync_t;

typedef struct __attribute__((packed)) {
    uint32_t uptime_s;
    uint8_t  reset_reason;
    uint8_t  fw_major;
    uint8_t  fw_minor;
    uint8_t  chip_id;
} log_boot_t;

typedef struct {
    bool     enabled;
    uint16_t used_sectors;
    uint16_t total_sectors;
    uint32_t used_bytes;
    uint32_t boot_id;
    uint32_t min_seq;
    uint32_t max_seq;
    uint32_t stage_bytes;
} log_store_info_t;

#define LOG_MAX_SECTORS 512u

typedef struct {
    bool     active;
    uint16_t count;          /* number of matching flash sectors */
    uint16_t idx;            /* current index into sectors[] */
    uint16_t sectors[LOG_MAX_SECTORS];
    uint16_t sector_used[LOG_MAX_SECTORS];
    uint32_t sector_off;     /* current offset within sector payload (0..sector_used[idx]) */
    bool     in_stage;       /* reading trailing unflushed stage snapshot */
    uint8_t *stage_snap;     /* optional heap snapshot of unflushed stage bytes (payload only) */
    uint32_t stage_len;
    uint32_t stage_off;
    uint32_t total_bytes;
    uint32_t read_bytes;
    uint32_t boot_id;
    uint32_t filter_min_uptime_s; /* 0 = no filter */
    bool     filter_by_boot;
    uint32_t target_boot_id;
} log_store_iter_t;

bool log_store_init(uint8_t reset_reason, uint8_t fw_major, uint8_t fw_minor, uint8_t chip_id);
bool log_store_is_enabled(void);
void log_store_append_sample(const log_sample_t *s);
void log_store_append_event(uint32_t uptime_s, const char *text);
void log_store_append_time_sync(uint32_t uptime_s, uint64_t unix_ms);
void log_store_request_flush(void);
bool log_store_flush_sync(uint32_t timeout_ms);
void log_store_clear_async(void);
bool log_store_clear_sync(void);
void log_store_get_info(log_store_info_t *out);

bool log_store_iter_open(log_store_iter_t *it, uint8_t scope, uint16_t minutes);
size_t log_store_iter_read(log_store_iter_t *it, uint8_t *buf, size_t cap);
void log_store_iter_close(log_store_iter_t *it);
uint32_t log_store_iter_total_bytes(const log_store_iter_t *it);

uint32_t log_store_crc32_update(uint32_t crc, const uint8_t *data, size_t len);
size_t log_store_format_record(uint8_t type, const uint8_t *payload, uint8_t plen, char *out, size_t cap);
