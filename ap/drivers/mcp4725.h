#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MCP4725_CH1 = 0,
    MCP4725_CH2 = 1,
    MCP4725_CH_MAX
} mcp4725_chan_t;

/**
 * @brief Initialize I2C1 and both MCP4725 gain DACs (muted at 0V).
 */
bk_err_t mcp4725_init(void);

/**
 * @brief Set raw 12-bit DAC code (0..4095).
 */
bk_err_t mcp4725_set_raw(mcp4725_chan_t ch, uint16_t code);

/**
 * @brief Set AD603 gain percentage (0..100%) or mute when enabled is false.
 */
bk_err_t mcp4725_set_gain_pct(mcp4725_chan_t ch, uint8_t gain_pct, bool enabled);

#ifdef __cplusplus
}
#endif
