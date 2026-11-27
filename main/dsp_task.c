#include <math.h>
#include <string.h>
#include <stdint.h>
#include "app_config.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "dsp";

/* ---------------- FFT / phổ ---------------- */
static float    s_re[FFT_N], s_im[FFT_N], s_win[FFT_N];
static float    s_cos[FFT_N / 2], s_sin[FFT_N / 2];
static uint16_t s_edge[NUM_BANDS + 1];
static float    s_agc = AGC_FLOOR;
volatile uint32_t g_fft_us;

static void tables_init(void)
{
    const float two_pi = 6.2831853f;
    for (int i = 0; i < FFT_N; i++)                       /* cửa sổ Hann */
        s_win[i] = 0.5f * (1.0f - cosf(two_pi * i / (FFT_N - 1)));
    for (int i = 0; i < FFT_N / 2; i++) {
        s_cos[i] = cosf(two_pi * i / FFT_N);
        s_sin[i] = sinf(two_pi * i / FFT_N);
    }
    /* 16 dải chia theo thang log từ bin 1 (31 Hz) đến bin 255 (~8 kHz) */
    s_edge[0] = 1;
    for (int b = 1; b <= NUM_BANDS; b++) {
        uint16_t e = (uint16_t)(powf((float)(FFT_N / 2 - 1), (float)b / NUM_BANDS) + 0.5f);
        if (e <= s_edge[b - 1]) e = s_edge[b - 1] + 1;
        s_edge[b] = e;
    }
    s_edge[NUM_BANDS] = FFT_N / 2;
}

/* FFT radix-2 tại chỗ (decimation-in-time). C3 không có FPU nên float = softfloat. */
static void fft(void)
{
    for (int i = 1, j = 0; i < FFT_N; i++) {              /* hoán vị bit-reversal */
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = s_re[i]; s_re[i] = s_re[j]; s_re[j] = t;
            t = s_im[i]; s_im[i] = s_im[j]; s_im[j] = t;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        int half = len >> 1, step = FFT_N / len;
        for (int i = 0; i < FFT_N; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = s_cos[k * step], wi = -s_sin[k * step];
                int a = i + k, b = a + half;
                float tr = s_re[b] * wr - s_im[b] * wi;
                float ti = s_re[b] * wi + s_im[b] * wr;
                s_re[b] = s_re[a] - tr;  s_im[b] = s_im[a] - ti;
                s_re[a] += tr;           s_im[a] += ti;
            }
        }
    }
}

static uint8_t avg_u8(const uint8_t *v, int from, int to)   /* [from, to) */
{
    int s = 0;
    for (int i = from; i < to; i++) s += v[i];
    return (uint8_t)(s / (to - from));
}

static void process(const int32_t *pcm, uint8_t sens, uint8_t beat,
                    spectrum_frame_t *out, float *peak_out)
{
    /* INMP441: 24 bit dữ liệu nằm ở bit cao của slot 32 bit -> >> 8 */
    int64_t sum = 0;
    for (int i = 0; i < FFT_N; i++) sum += (pcm[i] >> 8);
    const float mean = (float)sum / FFT_N;                /* bỏ DC */

    for (int i = 0; i < FFT_N; i++) {
        s_re[i] = ((float)(pcm[i] >> 8) - mean) * (1.0f / 8388608.0f) * s_win[i];
        s_im[i] = 0.0f;
    }
    fft();

    float bf[NUM_BANDS], peak = 0.0f;
    for (int b = 0; b < NUM_BANDS; b++) {
        float acc = 0.0f;
        int n = s_edge[b + 1] - s_edge[b];
        for (int k = s_edge[b]; k < s_edge[b + 1]; k++)
            acc += sqrtf(s_re[k] * s_re[k] + s_im[k] * s_im[k]);
        bf[b] = acc / n * (1.0f + TILT * b);
        if (bf[b] > peak) peak = bf[b];
    }

    /* AGC: chuẩn hóa theo đỉnh trôi chậm, nén căn bậc hai cho gần cảm nhận độ to */
    s_agc = fmaxf(AGC_FLOOR, fmaxf(s_agc * AGC_DECAY, peak));
    const float gain = 0.4f + sens * (2.2f / 255.0f);
    for (int b = 0; b < NUM_BANDS; b++) {
        float v = sqrtf(bf[b] / s_agc) * gain;
        out->band[b] = (uint8_t)(fminf(v, 1.0f) * 255.0f);
    }
    out->bass   = avg_u8(out->band, 0, 5);          /* ~30-190 Hz      */
    out->mid    = avg_u8(out->band, 5, 11);         /* ~190 Hz-1.4 kHz */
    out->treble = avg_u8(out->band, 11, NUM_BANDS); /* ~1.4-8 kHz      */
    out->beat   = beat;                             /* từ detect_beat() */

    *peak_out = peak;
}

static void dsp_fft_task(void *arg)
{
    tables_init();
    xEventGroupSync(g_evt, BIT_SYNC_DSP, BIT_SYNC_ALL, portMAX_DELAY);

    app_settings_t cfg = { .sensitivity = 128 };
    spectrum_frame_t frame;
    uint32_t n = 0;

    for (;;) {
        uint32_t idx;
        xTaskNotifyWait(0, UINT32_MAX, &idx, portMAX_DELAY);   /* chờ buffer đầy */
        idx &= 1;
        g_dsp_busy = (int)idx;

        settings_get(&cfg);      
        beat_set_sensitivity(cfg.sensitivity);                              /* mutex, copy ngắn */

        uint8_t beat = g_beat_strength;      /* nhịp do audio_task bắt trong khung vừa rồi */
        g_beat_strength = 0;

        float peak;
        int64_t t0 = esp_timer_get_time();
        process(g_pcm[idx], cfg.sensitivity, beat, &frame, &peak);
        g_fft_us = (uint32_t)(esp_timer_get_time() - t0);
        g_dsp_busy = -1;

        if (peak > SILENCE_MAG || g_level > 0) {               /* có âm thanh (phổ hoặc RMS): rearm watchdog */
            xTimerReset(g_silence_timer, 0);
            xEventGroupClearBits(g_evt, BIT_SILENCE);
        }
        xQueueOverwrite(g_led_q, &frame);                      /* mailbox: luôn là khung mới nhất */
        xQueueOverwrite(g_ble_q, &frame);

        if ((++n & 63) == 0)
            ESP_LOGI(TAG, "FFT %u us, peak x1000=%d, agc x1000=%d",
                     (unsigned)g_fft_us, (int)(peak * 1000), (int)(s_agc * 1000));
    }
}

void dsp_start(void)
{
    xTaskCreate(dsp_fft_task, "DSP_FFT", 4096, NULL, 5, &g_dsp_task);
}