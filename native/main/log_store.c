#include "log_store.h"
#include "esp_partition.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "LOGSTORE"
#define LOG_PAYLOAD_CAP (LOG_SECTOR_SIZE - sizeof(log_sector_hdr_t))
#define LOG_AUTO_FLUSH_MS (120u * 1000u)

typedef struct {
    uint32_t seq;
    uint32_t boot_id;
    uint16_t used_bytes;
    uint16_t sector_idx;
} sector_meta_t;

static const esp_partition_t *s_part;
static bool s_enabled;
static uint16_t s_total_sectors;
static uint16_t s_next_sector;
static uint32_t s_next_seq = 1;
static uint32_t s_cur_boot_id = 1;
static uint16_t s_valid_sectors;
static uint32_t s_valid_bytes;
static uint32_t s_min_seq;
static uint32_t s_max_seq;
static uint32_t s_last_uptime_s;

static uint8_t s_stage_buf[LOG_SECTOR_SIZE];
static uint32_t s_stage_pos = sizeof(log_sector_hdr_t);
static uint8_t s_flush_buf[LOG_SECTOR_SIZE];
static uint32_t s_flush_len;
static uint16_t s_flush_sector;
static uint32_t s_flush_seq;
static uint32_t s_flush_boot_id;
static bool s_flush_pending;
static bool s_clear_pending;
static int64_t s_last_flush_ms;
static uint32_t s_dropped_recs;

/* Cached per-sector metadata so iter_open doesn't re-scan 512 Flash headers */
static sector_meta_t s_meta[LOG_MAX_SECTORS];
static bool s_meta_valid[LOG_MAX_SECTORS];

static SemaphoreHandle_t s_mtx;
static SemaphoreHandle_t s_wake_sem;
static SemaphoreHandle_t s_done_sem;
static TaskHandle_t s_task;

static inline int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void finalize_stage_to_flush_locked(void) {
    if (s_stage_pos <= sizeof(log_sector_hdr_t) || s_flush_pending) return;

    uint16_t payload_bytes = (uint16_t)(s_stage_pos - sizeof(log_sector_hdr_t));
    log_sector_hdr_t hdr = {
        .magic = LOG_SECTOR_MAGIC,
        .seq = s_next_seq,
        .boot_id = s_cur_boot_id,
        .used_bytes = payload_bytes,
        .ver = LOG_FORMAT_VER,
        .flags = 0,
    };
    memcpy(s_stage_buf, &hdr, sizeof(hdr));
    if (s_stage_pos < LOG_SECTOR_SIZE) {
        memset(s_stage_buf + s_stage_pos, 0xFF, LOG_SECTOR_SIZE - s_stage_pos);
    }

    memcpy(s_flush_buf, s_stage_buf, LOG_SECTOR_SIZE);
    s_flush_len = payload_bytes;
    s_flush_sector = s_next_sector;
    s_flush_seq = s_next_seq;
    s_flush_boot_id = s_cur_boot_id;
    s_flush_pending = true;

    s_next_seq++;
    s_next_sector = (uint16_t)((s_next_sector + 1u) % s_total_sectors);
    s_stage_pos = sizeof(log_sector_hdr_t);

    if (s_wake_sem) xSemaphoreGive(s_wake_sem);
}

static void recompute_stats_locked(void) {
    uint16_t cnt = 0;
    uint32_t bytes = 0;
    uint32_t min_s = UINT32_MAX;
    uint32_t max_s = 0;
    for (uint16_t i = 0; i < s_total_sectors; i++) {
        if (!s_meta_valid[i]) continue;
        cnt++;
        bytes += s_meta[i].used_bytes;
        if (s_meta[i].seq < min_s) min_s = s_meta[i].seq;
        if (s_meta[i].seq > max_s) max_s = s_meta[i].seq;
    }
    s_valid_sectors = cnt;
    s_valid_bytes = bytes;
    s_min_seq = cnt ? min_s : 0;
    s_max_seq = cnt ? max_s : 0;
}

static void perform_clear(void) {
    if (!s_part) return;
    ESP_LOGI(TAG, "Clearing logbuf partition (%u sectors)...", s_total_sectors);
    for (uint16_t i = 0; i < s_total_sectors; i++) {
        esp_partition_erase_range(s_part, (size_t)i * LOG_SECTOR_SIZE, LOG_SECTOR_SIZE);
        if ((i & 0x07u) == 0x07u) vTaskDelay(pdMS_TO_TICKS(5));
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    memset(s_meta_valid, 0, sizeof(s_meta_valid));
    memset(s_meta, 0, sizeof(s_meta));
    s_next_sector = 0;
    s_next_seq = 1;
    s_valid_sectors = 0;
    s_valid_bytes = 0;
    s_min_seq = 0;
    s_max_seq = 0;
    s_stage_pos = sizeof(log_sector_hdr_t);
    s_flush_pending = false;
    s_clear_pending = false;
    s_last_flush_ms = now_ms();
    xSemaphoreGive(s_mtx);
    ESP_LOGI(TAG, "Logbuf cleared");
}

static void flush_task(void *arg) {
    (void)arg;
    while (true) {
        xSemaphoreTake(s_wake_sem, pdMS_TO_TICKS(5000));

        if (!s_enabled || !s_part) continue;

        bool do_clear = false;
        bool do_flush = false;
        uint16_t sector = 0;
        uint32_t seq = 0, boot_id = 0, plen = 0;

        xSemaphoreTake(s_mtx, portMAX_DELAY);
        if (s_clear_pending) {
            do_clear = true;
            s_flush_pending = false;
        } else {
            if (!s_flush_pending &&
                s_stage_pos > sizeof(log_sector_hdr_t) &&
                (now_ms() - s_last_flush_ms >= (int64_t)LOG_AUTO_FLUSH_MS)) {
                finalize_stage_to_flush_locked();
            }
            if (s_flush_pending) {
                do_flush = true;
                sector = s_flush_sector;
                seq = s_flush_seq;
                boot_id = s_flush_boot_id;
                plen = s_flush_len;
            }
        }
        xSemaphoreGive(s_mtx);

        if (do_clear) {
            perform_clear();
            if (s_done_sem) xSemaphoreGive(s_done_sem);
            continue;
        }

        if (do_flush) {
            size_t off = (size_t)sector * LOG_SECTOR_SIZE;
            esp_err_t rc = esp_partition_erase_range(s_part, off, LOG_SECTOR_SIZE);
            if (rc == ESP_OK) {
                rc = esp_partition_write(s_part, off, s_flush_buf, LOG_SECTOR_SIZE);
            }
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            if (rc == ESP_OK) {
                s_meta[sector].seq = seq;
                s_meta[sector].boot_id = boot_id;
                s_meta[sector].used_bytes = (uint16_t)plen;
                s_meta[sector].sector_idx = sector;
                s_meta_valid[sector] = true;
                recompute_stats_locked();
                s_last_flush_ms = now_ms();
            } else {
                ESP_LOGW(TAG, "Flush sector %u failed: %s", sector, esp_err_to_name(rc));
            }
            s_flush_pending = false;
            xSemaphoreGive(s_mtx);
            if (s_done_sem) xSemaphoreGive(s_done_sem);
        }
    }
}

static void append_record_raw(uint8_t type, const void *payload, uint8_t plen) {
    if (!s_enabled || !s_mtx) return;
    size_t rec_len = 2u + (size_t)plen;
    if (rec_len > LOG_PAYLOAD_CAP) return;

    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(10)) != pdTRUE) {
        s_dropped_recs++;
        return;
    }

    if (s_clear_pending) {
        xSemaphoreGive(s_mtx);
        return;
    }

    if (s_stage_pos + rec_len > LOG_SECTOR_SIZE) {
        finalize_stage_to_flush_locked();
        if (s_stage_pos + rec_len > LOG_SECTOR_SIZE) {
            /* Flush buffer still busy; drop record instead of stalling BLE */
            s_dropped_recs++;
            xSemaphoreGive(s_mtx);
            return;
        }
    }

    s_stage_buf[s_stage_pos++] = type;
    s_stage_buf[s_stage_pos++] = plen;
    if (plen && payload) {
        memcpy(s_stage_buf + s_stage_pos, payload, plen);
        s_stage_pos += plen;
    }

    if (plen >= 4 && payload) {
        uint32_t up = 0;
        memcpy(&up, payload, 4);
        if (up > s_last_uptime_s) s_last_uptime_s = up;
    }

    xSemaphoreGive(s_mtx);
}

bool log_store_init(uint8_t reset_reason, uint8_t fw_major, uint8_t fw_minor, uint8_t chip_id) {
    s_part = esp_partition_find_first(LOG_PARTITION_TYPE, LOG_PARTITION_SUB, LOG_PARTITION_LABEL);
    if (!s_part) {
        ESP_LOGI(TAG, "No '%s' partition found; onboard Flash logging disabled", LOG_PARTITION_LABEL);
        s_enabled = false;
        return false;
    }

    uint32_t secs = s_part->size / LOG_SECTOR_SIZE;
    if (secs == 0) {
        s_enabled = false;
        return false;
    }
    if (secs > LOG_MAX_SECTORS) secs = LOG_MAX_SECTORS;
    s_total_sectors = (uint16_t)secs;

    s_mtx = xSemaphoreCreateMutex();
    s_wake_sem = xSemaphoreCreateBinary();
    s_done_sem = xSemaphoreCreateBinary();
    if (!s_mtx || !s_wake_sem || !s_done_sem) {
        ESP_LOGE(TAG, "Failed to allocate log_store sync primitives");
        s_enabled = false;
        return false;
    }

    memset(s_meta_valid, 0, sizeof(s_meta_valid));
    memset(s_meta, 0, sizeof(s_meta));

    uint32_t max_seq = 0;
    uint32_t max_boot = 0;
    uint16_t max_seq_idx = 0;
    uint16_t valid_cnt = 0;

    for (uint16_t i = 0; i < s_total_sectors; i++) {
        log_sector_hdr_t hdr;
        if (esp_partition_read(s_part, (size_t)i * LOG_SECTOR_SIZE, &hdr, sizeof(hdr)) != ESP_OK) {
            continue;
        }
        if (hdr.magic == LOG_SECTOR_MAGIC &&
            hdr.ver == LOG_FORMAT_VER &&
            hdr.used_bytes > 0 &&
            hdr.used_bytes <= LOG_PAYLOAD_CAP) {
            s_meta[i].seq = hdr.seq;
            s_meta[i].boot_id = hdr.boot_id;
            s_meta[i].used_bytes = hdr.used_bytes;
            s_meta[i].sector_idx = i;
            s_meta_valid[i] = true;
            valid_cnt++;
            if (hdr.seq >= max_seq) {
                max_seq = hdr.seq;
                max_seq_idx = i;
            }
            if (hdr.boot_id > max_boot) {
                max_boot = hdr.boot_id;
            }
        }
    }

    s_next_seq = valid_cnt ? (max_seq + 1u) : 1u;
    s_next_sector = valid_cnt ? (uint16_t)((max_seq_idx + 1u) % s_total_sectors) : 0u;
    s_cur_boot_id = max_boot + 1u;
    s_stage_pos = sizeof(log_sector_hdr_t);
    s_last_flush_ms = now_ms();
    recompute_stats_locked();

    s_enabled = true;
    xTaskCreate(flush_task, "log_flush", 3072, NULL, 2, &s_task);

    log_boot_t boot = {
        .uptime_s = 0,
        .reset_reason = reset_reason,
        .fw_major = fw_major,
        .fw_minor = fw_minor,
        .chip_id = chip_id,
    };
    append_record_raw(LOG_REC_BOOT, &boot, sizeof(boot));

    ESP_LOGI(TAG, "Enabled: %u/%u sectors used (%lu B), next_sec=%u boot_id=%lu",
             s_valid_sectors, s_total_sectors, (unsigned long)s_valid_bytes,
             s_next_sector, (unsigned long)s_cur_boot_id);
    return true;
}

bool log_store_is_enabled(void) { return s_enabled; }

void log_store_append_sample(const log_sample_t *s) {
    if (!s) return;
    append_record_raw(LOG_REC_SAMPLE, s, sizeof(*s));
}

void log_store_append_event(uint32_t uptime_s, const char *text) {
    if (!text || !text[0]) return;
    size_t tlen = strlen(text);
    if (tlen > LOG_EVENT_TEXT_MAX) tlen = LOG_EVENT_TEXT_MAX;
    uint8_t buf[4 + LOG_EVENT_TEXT_MAX];
    memcpy(buf, &uptime_s, 4);
    memcpy(buf + 4, text, tlen);
    append_record_raw(LOG_REC_EVENT, buf, (uint8_t)(4u + tlen));
}

void log_store_append_time_sync(uint32_t uptime_s, uint64_t unix_ms) {
    log_time_sync_t ts = {
        .uptime_s = uptime_s,
        .unix_ms = unix_ms,
    };
    append_record_raw(LOG_REC_TIME_SYNC, &ts, sizeof(ts));
}

void log_store_request_flush(void) {
    if (!s_enabled || !s_mtx) return;
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(10)) == pdTRUE) {
        if (!s_flush_pending && s_stage_pos > sizeof(log_sector_hdr_t)) {
            finalize_stage_to_flush_locked();
        }
        xSemaphoreGive(s_mtx);
    }
}

bool log_store_flush_sync(uint32_t timeout_ms) {
    if (!s_enabled || !s_mtx) return false;
    int64_t deadline = now_ms() + (int64_t)timeout_ms;

    while (now_ms() < deadline) {
        bool need_wait = false;
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        if (s_flush_pending) {
            need_wait = true;
            if (s_wake_sem) xSemaphoreGive(s_wake_sem);
        } else if (s_stage_pos > sizeof(log_sector_hdr_t)) {
            finalize_stage_to_flush_locked();
            need_wait = s_flush_pending;
        }
        xSemaphoreGive(s_mtx);

        if (!need_wait) return true;
        xSemaphoreTake(s_done_sem, pdMS_TO_TICKS(50));
    }
    return false;
}

void log_store_clear_async(void) {
    if (!s_enabled || !s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_clear_pending = true;
    xSemaphoreGive(s_mtx);
    if (s_wake_sem) xSemaphoreGive(s_wake_sem);
}

bool log_store_clear_sync(void) {
    if (!s_enabled || !s_mtx) return false;
    log_store_clear_async();
    int64_t deadline = now_ms() + 20000;
    while (now_ms() < deadline) {
        bool clearing = false;
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        clearing = s_clear_pending;
        xSemaphoreGive(s_mtx);
        if (!clearing) return true;
        xSemaphoreTake(s_done_sem, pdMS_TO_TICKS(100));
    }
    return false;
}

void log_store_get_info(log_store_info_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_enabled || !s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    out->enabled = s_enabled;
    out->used_sectors = s_valid_sectors;
    out->total_sectors = s_total_sectors;
    out->stage_bytes = (s_stage_pos > sizeof(log_sector_hdr_t))
                           ? (uint32_t)(s_stage_pos - sizeof(log_sector_hdr_t))
                           : 0u;
    out->used_bytes = s_valid_bytes + out->stage_bytes;
    out->boot_id = s_cur_boot_id;
    out->min_seq = s_min_seq;
    out->max_seq = s_max_seq;
    xSemaphoreGive(s_mtx);
}

static int cmp_meta_seq(const void *a, const void *b) {
    const sector_meta_t *ma = (const sector_meta_t *)a;
    const sector_meta_t *mb = (const sector_meta_t *)b;
    if (ma->seq < mb->seq) return -1;
    if (ma->seq > mb->seq) return 1;
    return 0;
}

static bool read_sector_first_uptime(uint16_t sector_idx, uint32_t *out_up) {
    if (!s_part || !out_up) return false;
    uint8_t hdr[6];
    if (esp_partition_read(s_part, (size_t)sector_idx * LOG_SECTOR_SIZE + sizeof(log_sector_hdr_t),
                           hdr, sizeof(hdr)) != ESP_OK) {
        return false;
    }
    if (hdr[1] < 4) return false;
    memcpy(out_up, hdr + 2, 4);
    return true;
}

bool log_store_iter_open(log_store_iter_t *it, uint8_t scope, uint16_t minutes) {
    if (!it) return false;
    memset(it, 0, sizeof(*it));
    if (!s_enabled || !s_part || !s_mtx) return false;

    static sector_meta_t sorted[LOG_MAX_SECTORS];
    uint16_t n = 0;

    xSemaphoreTake(s_mtx, portMAX_DELAY);
    it->boot_id = s_cur_boot_id;
    for (uint16_t i = 0; i < s_total_sectors; i++) {
        if (s_meta_valid[i]) {
            sorted[n++] = s_meta[i];
        }
    }
    uint32_t stage_bytes = (s_stage_pos > sizeof(log_sector_hdr_t))
                               ? (uint32_t)(s_stage_pos - sizeof(log_sector_hdr_t))
                               : 0u;
    if (stage_bytes > 0) {
        it->stage_snap = (uint8_t *)malloc(stage_bytes);
        if (it->stage_snap) {
            memcpy(it->stage_snap, s_stage_buf + sizeof(log_sector_hdr_t), stage_bytes);
            it->stage_len = stage_bytes;
        }
    }
    uint32_t cur_up = s_last_uptime_s;
    xSemaphoreGive(s_mtx);

    /* Sort valid sectors chronologically by seq */
    for (uint16_t i = 1; i < n; i++) {
        sector_meta_t key = sorted[i];
        int j = (int)i - 1;
        while (j >= 0 && cmp_meta_seq(&sorted[j], &key) > 0) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }

    uint16_t start_idx = 0;
    if (scope == LOG_SCOPE_LAST) {
        start_idx = n;
        for (uint16_t i = 0; i < n; i++) {
            if (sorted[i].boot_id == it->boot_id) {
                start_idx = i;
                break;
            }
        }
    } else if (scope == LOG_SCOPE_MINUTES && minutes > 0) {
        uint32_t target_s = (uint32_t)minutes * 60u;
        uint32_t covered_s = 0;
        uint32_t cur_boot = it->boot_id;
        uint32_t boot_end_up = cur_up;
        start_idx = n;
        for (int i = (int)n - 1; i >= 0; i--) {
            uint32_t first_up = 0;
            bool ok_up = read_sector_first_uptime(sorted[i].sector_idx, &first_up);
            if (sorted[i].boot_id != cur_boot) {
                cur_boot = sorted[i].boot_id;
                boot_end_up = ok_up ? (first_up + 120u) : 120u;
            }
            start_idx = (uint16_t)i;
            uint32_t span = (ok_up && boot_end_up > first_up) ? (boot_end_up - first_up) : 120u;
            if (sorted[i].boot_id == it->boot_id) {
                covered_s = span;
            } else {
                covered_s += 120u;
            }
            if (covered_s >= target_s) break;
        }
    }

    uint32_t total = it->stage_len;
    for (uint16_t i = start_idx; i < n; i++) {
        it->sectors[it->count] = sorted[i].sector_idx;
        it->sector_used[it->count] = sorted[i].used_bytes;
        total += sorted[i].used_bytes;
        it->count++;
    }

    it->total_bytes = total;
    it->active = true;
    return true;
}

size_t log_store_iter_read(log_store_iter_t *it, uint8_t *buf, size_t cap) {
    if (!it || !it->active || !buf || cap == 0 || !s_part) return 0;
    size_t written = 0;

    while (written < cap) {
        if (!it->in_stage) {
            if (it->idx >= it->count) {
                it->in_stage = true;
                continue;
            }
            uint32_t rem = (uint32_t)it->sector_used[it->idx] - it->sector_off;
            if (rem == 0) {
                it->idx++;
                it->sector_off = 0;
                continue;
            }
            size_t take = cap - written;
            if (take > rem) take = rem;
            size_t flash_off = (size_t)it->sectors[it->idx] * LOG_SECTOR_SIZE +
                               sizeof(log_sector_hdr_t) + it->sector_off;
            if (esp_partition_read(s_part, flash_off, buf + written, take) != ESP_OK) {
                it->idx++;
                it->sector_off = 0;
                continue;
            }
            it->sector_off += (uint32_t)take;
            written += take;
            it->read_bytes += (uint32_t)take;
        } else {
            if (!it->stage_snap || it->stage_off >= it->stage_len) break;
            uint32_t rem = it->stage_len - it->stage_off;
            size_t take = cap - written;
            if (take > rem) take = rem;
            memcpy(buf + written, it->stage_snap + it->stage_off, take);
            it->stage_off += (uint32_t)take;
            written += take;
            it->read_bytes += (uint32_t)take;
        }
    }
    return written;
}

void log_store_iter_close(log_store_iter_t *it) {
    if (!it) return;
    if (it->stage_snap) {
        free(it->stage_snap);
        it->stage_snap = NULL;
    }
    it->active = false;
}

uint32_t log_store_iter_total_bytes(const log_store_iter_t *it) {
    return it ? it->total_bytes : 0u;
}

uint32_t log_store_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc;
}

size_t log_store_format_record(uint8_t type, const uint8_t *payload, uint8_t plen, char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    int n = 0;
    if (type == LOG_REC_SAMPLE && plen >= sizeof(log_sample_t)) {
        log_sample_t s;
        memcpy(&s, payload, sizeof(s));
        uint8_t mode = (uint8_t)((s.flags & LOG_SF_MODE_MASK) >> LOG_SF_MODE_SHIFT);
        const char *mstr = mode == 1 ? "ERG" : (mode == 2 ? "SIM" : (mode == 3 ? "RES" : "-"));
        n = snprintf(out, cap,
                     "SMP up=%lus rawW=%d outW=%d rpm=%.1f spd=%.2f hr=%u mode=%s tgt=%u gr=%.2f fl=%02x",
                     (unsigned long)s.uptime_s, (int)s.raw_watts, (int)s.out_watts,
                     s.rpm2 * 0.5f, s.speed100 * 0.01f, (unsigned)s.hr_bpm,
                     mstr, (unsigned)s.target_w, s.grade100 * 0.01f, (unsigned)s.flags);
    } else if (type == LOG_REC_EVENT && plen > 4) {
        uint32_t up = 0;
        memcpy(&up, payload, 4);
        size_t tlen = plen - 4;
        char txt[LOG_EVENT_TEXT_MAX + 1];
        if (tlen > LOG_EVENT_TEXT_MAX) tlen = LOG_EVENT_TEXT_MAX;
        memcpy(txt, payload + 4, tlen);
        txt[tlen] = '\0';
        n = snprintf(out, cap, "EV up=%lus %s", (unsigned long)up, txt);
    } else if (type == LOG_REC_TIME_SYNC && plen >= sizeof(log_time_sync_t)) {
        log_time_sync_t ts;
        memcpy(&ts, payload, sizeof(ts));
        n = snprintf(out, cap, "TIME up=%lus unix_ms=%llu",
                     (unsigned long)ts.uptime_s, (unsigned long long)ts.unix_ms);
    } else if (type == LOG_REC_BOOT && plen >= sizeof(log_boot_t)) {
        log_boot_t b;
        memcpy(&b, payload, sizeof(b));
        n = snprintf(out, cap, "BOOT up=%lus rst=%u fw=v%u.%u chip=%u",
                     (unsigned long)b.uptime_s, (unsigned)b.reset_reason,
                     (unsigned)b.fw_major, (unsigned)b.fw_minor, (unsigned)b.chip_id);
    } else {
        n = snprintf(out, cap, "UNK type=%u len=%u", (unsigned)type, (unsigned)plen);
    }
    if (n < 0) return 0;
    return (size_t)n >= cap ? (cap - 1) : (size_t)n;
}
