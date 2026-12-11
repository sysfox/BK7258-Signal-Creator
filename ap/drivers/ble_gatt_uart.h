#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief BLE advertised device name and custom BK-SIGP GATT service/char UUIDs:
 *   Service: b7250001-5147-4352-8000-00805f9b34fb
 *   RX Char: b7250002-5147-4352-8000-00805f9b34fb (Write / WriteWithoutResponse)
 *   TX Char: b7250003-5147-4352-8000-00805f9b34fb (Notify + CCCD 0x2902)
 */
#define BLE_GATT_UART_DEVICE_NAME "BK7258-SIGGEN"

/**
 * @brief Initialize BK7258 BLE GATT UART transport, register the custom
 *        BK-SIGP service, and begin BLE advertising.
 */
bk_err_t ble_gatt_uart_init(void);

/**
 * @brief Returns true when a BLE central is connected and has subscribed
 *        to TX notifications (CCCD bit0 set).
 */
bool ble_gatt_uart_is_ready(void);

/**
 * @brief Return negotiated ATT MTU (defaults to 23 until MTU exchange).
 */
uint16_t ble_gatt_uart_get_mtu(void);

/**
 * @brief Process deferred GAP tasks (such as restarting advertising after disconnect).
 *        Should be called periodically from the protocol service task.
 */
void ble_gatt_uart_poll(void);

/**
 * @brief Read received bytes written to the RX characteristic.
 */
size_t ble_gatt_uart_read(uint8_t *dst, size_t max_len, uint32_t timeout_ms);

/**
 * @brief Send bytes over BLE GATT TX notifications, transparently splitting
 *        payloads into (ATT_MTU - 3) chunks.
 */
bk_err_t ble_gatt_uart_write(const uint8_t *data, size_t len, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
