#include "st7789_spi.h"
#include "board_pins.h"
#include "font8x16.h"

#include <string.h>
#include <os/os.h>
#include <driver/gpio.h>
#include <driver/spi.h>
#include <driver/dma.h>
#include <soc/soc.h>
#include "gpio_struct.h"
#include "spi_struct.h"
#include "spi_ll.h"

extern bk_err_t gpio_dev_map(gpio_id_t gpio_id, gpio_dev_t dev);
extern bk_err_t gpio_dev_unmap(gpio_id_t gpio_id);

#define AON_GPIO_HW     ((gpio_hw_t *)SOC_AON_GPIO_REG_BASE)
#define SPI0_HW         ((spi_hw_t *)SOC_SPI_REG_BASE)
#define SPI0_BAUD_HZ    49000000U

#define FILL_BUF_BYTES  4096U
#define TEXT_BATCH_CHARS 20U

static uint32_t s_cs_hi, s_cs_lo;
static uint32_t s_dc_hi, s_dc_lo;

static uint8_t s_fill_buf[FILL_BUF_BYTES] __attribute__((aligned(4)));
static uint8_t s_text_buf[TEXT_BATCH_CHARS * 8U * 16U * 2U] __attribute__((aligned(4)));

static inline void gpio_fast_write(gpio_id_t pin, uint32_t val)
{
    AON_GPIO_HW->gpio_num[pin].cfg.v = val;
}

static void spi_tx_buffer(const uint8_t *data, uint32_t len)
{
    while (len > 0U) {
        uintptr_t misalign = (uintptr_t)data & 3U;
        if (misalign != 0U && len >= 36U) {
            uint32_t head = (uint32_t)(4U - misalign);
            bk_spi_write_bytes(SPI_ID_0, data, head);
            data += head;
            len -= head;
            continue;
        }
        if (((uintptr_t)data & 3U) == 0U && len >= 32U) {
            uint32_t dma_len = len & ~3U;
            bk_spi_dma_write_bytes(SPI_ID_0, data, dma_len);
            data += dma_len;
            len -= dma_len;
            continue;
        }
        bk_spi_write_bytes(SPI_ID_0, data, len);
        break;
    }
}

static void lcd_write_cmd(uint8_t cmd)
{
    gpio_fast_write(PIN_TFT_CS, s_cs_lo);
    gpio_fast_write(PIN_TFT_DC, s_dc_lo);
    bk_spi_write_bytes(SPI_ID_0, &cmd, 1);
    gpio_fast_write(PIN_TFT_CS, s_cs_hi);
}

static void lcd_write_data8(uint8_t data)
{
    gpio_fast_write(PIN_TFT_CS, s_cs_lo);
    gpio_fast_write(PIN_TFT_DC, s_dc_hi);
    bk_spi_write_bytes(SPI_ID_0, &data, 1);
    gpio_fast_write(PIN_TFT_CS, s_cs_hi);
}

static void lcd_write_data_buf(const uint8_t *data, uint32_t len)
{
    gpio_fast_write(PIN_TFT_CS, s_cs_lo);
    gpio_fast_write(PIN_TFT_DC, s_dc_hi);
    spi_tx_buffer(data, len);
    gpio_fast_write(PIN_TFT_CS, s_cs_hi);
}

static void config_output_pin(gpio_id_t pin, bool initial_high, uint32_t capacity)
{
    gpio_config_t cfg = {
        .io_mode   = GPIO_OUTPUT_ENABLE,
        .pull_mode = GPIO_PULL_DISABLE,
        .func_mode = GPIO_SECOND_FUNC_DISABLE,
    };
    gpio_dev_unmap(pin);
    bk_gpio_set_config(pin, &cfg);
    bk_gpio_set_capacity(pin, capacity);
    if (initial_high) {
        bk_gpio_set_output_high(pin);
    } else {
        bk_gpio_set_output_low(pin);
    }
}

static void cache_pin_reg_masks(gpio_id_t pin, uint32_t *out_hi, uint32_t *out_lo)
{
    uint32_t base = AON_GPIO_HW->gpio_num[pin].cfg.v;
    *out_hi = base | (1U << 1);
    *out_lo = base & ~(1U << 1);
}

void st7789_backlight_set(bool on)
{
    if (on) {
        bk_gpio_set_output_high(PIN_TFT_BLK);
    } else {
        bk_gpio_set_output_low(PIN_TFT_BLK);
    }
}

bk_err_t st7789_init(uint16_t bg_color)
{
    bk_err_t ret = bk_gpio_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    ret = bk_dma_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    ret = bk_spi_driver_init();
    if (ret != BK_OK) {
        return ret;
    }

    config_output_pin(PIN_TFT_BLK, false, 1);
    config_output_pin(PIN_TFT_RES, true,  1);
    config_output_pin(PIN_TFT_CS,  true,  3);
    config_output_pin(PIN_TFT_DC,  true,  3);

    cache_pin_reg_masks(PIN_TFT_CS, &s_cs_hi, &s_cs_lo);
    cache_pin_reg_masks(PIN_TFT_DC, &s_dc_hi, &s_dc_lo);

    spi_config_t spi_cfg = {0};
    spi_cfg.role             = SPI_ROLE_MASTER;
    spi_cfg.bit_width        = SPI_BIT_WIDTH_8BITS;
    spi_cfg.polarity         = SPI_POLARITY_HIGH;
    spi_cfg.phase            = SPI_PHASE_2ND_EDGE;
    spi_cfg.wire_mode        = SPI_3WIRE_MODE;
    spi_cfg.baud_rate        = SPI0_BAUD_HZ;
    spi_cfg.bit_order        = SPI_MSB_FIRST;
#if CONFIG_SPI_DMA
    spi_cfg.dma_mode         = SPI_DMA_MODE_ENABLE;
    spi_cfg.spi_tx_dma_width = DMA_DATA_WIDTH_8BITS;
    spi_cfg.spi_rx_dma_width = DMA_DATA_WIDTH_8BITS;
#endif
    ret = bk_spi_init(SPI_ID_0, &spi_cfg);
    if (ret != BK_OK) {
        return ret;
    }

    /*
     * bk_spi_init() maps default SPI0 pins (GPIO_14..17), where GPIO_14 is
     * wired to AD9833 CS2 on this board. Release unused default pins and
     * route SPI0 SCK/MOSI to the actual TFT pins (GPIO_33 / GPIO_16).
     */
    gpio_dev_unmap(GPIO_14);
    gpio_dev_unmap(GPIO_15);
    gpio_dev_unmap(GPIO_17);
    config_output_pin(GPIO_14, true, 1);

    gpio_dev_unmap(PIN_TFT_SCK);
    gpio_dev_map(PIN_TFT_SCK, GPIO_DEV_SPI0_SCK);
    bk_gpio_set_capacity(PIN_TFT_SCK, 3);

    gpio_dev_unmap(PIN_TFT_SDA);
    gpio_dev_map(PIN_TFT_SDA, GPIO_DEV_SPI0_MOSI);
    bk_gpio_set_capacity(PIN_TFT_SDA, 3);

    /* TX-only display bus: eliminate inter-byte idle cycles */
    spi_ll_set_byte_interval(SPI0_HW, 0);

    /* Hardware reset */
    bk_gpio_set_output_low(PIN_TFT_RES);
    rtos_delay_milliseconds(100);
    bk_gpio_set_output_high(PIN_TFT_RES);
    rtos_delay_milliseconds(120);

    /* Sleep Out */
    lcd_write_cmd(0x11);
    rtos_delay_milliseconds(120);

    /* MADCTL: Landscape 320x240 rotated 180 deg from 0xA0 -> 0x60 (MY=0, MX=1, MV=1) */
    lcd_write_cmd(0x36);
    lcd_write_data8(0x60);

    /* COLMOD: 16-bit RGB565 */
    lcd_write_cmd(0x3A);
    lcd_write_data8(0x05);

    /* Porch & Gate settings tuned with FRCTRL2=0x00 for ~120Hz panel scan */
    lcd_write_cmd(0xB2);
    static const uint8_t porch_cfg[5] = { 0x06, 0x06, 0x00, 0x33, 0x33 };
    lcd_write_data_buf(porch_cfg, sizeof(porch_cfg));

    lcd_write_cmd(0xB7);
    lcd_write_data8(0x35);

    /* Power settings */
    lcd_write_cmd(0xBB);
    lcd_write_data8(0x28);

    lcd_write_cmd(0xC0);
    lcd_write_data8(0x2C);

    lcd_write_cmd(0xC2);
    lcd_write_data8(0x01);

    lcd_write_cmd(0xC3);
    lcd_write_data8(0x0B);

    lcd_write_cmd(0xC4);
    lcd_write_data8(0x20);

    /* FRCTRL2: 0x00 -> max normal-mode panel frame rate (~119-120Hz) */
    lcd_write_cmd(0xC6);
    lcd_write_data8(0x00);

    lcd_write_cmd(0xD0);
    static const uint8_t pwr_ctrl[2] = { 0xA4, 0xA1 };
    lcd_write_data_buf(pwr_ctrl, sizeof(pwr_ctrl));

    /* Positive & Negative Gamma */
    static const uint8_t gamma_pos[14] = {
        0xD0, 0x01, 0x08, 0x0F, 0x11, 0x2A, 0x36,
        0x55, 0x44, 0x3A, 0x0B, 0x06, 0x11, 0x20
    };
    static const uint8_t gamma_neg[14] = {
        0xD0, 0x02, 0x07, 0x0A, 0x0B, 0x18, 0x34,
        0x43, 0x4A, 0x2B, 0x1B, 0x1C, 0x22, 0x1F
    };

    lcd_write_cmd(0xE0);
    lcd_write_data_buf(gamma_pos, sizeof(gamma_pos));

    lcd_write_cmd(0xE1);
    lcd_write_data_buf(gamma_neg, sizeof(gamma_neg));

    /* Display ON */
    lcd_write_cmd(0x29);

    st7789_fill_rect(0, 0, ST7789_WIDTH, ST7789_HEIGHT, bg_color);
    st7789_backlight_set(true);

    return BK_OK;
}

void st7789_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint8_t caset[4] = {
        (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF),
        (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF)
    };
    uint8_t raset[4] = {
        (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF),
        (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF)
    };

    lcd_write_cmd(0x2A);
    lcd_write_data_buf(caset, 4);

    lcd_write_cmd(0x2B);
    lcd_write_data_buf(raset, 4);

    lcd_write_cmd(0x2C);
}

void st7789_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (w == 0 || h == 0 || x >= ST7789_WIDTH || y >= ST7789_HEIGHT) {
        return;
    }
    if (x + w > ST7789_WIDTH) {
        w = ST7789_WIDTH - x;
    }
    if (y + h > ST7789_HEIGHT) {
        h = ST7789_HEIGHT - y;
    }

    st7789_set_window(x, y, x + w - 1, y + h - 1);

    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFF);
    uint32_t total_bytes = (uint32_t)w * (uint32_t)h * 2U;
    uint32_t init_bytes = (total_bytes < FILL_BUF_BYTES) ? total_bytes : FILL_BUF_BYTES;

    for (uint32_t i = 0; i < init_bytes; i += 2U) {
        s_fill_buf[i]     = hi;
        s_fill_buf[i + 1] = lo;
    }

    gpio_fast_write(PIN_TFT_CS, s_cs_lo);
    gpio_fast_write(PIN_TFT_DC, s_dc_hi);
    uint32_t remain = total_bytes;
    while (remain > 0U) {
        uint32_t chunk = (remain < FILL_BUF_BYTES) ? remain : FILL_BUF_BYTES;
        spi_tx_buffer(s_fill_buf, chunk);
        remain -= chunk;
    }
    gpio_fast_write(PIN_TFT_CS, s_cs_hi);
}

void st7789_draw_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (w == 0 || h == 0) {
        return;
    }
    st7789_fill_rect(x, y, w, 1, color);
    if (h > 1) {
        st7789_fill_rect(x, y + h - 1, w, 1, color);
    }
    if (h > 2) {
        st7789_fill_rect(x, y + 1, 1, h - 2, color);
        if (w > 1) {
            st7789_fill_rect(x + w - 1, y + 1, 1, h - 2, color);
        }
    }
}

void st7789_blit_rgb565_be(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint8_t *rgb565_be)
{
    if (w == 0 || h == 0 || rgb565_be == NULL || x >= ST7789_WIDTH || y >= ST7789_HEIGHT) {
        return;
    }
    st7789_set_window(x, y, x + w - 1, y + h - 1);

    uint32_t bytes = (uint32_t)w * (uint32_t)h * 2U;
    lcd_write_data_buf(rgb565_be, bytes);
}

void st7789_draw_char(uint16_t x, uint16_t y, char ch, uint16_t fg, uint16_t bg)
{
    char buf[2] = { ch, '\0' };
    st7789_draw_text(x, y, buf, fg, bg);
}

void st7789_draw_text(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!str || y + 16U > ST7789_HEIGHT || x >= ST7789_WIDTH) {
        return;
    }

    uint16_t max_chars = (ST7789_WIDTH - x) / 8U;
    size_t total_len = strlen(str);
    if (total_len > max_chars) {
        total_len = max_chars;
    }
    if (total_len == 0U) {
        return;
    }

    uint8_t fg_hi = (uint8_t)(fg >> 8), fg_lo = (uint8_t)(fg & 0xFF);
    uint8_t bg_hi = (uint8_t)(bg >> 8), bg_lo = (uint8_t)(bg & 0xFF);

    size_t offset = 0;
    while (offset < total_len) {
        size_t batch = total_len - offset;
        if (batch > TEXT_BATCH_CHARS) {
            batch = TEXT_BATCH_CHARS;
        }

        uint16_t bx = (uint16_t)(x + offset * 8U);
        uint16_t bw = (uint16_t)(batch * 8U);
        uint32_t row_bytes = (uint32_t)bw * 2U;

        for (size_t c = 0; c < batch; c++) {
            char ch = str[offset + c];
            uint8_t idx = (ch >= 0x20 && ch <= 0x7E) ? (uint8_t)(ch - 0x20) : 0;
            const uint8_t *glyph = s_font8x16[idx];
            uint32_t col_base = (uint32_t)c * 16U;

            for (int row = 0; row < 16; row++) {
                uint8_t bits = glyph[row];
                uint8_t *dst = &s_text_buf[(uint32_t)row * row_bytes + col_base];
                for (int col = 0; col < 8; col++) {
                    if (bits & (0x80 >> col)) {
                        dst[col * 2 + 0] = fg_hi;
                        dst[col * 2 + 1] = fg_lo;
                    } else {
                        dst[col * 2 + 0] = bg_hi;
                        dst[col * 2 + 1] = bg_lo;
                    }
                }
            }
        }

        st7789_set_window(bx, y, bx + bw - 1U, y + 15U);
        lcd_write_data_buf(s_text_buf, row_bytes * 16U);
        offset += batch;
    }
}

void st7789_draw_badge(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                       const char *str, uint16_t fg, uint16_t bg, uint16_t border)
{
    st7789_fill_rect(x, y, w, h, bg);
    st7789_draw_rect(x, y, w, h, border);
    if (str) {
        size_t len = strlen(str);
        uint16_t tw = (uint16_t)(len * 8);
        uint16_t tx = (w > tw) ? (x + (w - tw) / 2) : (x + 2);
        uint16_t ty = (h > 16) ? (y + (h - 16) / 2) : y;
        st7789_draw_text(tx, ty, str, fg, bg);
    }
}
