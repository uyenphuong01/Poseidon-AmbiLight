#include "app_config.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "button";
#define BTN_LONG_PRESS_MS 800

static void IRAM_ATTR btn_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(g_btn_sem, &hp);
    portYIELD_FROM_ISR(hp);
}

static void button_task(void *arg)
{
    for (;;) {
        /* Chờ cạnh xuống (nút nối GPIO xuống GND, bật pull-up). */
        if (xSemaphoreTake(g_btn_sem, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        vTaskDelay(pdMS_TO_TICKS(BTN_DEBOUNCE_MS));
        if (gpio_get_level(PIN_BUTTON) != 0) {
            ESP_LOGD(TAG, "Bỏ qua cạnh nhiễu/dội nút");
            continue;
        }

        TickType_t pressed_at = xTaskGetTickCount();
        bool long_press = false;

        /* Theo dõi nút đang được giữ; không xử lý ISR trong lúc giữ. */
        while (gpio_get_level(PIN_BUTTON) == 0) {
            TickType_t held = xTaskGetTickCount() - pressed_at;

            if (!long_press &&
                held >= pdMS_TO_TICKS(BTN_LONG_PRESS_MS)) {
                long_press = true;
                settings_toggle_power();
                app_settings_t cfg = {0};
                settings_get(&cfg);
                ESP_LOGI(TAG, "LONG PRESS %u ms -> power=%s",
                         (unsigned)pdTICKS_TO_MS(held),
                         cfg.power ? "ON" : "OFF");
            }

            vTaskDelay(pdMS_TO_TICKS(10));
        }

        /* Chờ tiếp điểm ổn định sau khi nhả, rồi xả semaphore do bounce. */
        vTaskDelay(pdMS_TO_TICKS(BTN_DEBOUNCE_MS));
        xSemaphoreTake(g_btn_sem, 0);

        TickType_t held_ms = pdTICKS_TO_MS(xTaskGetTickCount() - pressed_at);
        if (!long_press) {
            settings_next_color();
            app_settings_t cfg = {0};
            settings_get(&cfg);
            ESP_LOGI(TAG, "SHORT PRESS %u ms -> color mode=%u hue=%u power=%s",
                     (unsigned)held_ms, cfg.mode, cfg.hue,
                     cfg.power ? "ON" : "OFF");
        } else {
            ESP_LOGI(TAG, "Released after long press (%u ms)",
                     (unsigned)held_ms);
        }
    }
}

void button_start(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BUTTON, btn_isr, NULL));

    BaseType_t ok = xTaskCreate(button_task, "Button", 2048, NULL, 3, NULL);
    ESP_LOGI(TAG, "Button task start: %s", ok == pdPASS ? "OK" : "FAILED");
}
