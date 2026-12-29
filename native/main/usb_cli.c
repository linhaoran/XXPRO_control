#include "usb_cli.h"
#include "log_store.h"
#include "sdkconfig.h"

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "USBCLI"

static log_store_iter_t s_cli_iter;

static inline uint32_t cli_uptime_s(void) {
    return (uint32_t)(esp_timer_get_time() / 1000000ULL);
}

static void cli_write(const char *s, size_t len) {
    if (!s || !len) return;
    size_t off = 0;
    while (off < len) {
        int n = usb_serial_jtag_write_bytes(s + off, len - off, pdMS_TO_TICKS(100));
        if (n <= 0) break;
        off += (size_t)n;
    }
}

static void cli_puts(const char *s) {
    cli_write(s, strlen(s));
}

static bool parse_scope(const char *arg, uint8_t *scope, uint16_t *minutes) {
    *scope = LOG_SCOPE_LAST;
    *minutes = 60;
    if (!arg || !arg[0] || strcmp(arg, "last") == 0) {
        *scope = LOG_SCOPE_LAST;
        return true;
    }
    if (strcmp(arg, "all") == 0) {
        *scope = LOG_SCOPE_ALL;
        return true;
    }
    char *end = NULL;
    long m = strtol(arg, &end, 10);
    if (end && *end == '\0' && m > 0 && m <= 10080) {
        *scope = LOG_SCOPE_MINUTES;
        *minutes = (uint16_t)m;
        return true;
    }
    return false;
}

static void cmd_log_dump_text(uint8_t scope, uint16_t minutes) {
    log_store_flush_sync(400);
    if (!log_store_iter_open(&s_cli_iter, scope, minutes)) {
        cli_puts("LOGDUMP ERR disabled\n");
        return;
    }
    char line[200];
    int hn = snprintf(line, sizeof(line), "LOGDUMP BEGIN bytes=%lu boot=%lu\n",
                      (unsigned long)log_store_iter_total_bytes(&s_cli_iter),
                      (unsigned long)s_cli_iter.boot_id);
    if (hn > 0) cli_write(line, (size_t)hn);

    uint8_t raw[256];
    size_t fill = 0;
    uint32_t lines = 0;
    while (true) {
        size_t got = log_store_iter_read(&s_cli_iter, raw + fill, sizeof(raw) - fill);
        if (got == 0 && fill == 0) break;
        fill += got;

        size_t pos = 0;
        while (pos + 2 <= fill) {
            uint8_t type = raw[pos];
            uint8_t plen = raw[pos + 1];
            if (pos + 2 + plen > fill) break;
            size_t fn = log_store_format_record(type, raw + pos + 2, plen, line, sizeof(line) - 2);
            line[fn++] = '\n';
            cli_write(line, fn);
            pos += 2 + plen;
            if ((++lines & 0x0Fu) == 0) vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (pos > 0) {
            memmove(raw, raw + pos, fill - pos);
            fill -= pos;
        }
        if (got == 0) break;
    }
    log_store_iter_close(&s_cli_iter);
    cli_puts("LOGDUMP END\n");
}

static void cmd_log_dump_bin(uint8_t scope, uint16_t minutes) {
    log_store_flush_sync(400);
    if (!log_store_iter_open(&s_cli_iter, scope, minutes)) {
        cli_puts("LOGBIN ERR disabled\n");
        return;
    }
    char line[320];
    int hn = snprintf(line, sizeof(line), "LOGBIN BEGIN bytes=%lu boot=%lu\n",
                      (unsigned long)log_store_iter_total_bytes(&s_cli_iter),
                      (unsigned long)s_cli_iter.boot_id);
    if (hn > 0) cli_write(line, (size_t)hn);

    static const char hex_tbl[] = "0123456789abcdef";
    uint8_t chunk[128];
    uint32_t seq = 0;
    uint32_t sent = 0;
    uint32_t crc = 0xFFFFFFFFu;
    while (true) {
        size_t n = log_store_iter_read(&s_cli_iter, chunk, sizeof(chunk));
        if (n == 0) break;
        crc = log_store_crc32_update(crc, chunk, n);
        sent += (uint32_t)n;

        int off = snprintf(line, sizeof(line), "LOGBIN DATA %lu ", (unsigned long)seq++);
        if (off < 0) off = 0;
        for (size_t i = 0; i < n && (size_t)off + 3 < sizeof(line); i++) {
            line[off++] = hex_tbl[chunk[i] >> 4];
            line[off++] = hex_tbl[chunk[i] & 0x0Fu];
        }
        line[off++] = '\n';
        cli_write(line, (size_t)off);
        if ((seq & 0x07u) == 0) vTaskDelay(pdMS_TO_TICKS(2));
    }
    crc ^= 0xFFFFFFFFu;
    log_store_iter_close(&s_cli_iter);
    int en = snprintf(line, sizeof(line), "LOGBIN END bytes=%lu crc32=%08lx\n",
                      (unsigned long)sent, (unsigned long)crc);
    if (en > 0) cli_write(line, (size_t)en);
}

static void handle_line(char *line) {
    while (*line == ' ' || *line == '\t' || *line == '\r') line++;
    size_t len = strlen(line);
    while (len && (line[len - 1] == ' ' || line[len - 1] == '\t' || line[len - 1] == '\r' || line[len - 1] == '\n')) {
        line[--len] = '\0';
    }
    if (!len) return;

    char *tok = strtok(line, " \t");
    if (!tok || strcmp(tok, "log") != 0) return;
    char *sub = strtok(NULL, " \t");
    if (!sub || strcmp(sub, "help") == 0) {
        cli_puts("LOGHELP commands: log info | log time <unix_sec> | log dump [last|all|<min>] | log dumpbin [last|all|<min>] | log clear\n");
        return;
    }

    if (strcmp(sub, "info") == 0) {
        log_store_info_t info;
        log_store_get_info(&info);
        char out[160];
        int n = snprintf(out, sizeof(out),
                         "LOGINFO enabled=%d sectors=%u/%u bytes=%lu boot=%lu seq=%lu..%lu stage=%lu\n",
                         info.enabled ? 1 : 0, info.used_sectors, info.total_sectors,
                         (unsigned long)info.used_bytes, (unsigned long)info.boot_id,
                         (unsigned long)info.min_seq, (unsigned long)info.max_seq,
                         (unsigned long)info.stage_bytes);
        if (n > 0) cli_write(out, (size_t)n);
        return;
    }

    if (strcmp(sub, "time") == 0) {
        char *arg = strtok(NULL, " \t");
        if (!arg) {
            cli_puts("LOGTIME ERR missing unix_sec\n");
            return;
        }
        unsigned long long unix_s = strtoull(arg, NULL, 10);
        if (unix_s < 1600000000ULL) {
            cli_puts("LOGTIME ERR invalid unix_sec\n");
            return;
        }
        log_store_append_time_sync(cli_uptime_s(), unix_s * 1000ULL);
        cli_puts("LOGTIME OK\n");
        return;
    }

    if (strcmp(sub, "clear") == 0) {
        bool ok = log_store_clear_sync();
        cli_puts(ok ? "LOGCLEAR OK\n" : "LOGCLEAR ERR\n");
        return;
    }

    if (strcmp(sub, "dump") == 0 || strcmp(sub, "dumpbin") == 0) {
        char *arg = strtok(NULL, " \t");
        uint8_t scope = LOG_SCOPE_LAST;
        uint16_t minutes = 60;
        if (!parse_scope(arg, &scope, &minutes)) {
            cli_puts("LOG ERR invalid scope (use last|all|<minutes>)\n");
            return;
        }
        if (strcmp(sub, "dump") == 0) cmd_log_dump_text(scope, minutes);
        else cmd_log_dump_bin(scope, minutes);
        return;
    }

    cli_puts("LOG ERR unknown subcommand; try 'log help'\n");
}

static void usb_cli_task(void *arg) {
    (void)arg;
    char line[128];
    size_t pos = 0;
    uint8_t rx[64];

    while (true) {
        int n = usb_serial_jtag_read_bytes(rx, sizeof(rx), pdMS_TO_TICKS(100));
        if (n <= 0) continue;
        for (int i = 0; i < n; i++) {
            uint8_t c = rx[i];
            if (c == '\r' || c == '\n') {
                if (pos > 0) {
                    line[pos] = '\0';
                    handle_line(line);
                    pos = 0;
                }
            } else if (c == 0x08 || c == 0x7F) {
                if (pos > 0) pos--;
            } else if (c >= 32 && c < 127 && pos + 1 < sizeof(line)) {
                line[pos++] = (char)c;
            }
        }
    }
}

void usb_cli_start(void) {
    usb_serial_jtag_driver_config_t cfg = {
        .rx_buffer_size = 512,
        .tx_buffer_size = 1024,
    };
    esp_err_t rc = usb_serial_jtag_driver_install(&cfg);
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "USB Serial/JTAG driver install failed: %s", esp_err_to_name(rc));
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    xTaskCreate(usb_cli_task, "usb_cli", 4096, NULL, 2, NULL);
    ESP_LOGI(TAG, "USB log CLI ready (type 'log help')");
}
#else
void usb_cli_start(void) {}
#endif
