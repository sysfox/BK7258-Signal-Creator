#include "ble_gatt_uart.h"

#include <string.h>
#include <os/os.h>
#include <components/log.h>

#include "components/bluetooth/bk_dm_bluetooth.h"
#include "components/bluetooth/bk_dm_bluetooth_types.h"
#include "components/bluetooth/bk_dm_gap_ble.h"
#include "components/bluetooth/bk_dm_gap_ble_types.h"
#include "components/bluetooth/bk_dm_gatt_common.h"
#include "components/bluetooth/bk_dm_gatt_types.h"
#include "components/bluetooth/bk_dm_gatts.h"

#define TAG "ble_uart"

#define BLE_SYNC_TIMEOUT_MS   4000U
#define BLE_ADV_HANDLE        0U
#define BLE_RX_RING_SIZE      1024U
#define BLE_RX_ATTR_MAX_LEN   512U
#define BLE_DEFAULT_ATT_MTU   23U
#define BLE_MAX_ATT_MTU       517U

#define BK_GATT_ATTR_TYPE16(iuuid) { .len = BK_UUID_LEN_16, .uuid = { .uuid16 = (iuuid) } }
#define BK_GATT_ATTR_UUID128(iuuid) { \
    .len = BK_UUID_LEN_128, \
    .uuid = { .uuid128 = { \
        (iuuid)[0], (iuuid)[1], (iuuid)[2], (iuuid)[3], \
        (iuuid)[4], (iuuid)[5], (iuuid)[6], (iuuid)[7], \
        (iuuid)[8], (iuuid)[9], (iuuid)[10], (iuuid)[11], \
        (iuuid)[12], (iuuid)[13], (iuuid)[14], (iuuid)[15] \
    } } \
}
#define BK_GATT_ATTR_VAL(ilen, ival) { .attr_max_len = (ilen), .attr_len = (ilen), .attr_value = (ival) }

enum {
    SIG_GATT_IDX_SVC = 0,
    SIG_GATT_IDX_RX_DECL,
    SIG_GATT_IDX_TX_DECL,
    SIG_GATT_IDX_TX_CCCD,
    SIG_GATT_IDX_NB,
};

/* Little-endian 128-bit UUIDs: b725000{1,2,3}-5147-4352-8000-00805f9b34fb */
static const uint8_t s_sig_svc_uuid128[16] = {
    0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80,
    0x52, 0x43, 0x47, 0x51, 0x01, 0x00, 0x25, 0xb7
};

static const uint8_t s_sig_rx_uuid128[16] = {
    0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80,
    0x52, 0x43, 0x47, 0x51, 0x02, 0x00, 0x25, 0xb7
};

static const uint8_t s_sig_tx_uuid128[16] = {
    0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80,
    0x52, 0x43, 0x47, 0x51, 0x03, 0x00, 0x25, 0xb7
};

static uint8_t s_rx_attr_buf[BLE_RX_ATTR_MAX_LEN] = {0};
static uint8_t s_tx_cccd_buf[2] = {0};
static uint16_t s_attr_handles[SIG_GATT_IDX_NB] = {0};

static const bk_gatts_attr_db_t s_sig_gatt_db[SIG_GATT_IDX_NB] = {
    [SIG_GATT_IDX_SVC] = {
        .att_desc = {
            .attr_type = BK_GATT_ATTR_TYPE16(BK_GATT_UUID_PRI_SERVICE),
            .attr_content = BK_GATT_ATTR_UUID128(s_sig_svc_uuid128),
        },
    },
    [SIG_GATT_IDX_RX_DECL] = {
        .att_desc = {
            .attr_type = BK_GATT_ATTR_TYPE16(BK_GATT_UUID_CHAR_DECLARE),
            .attr_content = BK_GATT_ATTR_UUID128(s_sig_rx_uuid128),
            .value = BK_GATT_ATTR_VAL(sizeof(s_rx_attr_buf), s_rx_attr_buf),
            .prop = BK_GATT_CHAR_PROP_BIT_WRITE | BK_GATT_CHAR_PROP_BIT_WRITE_NR,
            .perm = BK_GATT_PERM_WRITE,
        },
        .attr_control = { .auto_rsp = BK_GATT_AUTO_RSP },
    },
    [SIG_GATT_IDX_TX_DECL] = {
        .att_desc = {
            .attr_type = BK_GATT_ATTR_TYPE16(BK_GATT_UUID_CHAR_DECLARE),
            .attr_content = BK_GATT_ATTR_UUID128(s_sig_tx_uuid128),
            .value = BK_GATT_ATTR_VAL(0, NULL),
            .prop = BK_GATT_CHAR_PROP_BIT_NOTIFY,
            .perm = BK_GATT_PERM_READ,
        },
        .attr_control = { .auto_rsp = BK_GATT_AUTO_RSP },
    },
    [SIG_GATT_IDX_TX_CCCD] = {
        .att_desc = {
            .attr_type = BK_GATT_ATTR_TYPE16(BK_GATT_UUID_CHAR_CLIENT_CONFIG),
            .value = BK_GATT_ATTR_VAL(sizeof(s_tx_cccd_buf), s_tx_cccd_buf),
            .perm = BK_GATT_PERM_READ | BK_GATT_PERM_WRITE,
        },
        .attr_control = { .auto_rsp = BK_GATT_AUTO_RSP },
    },
};

static uint8_t s_rx_ring[BLE_RX_RING_SIZE];
static volatile size_t s_rx_head = 0;
static volatile size_t s_rx_tail = 0;

static beken_semaphore_t s_ble_sema = NULL;
static beken_semaphore_t s_notify_sema = NULL;
static beken_semaphore_t s_rx_sem = NULL;
static beken_mutex_t s_rx_mutex = NULL;
static beken_mutex_t s_tx_mutex = NULL;

static bk_gatt_if_t s_gatts_if = 0;
static volatile uint16_t s_conn_id = 0xFFFFU;
static volatile uint16_t s_att_mtu = BLE_DEFAULT_ATT_MTU;
static volatile bool s_connected = false;
static volatile bool s_notify_enabled = false;
static volatile bool s_adv_restart_needed = false;
static volatile bk_gatt_status_t s_notify_status = BK_GATT_OK;
static bool s_inited = false;

static void rx_ring_clear(void)
{
    if (s_rx_mutex) {
        rtos_lock_mutex(&s_rx_mutex);
    }
    s_rx_head = 0;
    s_rx_tail = 0;
    if (s_rx_mutex) {
        rtos_unlock_mutex(&s_rx_mutex);
    }
}

static void rx_ring_push(const uint8_t *data, size_t len)
{
    if (!data || len == 0U || !s_rx_mutex) {
        return;
    }

    rtos_lock_mutex(&s_rx_mutex);
    for (size_t i = 0; i < len; i++) {
        size_t next = (s_rx_head + 1U) % BLE_RX_RING_SIZE;
        if (next == s_rx_tail) {
            /* Drop oldest byte on overrun */
            s_rx_tail = (s_rx_tail + 1U) % BLE_RX_RING_SIZE;
        }
        s_rx_ring[s_rx_head] = data[i];
        s_rx_head = next;
    }
    rtos_unlock_mutex(&s_rx_mutex);

    if (s_rx_sem) {
        (void)rtos_set_semaphore(&s_rx_sem);
    }
}

static void gap_ble_cb(bk_ble_gap_cb_event_t event, bk_ble_gap_cb_param_t *param)
{
    (void)param;
    switch (event) {
    case BK_BLE_GAP_EXT_ADV_PARAMS_SET_COMPLETE_EVT:
    case BK_BLE_GAP_EXT_ADV_DATA_RAW_SET_COMPLETE_EVT:
    case BK_BLE_GAP_EXT_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT:
    case BK_BLE_GAP_EXT_ADV_START_COMPLETE_EVT:
    case BK_BLE_GAP_EXT_ADV_STOP_COMPLETE_EVT:
        if (s_ble_sema) {
            (void)rtos_set_semaphore(&s_ble_sema);
        }
        break;
    default:
        break;
    }
}

static int32_t gatts_cb(bk_gatts_cb_event_t event, bk_gatt_if_t gatts_if, bk_ble_gatts_cb_param_t *comm_param)
{
    (void)gatts_if;

    switch (event) {
    case BK_GATTS_REG_EVT: {
        struct gatts_reg_evt_param *p = &comm_param->reg;
        s_gatts_if = p->gatt_if;
        if (s_ble_sema) {
            (void)rtos_set_semaphore(&s_ble_sema);
        }
        break;
    }

    case BK_GATTS_CREAT_ATTR_TAB_EVT: {
        struct gatts_add_attr_tab_evt_param *p = &comm_param->add_attr_tab;
        if (p->status == BK_GATT_OK && p->num_handle == SIG_GATT_IDX_NB) {
            for (int i = 0; i < SIG_GATT_IDX_NB; i++) {
                s_attr_handles[i] = p->handles[i];
            }
        } else {
            BK_LOGE(TAG, "create_attr_tab failed status=%d num=%d\r\n", p->status, p->num_handle);
        }
        if (s_ble_sema) {
            (void)rtos_set_semaphore(&s_ble_sema);
        }
        break;
    }

    case BK_GATTS_START_EVT:
        if (s_ble_sema) {
            (void)rtos_set_semaphore(&s_ble_sema);
        }
        break;

    case BK_GATTS_CONNECT_EVT: {
        struct gatts_connect_evt_param *p = &comm_param->connect;
        s_conn_id = p->conn_id;
        s_att_mtu = BLE_DEFAULT_ATT_MTU;
        s_notify_enabled = false;
        s_tx_cccd_buf[0] = 0;
        s_tx_cccd_buf[1] = 0;
        s_connected = true;
        s_adv_restart_needed = false;
        rx_ring_clear();
        BK_LOGI(TAG, "BLE central connected conn_id=%u\r\n", (unsigned)p->conn_id);
        break;
    }

    case BK_GATTS_DISCONNECT_EVT: {
        struct gatts_disconnect_evt_param *p = &comm_param->disconnect;
        s_connected = false;
        s_notify_enabled = false;
        s_conn_id = 0xFFFFU;
        s_att_mtu = BLE_DEFAULT_ATT_MTU;
        s_tx_cccd_buf[0] = 0;
        s_tx_cccd_buf[1] = 0;
        s_adv_restart_needed = true;
        if (s_notify_sema) {
            (void)rtos_set_semaphore(&s_notify_sema);
        }
        if (s_rx_sem) {
            (void)rtos_set_semaphore(&s_rx_sem);
        }
        BK_LOGI(TAG, "BLE central disconnected conn_id=%u\r\n", (unsigned)p->conn_id);
        break;
    }

    case BK_GATTS_MTU_EVT: {
        struct gatts_mtu_evt_param *p = &comm_param->mtu;
        uint16_t mtu = p->mtu;
        if (mtu < BLE_DEFAULT_ATT_MTU) {
            mtu = BLE_DEFAULT_ATT_MTU;
        } else if (mtu > BLE_MAX_ATT_MTU) {
            mtu = BLE_MAX_ATT_MTU;
        }
        s_att_mtu = mtu;
        BK_LOGI(TAG, "BLE ATT MTU updated: %u\r\n", (unsigned)mtu);
        break;
    }

    case BK_GATTS_WRITE_EVT: {
        struct gatts_write_evt_param *p = &comm_param->write;
        if (p->handle == s_attr_handles[SIG_GATT_IDX_TX_CCCD]) {
            if (p->len >= 2U && p->value != NULL) {
                uint16_t cccd = (uint16_t)p->value[0] | ((uint16_t)p->value[1] << 8);
                s_notify_enabled = ((cccd & 0x0001U) != 0U);
                BK_LOGI(TAG, "TX CCCD=0x%04X (ready=%d)\r\n",
                        (unsigned)cccd, ble_gatt_uart_is_ready() ? 1 : 0);
            }
        } else if (p->handle == s_attr_handles[SIG_GATT_IDX_RX_DECL]) {
            if (p->len > 0U && p->value != NULL) {
                rx_ring_push(p->value, p->len);
            }
        }
        break;
    }

    case BK_GATTS_CONF_EVT: {
        struct gatts_conf_evt_param *p = &comm_param->conf;
        s_notify_status = p->status;
        if (s_notify_sema) {
            (void)rtos_set_semaphore(&s_notify_sema);
        }
        break;
    }

    default:
        break;
    }

    return 0;
}

static bk_err_t start_advertising(void)
{
    const bk_ble_gap_ext_adv_t ext_adv = {
        .instance = BLE_ADV_HANDLE,
        .duration = 0,
        .max_events = 0,
    };

    ble_err_t err = bk_ble_gap_adv_start(1, &ext_adv);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gap_adv_start failed: %d\r\n", err);
        return BK_FAIL;
    }

    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGW(TAG, "wait adv_start timeout\r\n");
    }
    return BK_OK;
}

static bk_err_t setup_advertising(void)
{
    bk_err_t ret = bk_ble_gap_set_device_name(BLE_GATT_UART_DEVICE_NAME);
    if (ret != BK_OK) {
        BK_LOGW(TAG, "bk_ble_gap_set_device_name err=%d\r\n", ret);
    }

    bk_ble_gap_ext_adv_params_t adv_param = {
        .type = BK_BLE_GAP_SET_EXT_ADV_PROP_LEGACY_IND,
        .interval_min = 120,
        .interval_max = 160,
        .channel_map = BK_ADV_CHNL_ALL,
        .filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
        .primary_phy = BK_BLE_GAP_PRI_PHY_1M,
        .secondary_phy = BK_BLE_GAP_PHY_1M,
        .sid = 0,
        .scan_req_notif = 0,
        .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    };

    ble_err_t err = bk_ble_gap_set_adv_params(BLE_ADV_HANDLE, &adv_param);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gap_set_adv_params failed: %d\r\n", err);
        return BK_FAIL;
    }
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "wait adv_params timeout\r\n");
        return BK_FAIL;
    }

    /* ADV payload (21 bytes <= 31B): Flags + Complete 128-bit Service UUID */
    uint8_t adv_data[31];
    uint16_t adv_len = 0;
    adv_data[adv_len++] = 2U;
    adv_data[adv_len++] = BK_BLE_AD_TYPE_FLAG;
    adv_data[adv_len++] = 0x06U;
    adv_data[adv_len++] = 17U;
    adv_data[adv_len++] = BK_BLE_AD_TYPE_128SRV_CMPL;
    memcpy(&adv_data[adv_len], s_sig_svc_uuid128, sizeof(s_sig_svc_uuid128));
    adv_len += (uint16_t)sizeof(s_sig_svc_uuid128);

    err = bk_ble_gap_set_adv_data_raw(BLE_ADV_HANDLE, adv_len, adv_data);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gap_set_adv_data_raw failed: %d\r\n", err);
        return BK_FAIL;
    }
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "wait adv_data timeout\r\n");
        return BK_FAIL;
    }

    /* Scan response payload (15 bytes <= 31B): Complete Local Name */
    uint8_t scan_rsp[31];
    size_t name_len = strlen(BLE_GATT_UART_DEVICE_NAME);
    if (name_len > 29U) {
        name_len = 29U;
    }
    uint16_t rsp_len = 0;
    scan_rsp[rsp_len++] = (uint8_t)(name_len + 1U);
    scan_rsp[rsp_len++] = BK_BLE_AD_TYPE_NAME_CMPL;
    memcpy(&scan_rsp[rsp_len], BLE_GATT_UART_DEVICE_NAME, name_len);
    rsp_len += (uint16_t)name_len;

    err = bk_ble_gap_set_scan_rsp_data_raw(BLE_ADV_HANDLE, rsp_len, scan_rsp);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gap_set_scan_rsp_data_raw failed: %d\r\n", err);
        return BK_FAIL;
    }
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "wait scan_rsp timeout\r\n");
        return BK_FAIL;
    }

    return start_advertising();
}

bk_err_t ble_gatt_uart_init(void)
{
    if (s_inited) {
        return BK_OK;
    }

    bk_err_t ret = rtos_init_semaphore(&s_ble_sema, 1);
    if (ret != BK_OK) {
        return ret;
    }
    ret = rtos_init_semaphore(&s_notify_sema, 1);
    if (ret != BK_OK) {
        return ret;
    }
    ret = rtos_init_semaphore(&s_rx_sem, 1);
    if (ret != BK_OK) {
        return ret;
    }
    ret = rtos_init_mutex(&s_rx_mutex);
    if (ret != BK_OK) {
        return ret;
    }
    ret = rtos_init_mutex(&s_tx_mutex);
    if (ret != BK_OK) {
        return ret;
    }

    bt_err_t bt_ret = bk_bluetooth_init();
    if (bt_ret != BK_OK) {
        BK_LOGE(TAG, "bk_bluetooth_init failed: %d\r\n", bt_ret);
        return BK_FAIL;
    }

    (void)bk_ble_gatt_set_local_mtu(BLE_MAX_ATT_MTU);

    bk_ble_gap_register_callback(gap_ble_cb);
    bk_ble_gatts_register_callback(gatts_cb);

    ble_err_t err = bk_ble_gatts_app_register(0);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gatts_app_register failed: %d\r\n", err);
        return BK_FAIL;
    }
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "wait gatts reg timeout\r\n");
        return BK_FAIL;
    }

    err = bk_ble_gatts_create_attr_tab(s_sig_gatt_db, s_gatts_if, SIG_GATT_IDX_NB, 16);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gatts_create_attr_tab failed: %d\r\n", err);
        return BK_FAIL;
    }
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "wait create_attr_tab timeout\r\n");
        return BK_FAIL;
    }

    err = bk_ble_gatts_start_service(s_attr_handles[SIG_GATT_IDX_SVC]);
    if (err != BK_OK) {
        BK_LOGE(TAG, "bk_ble_gatts_start_service failed: %d\r\n", err);
        return BK_FAIL;
    }
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "wait start_service timeout\r\n");
        return BK_FAIL;
    }

    ret = setup_advertising();
    if (ret != BK_OK) {
        return ret;
    }

    uint8_t mac[6] = {0};
    (void)bk_bluetooth_get_address(mac);
    s_inited = true;
    BK_LOGI(TAG, "BLE GATT UART ready name=%s mac=%02X:%02X:%02X:%02X:%02X:%02X\r\n",
            BLE_GATT_UART_DEVICE_NAME,
            mac[5], mac[4], mac[3], mac[2], mac[1], mac[0]);
    return BK_OK;
}

bool ble_gatt_uart_is_ready(void)
{
    return s_inited && s_connected && s_notify_enabled;
}

uint16_t ble_gatt_uart_get_mtu(void)
{
    return s_att_mtu;
}

void ble_gatt_uart_poll(void)
{
    if (s_inited && s_adv_restart_needed && !s_connected) {
        s_adv_restart_needed = false;
        (void)start_advertising();
    }
}

size_t ble_gatt_uart_read(uint8_t *dst, size_t max_len, uint32_t timeout_ms)
{
    if (!s_inited || !dst || max_len == 0U) {
        return 0U;
    }

    size_t count = 0U;
    rtos_lock_mutex(&s_rx_mutex);
    while (count < max_len && s_rx_tail != s_rx_head) {
        dst[count++] = s_rx_ring[s_rx_tail];
        s_rx_tail = (s_rx_tail + 1U) % BLE_RX_RING_SIZE;
    }
    rtos_unlock_mutex(&s_rx_mutex);

    if (count > 0U || timeout_ms == 0U) {
        return count;
    }

    if (rtos_get_semaphore(&s_rx_sem, timeout_ms) == kNoErr) {
        rtos_lock_mutex(&s_rx_mutex);
        while (count < max_len && s_rx_tail != s_rx_head) {
            dst[count++] = s_rx_ring[s_rx_tail];
            s_rx_tail = (s_rx_tail + 1U) % BLE_RX_RING_SIZE;
        }
        rtos_unlock_mutex(&s_rx_mutex);
    }

    return count;
}

bk_err_t ble_gatt_uart_write(const uint8_t *data, size_t len, uint32_t timeout_ms)
{
    if (!ble_gatt_uart_is_ready()) {
        return BK_FAIL;
    }
    if (!data || len == 0U) {
        return BK_OK;
    }

    rtos_lock_mutex(&s_tx_mutex);
    if (!ble_gatt_uart_is_ready()) {
        rtos_unlock_mutex(&s_tx_mutex);
        return BK_FAIL;
    }

    uint16_t mtu = s_att_mtu;
    size_t max_chunk = (mtu > 3U) ? (size_t)(mtu - 3U) : 20U;
    size_t offset = 0U;
    bk_err_t result = BK_OK;

    while (offset < len) {
        if (!ble_gatt_uart_is_ready()) {
            result = BK_FAIL;
            break;
        }

        size_t chunk = len - offset;
        if (chunk > max_chunk) {
            chunk = max_chunk;
        }

        /* Drain any stale confirmation token before sending */
        (void)rtos_get_semaphore(&s_notify_sema, 0);

        ble_err_t err = bk_ble_gatts_send_indicate(s_gatts_if,
                                                   s_conn_id,
                                                   s_attr_handles[SIG_GATT_IDX_TX_DECL],
                                                   (uint16_t)chunk,
                                                   (uint8_t *)(data + offset),
                                                   false);
        if (err != BK_OK) {
            BK_LOGE(TAG, "bk_ble_gatts_send_indicate err=%d\r\n", err);
            result = BK_FAIL;
            break;
        }

        uint32_t wait_ms = (timeout_ms > 0U) ? timeout_ms : BLE_SYNC_TIMEOUT_MS;
        if (rtos_get_semaphore(&s_notify_sema, wait_ms) != kNoErr) {
            BK_LOGW(TAG, "wait BLE notify conf timeout\r\n");
            result = BK_ERR_TIMEOUT;
            break;
        }

        if (!ble_gatt_uart_is_ready() || s_notify_status != BK_GATT_OK) {
            result = BK_FAIL;
            break;
        }

        offset += chunk;
    }

    rtos_unlock_mutex(&s_tx_mutex);
    return result;
}
