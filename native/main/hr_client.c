#include "bridge.h"

#define TAG "hr_client"

static uint16_t link_id = NO_LINK;
static uint16_t svc_start, svc_end, hr_val_h, hr_end_h, hr_cccd_h;
static bool connecting, live, closing, stale_flag;
static uint8_t hr_bpm;
static int64_t last_rx_ms, connect_deadline;
static int8_t last_rssi = -127;
static char live_name[HR_NAME_MAX];

static int hr_gap_cb(struct ble_gap_event *e, void *arg);

static int hr_fail(int rc) {
    ESP_LOGW(TAG, "HRS GATT failed rc=%d", rc);
    bridge_log("HR gatt_err=%d", rc);
    hr_client_close();
    return 0;
}

void hr_client_reset(void) {
    link_id = NO_LINK;
    svc_start = svc_end = hr_val_h = hr_end_h = hr_cccd_h = 0;
    connecting = live = closing = stale_flag = false;
    hr_bpm = 0;
    last_rx_ms = connect_deadline = 0;
    last_rssi = -127;
    live_name[0] = '\0';
}

void hr_client_close(void) {
    if (connecting && link_id == NO_LINK) {
        ble_gap_conn_cancel();
        hr_client_reset();
        return;
    }
    if (link_id == NO_LINK || closing) return;
    closing = true;
    live = false;
    hr_bpm = 0;
    int rc = ble_gap_terminate(link_id, BLE_ERR_REM_USER_CONN_TERM);
    if (rc) {
        ESP_LOGW(TAG, "HR terminate rc=%d", rc);
        hr_client_reset();
    }
}

static int hr_write_cb(uint16_t c, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg) {
    if (c != link_id || closing) return 0;
    if (err->status) return hr_fail(err->status);
    live = true;
    last_rx_ms = millis();
    connect_deadline = 0;
    bridge_log("HR live %s", live_name[0] ? live_name : "strap");
    if (live_name[0]) bridge_hr_live(live_name);
    return 0;
}

static int hr_desc_cb(uint16_t c, const struct ble_gatt_error *err, uint16_t val,
                      const struct ble_gatt_dsc *d, void *arg) {
    if (c != link_id || closing) return 0;
    if (!err->status) {
        if (ble_uuid_u16(&d->uuid.u) == 0x2902 && d->handle > hr_val_h && d->handle <= hr_end_h) {
            hr_cccd_h = d->handle;
        }
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !hr_cccd_h) return hr_fail(err->status ? err->status : -2);
    uint16_t v = 1; // Enable Notification
    int rc = ble_gattc_write_flat(c, hr_cccd_h, &v, 2, hr_write_cb, NULL);
    return rc ? hr_fail(rc) : 0;
}

static int hr_chr_cb(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg) {
    if (c != link_id || closing) return 0;
    if (!err->status) {
        if (hr_val_h && chr->def_handle > hr_val_h && chr->def_handle <= hr_end_h) {
            hr_end_h = chr->def_handle - 1;
        }
        if (ble_uuid_u16(&chr->uuid.u) == 0x2a37) {
            hr_val_h = chr->val_handle;
            hr_end_h = svc_end;
        }
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !hr_val_h) return hr_fail(err->status ? err->status : -3);
    if (hr_end_h <= hr_val_h) return hr_fail(-4);
    int rc = ble_gattc_disc_all_dscs(c, hr_val_h, hr_end_h, hr_desc_cb, NULL);
    return rc ? hr_fail(rc) : 0;
}

static int hr_svc_cb(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg) {
    if (c != link_id || closing) return 0;
    if (!err->status) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !svc_start) return hr_fail(err->status ? err->status : -1);
    int rc = ble_gattc_disc_all_chrs(c, svc_start, svc_end, hr_chr_cb, NULL);
    return rc ? hr_fail(rc) : 0;
}

static int hr_gap_cb(struct ble_gap_event *e, void *arg) {
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        connecting = false;
        if (e->connect.status) {
            bridge_log("HR conn_err=%d", e->connect.status);
            hr_client_reset();
            break;
        }
        link_id = e->connect.conn_handle;
        svc_start = svc_end = hr_val_h = hr_end_h = hr_cccd_h = 0;
        connect_deadline = millis() + 12000;
        bridge_log("HR linked h=%u %s", link_id, live_name[0] ? live_name : "");
        {
            int rc = ble_gattc_disc_svc_by_uuid(link_id, BLE_UUID16_DECLARE(0x180d), hr_svc_cb, NULL);
            if (rc) hr_fail(rc);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (e->disconnect.conn.conn_handle == link_id) {
            bridge_log("HR disc r=%d", e->disconnect.reason);
            hr_client_reset();
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (closing || e->notify_rx.conn_handle != link_id) break;
        if (e->notify_rx.attr_handle != hr_val_h) break;
        uint8_t raw[20];
        int n = OS_MBUF_PKTLEN(e->notify_rx.om);
        if (n < 2 || n > (int)sizeof(raw) || os_mbuf_copydata(e->notify_rx.om, 0, n, raw)) break;
        uint8_t bpm = parse_hrs_measurement(raw, (size_t)n);
        if (bpm > 0) {
            hr_bpm = bpm;
            last_rx_ms = millis();
            live = true;
            stale_flag = false;
        }
        break;
    }
    }
    return 0;
}

int hr_client_connect(const ble_addr_t *addr, const char *name) {
    if (!addr || connecting || link_id != NO_LINK) return -1;
    if (name && name[0]) {
        size_t len = strlen(name);
        if (len >= sizeof(live_name)) len = sizeof(live_name) - 1;
        memcpy(live_name, name, len);
        live_name[len] = '\0';
    } else {
        live_name[0] = '\0';
    }
    connecting = true;
    connect_deadline = millis() + 12000;
    int rc = ble_gap_connect(BLE_OWN_ADDR_PUBLIC, addr, 10000, NULL, hr_gap_cb, NULL);
    if (rc) {
        ESP_LOGW(TAG, "HR connect rc=%d", rc);
        bridge_log("HR connect_err=%d", rc);
        hr_client_reset();
    }
    return rc;
}

void hr_client_tick(void) {
    bool want = (cfg.sys_flags & SYS_FLAG_EXPOSE_HRS) && hr_has_target() && cfg.sim.synth_hr_bpm < 50;
    if (!want) {
        if (link_id != NO_LINK || connecting) hr_client_close();
        return;
    }
    int64_t now = millis();
    if (connect_deadline && now >= connect_deadline && !live) {
        bridge_log("HR init timeout");
        hr_client_close();
        return;
    }
    if (live && last_rx_ms && (now - last_rx_ms > 5000)) {
        bridge_log("HR stale timeout");
        hr_bpm = 0;
        stale_flag = true;
        hr_client_close();
    }
}

bool hr_client_connecting(void) { return connecting; }
bool hr_client_joining(void) { return connecting || link_id != NO_LINK; }
bool hr_client_is_live(void) { return live; }
bool hr_client_is_stale(void) { return stale_flag; }

uint8_t hr_client_bpm(void) {
    if (!live || !last_rx_ms || (millis() - last_rx_ms > 5000)) return 0;
    return hr_bpm;
}

int8_t hr_client_rssi(void) {
    if (link_id == NO_LINK) return -127;
    int8_t r = -127;
    if (ble_gap_conn_rssi(link_id, &r) == 0) last_rssi = r;
    return last_rssi;
}
