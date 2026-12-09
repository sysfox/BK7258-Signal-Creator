#include "bk_private/bk_init.h"
#include <components/system.h>
#include <os/os.h>

#include "ad9833.h"
#include "mcp4725.h"
#include "input_monitor.h"
#include "ui_app.h"
#include "usb_proto_service.h"

#define TAG "SignalCreator"

int main(void)
{
    bk_init();

    BK_LOGI(TAG, "BK7258 Dual-Channel Signal Generator Starting...\r\n");

    if (ad9833_init() != BK_OK) {
        BK_LOGE(TAG, "ad9833_init failed\r\n");
    }

    if (mcp4725_init() != BK_OK) {
        BK_LOGE(TAG, "mcp4725_init failed\r\n");
    }

    if (input_monitor_init() != BK_OK) {
        BK_LOGE(TAG, "input_monitor_init failed\r\n");
    }

    if (ui_app_start() != BK_OK) {
        BK_LOGE(TAG, "ui_app_start failed\r\n");
    }

    if (usb_proto_service_start() != BK_OK) {
        BK_LOGE(TAG, "usb_proto_service_start failed\r\n");
    }

    return 0;
}
