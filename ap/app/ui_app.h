#pragma once

#include <common/bk_err.h>
#include "sig_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ui_app_state_evt_cb_t)(const sig_proto_state_t *state);

bk_err_t ui_app_start(void);

void ui_app_register_state_callback(ui_app_state_evt_cb_t cb);
void ui_app_get_proto_state(sig_proto_state_t *out_state);
uint8_t ui_app_proto_set_channel(uint8_t channel, uint8_t mask, const sig_proto_chan_t *in_ch, sig_proto_state_t *out_state);
uint8_t ui_app_proto_set_output_all(uint8_t ch_mask, uint8_t en_mask, sig_proto_state_t *out_state);
uint8_t ui_app_proto_set_active_ui(uint8_t active_ch, uint8_t active_param, uint8_t step_idx, uint8_t mask, sig_proto_state_t *out_state);
uint8_t ui_app_proto_reset_defaults(sig_proto_state_t *out_state);
uint8_t ui_app_proto_set_sync_snapshot(const sig_proto_chan_t *ch1, const sig_proto_chan_t *ch2, sig_proto_state_t *out_state);

#ifdef __cplusplus
}
#endif
