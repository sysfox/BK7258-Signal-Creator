#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BTN_ID_PUSH = 0,
    BTN_ID_KEY0,
    BTN_ID_KEY1,
    BTN_ID_KEY2,
    BTN_ID_KEY3,
    BTN_ID_MAX
} btn_id_t;

typedef enum {
    ENC_DIR_NONE = 0,
    ENC_DIR_CW   = 1,
    ENC_DIR_CCW  = -1,
} enc_dir_t;

typedef struct {
    bool is_pressed;
    bool tested_ok;
    uint32_t press_count;
} btn_status_t;

typedef struct {
    int32_t enc_count;
    enc_dir_t enc_last_dir;
    bool enc_cw_ok;
    bool enc_ccw_ok;
    uint8_t raw_a;
    uint8_t raw_b;
    btn_status_t btns[BTN_ID_MAX];
} input_snapshot_t;

bk_err_t input_monitor_init(void);
void input_monitor_get_snapshot(input_snapshot_t *out);
void input_monitor_reset_stats(void);

#ifdef __cplusplus
}
#endif
