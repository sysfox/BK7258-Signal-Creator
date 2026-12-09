#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ST7789_WIDTH    320
#define ST7789_HEIGHT   240

/* RGB565 color helper */
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

#define COLOR_BG        RGB565(11, 15, 25)     /* #0B0F19 */
#define COLOR_CARD      RGB565(20, 27, 45)     /* #141B2D */
#define COLOR_HEADER    RGB565(25, 36, 62)     /* #19243E */
#define COLOR_BORDER    RGB565(48, 65, 102)    /* #304166 */
#define COLOR_TEXT      RGB565(235, 242, 255)  /* #EBF2FF */
#define COLOR_MUTED     RGB565(140, 155, 185)  /* #8C9BB9 */
#define COLOR_ACCENT    RGB565(56, 189, 248)   /* #38BDF8 */
#define COLOR_GREEN     RGB565(34, 197, 94)    /* #22C55E */
#define COLOR_GREEN_BG  RGB565(15, 60, 35)
#define COLOR_AMBER     RGB565(251, 191, 36)   /* #FBBF24 */
#define COLOR_AMBER_BG  RGB565(75, 50, 12)
#define COLOR_RED       RGB565(248, 113, 113)  /* #F87171 */
#define COLOR_WAIT_BG   RGB565(38, 48, 74)

bk_err_t st7789_init(uint16_t bg_color);
void st7789_backlight_set(bool on);

void st7789_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void st7789_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void st7789_draw_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void st7789_blit_rgb565_be(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint8_t *rgb565_be);

void st7789_draw_char(uint16_t x, uint16_t y, char ch, uint16_t fg, uint16_t bg);
void st7789_draw_text(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);
void st7789_draw_badge(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                       const char *str, uint16_t fg, uint16_t bg, uint16_t border);

#ifdef __cplusplus
}
#endif
