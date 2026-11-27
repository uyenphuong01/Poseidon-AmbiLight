#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "freertos/timers.h"
#include "esp_system.h"

/* ---------------- GPIO ---------------- */
#define PIN_I2S_BCLK   4
#define PIN_I2S_WS     5
#define PIN_I2S_SD     6
#define PIN_LED_LEFT   7
#define PIN_LED_RIGHT  10
#define PIN_BUTTON     3

/* ---------------- Audio / DSP ---------------- */
#define AUDIO_FS_HZ    16000
#define FFT_N          512            /* bin = 31.25 Hz, cửa sổ 32 ms */
#define BEAT_BLOCK     256            /* 256 mẫu = 16 ms, khối bắt beat */
#define NUM_BANDS      16
#define SILENCE_MAG    0.05f          /* đỉnh phổ < ngưỡng này = im lặng (hiệu chỉnh!) */
#define AGC_FLOOR      0.10f          /* sàn chuẩn hóa, tránh khuếch đại nhiễu nền */
#define AGC_DECAY      0.995f         /* ~6 s ở 31 khung/s */
#define TILT           0.12f          /* bù độ dốc phổ: dải cao yếu hơn dải thấp */

/* ---------------- LED ---------------- */
#define LEDS_PER_SIDE   16
#define LED_FRAME_MS    16
#define MAX_BRIGHTNESS  180           /* giới hạn dòng: 32 LED trắng full ~1.9 A */
#define RIGHT_REVERSED  0

/* ---------------- Button ---------------- */
#define BTN_DEBOUNCE_MS 30
#define BTN_DOUBLE_MS   300

/* ---------------- Event group bits ---------------- */
#define BIT_SILENCE       (1u << 0)
#define BIT_BLE_CONNECTED (1u << 1)
#define BIT_SPEC_SUB      (1u << 2)   /* app đã đăng ký notify phổ */
#define BIT_CFG_SUB       (1u << 3)   /* app đã đăng ký notify cấu hình */
#define BIT_CFG_CHANGED   (1u << 4)   /* cấu hình đổi do nút nhấn */
#define BIT_SYNC_AUDIO    (1u << 5)
#define BIT_SYNC_DSP      (1u << 6)
#define BIT_SYNC_LED      (1u << 7)
#define BIT_SYNC_ALL      (BIT_SYNC_AUDIO | BIT_SYNC_DSP | BIT_SYNC_LED)

/* ---------------- Types ---------------- */
typedef enum { MODE_MUSIC = 0, MODE_RAINBOW, MODE_STATIC, MODE_COUNT } led_mode_t;

typedef struct {
    bool    power;
    uint8_t mode;          /* led_mode_t */
    uint8_t hue;           /* 0..255 (60° ≈ 42.5) */
    uint8_t sat;           /* 0..255 */
    uint8_t brightness;    /* 0..255 */
    uint8_t sensitivity;   /* 0..255 */
} app_settings_t;

/* Gói gửi BLE nguyên khối: 16 band + bass/mid/treble + beat = 20 byte */
typedef struct {
    uint8_t band[NUM_BANDS];
    uint8_t bass, mid, treble;
    uint8_t beat;
} spectrum_frame_t;

/* ---------------- Shared handles ---------------- */
extern EventGroupHandle_t g_evt;
extern QueueHandle_t      g_led_q;      /* mailbox DSP -> LED */
extern QueueHandle_t      g_ble_q;      /* mailbox DSP -> BLE */
extern SemaphoreHandle_t  g_btn_sem;    /* ISR -> button task */
extern TimerHandle_t      g_silence_timer;
extern TaskHandle_t       g_dsp_task;
extern TaskHandle_t       g_led_task;
extern volatile uint32_t  g_hue_rot;    /* tăng bởi timer auto-reload */
extern volatile uint32_t  g_fft_us;

extern int32_t            g_pcm[2][FFT_N];  /* double buffer A/B */
extern volatile int       g_dsp_busy;

/* Bắt beat (beat.c) */
extern volatile uint8_t   g_beat_strength;           /* nhịp gần nhất, DSP lấy đi để gửi app */
extern volatile uint8_t   g_level; 
uint8_t beat_process(const int32_t *pcm, int n);     /* trả về độ mạnh nhịp 0..255 */
void beat_set_sensitivity(uint8_t sens);             /* 0..255, 128 = mặc định */

/* ---------------- Module API ---------------- */
void settings_init(void);
bool settings_get(app_settings_t *out);
void settings_apply(const app_settings_t *in);   /* từ BLE */
void settings_next_color(void);                  /* từ nút */
void settings_toggle_power(void);                /* từ nút */

void audio_start(void);
void dsp_start(void);
void led_start(void);
void button_start(void);
void ble_start(void);