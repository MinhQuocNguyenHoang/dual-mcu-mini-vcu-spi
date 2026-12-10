#include "ble_gatt_svc.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "ble_cmd_parser.h"
#include "hal_ble_notify.h"
#include "hal_console.h"
#include "hal_time.h"

/*
 * Custom 128-bit GATT UUIDs (NimBLE stores UUID bytes in little-endian order):
 *   Service : 12340001-1234-1234-1234-123456789ABC
 *   Command : 12340002-1234-1234-1234-123456789ABC (Write / Write No Rsp)
 *   Status  : 12340003-1234-1234-1234-123456789ABC (Read / Notify)
 */
static const ble_uuid128_t s_svc_uuid = BLE_UUID128_INIT(
    0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12, 0x34, 0x12,
    0x34, 0x12, 0x34, 0x12, 0x01, 0x00, 0x34, 0x12
);

static const ble_uuid128_t s_cmd_chr_uuid = BLE_UUID128_INIT(
    0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12, 0x34, 0x12,
    0x34, 0x12, 0x34, 0x12, 0x02, 0x00, 0x34, 0x12
);

static const ble_uuid128_t s_stat_chr_uuid = BLE_UUID128_INIT(
    0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12, 0x34, 0x12,
    0x34, 0x12, 0x34, 0x12, 0x03, 0x00, 0x34, 0x12
);

/* Shared between nimble_host_task and app_master_task; protected by spinlock */
static portMUX_TYPE    s_ble_state_mux   = portMUX_INITIALIZER_UNLOCKED;
static ble_cmd_rx_cb_t s_cmd_rx_cb       = NULL;
static uint8_t         s_own_addr_type   = 0U;
static uint16_t        s_conn_handle     = BLE_HS_CONN_HANDLE_NONE;
static uint16_t        s_stat_val_handle = 0U;
static bool            s_notify_enabled  = false;
static char            s_last_status[64] = "READY";

static void ble_start_advertising(void);
static int  ble_gap_event_cb(struct ble_gap_event *event, void *arg);
static int  ble_gatt_cmd_access_cb(uint16_t conn_handle,
                                   uint16_t attr_handle,
                                   struct ble_gatt_access_ctxt *ctxt,
                                   void *arg);
static int  ble_gatt_stat_access_cb(uint16_t conn_handle,
                                    uint16_t attr_handle,
                                    struct ble_gatt_access_ctxt *ctxt,
                                    void *arg);

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid      = &s_cmd_chr_uuid.u,
                .access_cb = ble_gatt_cmd_access_cb,
                .flags     = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid       = &s_stat_chr_uuid.u,
                .access_cb  = ble_gatt_stat_access_cb,
                .val_handle = &s_stat_val_handle,
                .flags      = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 }
        },
    },
    { 0 }
};

/* Called by NimBLE when the phone writes a command string */
static int ble_gatt_cmd_access_cb(uint16_t conn_handle,
                                  uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt,
                                  void *arg)
{
    uint8_t rx_buf[BLE_CMD_MAX_LEN + 2U];
    char log_line[96];

    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    uint16_t rx_len = OS_MBUF_PKTLEN(ctxt->om);

    /* Copy up to MAX+1 bytes so oversized writes still trigger ERR_TOO_LONG in parser */
    uint16_t copy_len = rx_len;
    if (copy_len > (uint16_t)(BLE_CMD_MAX_LEN + 1U)) {
        copy_len = (uint16_t)(BLE_CMD_MAX_LEN + 1U);
    }

    if (copy_len > 0U) {
        os_mbuf_copydata(ctxt->om, 0, (int)copy_len, rx_buf);
    }

    snprintf(log_line, sizeof(log_line),
             "[%lums][BLE] RX_CMD len=%u",
             (unsigned long)hal_time_get_ms(),
             (unsigned)rx_len);
    hal_console_log(log_line);

    if (s_cmd_rx_cb != NULL) {
        s_cmd_rx_cb(rx_buf, (size_t)copy_len);
    }

    return 0;
}

/* Return latest status text when the phone reads the Status characteristic */
static int ble_gatt_stat_access_cb(uint16_t conn_handle,
                                   uint16_t attr_handle,
                                   struct ble_gatt_access_ctxt *ctxt,
                                   void *arg)
{
    char snapshot[sizeof(s_last_status)];

    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    taskENTER_CRITICAL(&s_ble_state_mux);
    memcpy(snapshot, s_last_status, sizeof(snapshot));
    taskEXIT_CRITICAL(&s_ble_state_mux);

    int rc = os_mbuf_append(ctxt->om, snapshot, (uint16_t)strlen(snapshot));
    return (rc == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static void ble_start_advertising(void)
{
    struct ble_hs_adv_fields fields;
    struct ble_gap_adv_params adv_params;
    char log_line[96];

    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

    const char *name = ble_svc_gap_device_name();
    fields.name             = (const uint8_t *)name;
    fields.name_len         = (uint8_t)strlen(name);
    fields.name_is_complete = 1;

    if (ble_gap_adv_set_fields(&fields) != 0) {
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    if (ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                          &adv_params, ble_gap_event_cb, NULL) == 0) {
        snprintf(log_line, sizeof(log_line),
                 "[%lums][BLE] ADV_START name=%s",
                 (unsigned long)hal_time_get_ms(),
                 BLE_DEVICE_NAME);
        hal_console_log(log_line);
    }
}

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    char log_line[112];
    (void)arg;

    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                taskENTER_CRITICAL(&s_ble_state_mux);
                s_conn_handle    = event->connect.conn_handle;
                s_notify_enabled = false;
                taskEXIT_CRITICAL(&s_ble_state_mux);

                snprintf(log_line, sizeof(log_line),
                         "[%lums][BLE] CONNECTED handle=%u",
                         (unsigned long)hal_time_get_ms(),
                         (unsigned)event->connect.conn_handle);
                hal_console_log(log_line);
            } else {
                ble_start_advertising();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            taskENTER_CRITICAL(&s_ble_state_mux);
            s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
            s_notify_enabled = false;
            taskEXIT_CRITICAL(&s_ble_state_mux);

            snprintf(log_line, sizeof(log_line),
                     "[%lums][BLE] DISCONNECTED reason=%d -> Re-advertising",
                     (unsigned long)hal_time_get_ms(),
                     event->disconnect.reason);
            hal_console_log(log_line);

            /* Resume advertising right away so the phone can reconnect */
            ble_start_advertising();
            return 0;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            ble_start_advertising();
            return 0;

        case BLE_GAP_EVENT_SUBSCRIBE:
            if (event->subscribe.attr_handle == s_stat_val_handle) {
                taskENTER_CRITICAL(&s_ble_state_mux);
                s_notify_enabled = (event->subscribe.cur_notify != 0U);
                taskEXIT_CRITICAL(&s_ble_state_mux);
            }
            return 0;

        default:
            return 0;
    }
}

static void ble_on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0) {
        return;
    }
    if (ble_hs_id_infer_auto(0, &s_own_addr_type) != 0) {
        return;
    }
    ble_start_advertising();
}

static void ble_on_reset(int reason)
{
    char log_line[96];
    snprintf(log_line, sizeof(log_line),
             "[%lums][BLE] STACK_RESET reason=%d",
             (unsigned long)hal_time_get_ms(),
             reason);
    hal_console_log(log_line);
}

static void ble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* Init NVS (needed by BLE PHY calibration), NimBLE stack, and custom GATT service */
bool ble_gatt_svc_init(ble_cmd_rx_cb_t on_cmd_rx_cb)
{
    s_cmd_rx_cb = on_cmd_rx_cb;

    taskENTER_CRITICAL(&s_ble_state_mux);
    s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
    s_notify_enabled = false;
    taskEXIT_CRITICAL(&s_ble_state_mux);

    esp_err_t err = nvs_flash_init();
    if ((err == ESP_ERR_NVS_NO_FREE_PAGES) || (err == ESP_ERR_NVS_NEW_VERSION_FOUND)) {
        if (nvs_flash_erase() != ESP_OK) {
            return false;
        }
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return false;
    }

    if (nimble_port_init() != ESP_OK) {
        return false;
    }

    ble_hs_cfg.sync_cb  = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    if (ble_gatts_count_cfg(s_gatt_svcs) != 0) {
        return false;
    }
    if (ble_gatts_add_svcs(s_gatt_svcs) != 0) {
        return false;
    }
    if (ble_svc_gap_device_name_set(BLE_DEVICE_NAME) != 0) {
        return false;
    }

    nimble_port_freertos_init(ble_host_task);
    return true;
}

void hal_ble_notify_status(const char *text)
{
    char copy[sizeof(s_last_status)];
    uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
    bool notify = false;

    if (text == NULL) {
        return;
    }

    snprintf(copy, sizeof(copy), "%s", text);

    taskENTER_CRITICAL(&s_ble_state_mux);
    memcpy(s_last_status, copy, sizeof(s_last_status));
    conn   = s_conn_handle;
    notify = s_notify_enabled;
    taskEXIT_CRITICAL(&s_ble_state_mux);

    if ((conn == BLE_HS_CONN_HANDLE_NONE) || (!notify)) {
        return;
    }

    struct os_mbuf *om = ble_hs_mbuf_from_flat(copy, (uint16_t)strlen(copy));
    if (om != NULL) {
        ble_gatts_notify_custom(conn, s_stat_val_handle, om);
    }
}
