#include "app_config.h"

static SemaphoreHandle_t s_mtx;
static app_settings_t s_cfg = {
    .power = true, .mode = MODE_MUSIC, .hue = 160, .sat = 255,
    .brightness = 160, .sensitivity = 128,
};
static uint8_t s_color_idx;

typedef struct { uint8_t hue, sat; } swatch_t;
static const swatch_t PALETTE[] = {
    {0,255}, {18,255}, {43,255}, {85,255}, {128,255},
    {170,255}, {192,255}, {225,255}, {0,0} /* trắng */
};
#define N_PAL (sizeof(PALETTE) / sizeof(PALETTE[0]))

void settings_init(void)
{
    s_mtx = xSemaphoreCreateMutex();      /* mutex có priority inheritance (chương 8.3.3) */
    configASSERT(s_mtx);
}

/* Giữ mutex rất ngắn: chỉ copy struct. Timeout để không bao giờ block vô hạn. */
bool settings_get(app_settings_t *out)
{
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    *out = s_cfg;
    xSemaphoreGive(s_mtx);
    return true;
}

void settings_apply(const app_settings_t *in)
{
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(50)) != pdTRUE) return;
    s_cfg = *in;
    if (s_cfg.mode >= MODE_COUNT) s_cfg.mode = MODE_MUSIC;
    xSemaphoreGive(s_mtx);
}

void settings_next_color(void)
{
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(50)) != pdTRUE) return;
    s_color_idx = (s_color_idx + 1) % N_PAL;
    s_cfg.hue = PALETTE[s_color_idx].hue;
    s_cfg.sat = PALETTE[s_color_idx].sat;
    xSemaphoreGive(s_mtx);
    xEventGroupSetBits(g_evt, BIT_CFG_CHANGED);
}

void settings_toggle_power(void)
{
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(50)) != pdTRUE) return;
    s_cfg.power = !s_cfg.power;
    xSemaphoreGive(s_mtx);
    xEventGroupSetBits(g_evt, BIT_CFG_CHANGED);
}