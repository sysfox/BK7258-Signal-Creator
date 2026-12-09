#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AD9833_MCLK_HZ      25000000UL
#define AD9833_FREQ_MIN_HZ  1UL
#define AD9833_FREQ_MAX_HZ  12500000UL

typedef enum {
    AD9833_CH1 = 0,
    AD9833_CH2 = 1,
    AD9833_CH_MAX
} ad9833_chan_t;

typedef enum {
    AD9833_WAVE_SINE = 0,
    AD9833_WAVE_TRIANGLE,
    AD9833_WAVE_SQUARE,
    AD9833_WAVE_MAX
} ad9833_wave_t;

typedef struct {
    ad9833_wave_t wave;
    uint32_t freq_hz;
    uint16_t phase_deg;
    bool enabled;
} ad9833_config_t;

/**
 * @brief Initialize SPI1 bus and both AD9833 DDS channels (default muted).
 */
bk_err_t ad9833_init(void);

/**
 * @brief Apply waveform, frequency, phase, and enable state to one AD9833 channel.
 */
bk_err_t ad9833_apply(ad9833_chan_t ch, const ad9833_config_t *cfg);

#ifdef __cplusplus
}
#endif
