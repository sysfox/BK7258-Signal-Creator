#include "input_monitor.h"
#include "board_pins.h"

#include <string.h>
#include <os/os.h>
#include <driver/gpio.h>

extern bk_err_t gpio_dev_unmap(gpio_id_t gpio_id);

#define POLL_INTERVAL_MS        1U
#define BTN_DEBOUNCE_TICKS      20U
#define PUSH_RESET_HOLD_TICKS   1500U

static const gpio_id_t s_btn_pins[BTN_ID_MAX] = {
    PIN_EC11_PUSH,
    PIN_KEY0,
    PIN_KEY1,
    PIN_KEY2,
    PIN_KEY3,
};

typedef struct {
    bool stable_pressed;
    bool last_raw_pressed;
    uint16_t stable_ticks;
    uint32_t hold_ticks;
    bool hold_reset_fired;
} btn_debounce_t;

static beken_mutex_t s_lock = NULL;
static beken_thread_t s_poll_thread = NULL;
static input_snapshot_t s_state;
static btn_debounce_t s_btn_db[BTN_ID_MAX];

static void config_input_pullup(gpio_id_t pin)
{
    gpio_config_t cfg = {
        .io_mode   = GPIO_INPUT_ENABLE,
        .pull_mode = GPIO_PULL_UP_EN,
        .func_mode = GPIO_SECOND_FUNC_DISABLE,
    };
    gpio_dev_unmap(pin);
    bk_gpio_set_config(pin, &cfg);
}

void input_monitor_reset_stats(void)
{
    if (!s_lock) {
        return;
    }
    rtos_lock_mutex(&s_lock);
    s_state.enc_count = 0;
    s_state.enc_last_dir = ENC_DIR_NONE;
    s_state.enc_cw_ok = false;
    s_state.enc_ccw_ok = false;
    for (int i = 0; i < BTN_ID_MAX; i++) {
        s_state.btns[i].tested_ok = s_state.btns[i].is_pressed;
        s_state.btns[i].press_count = s_state.btns[i].is_pressed ? 1U : 0U;
    }
    rtos_unlock_mutex(&s_lock);
}

void input_monitor_get_snapshot(input_snapshot_t *out)
{
    if (!out) {
        return;
    }
    if (!s_lock) {
        memset(out, 0, sizeof(*out));
        return;
    }
    rtos_lock_mutex(&s_lock);
    *out = s_state;
    rtos_unlock_mutex(&s_lock);
}

static void input_poll_task(beken_thread_arg_t arg)
{
    (void)arg;

    /* Standard 4-edge Gray-code quadrature transition table */
    static const int8_t qdec_lut[16] = {
         0, -1, +1,  0,
        +1,  0,  0, -1,
        -1,  0,  0, +1,
         0, +1, -1,  0
    };

    uint8_t prev_ab = ((bk_gpio_get_input(PIN_EC11_A) ? 1U : 0U) << 1) |
                       (bk_gpio_get_input(PIN_EC11_B) ? 1U : 0U);
    int8_t enc_substep = 0;

    for (;;) {
        uint8_t raw_a = bk_gpio_get_input(PIN_EC11_A) ? 1U : 0U;
        uint8_t raw_b = bk_gpio_get_input(PIN_EC11_B) ? 1U : 0U;
        uint8_t curr_ab = (uint8_t)((raw_a << 1) | raw_b);

        int32_t enc_delta = 0;
        if (curr_ab != prev_ab) {
            enc_substep += qdec_lut[(prev_ab << 2) | curr_ab];
            prev_ab = curr_ab;

            if (enc_substep >= 4) {
                enc_delta = 1;
                enc_substep -= 4;
            } else if (enc_substep <= -4) {
                enc_delta = -1;
                enc_substep += 4;
            } else if (curr_ab == 0x03U) {
                if (enc_substep >= 2) {
                    enc_delta = 1;
                } else if (enc_substep <= -2) {
                    enc_delta = -1;
                }
                enc_substep = 0;
            }
        }

        bool reset_requested = false;
        bool btn_changed = false;
        bool new_pressed[BTN_ID_MAX];
        bool press_edge[BTN_ID_MAX];

        for (int i = 0; i < BTN_ID_MAX; i++) {
            bool raw_pressed = (bk_gpio_get_input(s_btn_pins[i]) == 0);
            btn_debounce_t *db = &s_btn_db[i];
            press_edge[i] = false;

            if (raw_pressed == db->last_raw_pressed) {
                if (db->stable_ticks < BTN_DEBOUNCE_TICKS) {
                    db->stable_ticks++;
                }
                if (db->stable_ticks >= BTN_DEBOUNCE_TICKS && db->stable_pressed != raw_pressed) {
                    db->stable_pressed = raw_pressed;
                    btn_changed = true;
                    if (raw_pressed) {
                        press_edge[i] = true;
                    } else {
                        db->hold_ticks = 0;
                        db->hold_reset_fired = false;
                    }
                }
            } else {
                db->last_raw_pressed = raw_pressed;
                db->stable_ticks = 0;
            }

            if (db->stable_pressed) {
                if (i == BTN_ID_PUSH) {
                    if (db->hold_ticks < PUSH_RESET_HOLD_TICKS) {
                        db->hold_ticks++;
                    }
                    if (db->hold_ticks >= PUSH_RESET_HOLD_TICKS && !db->hold_reset_fired) {
                        db->hold_reset_fired = true;
                        reset_requested = true;
                    }
                }
            }

            new_pressed[i] = db->stable_pressed;
        }

        if (reset_requested || enc_delta != 0 || btn_changed ||
            s_state.raw_a != raw_a || s_state.raw_b != raw_b) {
            rtos_lock_mutex(&s_lock);
            s_state.raw_a = raw_a;
            s_state.raw_b = raw_b;
            for (int i = 0; i < BTN_ID_MAX; i++) {
                s_state.btns[i].is_pressed = new_pressed[i];
                if (press_edge[i]) {
                    s_state.btns[i].tested_ok = true;
                    s_state.btns[i].press_count++;
                }
            }
            if (reset_requested) {
                s_state.enc_count = 0;
                s_state.enc_last_dir = ENC_DIR_NONE;
                s_state.enc_cw_ok = false;
                s_state.enc_ccw_ok = false;
                for (int i = 0; i < BTN_ID_MAX; i++) {
                    s_state.btns[i].tested_ok = s_state.btns[i].is_pressed;
                    s_state.btns[i].press_count = s_state.btns[i].is_pressed ? 1U : 0U;
                }
            } else {
                if (enc_delta > 0) {
                    s_state.enc_count += enc_delta;
                    s_state.enc_last_dir = ENC_DIR_CW;
                    s_state.enc_cw_ok = true;
                } else if (enc_delta < 0) {
                    s_state.enc_count += enc_delta;
                    s_state.enc_last_dir = ENC_DIR_CCW;
                    s_state.enc_ccw_ok = true;
                }
            }
            rtos_unlock_mutex(&s_lock);
        }

        rtos_delay_milliseconds(POLL_INTERVAL_MS);
    }
}

bk_err_t input_monitor_init(void)
{
    bk_err_t ret = bk_gpio_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    memset(&s_state, 0, sizeof(s_state));
    memset(s_btn_db, 0, sizeof(s_btn_db));

    config_input_pullup(PIN_EC11_A);
    config_input_pullup(PIN_EC11_B);
    for (int i = 0; i < BTN_ID_MAX; i++) {
        config_input_pullup(s_btn_pins[i]);
    }

    s_state.raw_a = bk_gpio_get_input(PIN_EC11_A) ? 1U : 0U;
    s_state.raw_b = bk_gpio_get_input(PIN_EC11_B) ? 1U : 0U;

    ret = rtos_init_mutex(&s_lock);
    if (ret != BK_OK) {
        return ret;
    }

    ret = rtos_create_thread(&s_poll_thread,
                             5,
                             "input_mon",
                             input_poll_task,
                             2048,
                             NULL);
    return ret;
}
