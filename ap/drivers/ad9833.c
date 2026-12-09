#include "ad9833.h"
#include "board_pins.h"

#include <string.h>
#include <os/os.h>
#include <driver/gpio.h>
#include <driver/spi.h>
#include <components/log.h>
#include "bk_misc.h"

extern bk_err_t gpio_dev_map(gpio_id_t gpio_id, gpio_dev_t dev);
extern bk_err_t gpio_dev_unmap(gpio_id_t gpio_id);

#define TAG "ad9833"

#define AD9833_SPI_BAUD_HZ      4000000U

/* AD9833 Control Register bits */
#define AD9833_CTRL_B28         (1U << 13)
#define AD9833_CTRL_FSEL        (1U << 11)
#define AD9833_CTRL_PSEL        (1U << 10)
#define AD9833_CTRL_RESET       (1U << 8)
#define AD9833_CTRL_SLEEP1      (1U << 7)
#define AD9833_CTRL_SLEEP12     (1U << 6)
#define AD9833_CTRL_OPBITEN     (1U << 5)
#define AD9833_CTRL_DIV2        (1U << 3)
#define AD9833_CTRL_MODE        (1U << 1)

/* AD9833 Register address prefixes */
#define AD9833_ADDR_FREQ0       0x4000U
#define AD9833_ADDR_FREQ1       0x8000U
#define AD9833_ADDR_PHASE0      0xC000U
#define AD9833_ADDR_PHASE1      0xE000U

typedef struct {
    gpio_id_t cs_pin;
    uint8_t active_bank;
} ad9833_chan_state_t;

static beken_mutex_t s_lock = NULL;
static bool s_inited = false;
static ad9833_chan_state_t s_ch[AD9833_CH_MAX] = {
    { .cs_pin = PIN_AD9833_CS1, .active_bank = 0 },
    { .cs_pin = PIN_AD9833_CS2, .active_bank = 0 },
};

static void config_cs_pin(gpio_id_t pin)
{
    gpio_config_t cfg = {
        .io_mode   = GPIO_OUTPUT_ENABLE,
        .pull_mode = GPIO_PULL_DISABLE,
        .func_mode = GPIO_SECOND_FUNC_DISABLE,
    };
    gpio_dev_unmap(pin);
    bk_gpio_set_config(pin, &cfg);
    bk_gpio_set_capacity(pin, 2);
    bk_gpio_set_output_high(pin);
}

static bk_err_t write_word(ad9833_chan_t ch, uint16_t word)
{
    gpio_id_t cs = s_ch[ch].cs_pin;
    uint8_t tx[2] = {
        (uint8_t)(word >> 8),
        (uint8_t)(word & 0xFFU),
    };

    bk_gpio_set_output_low(cs);
    bk_delay_us(1);
    bk_err_t ret = bk_spi_write_bytes(SPI_ID_1, tx, sizeof(tx));
    bk_delay_us(1);
    bk_gpio_set_output_high(cs);
    bk_delay_us(1);
    return ret;
}

static uint16_t build_ctrl_word(ad9833_wave_t wave, uint8_t bank, bool enabled)
{
    uint16_t ctrl = AD9833_CTRL_B28;

    if (bank != 0U) {
        ctrl |= AD9833_CTRL_FSEL | AD9833_CTRL_PSEL;
    }

    switch (wave) {
    case AD9833_WAVE_TRIANGLE:
        ctrl |= AD9833_CTRL_MODE;
        break;
    case AD9833_WAVE_SQUARE:
        ctrl |= AD9833_CTRL_OPBITEN | AD9833_CTRL_DIV2;
        break;
    case AD9833_WAVE_SINE:
    default:
        break;
    }

    if (!enabled) {
        ctrl |= AD9833_CTRL_RESET | AD9833_CTRL_SLEEP1 | AD9833_CTRL_SLEEP12;
    }

    return ctrl;
}

static uint32_t calc_freq_reg(uint32_t freq_hz)
{
    if (freq_hz < AD9833_FREQ_MIN_HZ) {
        freq_hz = AD9833_FREQ_MIN_HZ;
    } else if (freq_hz > AD9833_FREQ_MAX_HZ) {
        freq_hz = AD9833_FREQ_MAX_HZ;
    }
    uint64_t num = (uint64_t)freq_hz * (1ULL << 28) + (AD9833_MCLK_HZ / 2ULL);
    return (uint32_t)(num / AD9833_MCLK_HZ) & 0x0FFFFFFFUL;
}

static uint16_t calc_phase_reg(uint16_t phase_deg)
{
    uint32_t deg = phase_deg % 360U;
    return (uint16_t)(((deg * 4096U + 180U) / 360U) & 0x0FFFU);
}

bk_err_t ad9833_init(void)
{
    if (s_inited) {
        return BK_OK;
    }

    bk_err_t ret = bk_gpio_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    ret = bk_spi_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    spi_config_t spi_cfg = {0};
    spi_cfg.role       = SPI_ROLE_MASTER;
    spi_cfg.bit_width  = SPI_BIT_WIDTH_8BITS;
    spi_cfg.polarity   = SPI_POLARITY_HIGH;   /* SCLK idles high (SPI Mode 2) */
    spi_cfg.phase      = SPI_PHASE_1ST_EDGE;  /* AD9833 samples SDATA on falling edge */
    spi_cfg.wire_mode  = SPI_3WIRE_MODE;
    spi_cfg.baud_rate  = AD9833_SPI_BAUD_HZ;
    spi_cfg.bit_order  = SPI_MSB_FIRST;
#if CONFIG_SPI_DMA
    spi_cfg.dma_mode   = SPI_DMA_MODE_DISABLE;
#endif

    ret = bk_spi_init(SPI_ID_1, &spi_cfg);
    if (ret != BK_OK) {
        BK_LOGE(TAG, "bk_spi_init(SPI_ID_1) failed: %d\r\n", ret);
        return ret;
    }

    /*
     * bk_spi_init(SPI_ID_1) maps default SPI1 pins (GPIO_2..5), where:
     *   - GPIO_3 is CH1 FSYNC (driven manually as GPIO)
     *   - GPIO_5 is KEY3 on this board (must be released from SPI1_MISO)
     */
    gpio_dev_unmap(PIN_KEY3);
    config_cs_pin(PIN_AD9833_CS1);
    config_cs_pin(PIN_AD9833_CS2);

    gpio_dev_unmap(PIN_AD9833_SCK);
    gpio_dev_map(PIN_AD9833_SCK, GPIO_DEV_SPI1_SCK);
    bk_gpio_pull_up(PIN_AD9833_SCK);
    bk_gpio_set_capacity(PIN_AD9833_SCK, 2);

    gpio_dev_unmap(PIN_AD9833_SDA);
    gpio_dev_map(PIN_AD9833_SDA, GPIO_DEV_SPI1_MOSI);
    bk_gpio_set_capacity(PIN_AD9833_SDA, 2);

    ret = rtos_init_mutex(&s_lock);
    if (ret != BK_OK) {
        return ret;
    }

    s_inited = true;

    /* Put both AD9833 chips in RESET with B28=1 before loading frequency banks */
    write_word(AD9833_CH1, AD9833_CTRL_B28 | AD9833_CTRL_RESET);
    write_word(AD9833_CH2, AD9833_CTRL_B28 | AD9833_CTRL_RESET);

    /* Reset and mute both DDS channels with clean initial 1 kHz / 10 kHz registers */
    const ad9833_config_t init_ch1 = {
        .wave = AD9833_WAVE_SINE, .freq_hz = 1000UL, .phase_deg = 0U, .enabled = false
    };
    const ad9833_config_t init_ch2 = {
        .wave = AD9833_WAVE_TRIANGLE, .freq_hz = 10000UL, .phase_deg = 0U, .enabled = false
    };
    ad9833_apply(AD9833_CH1, &init_ch1);
    ad9833_apply(AD9833_CH2, &init_ch2);

    BK_LOGI(TAG, "Dual AD9833 initialized on SPI1 (4 MHz, Mode 2)\r\n");
    return BK_OK;
}

bk_err_t ad9833_apply(ad9833_chan_t ch, const ad9833_config_t *cfg)
{
    if (!s_inited || ch >= AD9833_CH_MAX || cfg == NULL) {
        return BK_ERR_PARAM;
    }

    uint32_t freq_reg = calc_freq_reg(cfg->freq_hz);
    uint16_t phase_reg = calc_phase_reg(cfg->phase_deg);

    rtos_lock_mutex(&s_lock);

    uint8_t next_bank = s_ch[ch].active_bank ^ 1U;
    uint16_t freq_addr = (next_bank == 0U) ? AD9833_ADDR_FREQ0 : AD9833_ADDR_FREQ1;
    uint16_t phase_addr = (next_bank == 0U) ? AD9833_ADDR_PHASE0 : AD9833_ADDR_PHASE1;

    uint16_t freq_lsb = (uint16_t)(freq_addr | (freq_reg & 0x3FFFU));
    uint16_t freq_msb = (uint16_t)(freq_addr | ((freq_reg >> 14) & 0x3FFFU));
    uint16_t phase_word = (uint16_t)(phase_addr | phase_reg);
    uint16_t ctrl_word = build_ctrl_word(cfg->wave, next_bank, cfg->enabled);

    /* Keep B28=1 active, preload inactive bank, then switch atomically */
    bk_err_t ret = write_word(ch, freq_lsb);
    if (ret == BK_OK) {
        ret = write_word(ch, freq_msb);
    }
    if (ret == BK_OK) {
        ret = write_word(ch, phase_word);
    }
    if (ret == BK_OK) {
        ret = write_word(ch, ctrl_word);
    }
    if (ret == BK_OK) {
        s_ch[ch].active_bank = next_bank;
    }

    rtos_unlock_mutex(&s_lock);
    return ret;
}
