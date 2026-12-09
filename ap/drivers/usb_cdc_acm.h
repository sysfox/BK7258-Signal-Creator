#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize and start the on-chip BK7258 USB Device CDC-ACM interface.
 *
 * Uses CherryUSB Full-Speed CDC-ACM on native USB_DP/USB_DN so Windows 10/11
 * enumerates a standard COM port without custom drivers.
 */
bk_err_t usb_cdc_acm_init(void);

/**
 * @brief Returns true once USB enumeration + SetConfiguration has completed.
 */
bool usb_cdc_acm_is_ready(void);

/**
 * @brief Read up to @p max_len received bytes from the CDC OUT ring buffer.
 *
 * Blocks up to @p timeout_ms waiting for initial data if the ring buffer is empty.
 * @return Number of bytes copied (0 on timeout).
 */
size_t usb_cdc_acm_read(uint8_t *dst, size_t max_len, uint32_t timeout_ms);

/**
 * @brief Write a buffer synchronously over USB CDC Bulk IN.
 *
 * Thread-safe; splits packets internally and emits a ZLP when length is a
 * multiple of 64 bytes.
 */
bk_err_t usb_cdc_acm_write(const uint8_t *data, size_t len, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
