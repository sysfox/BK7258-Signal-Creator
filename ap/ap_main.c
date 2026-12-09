#include "bk_private/bk_init.h"
#include <components/system.h>
#include <os/os.h>

#include "input_monitor.h"
#include "ui_app.h"

#define TAG "SignalCreator"

int main(void)
{
    bk_init();

    BK_LOGI(TAG, "BK7258 Display & Input Test Firmware Starting...\r\n");

    if (input_monitor_init() != BK_OK) {
        BK_LOGE(TAG, "input_monitor_init failed\r\n");
    }

    if (ui_app_start() != BK_OK) {
        BK_LOGE(TAG, "ui_app_start failed\r\n");
    }

    return 0;
}
