#include "ui_app.h"
#include "st7789_spi.h"
#include "gif_decoder.h"
#include "gif_asset.h"
#include "input_monitor.h"

#include <stdio.h>
#include <string.h>
#include <os/os.h>
#include <os/mem.h>
#include <modules/pm.h>
#include <driver/pwr_clk.h>
#include <components/log.h>

#define TAG "ui_app"

#define GIF_POS_X       10
#define GIF_POS_Y       32
#define GIF_TOTAL_FRAMES 22U

static beken_thread_t s_ui_thread = NULL;

static const char *s_btn_labels[BTN_ID_MAX] = {
    "PUSH",
    "KEY0",
    "KEY1",
    "KEY2",
    "KEY3",
};

static const char *s_btn_pins[BTN_ID_MAX] = {
    "P0",
    "P8",
    "P7",
    "P6",
    "P5",
};

static int count_passed_checks(const input_snapshot_t *snap)
{
    int passed = 0;
    if (snap->enc_cw_ok) {
        passed++;
    }
    if (snap->enc_ccw_ok) {
        passed++;
    }
    for (int i = 0; i < BTN_ID_MAX; i++) {
        if (snap->btns[i].tested_ok) {
            passed++;
        }
    }
    return passed;
}

static void draw_header_status(const input_snapshot_t *snap)
{
    int passed = count_passed_checks(snap);
    char buf[16];
    if (passed == 7) {
        snprintf(buf, sizeof(buf), "ALL 7/7 OK");
        st7789_draw_badge(194, 3, 120, 18, buf, COLOR_GREEN, COLOR_GREEN_BG, COLOR_GREEN);
    } else {
        snprintf(buf, sizeof(buf), "TEST %d/7", passed);
        st7789_draw_badge(194, 3, 120, 18, buf, COLOR_ACCENT, COLOR_CARD, COLOR_BORDER);
    }
}

static void draw_ec11_pins(uint8_t raw_a, uint8_t raw_b)
{
    st7789_fill_rect(228, 36, 8, 8, raw_a ? COLOR_ACCENT : COLOR_AMBER);
    st7789_fill_rect(256, 36, 8, 8, raw_b ? COLOR_ACCENT : COLOR_AMBER);
}

static void draw_ec11_dir_badge(enc_dir_t dir)
{
    if (dir == ENC_DIR_CW) {
        st7789_draw_badge(272, 31, 36, 18, "CW", COLOR_GREEN, COLOR_GREEN_BG, COLOR_GREEN);
    } else if (dir == ENC_DIR_CCW) {
        st7789_draw_badge(272, 31, 36, 18, "CCW", COLOR_AMBER, COLOR_AMBER_BG, COLOR_AMBER);
    } else {
        st7789_draw_badge(272, 31, 36, 18, "--", COLOR_MUTED, COLOR_WAIT_BG, COLOR_BORDER);
    }
}

static void draw_ec11_count(int32_t count)
{
    char buf[20];
    snprintf(buf, sizeof(buf), "CNT: %+05ld", (long)count);
    st7789_fill_rect(170, 54, 136, 16, COLOR_CARD);
    st7789_draw_text(170, 54, buf, COLOR_TEXT, COLOR_CARD);
}

static void draw_ec11_dir_checks(bool cw_ok, bool ccw_ok)
{
    if (cw_ok) {
        st7789_draw_badge(170, 76, 66, 22, "CW:OK", COLOR_GREEN, COLOR_GREEN_BG, COLOR_GREEN);
    } else {
        st7789_draw_badge(170, 76, 66, 22, "CW:--", COLOR_MUTED, COLOR_WAIT_BG, COLOR_BORDER);
    }

    if (ccw_ok) {
        st7789_draw_badge(240, 76, 68, 22, "CCW:OK", COLOR_GREEN, COLOR_GREEN_BG, COLOR_GREEN);
    } else {
        st7789_draw_badge(240, 76, 68, 22, "CCW:--", COLOR_MUTED, COLOR_WAIT_BG, COLOR_BORDER);
    }
}

static void draw_button_row_badge(int idx, const btn_status_t *btn)
{
    uint16_t row_y = (uint16_t)(112 + idx * 21);
    uint32_t cnt_disp = (btn->press_count > 99U) ? 99U : btn->press_count;
    char buf[16];

    if (btn->is_pressed) {
        snprintf(buf, sizeof(buf), "DOWN x%02lu", (unsigned long)cnt_disp);
        st7789_draw_badge(226, row_y, 82, 19, buf, COLOR_AMBER, COLOR_AMBER_BG, COLOR_AMBER);
    } else if (btn->tested_ok) {
        snprintf(buf, sizeof(buf), "PASS x%02lu", (unsigned long)cnt_disp);
        st7789_draw_badge(226, row_y, 82, 19, buf, COLOR_GREEN, COLOR_GREEN_BG, COLOR_GREEN);
    } else {
        st7789_draw_badge(226, row_y, 82, 19, "WAIT", COLOR_MUTED, COLOR_WAIT_BG, COLOR_BORDER);
    }
}

static void draw_static_layout(const input_snapshot_t *init_snap)
{
    /* Header bar */
    st7789_fill_rect(0, 0, ST7789_WIDTH, 24, COLOR_HEADER);
    st7789_fill_rect(0, 24, ST7789_WIDTH, 1, COLOR_BORDER);
    st7789_draw_text(8, 4, "BK7258 HW TEST", COLOR_TEXT, COLOR_HEADER);
    draw_header_status(init_snap);

    /* Left card: GIF viewer */
    st7789_fill_rect(6, 28, 152, 208, COLOR_CARD);
    st7789_draw_rect(6, 28, 152, 208, COLOR_BORDER);
    st7789_draw_rect(9, 31, 146, 146, COLOR_BORDER);
    st7789_fill_rect(12, 180, 140, 1, COLOR_BORDER);
    st7789_draw_text(12, 184, "EARTH.GIF 144P", COLOR_ACCENT, COLOR_CARD);
    st7789_draw_text(12, 202, "F:01/22   0FPS", COLOR_MUTED, COLOR_CARD);
    st7789_draw_text(12, 218, "GIF LOOPING", COLOR_GREEN, COLOR_CARD);

    /* Right top card: EC11 rotary encoder */
    st7789_fill_rect(164, 28, 150, 76, COLOR_CARD);
    st7789_draw_rect(164, 28, 150, 76, COLOR_BORDER);
    st7789_draw_text(170, 32, "EC11", COLOR_ACCENT, COLOR_CARD);
    st7789_draw_text(216, 32, "A", COLOR_MUTED, COLOR_CARD);
    st7789_draw_text(244, 32, "B", COLOR_MUTED, COLOR_CARD);
    draw_ec11_pins(init_snap->raw_a, init_snap->raw_b);
    draw_ec11_dir_badge(init_snap->enc_last_dir);
    draw_ec11_count(init_snap->enc_count);
    draw_ec11_dir_checks(init_snap->enc_cw_ok, init_snap->enc_ccw_ok);

    /* Right bottom card: 5 buttons */
    st7789_fill_rect(164, 108, 150, 128, COLOR_CARD);
    st7789_draw_rect(164, 108, 150, 128, COLOR_BORDER);
    for (int i = 0; i < BTN_ID_MAX; i++) {
        uint16_t row_y = (uint16_t)(112 + i * 21);
        st7789_draw_text(170, row_y + 2, s_btn_labels[i], COLOR_TEXT, COLOR_CARD);
        st7789_draw_text(204, row_y + 2, s_btn_pins[i], COLOR_MUTED, COLOR_CARD);
        draw_button_row_badge(i, &init_snap->btns[i]);
    }
    st7789_draw_text(170, 218, "Hold PUSH:Reset", COLOR_MUTED, COLOR_CARD);
}

static void refresh_dynamic_inputs(const input_snapshot_t *curr, input_snapshot_t *prev)
{
    bool header_dirty = false;

    if (curr->raw_a != prev->raw_a || curr->raw_b != prev->raw_b) {
        draw_ec11_pins(curr->raw_a, curr->raw_b);
    }
    if (curr->enc_last_dir != prev->enc_last_dir) {
        draw_ec11_dir_badge(curr->enc_last_dir);
    }
    if (curr->enc_count != prev->enc_count) {
        draw_ec11_count(curr->enc_count);
    }
    if (curr->enc_cw_ok != prev->enc_cw_ok || curr->enc_ccw_ok != prev->enc_ccw_ok) {
        draw_ec11_dir_checks(curr->enc_cw_ok, curr->enc_ccw_ok);
        header_dirty = true;
    }

    for (int i = 0; i < BTN_ID_MAX; i++) {
        if (curr->btns[i].is_pressed != prev->btns[i].is_pressed ||
            curr->btns[i].tested_ok != prev->btns[i].tested_ok ||
            curr->btns[i].press_count != prev->btns[i].press_count) {
            draw_button_row_badge(i, &curr->btns[i]);
            if (curr->btns[i].tested_ok != prev->btns[i].tested_ok) {
                header_dirty = true;
            }
        }
    }

    if (header_dirty) {
        draw_header_status(curr);
    }

    *prev = *curr;
}

static void ui_app_task(beken_thread_arg_t arg)
{
    (void)arg;

    bk_pm_module_vote_psram_ctrl(PM_POWER_PSRAM_MODULE_NAME_VIDP_LCD, PM_POWER_MODULE_STATE_ON);
    bk_pm_module_vote_cpu_freq(PM_DEV_ID_DISP, PM_CPU_FRQ_480M);

    BK_LOGI(TAG, "Initializing ST7789 display (SPI0 49MHz + DMA)...\r\n");
    if (st7789_init(COLOR_BG) != BK_OK) {
        BK_LOGE(TAG, "st7789_init failed!\r\n");
        rtos_delete_thread(NULL);
        return;
    }

    input_snapshot_t prev_snap;
    input_monitor_get_snapshot(&prev_snap);
    draw_static_layout(&prev_snap);

    gif_decoder_t *gif = gif_decoder_open(g_demo_gif, g_demo_gif_len);
    uint16_t gif_w = 0;
    uint16_t gif_h = 0;
    size_t frame_bytes = 0;
    uint8_t *gif_cache = NULL;
    uint32_t cached_frames = 0;

    if (!gif) {
        BK_LOGE(TAG, "gif_decoder_open failed!\r\n");
        st7789_draw_text(18, 96, "GIF OPEN ERR", COLOR_RED, COLOR_CARD);
    } else {
        gif_w = gif_decoder_width(gif);
        gif_h = gif_decoder_height(gif);
        frame_bytes = (size_t)gif_w * (size_t)gif_h * 2U;
        BK_LOGI(TAG, "GIF opened: %ux%u\r\n", gif_w, gif_h);

        gif_cache = (uint8_t *)psram_malloc((size_t)GIF_TOTAL_FRAMES * frame_bytes);
        if (gif_cache) {
            for (uint32_t i = 0; i < GIF_TOTAL_FRAMES; i++) {
                if (gif_decoder_next_frame(gif) == 1) {
                    memcpy(gif_cache + (size_t)i * frame_bytes,
                           gif_decoder_canvas_rgb565_be(gif),
                           frame_bytes);
                    cached_frames++;
                } else {
                    break;
                }
            }
            if (cached_frames == GIF_TOTAL_FRAMES) {
                gif_decoder_close(gif);
                gif = NULL;
                BK_LOGI(TAG, "GIF pre-decoded %lu frames in PSRAM\r\n",
                        (unsigned long)cached_frames);
            } else {
                psram_free(gif_cache);
                gif_cache = NULL;
                cached_frames = 0;
            }
        }
    }

    uint32_t frame_num = 0;
    uint32_t fps_frames = 0;
    uint32_t fps_val = 0;
    uint32_t fps_last_ms = rtos_get_time();
    uint32_t hb_last_ms = fps_last_ms;
    bool heartbeat = false;

    for (;;) {
        const uint8_t *frame_ptr = NULL;

        if (gif_cache && cached_frames > 0U) {
            frame_ptr = gif_cache + (size_t)frame_num * frame_bytes;
            frame_num = (frame_num + 1U) % cached_frames;
        } else if (gif) {
            if (gif_decoder_next_frame(gif) == 1) {
                frame_ptr = gif_decoder_canvas_rgb565_be(gif);
                frame_num = (frame_num % GIF_TOTAL_FRAMES) + 1U;
            } else {
                BK_LOGE(TAG, "GIF decode error, reopening\r\n");
                gif_decoder_close(gif);
                gif = gif_decoder_open(g_demo_gif, g_demo_gif_len);
                frame_num = 0;
            }
        }

        if (frame_ptr) {
            st7789_blit_rgb565_be(GIF_POS_X, GIF_POS_Y, gif_w, gif_h, frame_ptr);
            fps_frames++;

            uint32_t disp_frame = (gif_cache && cached_frames > 0U)
                                  ? ((frame_num == 0U) ? cached_frames : frame_num)
                                  : frame_num;
            char fbuf[4];
            snprintf(fbuf, sizeof(fbuf), "%02lu", (unsigned long)disp_frame);
            st7789_draw_text(28, 202, fbuf, COLOR_MUTED, COLOR_CARD);

            uint32_t now_ms = rtos_get_time();
            uint32_t fps_elapsed = now_ms - fps_last_ms;
            if (fps_elapsed >= 500U) {
                fps_val = (fps_frames * 1000U) / fps_elapsed;
                fps_frames = 0;
                fps_last_ms = now_ms;

                char fps_buf[8];
                snprintf(fps_buf, sizeof(fps_buf), "%3luFPS", (unsigned long)fps_val);
                st7789_draw_text(76, 202, fps_buf, COLOR_MUTED, COLOR_CARD);
            }

            if ((now_ms - hb_last_ms) >= 250U) {
                hb_last_ms = now_ms;
                heartbeat = !heartbeat;
                st7789_fill_rect(142, 222, 8, 8, heartbeat ? COLOR_GREEN : COLOR_WAIT_BG);
            }
        } else {
            rtos_delay_milliseconds(10);
        }

        input_snapshot_t curr_snap;
        input_monitor_get_snapshot(&curr_snap);
        refresh_dynamic_inputs(&curr_snap, &prev_snap);
    }
}

bk_err_t ui_app_start(void)
{
    return rtos_create_thread(&s_ui_thread,
                              4,
                              "ui_app",
                              ui_app_task,
                              4096,
                              NULL);
}
