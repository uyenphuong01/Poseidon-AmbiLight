#include <string.h>
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "app_config.h"

static const char *TAG = "ble";
#define DEVICE_NAME "AmbiLED"
#define CFG_LEN 6

/* UUID 12345678-1234-5678-1234-56789abc00NN (little-endian) */
#define UUID128(n) BLE_UUID128_INIT(n,0x00,0xbc,0x9a,0x78,0x56,0x34,0x12, \
                                    0x78,0x56,0x34,0x12,0x78,0x56,0x34,0x12)
static const ble_uuid128_t UUID_SVC  = UUID128(0x00);
static const ble_uuid128_t UUID_CFG  = UUID128(0x01);   /* read/write/notify */
static const ble_uuid128_t UUID_SPEC = UUID128(0x02);   /* notify */

static uint8_t  s_addr_type;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_cfg_h, s_spec_h;

static void advertise(void);
static int  gap_event(struct ble_gap_event *ev, void *arg);

static void pack_cfg(uint8_t *b)
{
    app_settings_t s = {0};
    settings_get(&s);
    b[0] = s.power; b[1] = s.mode; b[2] = s.hue;
    b[3] = s.sat;   b[4] = s.brightness; b[5] = s.sensitivity;
}

static int cfg_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t b[CFG_LEN]; uint16_t len = 0;
        if (OS_MBUF_PKTLEN(ctxt->om) != CFG_LEN) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        ble_hs_mbuf_to_flat(ctxt->om, b, sizeof b, &len);
        app_settings_t s = {
            .power = b[0] != 0, .mode = b[1], .hue = b[2],
            .sat = b[3], .brightness = b[4], .sensitivity = b[5],
        };
        settings_apply(&s);
        ESP_LOGI(TAG, "App ghi: power=%d mode=%d hue=%d sat=%d bright=%d sens=%d",
                 s.power, s.mode, s.hue, s.sat, s.brightness, s.sensitivity);
        return 0;
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t b[CFG_LEN]; pack_cfg(b);
        return os_mbuf_append(ctxt->om, b, sizeof b) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static int spec_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    return BLE_ATT_ERR_READ_NOT_PERMITTED;     /* chỉ notify */
}

static const struct ble_gatt_svc_def s_svcs[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &UUID_SVC.u,
      .characteristics = (struct ble_gatt_chr_def[]) {
        { .uuid = &UUID_CFG.u, .access_cb = cfg_access, .val_handle = &s_cfg_h,
          .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                   BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY },
        { .uuid = &UUID_SPEC.u, .access_cb = spec_access, .val_handle = &s_spec_h,
          .flags = BLE_GATT_CHR_F_NOTIFY },
        { 0 } } },
    { 0 },
};

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s_conn = ev->connect.conn_handle;
            xEventGroupSetBits(g_evt, BIT_BLE_CONNECTED);
            ESP_LOGI(TAG, "App DA KET NOI, conn=%d", s_conn);
        } else {
            ESP_LOGW(TAG, "Ket noi that bai, status=%d", ev->connect.status);
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        xEventGroupClearBits(g_evt, BIT_BLE_CONNECTED | BIT_SPEC_SUB | BIT_CFG_SUB);
        ESP_LOGW(TAG, "App ngat ket noi, ly do=%d -> quang ba lai", ev->disconnect.reason);
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        ESP_LOGW(TAG, "Quang ba ket thuc -> bat lai");
        advertise();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE: {
        EventBits_t bit = 0;
        if (ev->subscribe.attr_handle == s_spec_h) bit = BIT_SPEC_SUB;
        if (ev->subscribe.attr_handle == s_cfg_h)  bit = BIT_CFG_SUB;
        if (bit) {
            if (ev->subscribe.cur_notify) xEventGroupSetBits(g_evt, bit);
            else xEventGroupClearBits(g_evt, bit);
            ESP_LOGI(TAG, "Notify %s: %s", bit == BIT_SPEC_SUB ? "pho" : "cau hinh",
                     ev->subscribe.cur_notify ? "BAT" : "TAT");
        }
        break; }
    }
    return 0;
}

static void advertise(void)
{
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (uint8_t *)DEVICE_NAME; f.name_len = strlen(DEVICE_NAME); f.name_is_complete = 1;
    f.uuids128 = (ble_uuid128_t *)&UUID_SVC; f.num_uuids128 = 1; f.uuids128_is_complete = 1;
    ble_gap_adv_set_fields(&f);

    struct ble_gap_adv_params p = {0};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    int rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    if (rc) ESP_LOGE(TAG, "Quang ba that bai, rc=%d", rc);
    else    ESP_LOGI(TAG, "Dang quang ba, ten \"%s\" - SAN SANG KET NOI", DEVICE_NAME);
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_addr_type);

    uint8_t a[6] = {0};
    ble_hs_id_copy_addr(s_addr_type & 1, a, NULL);      /* 0 = public, 1 = random */
    ESP_LOGI(TAG, "=== BLE SAN SANG === dia chi %02X:%02X:%02X:%02X:%02X:%02X",
             a[5], a[4], a[3], a[2], a[1], a[0]);
    advertise();
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "BLE host reset, ly do=%d", reason);
}

static void host_task(void *p)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void notify(uint16_t handle, const void *data, uint16_t len)
{
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
    if (om) ble_gatts_notify_custom(s_conn, handle, om);
}

static void ble_notify_task(void *arg)
{
    spectrum_frame_t f;
    TickType_t last_tx = 0;
    for (;;) {
        bool got = xQueueReceive(g_ble_q, &f, pdMS_TO_TICKS(100)) == pdPASS;
        EventBits_t b = xEventGroupGetBits(g_evt);
        if (!(b & BIT_BLE_CONNECTED)) continue;

        /* Nút nhấn đổi cấu hình -> báo app (đọc & xóa cờ nguyên tử) */
        if ((b & BIT_CFG_SUB) &&
            (xEventGroupClearBits(g_evt, BIT_CFG_CHANGED) & BIT_CFG_CHANGED)) {
            uint8_t c[CFG_LEN]; pack_cfg(c);
            notify(s_cfg_h, c, sizeof c);
        }
        /* Phổ ~15 Hz (MTU mặc định 23 -> tối đa 20 byte, đúng 1 khung) */
        TickType_t now = xTaskGetTickCount();
        if (got && (b & BIT_SPEC_SUB) && (now - last_tx) >= pdMS_TO_TICKS(66)) {
            notify(s_spec_h, &f, sizeof f);
            last_tx = now;
        }
    }
}

void ble_start(void)
{
    ESP_LOGI(TAG, "Khoi dong NimBLE host...");
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb  = on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_gatts_count_cfg(s_svcs));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(s_svcs));
    ble_svc_gap_device_name_set(DEVICE_NAME);
    nimble_port_freertos_init(host_task);
    xTaskCreate(ble_notify_task, "BLE_Notify", 3072, NULL, 2, NULL);
}