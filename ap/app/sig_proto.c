#include "sig_proto.h"

#include <string.h>

static inline uint16_t read_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t read_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static inline void write_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static inline void write_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static void encode_chan_state(uint8_t *dst12, const sig_proto_chan_t *ch)
{
    write_u32_le(dst12 + 0, ch->freq_hz);
    write_u16_le(dst12 + 4, ch->phase_deg);
    dst12[6] = ch->wave;
    dst12[7] = ch->gain_pct;
    dst12[8] = ch->enabled ? 1U : 0U;
    dst12[9] = 0U;
    dst12[10] = 0U;
    dst12[11] = 0U;
}

static void decode_chan_state(const uint8_t *src12, sig_proto_chan_t *out)
{
    out->freq_hz = read_u32_le(src12 + 0);
    out->phase_deg = read_u16_le(src12 + 4);
    out->wave = src12[6];
    out->gain_pct = src12[7];
    out->enabled = (src12[8] != 0U) ? 1U : 0U;
}

uint16_t sig_proto_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000U) {
                crc = (uint16_t)((crc << 1) ^ 0x1021U);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

void sig_proto_encode_device_state(uint8_t *dst28, const sig_proto_state_t *state)
{
    encode_chan_state(dst28 + 0, &state->ch[0]);
    encode_chan_state(dst28 + 12, &state->ch[1]);
    dst28[24] = state->active_ch;
    dst28[25] = state->active_param;
    dst28[26] = state->freq_step_idx;
    dst28[27] = state->flags;
}

size_t sig_proto_encode_frame(uint8_t *out_buf, size_t cap, uint8_t type, uint8_t seq,
                              uint8_t cmd, uint8_t status, const uint8_t *payload, uint16_t payload_len)
{
    if (!out_buf || payload_len > SIG_PROTO_MAX_PAYLOAD) {
        return 0U;
    }

    size_t total = SIG_PROTO_HEADER_SIZE + (size_t)payload_len + SIG_PROTO_CRC_SIZE;
    if (cap < total) {
        return 0U;
    }

    out_buf[0] = SIG_PROTO_SOF0;
    out_buf[1] = SIG_PROTO_SOF1;
    out_buf[2] = SIG_PROTO_VERSION;
    out_buf[3] = type;
    out_buf[4] = seq;
    out_buf[5] = cmd;
    out_buf[6] = status;
    write_u16_le(out_buf + 7, payload_len);

    if (payload_len > 0U && payload != NULL) {
        memcpy(out_buf + SIG_PROTO_HEADER_SIZE, payload, payload_len);
    }

    uint16_t crc = sig_proto_crc16(out_buf + 2, (SIG_PROTO_HEADER_SIZE - 2U) + (size_t)payload_len);
    write_u16_le(out_buf + SIG_PROTO_HEADER_SIZE + payload_len, crc);
    return total;
}

static void send_frame(sig_proto_ctx_t *ctx, uint8_t type, uint8_t seq, uint8_t cmd,
                       uint8_t status, const uint8_t *payload, uint16_t payload_len)
{
    if (!ctx->ops.tx_bytes) {
        return;
    }

    uint8_t frame[SIG_PROTO_MAX_FRAME_SIZE];
    size_t n = sig_proto_encode_frame(frame, sizeof(frame), type, seq, cmd, status, payload, payload_len);
    if (n > 0U) {
        ctx->tx_frames++;
        ctx->ops.tx_bytes(frame, n);
    }
}

static void send_state_rsp(sig_proto_ctx_t *ctx, uint8_t seq, uint8_t cmd, const sig_proto_state_t *st)
{
    uint8_t payload[28];
    sig_proto_encode_device_state(payload, st);
    send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_OK, payload, sizeof(payload));
}

static void dispatch_request(sig_proto_ctx_t *ctx, uint8_t seq, uint8_t cmd,
                             const uint8_t *payload, uint16_t len)
{
    switch (cmd) {
    case SIG_CMD_PING: {
        uint32_t host_ts = (len >= 4U) ? read_u32_le(payload) : 0U;
        uint32_t uptime = ctx->ops.get_uptime_ms ? ctx->ops.get_uptime_ms() : 0U;
        uint8_t rsp[8];
        write_u32_le(rsp + 0, uptime);
        write_u32_le(rsp + 4, host_ts);
        send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_OK, rsp, sizeof(rsp));
        break;
    }

    case SIG_CMD_GET_INFO: {
        uint8_t info[40];
        memset(info, 0, sizeof(info));
        info[0] = 1U; /* proto_major */
        info[1] = 0U; /* proto_minor */
        info[2] = 1U; /* fw_major */
        info[3] = 0U; /* fw_minor */
        info[4] = 0U; /* fw_patch */
        info[5] = 2U; /* channel_count */
        write_u32_le(info + 8, SIG_PROTO_MCLK_HZ);
        write_u32_le(info + 12, SIG_PROTO_FREQ_MIN_HZ);
        write_u32_le(info + 16, SIG_PROTO_FREQ_MAX_HZ);
        write_u32_le(info + 20, 0x1FU); /* AD9833|MCP4725|ST7789|EC11|BLE_GATT */
        memcpy(info + 24, "BK7258-SIGGEN", 13);
        send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_OK, info, sizeof(info));
        break;
    }

    case SIG_CMD_GET_STATE: {
        if (!ctx->ops.get_state) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_UNSUPPORTED, NULL, 0U);
            break;
        }
        sig_proto_state_t st;
        memset(&st, 0, sizeof(st));
        ctx->ops.get_state(&st);
        send_state_rsp(ctx, seq, cmd, &st);
        break;
    }

    case SIG_CMD_SET_CHANNEL: {
        if (len < 16U) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_INVALID_PARAM, NULL, 0U);
            break;
        }
        uint8_t channel = payload[0];
        uint8_t mask = payload[1];
        if (channel > 1U) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_INVALID_PARAM, NULL, 0U);
            break;
        }
        if (!ctx->ops.set_channel) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_UNSUPPORTED, NULL, 0U);
            break;
        }
        sig_proto_chan_t ch_in;
        sig_proto_state_t st;
        memset(&st, 0, sizeof(st));
        decode_chan_state(payload + 4, &ch_in);
        uint8_t status = ctx->ops.set_channel(channel, mask, &ch_in, &st);
        if (status != SIG_STATUS_OK) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, status, NULL, 0U);
        } else {
            send_state_rsp(ctx, seq, cmd, &st);
        }
        break;
    }

    case SIG_CMD_SET_OUTPUT_ALL: {
        if (len < 2U) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_INVALID_PARAM, NULL, 0U);
            break;
        }
        if (!ctx->ops.set_output_all) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_UNSUPPORTED, NULL, 0U);
            break;
        }
        sig_proto_state_t st;
        memset(&st, 0, sizeof(st));
        uint8_t status = ctx->ops.set_output_all(payload[0], payload[1], &st);
        if (status != SIG_STATUS_OK) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, status, NULL, 0U);
        } else {
            send_state_rsp(ctx, seq, cmd, &st);
        }
        break;
    }

    case SIG_CMD_SET_ACTIVE_UI: {
        if (len < 4U) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_INVALID_PARAM, NULL, 0U);
            break;
        }
        if (!ctx->ops.set_active_ui) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_UNSUPPORTED, NULL, 0U);
            break;
        }
        sig_proto_state_t st;
        memset(&st, 0, sizeof(st));
        uint8_t status = ctx->ops.set_active_ui(payload[0], payload[1], payload[2], payload[3], &st);
        if (status != SIG_STATUS_OK) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, status, NULL, 0U);
        } else {
            send_state_rsp(ctx, seq, cmd, &st);
        }
        break;
    }

    case SIG_CMD_RESET_DEFAULTS: {
        if (!ctx->ops.reset_defaults) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_UNSUPPORTED, NULL, 0U);
            break;
        }
        sig_proto_state_t st;
        memset(&st, 0, sizeof(st));
        uint8_t status = ctx->ops.reset_defaults(&st);
        if (status != SIG_STATUS_OK) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, status, NULL, 0U);
        } else {
            send_state_rsp(ctx, seq, cmd, &st);
        }
        break;
    }

    case SIG_CMD_SET_SYNC_SNAPSHOT: {
        if (len < 24U) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_INVALID_PARAM, NULL, 0U);
            break;
        }
        if (!ctx->ops.set_sync_snapshot) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_UNSUPPORTED, NULL, 0U);
            break;
        }
        sig_proto_chan_t ch1, ch2;
        sig_proto_state_t st;
        memset(&st, 0, sizeof(st));
        decode_chan_state(payload + 0, &ch1);
        decode_chan_state(payload + 12, &ch2);
        uint8_t status = ctx->ops.set_sync_snapshot(&ch1, &ch2, &st);
        if (status != SIG_STATUS_OK) {
            send_frame(ctx, SIG_MSG_RSP, seq, cmd, status, NULL, 0U);
        } else {
            send_state_rsp(ctx, seq, cmd, &st);
        }
        break;
    }

    default:
        send_frame(ctx, SIG_MSG_RSP, seq, cmd, SIG_STATUS_ERR_INVALID_CMD, NULL, 0U);
        break;
    }
}

static void drop_rx_prefix(sig_proto_ctx_t *ctx, size_t count)
{
    if (count >= ctx->rx_len) {
        ctx->rx_len = 0U;
        return;
    }
    memmove(ctx->rx_buf, ctx->rx_buf + count, ctx->rx_len - count);
    ctx->rx_len -= count;
}

static void process_rx_buffer(sig_proto_ctx_t *ctx)
{
    while (ctx->rx_len >= (SIG_PROTO_HEADER_SIZE + SIG_PROTO_CRC_SIZE)) {
        if (ctx->rx_buf[0] != SIG_PROTO_SOF0) {
            const uint8_t *found = (const uint8_t *)memchr(ctx->rx_buf, SIG_PROTO_SOF0, ctx->rx_len);
            if (!found) {
                ctx->rx_len = 0U;
                break;
            }
            drop_rx_prefix(ctx, (size_t)(found - ctx->rx_buf));
            if (ctx->rx_len < 2U) {
                break;
            }
        }

        if (ctx->rx_buf[1] != SIG_PROTO_SOF1) {
            drop_rx_prefix(ctx, 1U);
            continue;
        }

        uint8_t ver = ctx->rx_buf[2];
        uint16_t payload_len = read_u16_le(ctx->rx_buf + 7);
        if (ver != SIG_PROTO_VERSION || payload_len > SIG_PROTO_MAX_PAYLOAD) {
            drop_rx_prefix(ctx, 1U);
            continue;
        }

        size_t total_len = SIG_PROTO_HEADER_SIZE + (size_t)payload_len + SIG_PROTO_CRC_SIZE;
        if (ctx->rx_len < total_len) {
            break;
        }

        uint16_t expected_crc = sig_proto_crc16(ctx->rx_buf + 2, (SIG_PROTO_HEADER_SIZE - 2U) + (size_t)payload_len);
        uint16_t actual_crc = read_u16_le(ctx->rx_buf + SIG_PROTO_HEADER_SIZE + payload_len);
        if (expected_crc != actual_crc) {
            ctx->crc_errors++;
            if (ctx->rx_buf[3] == SIG_MSG_REQ) {
                send_frame(ctx, SIG_MSG_RSP, ctx->rx_buf[4], ctx->rx_buf[5], SIG_STATUS_ERR_CRC, NULL, 0U);
            }
            drop_rx_prefix(ctx, 1U);
            continue;
        }

        uint8_t msg_type = ctx->rx_buf[3];
        uint8_t seq = ctx->rx_buf[4];
        uint8_t cmd = ctx->rx_buf[5];
        const uint8_t *payload = ctx->rx_buf + SIG_PROTO_HEADER_SIZE;
        ctx->rx_frames++;

        if (msg_type == SIG_MSG_REQ) {
            dispatch_request(ctx, seq, cmd, payload, payload_len);
        }

        drop_rx_prefix(ctx, total_len);
    }
}

void sig_proto_init(sig_proto_ctx_t *ctx, const sig_proto_ops_t *ops)
{
    if (!ctx) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->evt_seq = 1U;
    if (ops) {
        ctx->ops = *ops;
    }
}

void sig_proto_reset(sig_proto_ctx_t *ctx)
{
    if (!ctx) {
        return;
    }
    ctx->rx_len = 0U;
}

void sig_proto_feed(sig_proto_ctx_t *ctx, const uint8_t *data, size_t len)
{
    if (!ctx || !data || len == 0U) {
        return;
    }

    size_t offset = 0U;
    while (offset < len) {
        size_t space = sizeof(ctx->rx_buf) - ctx->rx_len;
        if (space == 0U) {
            /* Buffer full without valid frame: slide half buffer to recover sync */
            drop_rx_prefix(ctx, sizeof(ctx->rx_buf) / 2U);
            space = sizeof(ctx->rx_buf) - ctx->rx_len;
        }
        size_t chunk = ((len - offset) < space) ? (len - offset) : space;
        memcpy(ctx->rx_buf + ctx->rx_len, data + offset, chunk);
        ctx->rx_len += chunk;
        offset += chunk;
        process_rx_buffer(ctx);
    }
}

void sig_proto_send_state_event(sig_proto_ctx_t *ctx, const sig_proto_state_t *state)
{
    if (!ctx || !state) {
        return;
    }
    uint8_t payload[28];
    sig_proto_encode_device_state(payload, state);
    send_frame(ctx, SIG_MSG_EVT, ctx->evt_seq++, SIG_EVT_STATE_CHANGED, SIG_STATUS_OK, payload, sizeof(payload));
}

void sig_proto_send_error_event(sig_proto_ctx_t *ctx, uint16_t err_code, uint8_t source, uint8_t severity)
{
    if (!ctx) {
        return;
    }
    uint8_t payload[4];
    write_u16_le(payload + 0, err_code);
    payload[2] = source;
    payload[3] = severity;
    send_frame(ctx, SIG_MSG_EVT, ctx->evt_seq++, SIG_EVT_ERROR, SIG_STATUS_OK, payload, sizeof(payload));
}
