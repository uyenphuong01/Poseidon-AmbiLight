#include <stdio.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "app_config.h"

static const char *TAG = "main";

EventGroupHandle_t g_evt;
QueueHandle_t      g_led_q, g_ble_q;
SemaphoreHandle_t  g_btn_sem;
TimerHandle_t      g_silence_timer, g_hue_timer;
TaskHandle_t       g_dsp_task;
TaskHandle_t       g_led_task;
volatile uint32_t  g_hue_rot;

/* Callback timer chạy trong timer service task: ngắn, không block (chương 6). */
static void hue_cb(TimerHandle_t t)     { g_hue_rot++; }
static void silence_cb(TimerHandle_t t) { xEventGroupSetBits(g_evt, BIT_SILENCE); }

static void monitor_task(void *arg)
{
    static char buf[1024];
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        vTaskGetRunTimeStats(buf);
        printf("\nTask            Abs time   %%CPU\n%s\n", buf);
        ESP_LOGI(TAG, "FFT %u us (cua so %d us), heap free %u",
                 (unsigned)g_fft_us, FFT_N * 1000000 / AUDIO_FS_HZ,
                 (unsigned)esp_get_free_heap_size());
        ESP_LOGI(TAG, "BLE: %s",
                 (xEventGroupGetBits(g_evt) & BIT_BLE_CONNECTED) ? "da ket noi" : "dang cho ket noi");
    }
}

void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    settings_init();
    g_evt     = xEventGroupCreate();
    xEventGroupSetBits(g_evt, BIT_SILENCE);  
    g_led_q   = xQueueCreate(1, sizeof(spectrum_frame_t));   /* mailbox */
    g_ble_q   = xQueueCreate(1, sizeof(spectrum_frame_t));
    g_btn_sem = xSemaphoreCreateBinary();
    configASSERT(g_evt && g_led_q && g_ble_q && g_btn_sem);

    g_hue_timer     = xTimerCreate("hue", pdMS_TO_TICKS(40), pdTRUE,  NULL, hue_cb);
    g_silence_timer = xTimerCreate("silence", pdMS_TO_TICKS(2000), pdFALSE, NULL, silence_cb);
    configASSERT(g_hue_timer && g_silence_timer);

    dsp_start();      /* tạo trước để g_dsp_task hợp lệ */
    audio_start();
    led_start();
    button_start();
    ble_start();
    ESP_LOGI(TAG, "Da tao xong cac task: audio, dsp, led, button, ble. Cho BLE san sang...");

    xTimerStart(g_hue_timer, 0);
    xTimerStart(g_silence_timer, 0);
    xTaskCreate(monitor_task, "monitor", 3072, NULL, 1, NULL);
}
