#pragma once

#include <common/bk_err.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize USB CDC-ACM device transport and start the BK-SIGP v1.0
 *        protocol handler task.
 */
bk_err_t usb_proto_service_start(void);

#ifdef __cplusplus
}
#endif
