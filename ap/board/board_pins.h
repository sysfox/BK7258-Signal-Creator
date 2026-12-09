#pragma once

#include <driver/gpio_types.h>

/**
 * Hardware pin mapping derived from docs/BK7258_wiring.md.
 *
 * 2.4-inch TFT (ST7789, 240x320) + EC11 Rotary Encoder Module (U2):
 *   Pin 1:  GND
 *   Pin 2:  3V3
 *   Pin 3:  TFT_SCK   -> P33 (GPIO_33)
 *   Pin 4:  TFT_SDA   -> P16 (GPIO_16)
 *   Pin 5:  TFT_RES   -> P28 (GPIO_28)
 *   Pin 6:  TFT_DC    -> P1  (GPIO_1)
 *   Pin 7:  TFT_CS    -> P34 (GPIO_34)
 *   Pin 8:  TFT_BLK   -> P9  (GPIO_9, high-active via Q1 NPN)
 *   Pin 9:  EC11_A    -> P36 (GPIO_36)
 *   Pin 10: EC11_B    -> P35 (GPIO_35)
 *   Pin 11: EC11_PUSH -> P0  (GPIO_0, active low)
 *   Pin 12: KEY0      -> P8  (GPIO_8, active low)
 *
 * On-board Tactile Keys (active low, 10k pull-up + 100nF RC):
 *   SW17: KEY1 -> P7 (GPIO_7)
 *   SW13: KEY2 -> P6 (GPIO_6)
 *   SW12: KEY3 -> P5 (GPIO_5)
 *
 * Dual-Channel AD9833 DDS (SPI1, shared SCK/SDA, separate FSYNC):
 *   AD_SCK -> P2  (GPIO_2, SPI1_SCK)
 *   AD_SDA -> P4  (GPIO_4, SPI1_MOSI)
 *   CS1    -> P3  (GPIO_3, CH1 U7 FSYNC, active low)
 *   CS2    -> P14 (GPIO_14, CH2 U13 FSYNC, active low)
 *
 * Dual-Channel MCP4725 Gain DAC (I2C1, 4.7k pull-up to 3V3):
 *   I2C_SCL -> P42 (GPIO_42, I2C1_SCL)
 *   I2C_SDA -> P43 (GPIO_43, I2C1_SDA)
 */

#define PIN_TFT_SCK     GPIO_33
#define PIN_TFT_SDA     GPIO_16
#define PIN_TFT_RES     GPIO_28
#define PIN_TFT_DC      GPIO_1
#define PIN_TFT_CS      GPIO_34
#define PIN_TFT_BLK     GPIO_9

#define PIN_EC11_A      GPIO_36
#define PIN_EC11_B      GPIO_35
#define PIN_EC11_PUSH   GPIO_0

#define PIN_KEY0        GPIO_8
#define PIN_KEY1        GPIO_7
#define PIN_KEY2        GPIO_6
#define PIN_KEY3        GPIO_5

#define PIN_AD9833_SCK  GPIO_2
#define PIN_AD9833_SDA  GPIO_4
#define PIN_AD9833_CS1  GPIO_3
#define PIN_AD9833_CS2  GPIO_14

#define PIN_DAC_SCL     GPIO_42
#define PIN_DAC_SDA     GPIO_43
