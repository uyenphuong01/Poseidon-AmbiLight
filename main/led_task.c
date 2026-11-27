#include "app_config.h"
#include "led_strip.h"
#include "esp_log.h"

#define VU_MAX         80      /* độ sáng tối đa của thanh VU nền (0..255) */
#define BEAT_HUE_STEP  30      /* mỗi nhịp nhảy màu */

static led_strip_handle_t s_strip[2];
static const int s_pin[2] = { PIN_LED_LEFT, PIN_LED_RIGHT };
static uint8_t s_boost;        /* xung nháy khi có nhịp (tắt dần) */
static uint8_t s_hue_kick;     /* cộng dồn màu mỗi nhịp */
static int     s_vu;           /* mức to đã làm mượt (0..255) */

static void strips_init(void)
{
    for (int i = 0; i < 2; i++) {
        led_strip_config_t sc = {
            .strip_gpio_num = s_pin[i],
            .max_leds = LEDS_PER_SIDE,
            .led_model = LED_MODEL_WS2812,
            .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        };
        led_strip_rmt_config_t rc = {
            .clk_src = RMT_CLK_SRC_DEFAULT,
            .resolution_hz = 10 * 1000 * 1000,
            .mem_block_symbols = 0,         /* mặc định theo chip */
            .flags.with_dma = false,
        };
        ESP_ERROR_CHECK(led_strip_new_rmt_device(&sc, &rc, &s_strip[i]));
        led_strip_clear(s_strip[i]);
    }

    /* Tự kiểm tra: nháy xanh lá 0.5 s trên cả hai cột */
    for (int s = 0; s < 2; s++) {
        for (int i = 0; i < LEDS_PER_SIDE; i++) led_strip_set_pixel(s_strip[s], i, 0, 20, 0);
        led_strip_refresh(s_strip[s]);
    }
    vTaskDelay(pdMS_TO_TICKS(500));
    for (int s = 0; s < 2; s++) led_strip_clear(s_strip[s]);
}

static inline uint8_t scale8(uint8_t v, uint8_t s) { return (uint8_t)(((uint16_t)v * s) >> 8); }

static void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (s == 0) { *r = *g = *b = v; return; }
    uint8_t reg = h / 43, rem = (uint8_t)((h - reg * 43) * 6);
    uint8_t p = (v * (255 - s)) >> 8;
    uint8_t q = (v * (255 - ((s * rem) >> 8))) >> 8;
    uint8_t t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
    switch (reg) {
    case 0:  *r = v; *g = t; *b = p; break;
    case 1:  *r = q; *g = v; *b = p; break;
    case 2:  *r = p; *g = v; *b = t; break;
    case 3:  *r = p; *g = q; *b = v; break;
    case 4:  *r = t; *g = p; *b = v; break;
    default: *r = v; *g = p; *b = q; break;
    }
}

static void put_both(int i, uint8_t r, uint8_t g, uint8_t b)
{
    led_strip_set_pixel(s_strip[0], i, r, g, b);
    int j = RIGHT_REVERSED ? (LEDS_PER_SIDE - 1 - i) : i;
    led_strip_set_pixel(s_strip[1], j, r, g, b);        /* cột phải phản chiếu cột trái */
}

static void led_effect_task(void *arg)
{
    strips_init();
    app_settings_t cfg = { .power = true, .mode = MODE_MUSIC, .hue = 160, .sat = 255, .brightness = 160 };

    xEventGroupSync(g_evt, BIT_SYNC_LED, BIT_SYNC_ALL, portMAX_DELAY);
    TickType_t last = xTaskGetTickCount();

    for (;;) {
        settings_get(&cfg);                                   /* lỗi thì dùng bản copy cũ */

        /* Nhịp (Task Notification từ audio_task): giá trị = độ mạnh 0..255 */
        uint32_t bv;
        if (xTaskNotifyWait(0, UINT32_MAX, &bv, 0) == pdTRUE) {
            s_boost = (uint8_t)bv;
            s_hue_kick += BEAT_HUE_STEP;                      /* mỗi nhịp đổi màu */
        } else {
            s_boost = (uint8_t)((s_boost * 200) >> 8);        /* tắt dần ~150 ms */
        }

        /* Mức to: attack nhanh, release chậm; bước tối thiểu 1 để hội tụ về 0 */
        const int tgt = g_level;
        if (tgt > s_vu) {
            int d = ((tgt - s_vu) * 160) >> 8;
            s_vu += d ? d : 1;
            if (s_vu > tgt) s_vu = tgt;
        } else if (tgt < s_vu) {
            int d = ((s_vu - tgt) * 48) >> 8;
            s_vu -= d ? d : 1;
            if (s_vu < tgt) s_vu = tgt;
        }

        const bool silent = (xEventGroupGetBits(g_evt) & BIT_SILENCE) != 0;
        const uint8_t bright = (uint8_t)(((uint16_t)cfg.brightness * MAX_BRIGHTNESS) >> 8);
        const uint8_t hrot = (uint8_t)g_hue_rot;

        /* "Thở": tam giác 4 s, 15..115 */
        uint32_t ph = xTaskGetTickCount() % 4000;
        uint32_t tri = ph < 2000 ? ph : 4000 - ph;
        const uint8_t breath = (uint8_t)(15 + tri * 100 / 2000);

        const int lit16 = s_vu * LEDS_PER_SIDE * 16 / 255;    /* số LED sáng, độ phân giải 1/16 LED */

        for (int i = 0; i < LEDS_PER_SIDE; i++) {
            uint8_t h = cfg.hue, s = cfg.sat, vout = 0, r, g, b;
            if (cfg.power) {
                switch (cfg.mode) {
                case MODE_MUSIC:
                    if (silent) {
                        vout = scale8(breath, bright);
                    } else {
                        h = (uint8_t)(cfg.hue + hrot + s_hue_kick + i * 4);
                        int f = lit16 - i * 16;
                        if (f < 0)  f = 0;
                        if (f > 16) f = 16;
                        /* nền: thanh VU, giới hạn theo MAX_BRIGHTNESS */
                        uint8_t vb = scale8((uint8_t)(VU_MAX * f / 16), bright);
                        /* nháy: tới 255 theo thanh độ sáng của app, KHÔNG bị MAX_BRIGHTNESS kìm */
                        uint8_t vf = (uint8_t)(((uint16_t)s_boost * cfg.brightness) >> 8);
                        vout = vb > vf ? vb : vf;
                        /* xung nháy pha trắng một phần cho "chói" hơn */
                        s = (uint8_t)(((uint16_t)cfg.sat * (255 - (s_boost >> 1))) >> 8);
                    }
                    break;
                case MODE_RAINBOW:
                    h = (uint8_t)(cfg.hue + hrot + i * 16);
                    vout = scale8(255, bright);
                    break;
                default:    /* MODE_STATIC */
                    vout = scale8(255, bright);
                    break;
                }
            }
            hsv2rgb(h, s, vout, &r, &g, &b);
            put_both(i, r, g, b);
        }

        static bool warned;
        esp_err_t e0 = led_strip_refresh(s_strip[0]);
        esp_err_t e1 = led_strip_refresh(s_strip[1]);
        if ((e0 != ESP_OK || e1 != ESP_OK) && !warned) {
            ESP_LOGE("led", "refresh err L=%d R=%d", e0, e1);
            warned = true;
        }

        vTaskDelayUntil(&last, pdMS_TO_TICKS(LED_FRAME_MS));   /* chu kỳ cố định ~62 fps */
    }
}

void led_start(void)
{
    xTaskCreate(led_effect_task, "LED_Effect", 3072, NULL, 4, &g_led_task);
}