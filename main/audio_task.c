#include "app_config.h"
#include "driver/i2s_std.h"
#include "esp_log.h"

static const char *TAG = "audio";

/* L/R của INMP441 nối 3.3V -> RIGHT, nối GND -> LEFT (như code bạn vừa test) */
#define MIC_SLOT  I2S_STD_SLOT_RIGHT

int32_t g_pcm[2][FFT_N];
volatile int g_dsp_busy = -1;
static i2s_chan_handle_t s_rx;

static void i2s_init(void)
{
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.dma_desc_num  = 6;
    cc.dma_frame_num = BEAT_BLOCK;          /* 6 x 256 khung = 96 ms đệm phần cứng */
    ESP_ERROR_CHECK(i2s_new_channel(&cc, NULL, &s_rx));

    i2s_std_config_t sc = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_FS_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED, .bclk = PIN_I2S_BCLK, .ws = PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED, .din  = PIN_I2S_SD,
        },
    };
    sc.slot_cfg.slot_mask = MIC_SLOT;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_rx, &sc));
}

static void audio_sample_task(void *arg)
{
    xEventGroupSync(g_evt, BIT_SYNC_AUDIO, BIT_SYNC_ALL, portMAX_DELAY);
    ESP_ERROR_CHECK(i2s_channel_enable(s_rx));
    ESP_LOGI(TAG, "I2S dang thu mau: fs=%d Hz, khoi %d mau (%d ms), khung FFT %d mau",
             AUDIO_FS_HZ, BEAT_BLOCK, BEAT_BLOCK * 1000 / AUDIO_FS_HZ, FFT_N);

    int cur = 0;
    for (;;) {
        if (g_dsp_busy == cur) ESP_LOGW(TAG, "overrun: DSP chua xong buffer %d", cur);

        bool ok = true;
        for (int h = 0; h < FFT_N / BEAT_BLOCK; h++) {
            int32_t *p = &g_pcm[cur][h * BEAT_BLOCK];
            size_t got = 0;
            esp_err_t e = i2s_channel_read(s_rx, p, BEAT_BLOCK * sizeof(int32_t),
                                           &got, pdMS_TO_TICKS(100));
            if (e != ESP_OK || got != BEAT_BLOCK * sizeof(int32_t)) {
                ESP_LOGW(TAG, "read err=%d got=%u", e, (unsigned)got);
                ok = false;
                break;
            }
            /* Bắt beat trên từng khối 16 ms -> báo LED ngay (Task Notification) */
            uint8_t b = beat_process(p, BEAT_BLOCK);
            if (b) {
                xTaskNotify(g_led_task, b, eSetValueWithOverwrite);
                if (b > g_beat_strength) g_beat_strength = b;   /* để DSP gửi lên app */
            }
        }
        if (!ok) continue;

        xTaskNotify(g_dsp_task, (uint32_t)cur, eSetValueWithOverwrite);   /* đủ 512 mẫu */
        cur ^= 1;
    }
}

void audio_start(void)
{
    i2s_init();
    xTaskCreate(audio_sample_task, "Audio_Sample", 4096, NULL, 6, NULL);
}