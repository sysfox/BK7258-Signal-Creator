#pragma once

#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize BLE GATT UART transport and start the BK-SIGP v1.0
 *        protocol handler task.
 */
bk_err_t ble_proto_service_start(void);

#ifdef __cplusplus
}
#endif
