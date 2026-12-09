#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <common/bk_err.h>
#include "st7789_spi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Design tokens for Signal Generator UI (RGB565) */
#define UI_COLOR_BG             RGB565(9, 13, 22)     /* #090D16 */
#define UI_COLOR_CHROME         RGB565(15, 22, 36)    /* #0F1624 */
#define UI_COLOR_CARD           RGB565(18, 26, 43)    /* #121A2B */
#define UI_COLOR_CARD_ACTIVE    RGB565(22, 33, 56)    /* #162138 */
#define UI_COLOR_CARD_DIM       RGB565(14, 20, 34)    /* #0E1422 */
#define UI_COLOR_SCOPE_BG       RGB565(7, 11, 18)     /* #070B12 */
#define UI_COLOR_SCOPE_GRID     RGB565(22, 34, 56)    /* #162238 */
#define UI_COLOR_SCOPE_AXIS     RGB565(36, 56, 90)    /* #24385A */
#define UI_COLOR_BORDER         RGB565(38, 53, 84)    /* #263554 */
#define UI_COLOR_PILL_BG        RGB565(26, 37, 61)    /* #1A253D */

#define UI_COLOR_TEXT           RGB565(241, 245, 249) /* #F1F5F9 */
#define UI_COLOR_TEXT_DIM       RGB565(126, 145, 179) /* #7E91B3 */
#define UI_COLOR_TEXT_GHOST     RGB565(56, 74, 108)   /* #384A6C */

#define UI_COLOR_CH1            RGB565(56, 189, 248)  /* #38BDF8 Cyan */
#define UI_COLOR_CH1_BG         RGB565(14, 51, 77)    /* #0E334D */
#define UI_COLOR_CH2            RGB565(251, 191, 36)  /* #FBBF24 Amber */
#define UI_COLOR_CH2_BG         RGB565(66, 46, 9)     /* #422E09 */

#define UI_COLOR_GREEN          RGB565(34, 197, 94)   /* #22C55E */
#define UI_COLOR_GREEN_BG       RGB565(15, 61, 34)    /* #0F3D22 */
#define UI_COLOR_SLATE          RGB565(100, 116, 139) /* #64748B */
#define UI_COLOR_SLATE_BG       RGB565(30, 41, 59)    /* #1E293B */
#define UI_COLOR_RED            RGB565(248, 113, 113) /* #F87171 */

typedef enum {
    UI_WAVE_SINE = 0,
    UI_WAVE_TRIANGLE,
    UI_WAVE_SQUARE,
} ui_wave_icon_t;

bk_err_t ui_gfx_init(uint16_t clear_color);
void ui_gfx_flush_band(uint16_t y, uint16_t h);
void ui_gfx_flush_all(void);

uint16_t ui_gfx_blend(uint16_t fg, uint16_t bg, uint8_t alpha);

void ui_gfx_pixel(int16_t x, int16_t y, uint16_t color);
void ui_gfx_pixel_alpha(int16_t x, int16_t y, uint16_t color, uint8_t alpha);
void ui_gfx_hline(int16_t x, int16_t y, int16_t w, uint16_t color);
void ui_gfx_vline(int16_t x, int16_t y, int16_t h, uint16_t color);
void ui_gfx_dashed_hline(int16_t x, int16_t y, int16_t w, uint16_t color, uint8_t dash, uint8_t gap);
void ui_gfx_dashed_vline(int16_t x, int16_t y, int16_t h, uint16_t color, uint8_t dash, uint8_t gap);

void ui_gfx_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void ui_gfx_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void ui_gfx_fill_rrect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);
void ui_gfx_draw_rrect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);
void ui_gfx_draw_rrect_thick(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint8_t thick, uint16_t color);
void ui_gfx_fill_circle(int16_t cx, int16_t cy, int16_t r, uint16_t color);
void ui_gfx_draw_degree_sym(int16_t x, int16_t y, uint16_t color);

void ui_gfx_draw_line_aa(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color, uint8_t alpha);
void ui_gfx_draw_line_thick(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);

void ui_gfx_text_micro(int16_t x, int16_t y, const char *str, uint16_t fg);
void ui_gfx_text_8x16(int16_t x, int16_t y, const char *str, uint16_t fg);
void ui_gfx_hero_char(int16_t x, int16_t y, char ch, uint16_t fg);
int16_t ui_gfx_micro_width(const char *str);

void ui_gfx_draw_wave_icon(int16_t x, int16_t y, int16_t w, int16_t h, ui_wave_icon_t wave, uint16_t color);

#ifdef __cplusplus
}
#endif
