#include "ble_proto_service.h"
#include "sig_proto.h"
#include "ble_gatt_uart.h"
#include "ui_app.h"

#include <stdbool.h>
#include <os/os.h>
#include <components/log.h>

#define TAG "bk_sigp"

static sig_proto_ctx_t s_proto;
static beken_thread_t s_proto_thread = NULL;
static beken_mutex_t s_evt_lock = NULL;
static volatile bool s_has_pending_evt = false;
static sig_proto_state_t s_pending_evt;

static uint32_t proto_get_uptime_ms(void)
{
    return (uint32_t)rtos_get_time();
}

static void proto_tx_bytes(const uint8_t *data, size_t len)
{
    (void)ble_gatt_uart_write(data, len, 500U);
}

static void on_local_ui_state_changed(const sig_proto_state_t *state)
{
    if (!state || !s_evt_lock || !ble_gatt_uart_is_ready()) {
        return;
    }

    rtos_lock_mutex(&s_evt_lock);
    s_pending_evt = *state;
    s_has_pending_evt = true;
    rtos_unlock_mutex(&s_evt_lock);
}

static void ble_proto_task(beken_thread_arg_t arg)
{
    (void)arg;

    uint8_t rx_chunk[256];
    bool prev_ready = false;

    for (;;) {
        ble_gatt_uart_poll();

        bool ready = ble_gatt_uart_is_ready();
        if (ready && !prev_ready) {
            sig_proto_reset(&s_proto);
            rtos_lock_mutex(&s_evt_lock);
            s_has_pending_evt = false;
            rtos_unlock_mutex(&s_evt_lock);
            BK_LOGI(TAG, "BLE GATT host connected (MTU=%u)\r\n", (unsigned)ble_gatt_uart_get_mtu());
        } else if (!ready && prev_ready) {
            sig_proto_reset(&s_proto);
            BK_LOGI(TAG, "BLE GATT host disconnected\r\n");
        }
        prev_ready = ready;

        size_t n = ble_gatt_uart_read(rx_chunk, sizeof(rx_chunk), 20U);
        if (n > 0U) {
            sig_proto_feed(&s_proto, rx_chunk, n);
        }

        if (ready && s_has_pending_evt) {
            sig_proto_state_t evt_copy;
            bool send_now = false;

            rtos_lock_mutex(&s_evt_lock);
            if (s_has_pending_evt) {
                evt_copy = s_pending_evt;
                s_has_pending_evt = false;
                send_now = true;
            }
            rtos_unlock_mutex(&s_evt_lock);

            if (send_now) {
                sig_proto_send_state_event(&s_proto, &evt_copy);
            }
        }
    }
}

bk_err_t ble_proto_service_start(void)
{
    bk_err_t ret = rtos_init_mutex(&s_evt_lock);
    if (ret != BK_OK) {
        return ret;
    }

    const sig_proto_ops_t ops = {
        .get_uptime_ms     = proto_get_uptime_ms,
        .get_state         = ui_app_get_proto_state,
        .set_channel       = ui_app_proto_set_channel,
        .set_output_all    = ui_app_proto_set_output_all,
        .set_active_ui     = ui_app_proto_set_active_ui,
        .reset_defaults    = ui_app_proto_reset_defaults,
        .set_sync_snapshot = ui_app_proto_set_sync_snapshot,
        .tx_bytes          = proto_tx_bytes,
    };
    sig_proto_init(&s_proto, &ops);

    ret = ble_gatt_uart_init();
    if (ret != BK_OK) {
        BK_LOGE(TAG, "ble_gatt_uart_init failed: %d\r\n", ret);
        return ret;
    }

    ui_app_register_state_callback(on_local_ui_state_changed);

    return rtos_create_thread(&s_proto_thread,
                              4,
                              "bk_sigp",
                              ble_proto_task,
                              4096,
                              NULL);
}
