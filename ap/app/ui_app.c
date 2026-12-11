#include "ui_app.h"
#include "ui_gfx.h"
#include "st7789_spi.h"
#include "input_monitor.h"
#include "ad9833.h"
#include "mcp4725.h"
#include "ble_gatt_uart.h"

#include <stdio.h>
#include <string.h>
#include <os/os.h>
#include <modules/pm.h>
#include <driver/pwr_clk.h>
#include <components/log.h>

#define TAG "ui_app"

/* Dirty band flags aligned to horizontal screen sections */
#define DIRTY_TOP       (1U << 0)
#define DIRTY_SCOPE     (1U << 1)
#define DIRTY_CARDS     (1U << 2)
#define DIRTY_FOOT      (1U << 3)
#define DIRTY_ALL       (DIRTY_TOP | DIRTY_SCOPE | DIRTY_CARDS | DIRTY_FOOT)

/* Band geometry */
#define BAND_TOP_Y      0U
#define BAND_TOP_H      25U
#define BAND_SCOPE_Y    25U
#define BAND_SCOPE_H    90U
#define BAND_CARDS_Y    115U
#define BAND_CARDS_H    100U
#define BAND_FOOT_Y     215U
#define BAND_FOOT_H     25U

typedef enum {
    PARAM_FREQ = 0,
    PARAM_GAIN,
    PARAM_PHASE,
    PARAM_WAVE,
    PARAM_MAX
} ui_param_t;

typedef struct {
    ad9833_wave_t wave;
    uint32_t freq_hz;
    uint16_t phase_deg;
    uint8_t gain_pct;
    bool enabled;
} sig_chan_t;

typedef struct {
    sig_chan_t ch[AD9833_CH_MAX];
    ad9833_chan_t active_ch;
    ui_param_t active_param;
    uint8_t freq_step_idx;
    bool btn_down[BTN_ID_MAX];
    bool heartbeat;
} sig_ui_state_t;

static const uint32_t s_freq_steps[] = {
    1UL, 10UL, 100UL, 1000UL, 10000UL, 100000UL, 1000000UL
};
static const char *s_step_labels[] = {
    "+1Hz", "+10Hz", "+100Hz", "+1kHz", "+10kHz", "+100kHz", "+1MHz"
};
#define FREQ_STEP_COUNT (sizeof(s_freq_steps) / sizeof(s_freq_steps[0]))

static const char *s_wave_short[AD9833_WAVE_MAX] = { "SIN", "TRI", "SQR" };
static const char *s_wave_full[AD9833_WAVE_MAX]  = { "SINE", "TRIANGLE", "SQUARE" };

/* 256-point Q14 sine lookup table (16384 = +1.0) */
static const int16_t s_sin_q14[256] = {
        0,   402,   804,  1205,  1606,  2006,  2404,  2801,
     3196,  3590,  3981,  4370,  4756,  5139,  5520,  5897,
     6270,  6639,  7005,  7366,  7723,  8076,  8423,  8765,
     9102,  9434,  9760, 10080, 10394, 10702, 11003, 11297,
    11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395,
    13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986,
    16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
    16384, 16379, 16364, 16340, 16305, 16261, 16207, 16143,
    16069, 15986, 15893, 15791, 15679, 15557, 15426, 15286,
    15137, 14978, 14811, 14635, 14449, 14256, 14053, 13842,
    13623, 13395, 13160, 12916, 12665, 12406, 12140, 11866,
    11585, 11297, 11003, 10702, 10394, 10080,  9760,  9434,
     9102,  8765,  8423,  8076,  7723,  7366,  7005,  6639,
     6270,  5897,  5520,  5139,  4756,  4370,  3981,  3590,
     3196,  2801,  2404,  2006,  1606,  1205,   804,   402,
        0,  -402,  -804, -1205, -1606, -2006, -2404, -2801,
    -3196, -3590, -3981, -4370, -4756, -5139, -5520, -5897,
    -6270, -6639, -7005, -7366, -7723, -8076, -8423, -8765,
    -9102, -9434, -9760,-10080,-10394,-10702,-11003,-11297,
   -11585,-11866,-12140,-12406,-12665,-12916,-13160,-13395,
   -13623,-13842,-14053,-14256,-14449,-14635,-14811,-14978,
   -15137,-15286,-15426,-15557,-15679,-15791,-15893,-15986,
   -16069,-16143,-16207,-16261,-16305,-16340,-16364,-16379,
   -16384,-16379,-16364,-16340,-16305,-16261,-16207,-16143,
   -16069,-15986,-15893,-15791,-15679,-15557,-15426,-15286,
   -15137,-14978,-14811,-14635,-14449,-14256,-14053,-13842,
   -13623,-13395,-13160,-12916,-12665,-12406,-12140,-11866,
   -11585,-11297,-11003,-10702,-10394,-10080, -9760, -9434,
    -9102, -8765, -8423, -8076, -7723, -7366, -7005, -6639,
    -6270, -5897, -5520, -5139, -4756, -4370, -3981, -3590,
    -3196, -2801, -2404, -2006, -1606, -1205,  -804,  -402,
};

static beken_thread_t s_ui_thread = NULL;
static beken_mutex_t s_state_lock = NULL;
static sig_ui_state_t s_ui;
static volatile uint32_t s_remote_dirty = 0U;
static bool s_hw_ready = false;
static ui_app_state_evt_cb_t s_evt_cb = NULL;

static uint16_t channel_accent(ad9833_chan_t ch)
{
    return (ch == AD9833_CH1) ? UI_COLOR_CH1 : UI_COLOR_CH2;
}

static uint16_t channel_bg_tint(ad9833_chan_t ch)
{
    return (ch == AD9833_CH1) ? UI_COLOR_CH1_BG : UI_COLOR_CH2_BG;
}

static void init_default_state(sig_ui_state_t *ui)
{
    memset(ui, 0, sizeof(*ui));

    ui->ch[AD9833_CH1].wave      = AD9833_WAVE_SINE;
    ui->ch[AD9833_CH1].freq_hz   = 1000UL;
    ui->ch[AD9833_CH1].phase_deg = 0U;
    ui->ch[AD9833_CH1].gain_pct  = 60U;
    ui->ch[AD9833_CH1].enabled   = true;

    ui->ch[AD9833_CH2].wave      = AD9833_WAVE_TRIANGLE;
    ui->ch[AD9833_CH2].freq_hz   = 10000UL;
    ui->ch[AD9833_CH2].phase_deg = 0U;
    ui->ch[AD9833_CH2].gain_pct  = 60U;
    ui->ch[AD9833_CH2].enabled   = true;

    ui->active_ch     = AD9833_CH1;
    ui->active_param  = PARAM_FREQ;
    ui->freq_step_idx = 3U; /* +1kHz */
}

static bk_err_t sync_channel_hw(ad9833_chan_t ch)
{
    const sig_chan_t *c = &s_ui.ch[ch];
    ad9833_config_t dds = {
        .wave      = c->wave,
        .freq_hz   = c->freq_hz,
        .phase_deg = c->phase_deg,
        .enabled   = c->enabled,
    };
    bk_err_t ret = ad9833_apply(ch, &dds);
    bk_err_t dac_ret = mcp4725_set_gain_pct((mcp4725_chan_t)ch, c->gain_pct, c->enabled);
    if (dac_ret != BK_OK) {
        BK_LOGW(TAG, "MCP4725 CH%d write failed (%d)\r\n", (int)ch + 1, dac_ret);
    }
    return ret;
}

static void export_proto_state_locked(sig_proto_state_t *out)
{
    for (int i = 0; i < 2; i++) {
        out->ch[i].freq_hz   = s_ui.ch[i].freq_hz;
        out->ch[i].phase_deg = s_ui.ch[i].phase_deg;
        out->ch[i].wave      = (uint8_t)s_ui.ch[i].wave;
        out->ch[i].gain_pct  = s_ui.ch[i].gain_pct;
        out->ch[i].enabled   = s_ui.ch[i].enabled ? 1U : 0U;
    }
    out->active_ch     = (uint8_t)s_ui.active_ch;
    out->active_param  = (uint8_t)s_ui.active_param;
    out->freq_step_idx = s_ui.freq_step_idx;
    out->flags         = s_hw_ready ? 0x01U : 0x00U;
}

static void clamp_proto_chan(sig_chan_t *dst)
{
    if (dst->freq_hz < AD9833_FREQ_MIN_HZ) {
        dst->freq_hz = AD9833_FREQ_MIN_HZ;
    } else if (dst->freq_hz > AD9833_FREQ_MAX_HZ) {
        dst->freq_hz = AD9833_FREQ_MAX_HZ;
    }
    if (dst->phase_deg > 359U) {
        dst->phase_deg = 359U;
    }
    if (dst->wave >= AD9833_WAVE_MAX) {
        dst->wave = AD9833_WAVE_SINE;
    }
    if (dst->gain_pct > 100U) {
        dst->gain_pct = 100U;
    }
}

static void draw_pill(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r,
                      uint16_t fill, uint16_t border, const char *label, uint16_t fg, bool micro)
{
    ui_gfx_fill_rrect(x, y, w, h, r, fill);
    if (border != fill) {
        ui_gfx_draw_rrect(x, y, w, h, r, border);
    }
    if (label && *label) {
        if (micro) {
            int16_t tw = ui_gfx_micro_width(label);
            int16_t tx = (int16_t)(x + (w - tw) / 2);
            int16_t ty = (int16_t)(y + (h - 7) / 2);
            ui_gfx_text_micro(tx, ty, label, fg);
        } else {
            int16_t tw = (int16_t)(strlen(label) * 8U);
            int16_t tx = (int16_t)(x + (w - tw) / 2);
            int16_t ty = (int16_t)(y + (h - 16) / 2);
            ui_gfx_text_8x16(tx, ty, label, fg);
        }
    }
}

static void render_top_bar(void)
{
    ui_gfx_fill_rect(0, 0, ST7789_WIDTH, 24, UI_COLOR_CHROME);
    ui_gfx_hline(0, 24, ST7789_WIDTH, UI_COLOR_BORDER);

    /* Instrument wordmark */
    ui_gfx_text_8x16(8, 4, "SIGNAL GEN", UI_COLOR_TEXT);

    /* Dual-channel live LEDs */
    bool c1 = s_ui.ch[AD9833_CH1].enabled;
    bool c2 = s_ui.ch[AD9833_CH2].enabled;
    uint16_t dot1 = c1 ? (s_ui.heartbeat ? UI_COLOR_CH1 : ui_gfx_blend(UI_COLOR_CH1, UI_COLOR_CHROME, 180))
                       : UI_COLOR_TEXT_GHOST;
    uint16_t dot2 = c2 ? (s_ui.heartbeat ? UI_COLOR_CH2 : ui_gfx_blend(UI_COLOR_CH2, UI_COLOR_CHROME, 180))
                       : UI_COLOR_TEXT_GHOST;

    ui_gfx_fill_circle(100, 12, 3, dot1);
    ui_gfx_text_micro(106, 9, "1", c1 ? UI_COLOR_CH1 : UI_COLOR_TEXT_DIM);

    ui_gfx_fill_circle(119, 12, 3, dot2);
    ui_gfx_text_micro(125, 9, "2", c2 ? UI_COLOR_CH2 : UI_COLOR_TEXT_DIM);

    /* Clock reference / BLE GATT connection badge */
    if (ble_gatt_uart_is_ready()) {
        draw_pill(140, 5, 62, 14, 3, UI_COLOR_CH1_BG, UI_COLOR_CH1, "BLE LINK", UI_COLOR_CH1, true);
    } else {
        draw_pill(140, 5, 62, 14, 3, UI_COLOR_PILL_BG, UI_COLOR_BORDER, "25MHZ DDS", UI_COLOR_TEXT_DIM, true);
    }

    /* Output summary badge */
    if (c1 && c2) {
        draw_pill(208, 4, 106, 16, 4, UI_COLOR_GREEN_BG, UI_COLOR_GREEN, "CH1+CH2 ON", UI_COLOR_GREEN, true);
    } else if (c1) {
        draw_pill(208, 4, 106, 16, 4, UI_COLOR_CH1_BG, UI_COLOR_CH1, "CH1 ACTIVE", UI_COLOR_CH1, true);
    } else if (c2) {
        draw_pill(208, 4, 106, 16, 4, UI_COLOR_CH2_BG, UI_COLOR_CH2, "CH2 ACTIVE", UI_COLOR_CH2, true);
    } else {
        draw_pill(208, 4, 106, 16, 4, UI_COLOR_SLATE_BG, UI_COLOR_BORDER, "STANDBY", UI_COLOR_SLATE, true);
    }
}

static uint16_t freq_to_cycles_q8(uint32_t freq_hz)
{
    /*
     * Smooth logarithmic-like cycle count across the 218px scope window:
     *   1 Hz -> ~1.0 cycle (256), 1 kHz -> ~3.2 cycles (820), 12.5 MHz -> ~6.2 cycles (1587).
     */
    if (freq_hz < 1UL) {
        freq_hz = 1UL;
    }

    static const uint32_t dec_thresh[8] = {
        1UL, 10UL, 100UL, 1000UL, 10000UL, 100000UL, 1000000UL, 10000000UL
    };
    uint32_t dec = 0;
    while (dec < 7U && freq_hz >= dec_thresh[dec + 1U]) {
        dec++;
    }
    uint32_t base = dec_thresh[dec];
    uint32_t frac_q8 = ((freq_hz - base) * 256U) / (base * 9U);
    if (frac_q8 > 256U) {
        frac_q8 = 256U;
    }
    uint32_t dec_q8 = (dec << 8) + frac_q8;
    return (uint16_t)(256U + (dec_q8 * 185U) / 256U);
}

static int16_t eval_wave_y(const sig_chan_t *c, uint8_t phase_u8, int16_t mid_y, int16_t amp)
{
    if (c->wave == AD9833_WAVE_SQUARE) {
        return (phase_u8 < 128U) ? (int16_t)(mid_y - amp) : (int16_t)(mid_y + amp);
    }
    if (c->wave == AD9833_WAVE_TRIANGLE) {
        int32_t offset = 0;
        if (phase_u8 < 64U) {
            offset = ((int32_t)phase_u8 * amp) / 64;
        } else if (phase_u8 < 192U) {
            offset = amp - (((int32_t)(phase_u8 - 64U) * 2 * amp) / 128);
        } else {
            offset = -amp + (((int32_t)(phase_u8 - 192U) * amp) / 64);
        }
        return (int16_t)(mid_y - offset);
    }
    int32_t s = s_sin_q14[phase_u8];
    return (int16_t)(mid_y - (s * amp) / 16384);
}

static void draw_trace(const sig_chan_t *c, int16_t sx, int16_t sy, int16_t sw, int16_t sh,
                       uint16_t color, bool primary)
{
    int16_t mid_y = (int16_t)(sy + sh / 2);
    int16_t max_amp = (int16_t)(sh / 2 - 7);
    int16_t amp = (int16_t)(6 + ((int32_t)c->gain_pct * (max_amp - 6)) / 100);
    uint32_t cycles_q8 = freq_to_cycles_q8(c->freq_hz);
    uint32_t ph_off = ((uint32_t)c->phase_deg * 256U) / 360U;

    int16_t prev_y = 0;
    for (int16_t i = 0; i < sw; i++) {
        uint8_t p = (uint8_t)((((uint32_t)i * cycles_q8) / (uint32_t)sw + ph_off) & 0xFFU);
        int16_t y = eval_wave_y(c, p, mid_y, amp);

        if (primary) {
            /* Subtle vertical area glow under/over waveform curve */
            int16_t y_top = (y < mid_y) ? y : mid_y;
            int16_t y_bot = (y > mid_y) ? y : mid_y;
            for (int16_t gy = y_top; gy <= y_bot; gy++) {
                ui_gfx_pixel_alpha((int16_t)(sx + i), gy, color, 28);
            }
        }

        if (i > 0) {
            if (primary) {
                ui_gfx_draw_line_thick((int16_t)(sx + i - 1), prev_y, (int16_t)(sx + i), y, color);
            } else {
                ui_gfx_draw_line_aa((int16_t)(sx + i - 1), prev_y, (int16_t)(sx + i), y, color, 88);
            }
        }
        prev_y = y;
    }
}

static void render_scope_card(void)
{
    /* Clear band */
    ui_gfx_fill_rect(0, BAND_SCOPE_Y, ST7789_WIDTH, BAND_SCOPE_H, UI_COLOR_BG);

    const int16_t card_x = 6;
    const int16_t card_y = 28;
    const int16_t card_w = 308;
    const int16_t card_h = 84;
    ui_gfx_fill_rrect(card_x, card_y, card_w, card_h, 6, UI_COLOR_CARD);
    ui_gfx_draw_rrect(card_x, card_y, card_w, card_h, 6, UI_COLOR_BORDER);

    /* Oscilloscope graticule well */
    const int16_t wx = 12;
    const int16_t wy = 34;
    const int16_t ww = 220;
    const int16_t wh = 72;
    ui_gfx_fill_rrect(wx, wy, ww, wh, 4, UI_COLOR_SCOPE_BG);
    ui_gfx_draw_rrect(wx, wy, ww, wh, 4, UI_COLOR_BORDER);

    /* Subtle 8x4 oscilloscope grid */
    for (int gx = 1; gx < 8; gx++) {
        int16_t x = (int16_t)(wx + (gx * ww) / 8);
        ui_gfx_dashed_vline(x, (int16_t)(wy + 2), (int16_t)(wh - 4),
                            (gx == 4) ? UI_COLOR_SCOPE_AXIS : UI_COLOR_SCOPE_GRID, 1, 3);
    }
    for (int gy = 1; gy < 4; gy++) {
        int16_t y = (int16_t)(wy + (gy * wh) / 4);
        ui_gfx_dashed_hline((int16_t)(wx + 2), y, (int16_t)(ww - 4),
                            (gy == 2) ? UI_COLOR_SCOPE_AXIS : UI_COLOR_SCOPE_GRID,
                            (gy == 2) ? 3 : 1, 3);
    }

    ad9833_chan_t act = s_ui.active_ch;
    ad9833_chan_t oth = (act == AD9833_CH1) ? AD9833_CH2 : AD9833_CH1;
    const sig_chan_t *act_c = &s_ui.ch[act];
    const sig_chan_t *oth_c = &s_ui.ch[oth];

    if (oth_c->enabled) {
        draw_trace(oth_c, (int16_t)(wx + 2), (int16_t)(wy + 1),
                   (int16_t)(ww - 4), (int16_t)(wh - 2), channel_accent(oth), false);
    }

    if (act_c->enabled) {
        draw_trace(act_c, (int16_t)(wx + 2), (int16_t)(wy + 1),
                   (int16_t)(ww - 4), (int16_t)(wh - 2), channel_accent(act), true);
    } else {
        ui_gfx_hline((int16_t)(wx + 6), (int16_t)(wy + wh / 2), (int16_t)(ww - 12), UI_COLOR_SLATE);
        draw_pill((int16_t)(wx + 48), (int16_t)(wy + 27), 124, 18, 4,
                  UI_COLOR_SLATE_BG, UI_COLOR_BORDER, "MUTED  PRESS K2", UI_COLOR_TEXT_DIM, true);
    }

    /* Right telemetry strip inside scope card */
    const int16_t tx = 239;
    uint16_t accent = channel_accent(act);
    uint16_t tint   = channel_bg_tint(act);

    draw_pill(tx, 34, 32, 15, 4, accent, accent, (act == AD9833_CH1) ? "CH1" : "CH2", UI_COLOR_BG, true);
    ui_gfx_text_micro((int16_t)(tx + 38), 38, act_c->enabled ? "LIVE" : "MUTE",
                      act_c->enabled ? UI_COLOR_GREEN : UI_COLOR_SLATE);

    /* Large vector waveform preview box */
    ui_gfx_fill_rrect(tx, 53, 68, 22, 4, tint);
    ui_gfx_draw_rrect(tx, 53, 68, 22, 4, UI_COLOR_BORDER);
    ui_gfx_draw_wave_icon((int16_t)(tx + 6), 57, 20, 14, (ui_wave_icon_t)act_c->wave, accent);
    ui_gfx_text_micro((int16_t)(tx + 31), 61, s_wave_short[act_c->wave], UI_COLOR_TEXT);

    /* Telemetry footer: full waveform name + gain/phase summary */
    char tbuf[16];
    snprintf(tbuf, sizeof(tbuf), "G%3u%% P%3u", (unsigned)act_c->gain_pct, (unsigned)act_c->phase_deg);
    ui_gfx_text_micro(tx, 83, s_wave_full[act_c->wave], UI_COLOR_TEXT_DIM);
    ui_gfx_text_micro(tx, 97, tbuf, UI_COLOR_TEXT);
    ui_gfx_draw_degree_sym((int16_t)(tx + 60), 96, UI_COLOR_TEXT_DIM);
}

static void render_frequency_readout(int16_t x, int16_t y, uint32_t freq_hz,
                                     bool is_active_card, bool editing_freq, uint8_t step_idx,
                                     uint16_t accent, uint16_t tint)
{
    /* Format 8 digits into "XX,XXX,XXX" */
    char digits[9];
    snprintf(digits, sizeof(digits), "%08lu", (unsigned long)freq_hz);

    bool seen_nonzero = false;
    int16_t cx = x;

    /* Map step_idx (0=1Hz .. 6=1MHz) -> digit index (7 down to 1) */
    int target_digit_idx = 7 - (int)step_idx;

    for (int i = 0; i < 8; i++) {
        if (digits[i] != '0') {
            seen_nonzero = true;
        }
        bool is_cursor = (is_active_card && editing_freq && i == target_digit_idx);

        if (is_cursor) {
            ui_gfx_fill_rrect((int16_t)(cx - 1), (int16_t)(y - 2), 10, 22, 2, tint);
        }

        uint16_t col;
        if (is_cursor) {
            col = accent;
        } else if (seen_nonzero || i == 7) {
            col = is_active_card ? UI_COLOR_TEXT : UI_COLOR_TEXT_DIM;
        } else {
            col = UI_COLOR_TEXT_GHOST;
        }

        ui_gfx_hero_char(cx, y, digits[i], col);

        if (is_cursor) {
            ui_gfx_fill_rect((int16_t)(cx - 1), (int16_t)(y + 20), 10, 2, accent);
        }

        cx += 10;
        if (i == 1 || i == 4) {
            uint16_t ccol = seen_nonzero ? (is_active_card ? UI_COLOR_TEXT_DIM : UI_COLOR_TEXT_GHOST)
                                         : UI_COLOR_TEXT_GHOST;
            ui_gfx_hero_char(cx, y, ',', ccol);
            cx += 4;
        }
    }

    ui_gfx_text_micro((int16_t)(cx + 3), (int16_t)(y + 11), "HZ",
                      is_active_card ? UI_COLOR_TEXT_DIM : UI_COLOR_TEXT_GHOST);
}

static void render_channel_card(ad9833_chan_t ch, int16_t x, int16_t y)
{
    const int16_t w = 151;
    const int16_t h = 96;
    const sig_chan_t *c = &s_ui.ch[ch];
    bool active = (s_ui.active_ch == ch);
    uint16_t accent = channel_accent(ch);
    uint16_t tint   = channel_bg_tint(ch);

    uint16_t card_fill = active ? UI_COLOR_CARD_ACTIVE : UI_COLOR_CARD_DIM;
    ui_gfx_fill_rrect(x, y, w, h, 6, card_fill);

    if (active) {
        ui_gfx_draw_rrect_thick(x, y, w, h, 6, 2, accent);
        ui_gfx_fill_rect((int16_t)(x + 8), (int16_t)(y + 2), (int16_t)(w - 16), 2, accent);
    } else {
        ui_gfx_draw_rrect(x, y, w, h, 6, UI_COLOR_BORDER);
    }

    /* Header row: CH badge + Wave badge + ON/OFF badge */
    draw_pill((int16_t)(x + 7), (int16_t)(y + 8), 28, 15, 3,
              active ? accent : UI_COLOR_PILL_BG,
              active ? accent : UI_COLOR_BORDER,
              (ch == AD9833_CH1) ? "CH1" : "CH2",
              active ? UI_COLOR_BG : UI_COLOR_TEXT_DIM, true);

    bool wave_focus = active && (s_ui.active_param == PARAM_WAVE);
    uint16_t w_fill = wave_focus ? tint : UI_COLOR_PILL_BG;
    uint16_t w_bdr  = wave_focus ? accent : UI_COLOR_BORDER;
    ui_gfx_fill_rrect((int16_t)(x + 39), (int16_t)(y + 8), 54, 15, 3, w_fill);
    ui_gfx_draw_rrect((int16_t)(x + 39), (int16_t)(y + 8), 54, 15, 3, w_bdr);
    ui_gfx_draw_wave_icon((int16_t)(x + 43), (int16_t)(y + 11), 14, 9,
                          (ui_wave_icon_t)c->wave, active ? accent : UI_COLOR_TEXT_DIM);
    ui_gfx_text_micro((int16_t)(x + 61), (int16_t)(y + 12), s_wave_short[c->wave],
                      active ? UI_COLOR_TEXT : UI_COLOR_TEXT_DIM);

    draw_pill((int16_t)(x + 98), (int16_t)(y + 8), 46, 15, 3,
              c->enabled ? UI_COLOR_GREEN_BG : UI_COLOR_SLATE_BG,
              c->enabled ? UI_COLOR_GREEN : UI_COLOR_BORDER,
              c->enabled ? "ON" : "OFF",
              c->enabled ? UI_COLOR_GREEN : UI_COLOR_SLATE, true);

    /* Frequency label + active decade step badge */
    bool freq_focus = active && (s_ui.active_param == PARAM_FREQ);
    ui_gfx_text_micro((int16_t)(x + 8), (int16_t)(y + 28), "FREQ",
                      freq_focus ? accent : UI_COLOR_TEXT_DIM);
    if (active) {
        const char *slabel = s_step_labels[s_ui.freq_step_idx];
        int16_t sw = ui_gfx_micro_width(slabel);
        ui_gfx_text_micro((int16_t)(x + w - 9 - sw), (int16_t)(y + 28), slabel,
                          freq_focus ? accent : UI_COLOR_TEXT_DIM);
    }

    /* Hero 8-digit tabular frequency readout */
    render_frequency_readout((int16_t)(x + 24), (int16_t)(y + 39), c->freq_hz,
                             active, freq_focus, s_ui.freq_step_idx, accent, tint);

    /* Bottom parameter pills: GAIN & PHASE */
    bool gain_focus  = active && (s_ui.active_param == PARAM_GAIN);
    bool phase_focus = active && (s_ui.active_param == PARAM_PHASE);

    char gbuf[12];
    snprintf(gbuf, sizeof(gbuf), "G:%3u%%", (unsigned)c->gain_pct);
    draw_pill((int16_t)(x + 7), (int16_t)(y + 68), 66, 20, 4,
              gain_focus ? tint : UI_COLOR_PILL_BG,
              gain_focus ? accent : UI_COLOR_BORDER,
              gbuf, gain_focus ? accent : (active ? UI_COLOR_TEXT : UI_COLOR_TEXT_DIM), true);

    char pbuf[12];
    snprintf(pbuf, sizeof(pbuf), "P:%3u ", (unsigned)c->phase_deg);
    draw_pill((int16_t)(x + 78), (int16_t)(y + 68), 66, 20, 4,
              phase_focus ? tint : UI_COLOR_PILL_BG,
              phase_focus ? accent : UI_COLOR_BORDER,
              pbuf, phase_focus ? accent : (active ? UI_COLOR_TEXT : UI_COLOR_TEXT_DIM), true);
    ui_gfx_draw_degree_sym((int16_t)(x + 124), (int16_t)(y + 73),
                           phase_focus ? accent : (active ? UI_COLOR_TEXT_DIM : UI_COLOR_TEXT_GHOST));
}

static void render_channel_cards(void)
{
    ui_gfx_fill_rect(0, BAND_CARDS_Y, ST7789_WIDTH, BAND_CARDS_H, UI_COLOR_BG);
    render_channel_card(AD9833_CH1, 6, 117);
    render_channel_card(AD9833_CH2, 163, 117);
}

static void render_footer_dock(void)
{
    ui_gfx_fill_rect(0, BAND_FOOT_Y, ST7789_WIDTH, BAND_FOOT_H, UI_COLOR_CHROME);
    ui_gfx_hline(0, BAND_FOOT_Y, ST7789_WIDTH, UI_COLOR_BORDER);

    static const char *labels[5] = {
        "K0 CH", "K1 WAV", "K2 OUT", "K3 STP", "EC PAR"
    };
    static const btn_id_t map_btn[5] = {
        BTN_ID_KEY0, BTN_ID_KEY1, BTN_ID_KEY2, BTN_ID_KEY3, BTN_ID_PUSH
    };

    uint16_t accent = channel_accent(s_ui.active_ch);
    uint16_t tint   = channel_bg_tint(s_ui.active_ch);

    for (int i = 0; i < 5; i++) {
        int16_t bx = (int16_t)(4 + i * 63);
        bool pressed = s_ui.btn_down[map_btn[i]];
        uint16_t fill = pressed ? accent : tint;
        uint16_t bdr  = pressed ? accent : UI_COLOR_BORDER;
        uint16_t fg   = pressed ? UI_COLOR_BG : UI_COLOR_TEXT;

        if (!pressed && i < 4) {
            fill = UI_COLOR_PILL_BG;
            fg   = UI_COLOR_TEXT_DIM;
        }
        draw_pill(bx, 219, 60, 18, 4, fill, bdr, labels[i], fg, true);
    }
}

static uint32_t handle_input_event(const input_event_t *evt)
{
    uint32_t dirty = 0;
    sig_chan_t *act = &s_ui.ch[s_ui.active_ch];

    if (evt->type == INPUT_EVT_BTN_CLICK) {
        switch (evt->btn) {
        case BTN_ID_KEY0:
            s_ui.active_ch = (s_ui.active_ch == AD9833_CH1) ? AD9833_CH2 : AD9833_CH1;
            dirty |= DIRTY_SCOPE | DIRTY_CARDS | DIRTY_FOOT;
            break;

        case BTN_ID_KEY1:
            act->wave = (ad9833_wave_t)((act->wave + 1U) % AD9833_WAVE_MAX);
            sync_channel_hw(s_ui.active_ch);
            dirty |= DIRTY_SCOPE | DIRTY_CARDS;
            break;

        case BTN_ID_KEY2:
            act->enabled = !act->enabled;
            sync_channel_hw(s_ui.active_ch);
            dirty |= DIRTY_TOP | DIRTY_SCOPE | DIRTY_CARDS;
            break;

        case BTN_ID_KEY3:
            s_ui.freq_step_idx = (uint8_t)((s_ui.freq_step_idx + 1U) % FREQ_STEP_COUNT);
            s_ui.active_param = PARAM_FREQ;
            dirty |= DIRTY_CARDS;
            break;

        case BTN_ID_PUSH:
            s_ui.active_param = (ui_param_t)((s_ui.active_param + 1U) % PARAM_MAX);
            dirty |= DIRTY_CARDS;
            break;

        default:
            break;
        }
    } else if (evt->type == INPUT_EVT_BTN_LONG_PRESS) {
        if (evt->btn == BTN_ID_KEY2) {
            /* Master toggle: if either channel is ON, mute both; else enable both */
            bool any_on = s_ui.ch[AD9833_CH1].enabled || s_ui.ch[AD9833_CH2].enabled;
            s_ui.ch[AD9833_CH1].enabled = !any_on;
            s_ui.ch[AD9833_CH2].enabled = !any_on;
            sync_channel_hw(AD9833_CH1);
            sync_channel_hw(AD9833_CH2);
            dirty |= DIRTY_TOP | DIRTY_SCOPE | DIRTY_CARDS;
        } else if (evt->btn == BTN_ID_PUSH) {
            /* Restore safe default preset */
            init_default_state(&s_ui);
            sync_channel_hw(AD9833_CH1);
            sync_channel_hw(AD9833_CH2);
            dirty |= DIRTY_ALL;
        }
    } else if (evt->type == INPUT_EVT_ENC_DELTA && evt->val != 0) {
        int32_t delta = evt->val;
        switch (s_ui.active_param) {
        case PARAM_FREQ: {
            int64_t step = (int64_t)s_freq_steps[s_ui.freq_step_idx];
            int64_t next = (int64_t)act->freq_hz + (int64_t)delta * step;
            if (next < (int64_t)AD9833_FREQ_MIN_HZ) {
                next = (int64_t)AD9833_FREQ_MIN_HZ;
            } else if (next > (int64_t)AD9833_FREQ_MAX_HZ) {
                next = (int64_t)AD9833_FREQ_MAX_HZ;
            }
            if ((uint32_t)next != act->freq_hz) {
                act->freq_hz = (uint32_t)next;
                sync_channel_hw(s_ui.active_ch);
                dirty |= DIRTY_SCOPE | DIRTY_CARDS;
            }
            break;
        }

        case PARAM_GAIN: {
            int32_t next = (int32_t)act->gain_pct + delta * 5;
            if (next < 0) {
                next = 0;
            } else if (next > 100) {
                next = 100;
            }
            if ((uint8_t)next != act->gain_pct) {
                act->gain_pct = (uint8_t)next;
                sync_channel_hw(s_ui.active_ch);
                dirty |= DIRTY_SCOPE | DIRTY_CARDS;
            }
            break;
        }

        case PARAM_PHASE: {
            int32_t next = ((int32_t)act->phase_deg + delta * 5) % 360;
            if (next < 0) {
                next += 360;
            }
            if ((uint16_t)next != act->phase_deg) {
                act->phase_deg = (uint16_t)next;
                sync_channel_hw(s_ui.active_ch);
                dirty |= DIRTY_SCOPE | DIRTY_CARDS;
            }
            break;
        }

        case PARAM_WAVE: {
            int32_t next = ((int32_t)act->wave + delta) % (int32_t)AD9833_WAVE_MAX;
            if (next < 0) {
                next += (int32_t)AD9833_WAVE_MAX;
            }
            if ((ad9833_wave_t)next != act->wave) {
                act->wave = (ad9833_wave_t)next;
                sync_channel_hw(s_ui.active_ch);
                dirty |= DIRTY_SCOPE | DIRTY_CARDS;
            }
            break;
        }

        default:
            break;
        }
    }

    return dirty;
}

static void flush_dirty_bands(uint32_t dirty)
{
    if (dirty == DIRTY_ALL) {
        render_top_bar();
        render_scope_card();
        render_channel_cards();
        render_footer_dock();
        ui_gfx_flush_all();
        return;
    }

    if (dirty & DIRTY_TOP) {
        render_top_bar();
        ui_gfx_flush_band(BAND_TOP_Y, BAND_TOP_H);
    }
    if (dirty & DIRTY_SCOPE) {
        render_scope_card();
        ui_gfx_flush_band(BAND_SCOPE_Y, BAND_SCOPE_H);
    }
    if (dirty & DIRTY_CARDS) {
        render_channel_cards();
        ui_gfx_flush_band(BAND_CARDS_Y, BAND_CARDS_H);
    }
    if (dirty & DIRTY_FOOT) {
        render_footer_dock();
        ui_gfx_flush_band(BAND_FOOT_Y, BAND_FOOT_H);
    }
}

static void ui_app_task(beken_thread_arg_t arg)
{
    (void)arg;

    bk_pm_module_vote_psram_ctrl(PM_POWER_PSRAM_MODULE_NAME_VIDP_LCD, PM_POWER_MODULE_STATE_ON);
    bk_pm_module_vote_cpu_freq(PM_DEV_ID_DISP, PM_CPU_FRQ_480M);

    BK_LOGI(TAG, "Initializing ST7789 display (SPI0 49MHz + DMA)...\r\n");
    if (st7789_init(UI_COLOR_BG) != BK_OK) {
        BK_LOGE(TAG, "st7789_init failed!\r\n");
        rtos_delete_thread(NULL);
        return;
    }

    if (ui_gfx_init(UI_COLOR_BG) != BK_OK) {
        BK_LOGE(TAG, "ui_gfx_init failed!\r\n");
        rtos_delete_thread(NULL);
        return;
    }

    rtos_lock_mutex(&s_state_lock);
    init_default_state(&s_ui);
    sync_channel_hw(AD9833_CH1);
    sync_channel_hw(AD9833_CH2);
    s_hw_ready = true;
    rtos_unlock_mutex(&s_state_lock);

    flush_dirty_bands(DIRTY_ALL);

    uint32_t hb_last_ms = rtos_get_time();
    bool prev_ble_ready = ble_gatt_uart_is_ready();

    for (;;) {
        uint32_t dirty = 0;
        bool notify_remote = false;
        sig_proto_state_t evt_snap;

        rtos_lock_mutex(&s_state_lock);

        if (s_remote_dirty != 0U) {
            dirty |= s_remote_dirty;
            s_remote_dirty = 0U;
        }

        input_event_t evt;
        while (input_monitor_pop_event(&evt)) {
            uint32_t ev_dirty = handle_input_event(&evt);
            if (ev_dirty != 0U) {
                dirty |= ev_dirty;
                notify_remote = true;
            }
        }

        input_snapshot_t snap;
        input_monitor_get_snapshot(&snap);
        for (int i = 0; i < BTN_ID_MAX; i++) {
            if (snap.btns[i].is_pressed != s_ui.btn_down[i]) {
                s_ui.btn_down[i] = snap.btns[i].is_pressed;
                dirty |= DIRTY_FOOT;
            }
        }

        uint32_t now_ms = rtos_get_time();
        if ((now_ms - hb_last_ms) >= 500U) {
            hb_last_ms = now_ms;
            s_ui.heartbeat = !s_ui.heartbeat;
            dirty |= DIRTY_TOP;
        }

        bool ble_ready = ble_gatt_uart_is_ready();
        if (ble_ready != prev_ble_ready) {
            prev_ble_ready = ble_ready;
            dirty |= DIRTY_TOP;
        }

        if (notify_remote) {
            export_proto_state_locked(&evt_snap);
        }

        if (dirty != 0U) {
            flush_dirty_bands(dirty);
        }

        ui_app_state_evt_cb_t cb = s_evt_cb;
        rtos_unlock_mutex(&s_state_lock);

        if (notify_remote && cb != NULL) {
            cb(&evt_snap);
        }

        rtos_delay_milliseconds(16);
    }
}

void ui_app_register_state_callback(ui_app_state_evt_cb_t cb)
{
    s_evt_cb = cb;
}

void ui_app_get_proto_state(sig_proto_state_t *out_state)
{
    if (!out_state || !s_state_lock) {
        return;
    }
    rtos_lock_mutex(&s_state_lock);
    export_proto_state_locked(out_state);
    rtos_unlock_mutex(&s_state_lock);
}

uint8_t ui_app_proto_set_channel(uint8_t channel, uint8_t mask, const sig_proto_chan_t *in_ch, sig_proto_state_t *out_state)
{
    if (channel >= AD9833_CH_MAX || !in_ch || !out_state || !s_state_lock) {
        return SIG_STATUS_ERR_INVALID_PARAM;
    }

    rtos_lock_mutex(&s_state_lock);
    sig_chan_t *dst = &s_ui.ch[channel];
    if (mask & SIG_CH_MASK_WAVE) {
        dst->wave = (ad9833_wave_t)in_ch->wave;
    }
    if (mask & SIG_CH_MASK_FREQ) {
        dst->freq_hz = in_ch->freq_hz;
    }
    if (mask & SIG_CH_MASK_PHASE) {
        dst->phase_deg = in_ch->phase_deg;
    }
    if (mask & SIG_CH_MASK_GAIN) {
        dst->gain_pct = in_ch->gain_pct;
    }
    if (mask & SIG_CH_MASK_ENABLED) {
        dst->enabled = (in_ch->enabled != 0U);
    }
    clamp_proto_chan(dst);
    s_ui.active_ch = (ad9833_chan_t)channel;

    bk_err_t hw_ret = sync_channel_hw((ad9833_chan_t)channel);
    s_remote_dirty |= DIRTY_TOP | DIRTY_SCOPE | DIRTY_CARDS;
    export_proto_state_locked(out_state);
    rtos_unlock_mutex(&s_state_lock);

    return (hw_ret == BK_OK) ? SIG_STATUS_OK : SIG_STATUS_ERR_HW_FAULT;
}

uint8_t ui_app_proto_set_output_all(uint8_t ch_mask, uint8_t en_mask, sig_proto_state_t *out_state)
{
    if (!out_state || !s_state_lock) {
        return SIG_STATUS_ERR_INVALID_PARAM;
    }

    rtos_lock_mutex(&s_state_lock);
    bk_err_t hw_ret = BK_OK;
    if (ch_mask & 0x01U) {
        s_ui.ch[AD9833_CH1].enabled = ((en_mask & 0x01U) != 0U);
        if (sync_channel_hw(AD9833_CH1) != BK_OK) {
            hw_ret = BK_FAIL;
        }
    }
    if (ch_mask & 0x02U) {
        s_ui.ch[AD9833_CH2].enabled = ((en_mask & 0x02U) != 0U);
        if (sync_channel_hw(AD9833_CH2) != BK_OK) {
            hw_ret = BK_FAIL;
        }
    }
    s_remote_dirty |= DIRTY_TOP | DIRTY_SCOPE | DIRTY_CARDS;
    export_proto_state_locked(out_state);
    rtos_unlock_mutex(&s_state_lock);

    return (hw_ret == BK_OK) ? SIG_STATUS_OK : SIG_STATUS_ERR_HW_FAULT;
}

uint8_t ui_app_proto_set_active_ui(uint8_t active_ch, uint8_t active_param, uint8_t step_idx, uint8_t mask, sig_proto_state_t *out_state)
{
    if (!out_state || !s_state_lock) {
        return SIG_STATUS_ERR_INVALID_PARAM;
    }

    rtos_lock_mutex(&s_state_lock);
    if (mask & SIG_UI_MASK_ACTIVE_CH) {
        s_ui.active_ch = (active_ch < AD9833_CH_MAX) ? (ad9833_chan_t)active_ch : AD9833_CH1;
    }
    if (mask & SIG_UI_MASK_ACTIVE_PARAM) {
        s_ui.active_param = (active_param < PARAM_MAX) ? (ui_param_t)active_param : PARAM_FREQ;
    }
    if (mask & SIG_UI_MASK_STEP_IDX) {
        s_ui.freq_step_idx = (step_idx < FREQ_STEP_COUNT) ? step_idx : (uint8_t)(FREQ_STEP_COUNT - 1U);
    }
    s_remote_dirty |= DIRTY_SCOPE | DIRTY_CARDS | DIRTY_FOOT;
    export_proto_state_locked(out_state);
    rtos_unlock_mutex(&s_state_lock);

    return SIG_STATUS_OK;
}

uint8_t ui_app_proto_reset_defaults(sig_proto_state_t *out_state)
{
    if (!out_state || !s_state_lock) {
        return SIG_STATUS_ERR_INVALID_PARAM;
    }

    rtos_lock_mutex(&s_state_lock);
    init_default_state(&s_ui);
    bk_err_t hw1 = sync_channel_hw(AD9833_CH1);
    bk_err_t hw2 = sync_channel_hw(AD9833_CH2);
    s_remote_dirty |= DIRTY_ALL;
    export_proto_state_locked(out_state);
    rtos_unlock_mutex(&s_state_lock);

    return (hw1 == BK_OK && hw2 == BK_OK) ? SIG_STATUS_OK : SIG_STATUS_ERR_HW_FAULT;
}

uint8_t ui_app_proto_set_sync_snapshot(const sig_proto_chan_t *ch1, const sig_proto_chan_t *ch2, sig_proto_state_t *out_state)
{
    if (!ch1 || !ch2 || !out_state || !s_state_lock) {
        return SIG_STATUS_ERR_INVALID_PARAM;
    }

    rtos_lock_mutex(&s_state_lock);
    const sig_proto_chan_t *inputs[2] = { ch1, ch2 };
    for (int i = 0; i < 2; i++) {
        s_ui.ch[i].freq_hz   = inputs[i]->freq_hz;
        s_ui.ch[i].phase_deg = inputs[i]->phase_deg;
        s_ui.ch[i].wave      = (ad9833_wave_t)inputs[i]->wave;
        s_ui.ch[i].gain_pct  = inputs[i]->gain_pct;
        s_ui.ch[i].enabled   = (inputs[i]->enabled != 0U);
        clamp_proto_chan(&s_ui.ch[i]);
    }
    bk_err_t hw1 = sync_channel_hw(AD9833_CH1);
    bk_err_t hw2 = sync_channel_hw(AD9833_CH2);
    s_remote_dirty |= DIRTY_TOP | DIRTY_SCOPE | DIRTY_CARDS;
    export_proto_state_locked(out_state);
    rtos_unlock_mutex(&s_state_lock);

    return (hw1 == BK_OK && hw2 == BK_OK) ? SIG_STATUS_OK : SIG_STATUS_ERR_HW_FAULT;
}

bk_err_t ui_app_start(void)
{
    if (!s_state_lock) {
        bk_err_t ret = rtos_init_mutex(&s_state_lock);
        if (ret != BK_OK) {
            return ret;
        }
        init_default_state(&s_ui);
    }

    return rtos_create_thread(&s_ui_thread,
                              4,
                              "ui_app",
                              ui_app_task,
                              4096,
                              NULL);
}
