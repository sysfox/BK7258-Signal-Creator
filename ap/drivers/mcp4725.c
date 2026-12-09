#include "mcp4725.h"
#include "board_pins.h"

#include <os/os.h>
#include <driver/gpio.h>
#include <driver/i2c.h>
#include <components/log.h>

extern bk_err_t gpio_dev_map(gpio_id_t gpio_id, gpio_dev_t dev);
extern bk_err_t gpio_dev_unmap(gpio_id_t gpio_id);

#define TAG "mcp4725"

/* 7-bit I2C addresses per docs/BK7258_wiring.md */
#define MCP4725_ADDR_CH1        0x61U   /* U6:  A0 -> A3V3 */
#define MCP4725_ADDR_CH2        0x60U   /* U12: A0 -> AGND */
#define MCP4725_I2C_TIMEOUT_MS  20U

/*
 * AD603 GNEG bias is ~1.055V (3.3V * 4.7k / (10k + 4.7k)).
 * Map 0..100% gain across 0.45V..1.65V (DAC codes 558..2048) for linear AD603 control.
 */
#define DAC_CODE_GAIN_MIN       558U
#define DAC_CODE_GAIN_MAX       2048U

static const uint8_t s_addrs[MCP4725_CH_MAX] = {
    MCP4725_ADDR_CH1,
    MCP4725_ADDR_CH2,
};

static beken_mutex_t s_lock = NULL;
static bool s_inited = false;

bk_err_t mcp4725_init(void)
{
    if (s_inited) {
        return BK_OK;
    }

    bk_err_t ret = bk_gpio_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    ret = bk_i2c_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    i2c_config_t cfg = {
        .baud_rate  = I2C_BAUD_RATE_100KHZ,
        .addr_mode  = I2C_ADDR_MODE_7BIT,
        .slave_addr = 0,
    };

    ret = bk_i2c_init(I2C_ID_1, &cfg);
    if (ret != BK_OK) {
        BK_LOGE(TAG, "bk_i2c_init(I2C_ID_1) failed: %d\r\n", ret);
        return ret;
    }

    /* Map actual board I2C pins (GPIO_42/43) to I2C1 explicitly */
    gpio_dev_unmap(PIN_DAC_SCL);
    gpio_dev_unmap(PIN_DAC_SDA);
    gpio_dev_map(PIN_DAC_SCL, GPIO_DEV_I2C1_SCL);
    gpio_dev_map(PIN_DAC_SDA, GPIO_DEV_I2C1_SDA);
    bk_gpio_pull_up(PIN_DAC_SCL);
    bk_gpio_pull_up(PIN_DAC_SDA);

    ret = rtos_init_mutex(&s_lock);
    if (ret != BK_OK) {
        return ret;
    }

    s_inited = true;

    for (int ch = 0; ch < MCP4725_CH_MAX; ch++) {
        bk_err_t wr = mcp4725_set_raw((mcp4725_chan_t)ch, 0U);
        if (wr != BK_OK) {
            BK_LOGW(TAG, "MCP4725 CH%d (0x%02X) not responding (%d)\r\n",
                    ch + 1, s_addrs[ch], wr);
        }
    }

    BK_LOGI(TAG, "MCP4725 I2C1 driver initialized (CH1=0x61, CH2=0x60)\r\n");
    return BK_OK;
}

bk_err_t mcp4725_set_raw(mcp4725_chan_t ch, uint16_t code)
{
    if (!s_inited || ch >= MCP4725_CH_MAX) {
        return BK_ERR_PARAM;
    }
    if (code > 4095U) {
        code = 4095U;
    }

    /* MCP4725 Fast Mode Write: [0 0 PD1=0 PD0=0 D11..D8] [D7..D0] */
    uint8_t buf[2] = {
        (uint8_t)((code >> 8) & 0x0FU),
        (uint8_t)(code & 0xFFU),
    };

    rtos_lock_mutex(&s_lock);
    bk_err_t ret = bk_i2c_master_write(I2C_ID_1, s_addrs[ch], buf, sizeof(buf), MCP4725_I2C_TIMEOUT_MS);
    rtos_unlock_mutex(&s_lock);

    return ret;
}

bk_err_t mcp4725_set_gain_pct(mcp4725_chan_t ch, uint8_t gain_pct, bool enabled)
{
    if (!enabled) {
        return mcp4725_set_raw(ch, 0U);
    }
    if (gain_pct > 100U) {
        gain_pct = 100U;
    }
    uint32_t span = DAC_CODE_GAIN_MAX - DAC_CODE_GAIN_MIN;
    uint16_t code = (uint16_t)(DAC_CODE_GAIN_MIN + ((uint32_t)gain_pct * span + 50U) / 100U);
    return mcp4725_set_raw(ch, code);
}
