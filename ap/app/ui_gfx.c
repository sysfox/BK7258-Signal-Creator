#include "ui_gfx.h"
#include "font8x16.h"

#include <string.h>
#include <stdlib.h>
#include <os/mem.h>
#include <components/log.h>

#define TAG "ui_gfx"
#define FB_BYTES ((size_t)ST7789_WIDTH * (size_t)ST7789_HEIGHT * 2U)

static uint8_t *s_fb = NULL;

/* Crisp 5x7 micro bitmap font for ASCII 0x20..0x5F (lowercase mapped to upper) */
static const uint8_t s_font5x7[][5] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00 }, /*   */
    { 0x00, 0x00, 0x5F, 0x00, 0x00 }, /* ! */
    { 0x00, 0x07, 0x00, 0x07, 0x00 }, /* " */
    { 0x14, 0x7F, 0x14, 0x7F, 0x14 }, /* # */
    { 0x24, 0x2A, 0x7F, 0x2A, 0x12 }, /* $ */
    { 0x23, 0x13, 0x08, 0x64, 0x62 }, /* % */
    { 0x36, 0x49, 0x55, 0x22, 0x50 }, /* & */
    { 0x00, 0x05, 0x03, 0x00, 0x00 }, /* ' */
    { 0x00, 0x1C, 0x22, 0x41, 0x00 }, /* ( */
    { 0x00, 0x41, 0x22, 0x1C, 0x00 }, /* ) */
    { 0x14, 0x08, 0x3E, 0x08, 0x14 }, /* * */
    { 0x08, 0x08, 0x3E, 0x08, 0x08 }, /* + */
    { 0x00, 0x50, 0x30, 0x00, 0x00 }, /* , */
    { 0x08, 0x08, 0x08, 0x08, 0x08 }, /* - */
    { 0x00, 0x60, 0x60, 0x00, 0x00 }, /* . */
    { 0x20, 0x10, 0x08, 0x04, 0x02 }, /* / */
    { 0x3E, 0x51, 0x49, 0x45, 0x3E }, /* 0 */
    { 0x00, 0x42, 0x7F, 0x40, 0x00 }, /* 1 */
    { 0x42, 0x61, 0x51, 0x49, 0x46 }, /* 2 */
    { 0x21, 0x41, 0x45, 0x4B, 0x31 }, /* 3 */
    { 0x18, 0x14, 0x12, 0x7F, 0x10 }, /* 4 */
    { 0x27, 0x45, 0x45, 0x45, 0x39 }, /* 5 */
    { 0x3C, 0x4A, 0x49, 0x49, 0x30 }, /* 6 */
    { 0x01, 0x71, 0x09, 0x05, 0x03 }, /* 7 */
    { 0x36, 0x49, 0x49, 0x49, 0x36 }, /* 8 */
    { 0x06, 0x49, 0x49, 0x29, 0x1E }, /* 9 */
    { 0x00, 0x36, 0x36, 0x00, 0x00 }, /* : */
    { 0x00, 0x56, 0x36, 0x00, 0x00 }, /* ; */
    { 0x08, 0x14, 0x22, 0x41, 0x00 }, /* < */
    { 0x14, 0x14, 0x14, 0x14, 0x14 }, /* = */
    { 0x00, 0x41, 0x22, 0x14, 0x08 }, /* > */
    { 0x02, 0x01, 0x51, 0x09, 0x06 }, /* ? */
    { 0x32, 0x49, 0x79, 0x41, 0x3E }, /* @ */
    { 0x7E, 0x11, 0x11, 0x11, 0x7E }, /* A */
    { 0x7F, 0x49, 0x49, 0x49, 0x36 }, /* B */
    { 0x3E, 0x41, 0x41, 0x41, 0x22 }, /* C */
    { 0x7F, 0x41, 0x41, 0x22, 0x1C }, /* D */
    { 0x7F, 0x49, 0x49, 0x49, 0x41 }, /* E */
    { 0x7F, 0x09, 0x09, 0x09, 0x01 }, /* F */
    { 0x3E, 0x41, 0x49, 0x49, 0x7A }, /* G */
    { 0x7F, 0x08, 0x08, 0x08, 0x7F }, /* H */
    { 0x00, 0x41, 0x7F, 0x41, 0x00 }, /* I */
    { 0x20, 0x40, 0x41, 0x3F, 0x01 }, /* J */
    { 0x7F, 0x08, 0x14, 0x22, 0x41 }, /* K */
    { 0x7F, 0x40, 0x40, 0x40, 0x40 }, /* L */
    { 0x7F, 0x02, 0x0C, 0x02, 0x7F }, /* M */
    { 0x7F, 0x04, 0x08, 0x10, 0x7F }, /* N */
    { 0x3E, 0x41, 0x41, 0x41, 0x3E }, /* O */
    { 0x7F, 0x09, 0x09, 0x09, 0x06 }, /* P */
    { 0x3E, 0x41, 0x51, 0x21, 0x5E }, /* Q */
    { 0x7F, 0x09, 0x19, 0x29, 0x46 }, /* R */
    { 0x46, 0x49, 0x49, 0x49, 0x31 }, /* S */
    { 0x01, 0x01, 0x7F, 0x01, 0x01 }, /* T */
    { 0x3F, 0x40, 0x40, 0x40, 0x3F }, /* U */
    { 0x1F, 0x20, 0x40, 0x20, 0x1F }, /* V */
    { 0x3F, 0x40, 0x38, 0x40, 0x3F }, /* W */
    { 0x63, 0x14, 0x08, 0x14, 0x63 }, /* X */
    { 0x07, 0x08, 0x70, 0x08, 0x07 }, /* Y */
    { 0x61, 0x51, 0x49, 0x45, 0x43 }, /* Z */
    { 0x00, 0x7F, 0x41, 0x41, 0x00 }, /* [ */
    { 0x02, 0x04, 0x08, 0x10, 0x20 }, /* \ */
    { 0x00, 0x41, 0x41, 0x7F, 0x00 }, /* ] */
    { 0x04, 0x02, 0x01, 0x02, 0x04 }, /* ^ */
    { 0x40, 0x40, 0x40, 0x40, 0x40 }, /* _ */
};

/*
 * Bold geometric 10x18 tabular digits ('0'..'9') stored as 18 rows of 10-bit masks.
 * Clean rounded-corner modern instrument numerals for frequency readout.
 */
static const uint16_t s_hero_digits[10][18] = {
    /* 0 */
    { 0x0F0, 0x1F8, 0x3FC, 0x30C, 0x30C, 0x30C, 0x30C, 0x31C, 0x33C, 0x36C, 0x3CC, 0x38C, 0x30C, 0x30C, 0x30C, 0x3FC, 0x1F8, 0x0F0 },
    /* 1 */
    { 0x030, 0x070, 0x0F0, 0x1F0, 0x330, 0x030, 0x030, 0x030, 0x030, 0x030, 0x030, 0x030, 0x030, 0x030, 0x030, 0x3FC, 0x3FC, 0x3FC },
    /* 2 */
    { 0x0F0, 0x1F8, 0x3FC, 0x30C, 0x30C, 0x00C, 0x00C, 0x018, 0x030, 0x060, 0x0C0, 0x180, 0x300, 0x300, 0x300, 0x3FC, 0x3FC, 0x3FC },
    /* 3 */
    { 0x0F0, 0x1F8, 0x3FC, 0x30C, 0x00C, 0x00C, 0x00C, 0x038, 0x0F0, 0x0F0, 0x018, 0x00C, 0x00C, 0x00C, 0x30C, 0x3FC, 0x1F8, 0x0F0 },
    /* 4 */
    { 0x018, 0x038, 0x078, 0x0D8, 0x198, 0x198, 0x318, 0x318, 0x318, 0x318, 0x3FC, 0x3FC, 0x3FC, 0x018, 0x018, 0x018, 0x018, 0x018 },
    /* 5 */
    { 0x3FC, 0x3FC, 0x3FC, 0x300, 0x300, 0x300, 0x300, 0x3F0, 0x3F8, 0x01C, 0x00C, 0x00C, 0x00C, 0x00C, 0x30C, 0x3FC, 0x1F8, 0x0F0 },
    /* 6 */
    { 0x0F0, 0x1F8, 0x3FC, 0x30C, 0x300, 0x300, 0x300, 0x3F0, 0x3F8, 0x31C, 0x30C, 0x30C, 0x30C, 0x30C, 0x30C, 0x3FC, 0x1F8, 0x0F0 },
    /* 7 */
    { 0x3FC, 0x3FC, 0x3FC, 0x00C, 0x00C, 0x018, 0x018, 0x030, 0x030, 0x060, 0x060, 0x0C0, 0x0C0, 0x0C0, 0x0C0, 0x0C0, 0x0C0, 0x0C0 },
    /* 8 */
    { 0x0F0, 0x1F8, 0x3FC, 0x30C, 0x30C, 0x30C, 0x30C, 0x1F8, 0x0F0, 0x1F8, 0x30C, 0x30C, 0x30C, 0x30C, 0x30C, 0x3FC, 0x1F8, 0x0F0 },
    /* 9 */
    { 0x0F0, 0x1F8, 0x3FC, 0x30C, 0x30C, 0x30C, 0x30C, 0x31C, 0x1FC, 0x0FC, 0x00C, 0x00C, 0x00C, 0x00C, 0x30C, 0x3FC, 0x1F8, 0x0F0 },
};

static inline void fb_put_raw(int16_t x, int16_t y, uint8_t hi, uint8_t lo)
{
    size_t idx = ((size_t)y * ST7789_WIDTH + (size_t)x) * 2U;
    s_fb[idx]     = hi;
    s_fb[idx + 1] = lo;
}

static inline uint16_t fb_get_raw(int16_t x, int16_t y)
{
    size_t idx = ((size_t)y * ST7789_WIDTH + (size_t)x) * 2U;
    return (uint16_t)(((uint16_t)s_fb[idx] << 8) | s_fb[idx + 1]);
}

bk_err_t ui_gfx_init(uint16_t clear_color)
{
    if (!s_fb) {
        s_fb = (uint8_t *)psram_malloc(FB_BYTES);
        if (!s_fb) {
            BK_LOGE(TAG, "psram_malloc(%u) failed!\r\n", (unsigned)FB_BYTES);
            return BK_ERR_NO_MEM;
        }
    }

    ui_gfx_fill_rect(0, 0, ST7789_WIDTH, ST7789_HEIGHT, clear_color);
    return BK_OK;
}

void ui_gfx_flush_band(uint16_t y, uint16_t h)
{
    if (!s_fb || y >= ST7789_HEIGHT || h == 0U) {
        return;
    }
    if ((uint32_t)y + h > ST7789_HEIGHT) {
        h = (uint16_t)(ST7789_HEIGHT - y);
    }
    const uint8_t *ptr = s_fb + ((size_t)y * ST7789_WIDTH * 2U);
    st7789_blit_rgb565_be(0, y, ST7789_WIDTH, h, ptr);
}

void ui_gfx_flush_all(void)
{
    ui_gfx_flush_band(0, ST7789_HEIGHT);
}

uint16_t ui_gfx_blend(uint16_t fg, uint16_t bg, uint8_t alpha)
{
    if (alpha == 0U) {
        return bg;
    }
    if (alpha == 255U) {
        return fg;
    }

    uint32_t fg_r = (fg >> 11) & 0x1FU;
    uint32_t fg_g = (fg >> 5) & 0x3FU;
    uint32_t fg_b = fg & 0x1FU;

    uint32_t bg_r = (bg >> 11) & 0x1FU;
    uint32_t bg_g = (bg >> 5) & 0x3FU;
    uint32_t bg_b = bg & 0x1FU;

    uint32_t inv = 255U - alpha;
    uint32_t r = (fg_r * alpha + bg_r * inv + 127U) / 255U;
    uint32_t g = (fg_g * alpha + bg_g * inv + 127U) / 255U;
    uint32_t b = (fg_b * alpha + bg_b * inv + 127U) / 255U;

    return (uint16_t)((r << 11) | (g << 5) | b);
}

void ui_gfx_pixel(int16_t x, int16_t y, uint16_t color)
{
    if (!s_fb || x < 0 || y < 0 || x >= ST7789_WIDTH || y >= ST7789_HEIGHT) {
        return;
    }
    fb_put_raw(x, y, (uint8_t)(color >> 8), (uint8_t)(color & 0xFFU));
}

void ui_gfx_pixel_alpha(int16_t x, int16_t y, uint16_t color, uint8_t alpha)
{
    if (!s_fb || x < 0 || y < 0 || x >= ST7789_WIDTH || y >= ST7789_HEIGHT) {
        return;
    }
    if (alpha == 255U) {
        fb_put_raw(x, y, (uint8_t)(color >> 8), (uint8_t)(color & 0xFFU));
        return;
    }
    if (alpha == 0U) {
        return;
    }
    uint16_t bg = fb_get_raw(x, y);
    uint16_t blended = ui_gfx_blend(color, bg, alpha);
    fb_put_raw(x, y, (uint8_t)(blended >> 8), (uint8_t)(blended & 0xFFU));
}

void ui_gfx_hline(int16_t x, int16_t y, int16_t w, uint16_t color)
{
    if (!s_fb || y < 0 || y >= ST7789_HEIGHT || w <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (x + w > ST7789_WIDTH) {
        w = ST7789_WIDTH - x;
    }
    if (w <= 0) {
        return;
    }

    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFFU);
    uint8_t *p = s_fb + ((size_t)y * ST7789_WIDTH + (size_t)x) * 2U;
    for (int16_t i = 0; i < w; i++) {
        p[0] = hi;
        p[1] = lo;
        p += 2;
    }
}

void ui_gfx_vline(int16_t x, int16_t y, int16_t h, uint16_t color)
{
    if (!s_fb || x < 0 || x >= ST7789_WIDTH || h <= 0) {
        return;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (y + h > ST7789_HEIGHT) {
        h = ST7789_HEIGHT - y;
    }
    if (h <= 0) {
        return;
    }

    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFFU);
    uint8_t *p = s_fb + ((size_t)y * ST7789_WIDTH + (size_t)x) * 2U;
    size_t stride = (size_t)ST7789_WIDTH * 2U;
    for (int16_t i = 0; i < h; i++) {
        p[0] = hi;
        p[1] = lo;
        p += stride;
    }
}

void ui_gfx_dashed_hline(int16_t x, int16_t y, int16_t w, uint16_t color, uint8_t dash, uint8_t gap)
{
    uint8_t period = (uint8_t)(dash + gap);
    if (period == 0U) {
        return;
    }
    for (int16_t i = 0; i < w; i++) {
        if ((i % period) < dash) {
            ui_gfx_pixel((int16_t)(x + i), y, color);
        }
    }
}

void ui_gfx_dashed_vline(int16_t x, int16_t y, int16_t h, uint16_t color, uint8_t dash, uint8_t gap)
{
    uint8_t period = (uint8_t)(dash + gap);
    if (period == 0U) {
        return;
    }
    for (int16_t i = 0; i < h; i++) {
        if ((i % period) < dash) {
            ui_gfx_pixel(x, (int16_t)(y + i), color);
        }
    }
}

void ui_gfx_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    if (!s_fb || w <= 0 || h <= 0) {
        return;
    }
    for (int16_t row = 0; row < h; row++) {
        ui_gfx_hline(x, (int16_t)(y + row), w, color);
    }
}

void ui_gfx_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    ui_gfx_hline(x, y, w, color);
    if (h > 1) {
        ui_gfx_hline(x, (int16_t)(y + h - 1), w, color);
    }
    if (h > 2) {
        ui_gfx_vline(x, (int16_t)(y + 1), (int16_t)(h - 2), color);
        if (w > 1) {
            ui_gfx_vline((int16_t)(x + w - 1), (int16_t)(y + 1), (int16_t)(h - 2), color);
        }
    }
}

static void draw_corner_spans(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color)
{
    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t dx = 0;
    int16_t dy = r;

    int16_t cx_l = x + r;
    int16_t cx_r = x + w - 1 - r;
    int16_t cy_t = y + r;
    int16_t cy_b = y + h - 1 - r;

    while (dx <= dy) {
        int16_t span_a = (cx_r + dx) - (cx_l - dx) + 1;
        ui_gfx_hline((int16_t)(cx_l - dx), (int16_t)(cy_t - dy), span_a, color);
        ui_gfx_hline((int16_t)(cx_l - dx), (int16_t)(cy_b + dy), span_a, color);

        int16_t span_b = (cx_r + dy) - (cx_l - dy) + 1;
        ui_gfx_hline((int16_t)(cx_l - dy), (int16_t)(cy_t - dx), span_b, color);
        ui_gfx_hline((int16_t)(cx_l - dy), (int16_t)(cy_b + dx), span_b, color);

        if (f >= 0) {
            dy--;
            ddF_y += 2;
            f += ddF_y;
        }
        dx++;
        ddF_x += 2;
        f += ddF_x;
    }
}

void ui_gfx_fill_rrect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (r <= 0) {
        ui_gfx_fill_rect(x, y, w, h, color);
        return;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }

    ui_gfx_fill_rect(x, (int16_t)(y + r), w, (int16_t)(h - 2 * r), color);
    draw_corner_spans(x, y, w, h, r, color);
}

void ui_gfx_draw_rrect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (r <= 0) {
        ui_gfx_draw_rect(x, y, w, h, color);
        return;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }

    ui_gfx_hline((int16_t)(x + r), y, (int16_t)(w - 2 * r), color);
    ui_gfx_hline((int16_t)(x + r), (int16_t)(y + h - 1), (int16_t)(w - 2 * r), color);
    ui_gfx_vline(x, (int16_t)(y + r), (int16_t)(h - 2 * r), color);
    ui_gfx_vline((int16_t)(x + w - 1), (int16_t)(y + r), (int16_t)(h - 2 * r), color);

    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t dx = 0;
    int16_t dy = r;

    int16_t cx_l = x + r;
    int16_t cx_r = x + w - 1 - r;
    int16_t cy_t = y + r;
    int16_t cy_b = y + h - 1 - r;

    while (dx <= dy) {
        ui_gfx_pixel((int16_t)(cx_l - dx), (int16_t)(cy_t - dy), color);
        ui_gfx_pixel((int16_t)(cx_l - dy), (int16_t)(cy_t - dx), color);
        ui_gfx_pixel((int16_t)(cx_r + dx), (int16_t)(cy_t - dy), color);
        ui_gfx_pixel((int16_t)(cx_r + dy), (int16_t)(cy_t - dx), color);
        ui_gfx_pixel((int16_t)(cx_l - dx), (int16_t)(cy_b + dy), color);
        ui_gfx_pixel((int16_t)(cx_l - dy), (int16_t)(cy_b + dx), color);
        ui_gfx_pixel((int16_t)(cx_r + dx), (int16_t)(cy_b + dy), color);
        ui_gfx_pixel((int16_t)(cx_r + dy), (int16_t)(cy_b + dx), color);

        if (f >= 0) {
            dy--;
            ddF_y += 2;
            f += ddF_y;
        }
        dx++;
        ddF_x += 2;
        f += ddF_x;
    }
}

void ui_gfx_draw_rrect_thick(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint8_t thick, uint16_t color)
{
    for (uint8_t i = 0; i < thick; i++) {
        int16_t ir = (r > (int16_t)i) ? (int16_t)(r - i) : 0;
        ui_gfx_draw_rrect((int16_t)(x + i), (int16_t)(y + i),
                          (int16_t)(w - 2 * i), (int16_t)(h - 2 * i), ir, color);
    }
}

void ui_gfx_fill_circle(int16_t cx, int16_t cy, int16_t r, uint16_t color)
{
    if (r <= 0) {
        ui_gfx_pixel(cx, cy, color);
        return;
    }
    for (int16_t dy = -r; dy <= r; dy++) {
        for (int16_t dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r + r) {
                ui_gfx_pixel((int16_t)(cx + dx), (int16_t)(cy + dy), color);
            }
        }
    }
}

void ui_gfx_draw_degree_sym(int16_t x, int16_t y, uint16_t color)
{
    ui_gfx_pixel((int16_t)(x + 1), y, color);
    ui_gfx_pixel(x, (int16_t)(y + 1), color);
    ui_gfx_pixel((int16_t)(x + 2), (int16_t)(y + 1), color);
    ui_gfx_pixel((int16_t)(x + 1), (int16_t)(y + 2), color);
}

void ui_gfx_draw_line_aa(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color, uint8_t alpha)
{
    int16_t dx = abs(x1 - x0);
    int16_t sx = (x0 < x1) ? 1 : -1;
    int16_t dy = -abs(y1 - y0);
    int16_t sy = (y0 < y1) ? 1 : -1;
    int16_t err = dx + dy;

    for (;;) {
        ui_gfx_pixel_alpha(x0, y0, color, alpha);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int16_t e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void ui_gfx_draw_line_thick(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color)
{
    int16_t dx = abs(x1 - x0);
    int16_t sx = (x0 < x1) ? 1 : -1;
    int16_t dy = -abs(y1 - y0);
    int16_t sy = (y0 < y1) ? 1 : -1;
    int16_t err = dx + dy;

    for (;;) {
        ui_gfx_pixel(x0, y0, color);
        ui_gfx_pixel(x0, (int16_t)(y0 + 1), color);
        ui_gfx_pixel_alpha(x0, (int16_t)(y0 - 1), color, 80);
        ui_gfx_pixel_alpha(x0, (int16_t)(y0 + 2), color, 80);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int16_t e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void ui_gfx_text_micro(int16_t x, int16_t y, const char *str, uint16_t fg)
{
    if (!str) {
        return;
    }
    int16_t cx = x;
    while (*str) {
        char ch = *str++;
        if (ch >= 'a' && ch <= 'z') {
            ch = (char)(ch - ('a' - 'A'));
        }
        if (ch < 0x20 || ch > 0x5F) {
            ch = ' ';
        }
        const uint8_t *cols = s_font5x7[(uint8_t)(ch - 0x20)];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (1U << row)) {
                    ui_gfx_pixel((int16_t)(cx + col), (int16_t)(y + row), fg);
                }
            }
        }
        cx += 6;
    }
}

int16_t ui_gfx_micro_width(const char *str)
{
    if (!str || !*str) {
        return 0;
    }
    return (int16_t)(strlen(str) * 6U - 1U);
}

void ui_gfx_text_8x16(int16_t x, int16_t y, const char *str, uint16_t fg)
{
    if (!str) {
        return;
    }
    int16_t cx = x;
    while (*str) {
        char ch = *str++;
        uint8_t idx = (ch >= 0x20 && ch <= 0x7E) ? (uint8_t)(ch - 0x20) : 0U;
        const uint8_t *glyph = s_font8x16[idx];
        for (int row = 0; row < 16; row++) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; col++) {
                if (bits & (0x80U >> col)) {
                    ui_gfx_pixel((int16_t)(cx + col), (int16_t)(y + row), fg);
                }
            }
        }
        cx += 8;
    }
}

void ui_gfx_hero_char(int16_t x, int16_t y, char ch, uint16_t fg)
{
    if (ch >= '0' && ch <= '9') {
        const uint16_t *rows = s_hero_digits[(uint8_t)(ch - '0')];
        for (int row = 0; row < 18; row++) {
            uint16_t bits = rows[row];
            for (int col = 0; col < 10; col++) {
                if (bits & (0x200U >> col)) {
                    ui_gfx_pixel((int16_t)(x + col), (int16_t)(y + row), fg);
                }
            }
        }
    } else if (ch == ',') {
        ui_gfx_fill_rect((int16_t)(x + 1), (int16_t)(y + 14), 2, 3, fg);
        ui_gfx_pixel(x, (int16_t)(y + 17), fg);
        ui_gfx_pixel((int16_t)(x + 1), (int16_t)(y + 17), fg);
    } else if (ch == '.') {
        ui_gfx_fill_rect((int16_t)(x + 1), (int16_t)(y + 15), 2, 3, fg);
    }
}

void ui_gfx_draw_wave_icon(int16_t x, int16_t y, int16_t w, int16_t h, ui_wave_icon_t wave, uint16_t color)
{
    if (w < 8 || h < 6) {
        return;
    }
    int16_t mid_y = (int16_t)(y + h / 2);
    int16_t amp = (int16_t)((h - 2) / 2);

    if (wave == UI_WAVE_SQUARE) {
        int16_t q1 = (int16_t)(x + w / 4);
        int16_t mid_x = (int16_t)(x + w / 2);
        int16_t q3 = (int16_t)(x + (3 * w) / 4);
        int16_t top_y = (int16_t)(mid_y - amp);
        int16_t bot_y = (int16_t)(mid_y + amp);
        ui_gfx_vline(x, top_y, (int16_t)(mid_y - top_y + 1), color);
        ui_gfx_hline(x, top_y, (int16_t)(mid_x - x + 1), color);
        ui_gfx_vline(mid_x, top_y, (int16_t)(bot_y - top_y + 1), color);
        ui_gfx_hline(mid_x, bot_y, (int16_t)(x + w - 1 - mid_x + 1), color);
        ui_gfx_vline((int16_t)(x + w - 1), mid_y, (int16_t)(bot_y - mid_y + 1), color);
        (void)q1;
        (void)q3;
    } else if (wave == UI_WAVE_TRIANGLE) {
        int16_t p1 = (int16_t)(x + w / 4);
        int16_t p2 = (int16_t)(x + (3 * w) / 4);
        int16_t top_y = (int16_t)(mid_y - amp);
        int16_t bot_y = (int16_t)(mid_y + amp);
        ui_gfx_draw_line_aa(x, mid_y, p1, top_y, color, 255);
        ui_gfx_draw_line_aa(p1, top_y, p2, bot_y, color, 255);
        ui_gfx_draw_line_aa(p2, bot_y, (int16_t)(x + w - 1), mid_y, color, 255);
    } else {
        /* Smooth sine lookup across 16 samples */
        static const int8_t sin_lut[17] = {
            0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38, 0
        };
        int16_t prev_x = x;
        int16_t prev_y = mid_y;
        for (int i = 1; i <= 16; i++) {
            int16_t nx = (int16_t)(x + (i * (w - 1)) / 16);
            int16_t ny = (int16_t)(mid_y - (sin_lut[i] * amp) / 100);
            ui_gfx_draw_line_aa(prev_x, prev_y, nx, ny, color, 255);
            prev_x = nx;
            prev_y = ny;
        }
    }
}
