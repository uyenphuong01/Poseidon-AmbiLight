#include <math.h>
#include "app_config.h"
#include "esp_log.h"

static const char *TAG = "beat";

#define BEAT_DEBUG      1               /* in số liệu mỗi giây để hiệu chỉnh */
#define BEAT_WARMUP     20              /* bỏ ~320 ms đầu */
#define BEAT_HIST       64              /* lịch sử ~1 s */
#define BEAT_MIN_HIST   16
#define BEAT_C          1.5f            /* ngưỡng = mean + C*std */
#define BEAT_RATIO      1.3f            /* và tối thiểu 1.3 x mean */
#define BEAT_RISE       1.10f           /* phải tăng >= 10% so với khối trước */
#define BEAT_MIN_RMS    6000.0f         /* sàn tuyệt đối (đơn vị mẫu 24 bit) */
#define BEAT_COOLDOWN   8               /* khối (~128 ms) */

#define LEVEL_GATE        6000.0f       /* dưới mức này coi là im lặng */
#define LEVEL_PEAK_DECAY  0.998f        /* đỉnh trôi chậm, tau ~ 8 s */

volatile uint8_t g_beat_strength;
volatile uint8_t g_level;

/* Chặn DC ~13 Hz */
static float s_dc_x1, s_dc_y1;
static inline float dc_block(float x)
{
    float y = x - s_dc_x1 + 0.995f * s_dc_y1;
    s_dc_x1 = x;
    s_dc_y1 = y;
    return y;
}

/* Thông thấp 150 Hz (Butterworth bậc 2, fs = 16 kHz) */
typedef struct { float x1, x2, y1, y2; } biquad_t;
static biquad_t s_lp;
static inline float lp150(float x)
{
    const float b0 = 0.000837f, b1 = 0.001675f, b2 = 0.000837f;
    const float a1 = -1.91672f, a2 = 0.92007f;
    float y = b0 * x + b1 * s_lp.x1 + b2 * s_lp.x2 - a1 * s_lp.y1 - a2 * s_lp.y2;
    s_lp.x2 = s_lp.x1; s_lp.x1 = x;
    s_lp.y2 = s_lp.y1; s_lp.y1 = y;
    return y;
}

static float    s_hist[BEAT_HIST];
static int      s_hpos, s_hcnt, s_cool;
static float    s_prev_low;
static float    s_peak = LEVEL_GATE * 2.0f;
static uint32_t s_blocks;

static volatile float s_k = 1.0f;                    /* hệ số ngưỡng theo độ nhạy */

void beat_set_sensitivity(uint8_t sens)
{
    s_k = powf(2.0f, (128.0f - (float)sens) / 64.0f);   /* 0 -> 4x, 128 -> 1x, 255 -> 0.25x */
}

uint8_t beat_process(const int32_t *pcm, int n)
{
    double sq_full = 0.0, sq_low = 0.0;
    for (int i = 0; i < n; i++) {
        float x = dc_block((float)(pcm[i] >> 8));     /* 24 bit, bỏ DC */
        float l = lp150(x);                           /* dải bass < 150 Hz */
        sq_full += (double)x * x;
        sq_low  += (double)l * l;
    }
    const float rms_full = sqrtf((float)(sq_full / n));
    const float rms_low  = sqrtf((float)(sq_low / n));
    const float k = s_k;

    if (++s_blocks <= BEAT_WARMUP) { g_level = 0; return 0; }   /* để bộ lọc ổn định */

    /* ---------- Độ to tổng thể -> g_level (dùng cho thanh VU và phát hiện im lặng) ---------- */
    s_peak = fmaxf(s_peak * LEVEL_PEAK_DECAY, rms_full);
    float lvf = 0.0f;
    const float gate = LEVEL_GATE * k;
    if (rms_full > gate) {
        float span = fmaxf(s_peak, gate * 2.0f) - gate;
        lvf = sqrtf((rms_full - gate) / span);
        if (lvf > 1.0f) lvf = 1.0f;
    }
    g_level = (uint8_t)(lvf * 255.0f);

    /* ---------- Bắt beat trên rms_low ---------- */
    float m = 0.0f, sd = 0.0f;
    for (int i = 0; i < s_hcnt; i++) m += s_hist[i];
    if (s_hcnt) m /= s_hcnt;
    for (int i = 0; i < s_hcnt; i++) { float d = s_hist[i] - m; sd += d * d; }
    if (s_hcnt) sd = sqrtf(sd / s_hcnt);

    float thr = fmaxf(m + BEAT_C * k * sd, (1.0f + (BEAT_RATIO - 1.0f) * k) * m);
    if (thr < BEAT_MIN_RMS * k) thr = BEAT_MIN_RMS * k;
    const bool rising = rms_low > BEAT_RISE * s_prev_low;

    uint8_t out = 0;
    if (s_cool > 0) {
        s_cool--;
    } else if (s_hcnt >= BEAT_MIN_HIST && rms_low > thr && rising) {
        float s = 150.0f + (rms_low / thr - 1.0f) * 200.0f;   /* càng vượt ngưỡng càng mạnh */
        out = (uint8_t)(s > 255.0f ? 255.0f : s);
        s_cool = BEAT_COOLDOWN;
        ESP_LOGI(TAG, "BEAT low=%.0f thr=%.0f", rms_low, thr);
    }

    s_hist[s_hpos] = rms_low;
    s_hpos = (s_hpos + 1) % BEAT_HIST;
    if (s_hcnt < BEAT_HIST) s_hcnt++;
    s_prev_low = rms_low;

#if BEAT_DEBUG
    if ((s_blocks & 63) == 0)
        ESP_LOGI(TAG, "full=%.0f low=%.0f mean=%.0f thr=%.0f level=%u",
                 rms_full, rms_low, m, thr, (unsigned)g_level);
#endif
    return out;
}