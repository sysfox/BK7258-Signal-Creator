#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SIG_PROTO_SOF0              0xAAU
#define SIG_PROTO_SOF1              0x55U
#define SIG_PROTO_VERSION           0x01U
#define SIG_PROTO_HEADER_SIZE       9U
#define SIG_PROTO_CRC_SIZE          2U
#define SIG_PROTO_MAX_PAYLOAD       256U
#define SIG_PROTO_MAX_FRAME_SIZE    (SIG_PROTO_HEADER_SIZE + SIG_PROTO_MAX_PAYLOAD + SIG_PROTO_CRC_SIZE)

#define SIG_PROTO_MCLK_HZ           25000000UL
#define SIG_PROTO_FREQ_MIN_HZ       1UL
#define SIG_PROTO_FREQ_MAX_HZ       12500000UL
#define SIG_PROTO_PHASE_MAX_DEG     359U
#define SIG_PROTO_GAIN_MAX_PCT      100U
#define SIG_PROTO_MAX_STEP_IDX      6U

typedef enum {
    SIG_MSG_REQ = 0x01,
    SIG_MSG_RSP = 0x02,
    SIG_MSG_EVT = 0x03,
} sig_msg_type_t;

typedef enum {
    SIG_CMD_PING              = 0x01,
    SIG_CMD_GET_INFO          = 0x02,
    SIG_CMD_GET_STATE         = 0x10,
    SIG_CMD_SET_CHANNEL       = 0x11,
    SIG_CMD_SET_OUTPUT_ALL    = 0x12,
    SIG_CMD_SET_ACTIVE_UI     = 0x13,
    SIG_CMD_RESET_DEFAULTS    = 0x14,
    SIG_CMD_SET_SYNC_SNAPSHOT = 0x20,
    SIG_EVT_STATE_CHANGED     = 0x80,
    SIG_EVT_ERROR             = 0x81,
} sig_cmd_id_t;

typedef enum {
    SIG_STATUS_OK                = 0x00,
    SIG_STATUS_ERR_INVALID_CMD   = 0x01,
    SIG_STATUS_ERR_INVALID_PARAM = 0x02,
    SIG_STATUS_ERR_BUSY          = 0x03,
    SIG_STATUS_ERR_HW_FAULT      = 0x04,
    SIG_STATUS_ERR_CRC           = 0x05,
    SIG_STATUS_ERR_UNSUPPORTED   = 0x06,
} sig_status_t;

typedef enum {
    SIG_CH_MASK_WAVE    = (1U << 0),
    SIG_CH_MASK_FREQ    = (1U << 1),
    SIG_CH_MASK_PHASE   = (1U << 2),
    SIG_CH_MASK_GAIN    = (1U << 3),
    SIG_CH_MASK_ENABLED = (1U << 4),
} sig_chan_mask_t;

typedef enum {
    SIG_UI_MASK_ACTIVE_CH    = (1U << 0),
    SIG_UI_MASK_ACTIVE_PARAM = (1U << 1),
    SIG_UI_MASK_STEP_IDX     = (1U << 2),
} sig_ui_mask_t;

typedef struct {
    uint32_t freq_hz;
    uint16_t phase_deg;
    uint8_t wave;
    uint8_t gain_pct;
    uint8_t enabled;
} sig_proto_chan_t;

typedef struct {
    sig_proto_chan_t ch[2];
    uint8_t active_ch;
    uint8_t active_param;
    uint8_t freq_step_idx;
    uint8_t flags;
} sig_proto_state_t;

typedef struct {
    uint32_t (*get_uptime_ms)(void);
    void (*get_state)(sig_proto_state_t *out_state);
    uint8_t (*set_channel)(uint8_t channel, uint8_t mask, const sig_proto_chan_t *in_ch, sig_proto_state_t *out_state);
    uint8_t (*set_output_all)(uint8_t ch_mask, uint8_t en_mask, sig_proto_state_t *out_state);
    uint8_t (*set_active_ui)(uint8_t active_ch, uint8_t active_param, uint8_t step_idx, uint8_t mask, sig_proto_state_t *out_state);
    uint8_t (*reset_defaults)(sig_proto_state_t *out_state);
    uint8_t (*set_sync_snapshot)(const sig_proto_chan_t *ch1, const sig_proto_chan_t *ch2, sig_proto_state_t *out_state);
    void (*tx_bytes)(const uint8_t *data, size_t len);
} sig_proto_ops_t;

typedef struct {
    uint8_t rx_buf[544];
    size_t rx_len;
    uint32_t crc_errors;
    uint32_t rx_frames;
    uint32_t tx_frames;
    uint8_t evt_seq;
    sig_proto_ops_t ops;
} sig_proto_ctx_t;

void sig_proto_init(sig_proto_ctx_t *ctx, const sig_proto_ops_t *ops);
void sig_proto_reset(sig_proto_ctx_t *ctx);
void sig_proto_feed(sig_proto_ctx_t *ctx, const uint8_t *data, size_t len);
void sig_proto_send_state_event(sig_proto_ctx_t *ctx, const sig_proto_state_t *state);
void sig_proto_send_error_event(sig_proto_ctx_t *ctx, uint16_t err_code, uint8_t source, uint8_t severity);

uint16_t sig_proto_crc16(const uint8_t *data, size_t len);
size_t sig_proto_encode_frame(uint8_t *out_buf, size_t cap, uint8_t type, uint8_t seq,
                              uint8_t cmd, uint8_t status, const uint8_t *payload, uint16_t payload_len);
void sig_proto_encode_device_state(uint8_t *dst28, const sig_proto_state_t *state);

#ifdef __cplusplus
}
#endif
