#include "ble_gatt_uart.h"

#include <string.h>
#include <os/os.h>
#include <components/log.h>

#include "components/bluetooth/bk_ble.h"
#include "components/bluetooth/bk_ble_types.h"
#include "components/bluetooth/bk_dm_bluetooth.h"

#define TAG "ble_uart"

#define BLE_SYNC_TIMEOUT_MS     4000U
#define BLE_STACK_WAIT_STEP_MS  20U
#define BLE_STACK_WAIT_MAX_MS   3000U
#define BLE_INVALID_ACTV_IDX    0xFFU
#define BLE_INVALID_CONN_IDX    0xFFU
#define BLE_RX_RING_SIZE        1024U
#define BLE_RX_ATTR_MAX_LEN     512U
#define BLE_DEFAULT_ATT_MTU     23U
#define BLE_MAX_ATT_MTU         517U
#define SIG_PRF_TASK_ID         10U

#define DECL_PRIMARY_SERVICE_128 {0x00, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define DECL_CHARACTERISTIC_128  {0x03, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define DESC_CLIENT_CHAR_CFG_128 {0x02, 0x29, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}

enum {
    SIG_IDX_SVC = 0,
    SIG_IDX_RX_DECL,
    SIG_IDX_RX_VAL,
    SIG_IDX_TX_DECL,
    SIG_IDX_TX_VAL,
    SIG_IDX_TX_CCCD,
    SIG_IDX_NB,
};

/* Little-endian 128-bit UUIDs: b725000{1,2,3}-5147-4352-8000-00805f9b34fb */
static const uint8_t s_sig_svc_uuid128[16] = {
    0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80,
    0x52, 0x43, 0x47, 0x51, 0x01, 0x00, 0x25, 0xb7
};

#define SIG_RX_UUID128_INIT \
    {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80, \
     0x52, 0x43, 0x47, 0x51, 0x02, 0x00, 0x25, 0xb7}

#define SIG_TX_UUID128_INIT \
    {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80, \
     0x52, 0x43, 0x47, 0x51, 0x03, 0x00, 0x25, 0xb7}

static const ble_attm_desc_t s_sig_gatt_db[SIG_IDX_NB] = {
    [SIG_IDX_SVC] = {
        DECL_PRIMARY_SERVICE_128,
        BK_BLE_PERM_SET(RD, ENABLE),
        0,
        0,
        0,
        NULL,
    },
    [SIG_IDX_RX_DECL] = {
        DECL_CHARACTERISTIC_128,
        BK_BLE_PERM_SET(RD, ENABLE),
        0,
        0,
        0,
        NULL,
    },
    [SIG_IDX_RX_VAL] = {
        SIG_RX_UUID128_INIT,
        BK_BLE_PERM_SET(WRITE_REQ, ENABLE) | BK_BLE_PERM_SET(WRITE_COMMAND, ENABLE),
        BK_BLE_PERM_SET(RI, ENABLE) | BK_BLE_PERM_SET(UUID_LEN, UUID_128),
        BLE_RX_ATTR_MAX_LEN,
        0,
        NULL,
    },
    [SIG_IDX_TX_DECL] = {
        DECL_CHARACTERISTIC_128,
        BK_BLE_PERM_SET(RD, ENABLE),
        0,
        0,
        0,
        NULL,
    },
    [SIG_IDX_TX_VAL] = {
        SIG_TX_UUID128_INIT,
        BK_BLE_PERM_SET(NTF, ENABLE),
        BK_BLE_PERM_SET(RI, ENABLE) | BK_BLE_PERM_SET(UUID_LEN, UUID_128),
        BLE_RX_ATTR_MAX_LEN,
        0,
        NULL,
    },
    [SIG_IDX_TX_CCCD] = {
        DESC_CLIENT_CHAR_CFG_128,
        BK_BLE_PERM_SET(RD, ENABLE) | BK_BLE_PERM_SET(WRITE_REQ, ENABLE),
        0,
        0,
        0,
        NULL,
    },
};

static uint8_t s_tx_cccd_buf[2] = {0};
static uint8_t s_rx_ring[BLE_RX_RING_SIZE];
static volatile size_t s_rx_head = 0;
static volatile size_t s_rx_tail = 0;

static beken_semaphore_t s_ble_sema = NULL;
static beken_semaphore_t s_notify_sema = NULL;
static beken_semaphore_t s_rx_sem = NULL;
static beken_mutex_t s_rx_mutex = NULL;
static beken_mutex_t s_tx_mutex = NULL;

static uint8_t s_adv_idx = BLE_INVALID_ACTV_IDX;
static volatile uint8_t s_conn_idx = BLE_INVALID_CONN_IDX;
static volatile uint16_t s_att_mtu = BLE_DEFAULT_ATT_MTU;
static volatile bool s_connected = false;
static volatile bool s_notify_enabled = false;
static volatile bool s_adv_restart_needed = false;
static volatile ble_err_t s_cmd_status = BK_ERR_BLE_SUCCESS;
static volatile uint8_t s_notify_status = 0;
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

static void ble_cmd_cb(ble_cmd_t cmd, ble_cmd_param_t *param)
{
    s_cmd_status = param ? param->status : BK_ERR_BLE_FAIL;

    switch (cmd) {
    case BLE_CREATE_ADV:
    case BLE_SET_ADV_DATA:
    case BLE_SET_RSP_DATA:
    case BLE_START_ADV:
    case BLE_STOP_ADV:
    case BLE_DELETE_ADV:
        if (s_ble_sema) {
            (void)rtos_set_semaphore(&s_ble_sema);
        }
        break;
    default:
        break;
    }
}

static void ble_notice_cb(ble_notice_t notice, void *param)
{
    switch (notice) {
    case BLE_5_STACK_OK:
        BK_LOGI(TAG, "BLE 5.x stack ok\r\n");
        break;

    case BLE_5_CREATE_DB: {
        ble_create_db_t *cd_ind = (ble_create_db_t *)param;
        s_cmd_status = cd_ind ? (ble_err_t)cd_ind->status : BK_ERR_BLE_FAIL;
        if (s_cmd_status != BK_ERR_BLE_SUCCESS) {
            BK_LOGE(TAG, "BLE_5_CREATE_DB failed status=%d\r\n", (int)s_cmd_status);
        }
        if (s_ble_sema) {
            (void)rtos_set_semaphore(&s_ble_sema);
        }
        break;
    }

    case BLE_5_CONNECT_EVENT: {
        ble_conn_ind_t *c_ind = (ble_conn_ind_t *)param;
        s_conn_idx = c_ind->conn_idx;
        s_att_mtu = BLE_DEFAULT_ATT_MTU;
        s_notify_enabled = false;
        s_tx_cccd_buf[0] = 0;
        s_tx_cccd_buf[1] = 0;
        s_connected = true;
        s_adv_restart_needed = false;
        rx_ring_clear();
        BK_LOGI(TAG, "BLE central connected conn_idx=%u\r\n", (unsigned)c_ind->conn_idx);
        break;
    }

    case BLE_5_DISCONNECT_EVENT: {
        ble_discon_ind_t *d_ind = (ble_discon_ind_t *)param;
        s_connected = false;
        s_notify_enabled = false;
        s_conn_idx = BLE_INVALID_CONN_IDX;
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
        BK_LOGI(TAG, "BLE central disconnected conn_idx=%u reason=0x%02X\r\n",
                (unsigned)d_ind->conn_idx, (unsigned)d_ind->reason);
        break;
    }

    case BLE_5_MTU_CHANGE: {
        ble_mtu_change_t *m_ind = (ble_mtu_change_t *)param;
        uint16_t mtu = m_ind->mtu_size;
        if (mtu < BLE_DEFAULT_ATT_MTU) {
            mtu = BLE_DEFAULT_ATT_MTU;
        } else if (mtu > BLE_MAX_ATT_MTU) {
            mtu = BLE_MAX_ATT_MTU;
        }
        s_att_mtu = mtu;
        BK_LOGI(TAG, "BLE ATT MTU updated: %u\r\n", (unsigned)mtu);
        break;
    }

    case BLE_5_WRITE_EVENT: {
        ble_write_req_t *w_req = (ble_write_req_t *)param;
        if (w_req->prf_id == SIG_PRF_TASK_ID) {
            if (w_req->att_idx == SIG_IDX_TX_CCCD) {
                if (w_req->len >= 2U && w_req->value != NULL) {
                    uint16_t cccd = (uint16_t)w_req->value[0] | ((uint16_t)w_req->value[1] << 8);
                    s_tx_cccd_buf[0] = w_req->value[0];
                    s_tx_cccd_buf[1] = w_req->value[1];
                    s_notify_enabled = ((cccd & 0x0001U) != 0U);
                    BK_LOGI(TAG, "TX CCCD=0x%04X (ready=%d)\r\n",
                            (unsigned)cccd, ble_gatt_uart_is_ready() ? 1 : 0);
                }
            } else if (w_req->att_idx == SIG_IDX_RX_VAL) {
                if (w_req->len > 0U && w_req->value != NULL) {
                    rx_ring_push(w_req->value, w_req->len);
                }
            }
        }
        break;
    }

    case BLE_5_READ_EVENT: {
        ble_read_req_t *r_req = (ble_read_req_t *)param;
        if (r_req->prf_id == SIG_PRF_TASK_ID) {
            if (r_req->att_idx == SIG_IDX_TX_CCCD) {
                (void)bk_ble_read_response_value(r_req->conn_idx,
                                                 sizeof(s_tx_cccd_buf),
                                                 s_tx_cccd_buf,
                                                 r_req->prf_id,
                                                 r_req->att_idx);
            } else {
                uint8_t dummy = 0;
                (void)bk_ble_read_response_value(r_req->conn_idx,
                                                 0U,
                                                 &dummy,
                                                 r_req->prf_id,
                                                 r_req->att_idx);
            }
        }
        break;
    }

    case BLE_5_ATT_INFO_REQ: {
        ble_att_info_req_t *a_ind = (ble_att_info_req_t *)param;
        if (a_ind->prf_id == SIG_PRF_TASK_ID) {
            a_ind->length = (a_ind->att_idx == SIG_IDX_TX_CCCD) ? 2U : BLE_RX_ATTR_MAX_LEN;
            a_ind->status = BK_ERR_BLE_SUCCESS;
        }
        break;
    }

    case BLE_5_TX_DONE: {
        bk_ble_gatt_cmp_evt_t *evt = (bk_ble_gatt_cmp_evt_t *)param;
        s_notify_status = evt ? evt->status : 0xFFU;
        if (s_notify_sema) {
            (void)rtos_set_semaphore(&s_notify_sema);
        }
        break;
    }

    case BLE_5_ADV_STOPPED_EVENT: {
        ble_adv_stopped_ind_t *adv_ind = (ble_adv_stopped_ind_t *)param;
        if (adv_ind && adv_ind->adv_idx == s_adv_idx && !s_connected) {
            s_adv_restart_needed = true;
        }
        break;
    }

    default:
        break;
    }
}

static bk_err_t wait_ble_cmd(const char *step)
{
    if (rtos_get_semaphore(&s_ble_sema, BLE_SYNC_TIMEOUT_MS) != kNoErr) {
        BK_LOGE(TAG, "%s timeout\r\n", step);
        return BK_ERR_TIMEOUT;
    }
    if (s_cmd_status != BK_ERR_BLE_SUCCESS) {
        BK_LOGE(TAG, "%s cmd status=%d\r\n", step, (int)s_cmd_status);
        return BK_FAIL;
    }
    return BK_OK;
}

static bk_err_t start_advertising(void)
{
    if (s_adv_idx == BLE_INVALID_ACTV_IDX) {
        return BK_FAIL;
    }

    (void)rtos_get_semaphore(&s_ble_sema, 0);
    ble_err_t err = bk_ble_start_advertising(s_adv_idx, 0, ble_cmd_cb);
    if (err != BK_ERR_BLE_SUCCESS) {
        BK_LOGE(TAG, "bk_ble_start_advertising failed: %d\r\n", (int)err);
        return BK_FAIL;
    }

    return wait_ble_cmd("start_advertising");
}

static bk_err_t setup_advertising(void)
{
    uint8_t name_len = (uint8_t)strlen(BLE_GATT_UART_DEVICE_NAME);
    (void)bk_ble_appm_set_dev_name(name_len, (uint8_t *)BLE_GATT_UART_DEVICE_NAME);

    s_adv_idx = bk_ble_get_idle_actv_idx_handle();
    if (s_adv_idx == BLE_INVALID_ACTV_IDX) {
        BK_LOGE(TAG, "no idle BLE activity slot\r\n");
        return BK_FAIL;
    }

    ble_adv_param_t adv_param;
    memset(&adv_param, 0, sizeof(adv_param));
    adv_param.chnl_map = ADV_ALL_CHNLS;
    adv_param.adv_intv_min = 120;
    adv_param.adv_intv_max = 160;
    adv_param.own_addr_type = OWN_ADDR_TYPE_PUBLIC_ADDR;
    adv_param.adv_type = ADV_TYPE_LEGACY;
    adv_param.adv_prop = ADV_PROP_CONNECTABLE_BIT | ADV_PROP_SCANNABLE_BIT;
    adv_param.prim_phy = PHY_TYPE_LE_1M;
    adv_param.second_phy = PHY_TYPE_LE_1M;

    (void)rtos_get_semaphore(&s_ble_sema, 0);
    ble_err_t err = bk_ble_create_advertising(s_adv_idx, &adv_param, ble_cmd_cb);
    if (err != BK_ERR_BLE_SUCCESS) {
        BK_LOGE(TAG, "bk_ble_create_advertising failed: %d\r\n", (int)err);
        return BK_FAIL;
    }
    if (wait_ble_cmd("create_advertising") != BK_OK) {
        return BK_FAIL;
    }

    /* ADV payload (21 bytes <= 31B): Flags + Complete 128-bit Service UUID */
    uint8_t adv_data[31];
    uint8_t adv_len = 0;
    adv_data[adv_len++] = 2U;
    adv_data[adv_len++] = 0x01U; /* Flags */
    adv_data[adv_len++] = 0x06U; /* LE General Discoverable + BR/EDR Not Supported */
    adv_data[adv_len++] = 17U;
    adv_data[adv_len++] = 0x07U; /* Complete List of 128-bit Service UUIDs */
    memcpy(&adv_data[adv_len], s_sig_svc_uuid128, sizeof(s_sig_svc_uuid128));
    adv_len = (uint8_t)(adv_len + sizeof(s_sig_svc_uuid128));

    (void)rtos_get_semaphore(&s_ble_sema, 0);
    err = bk_ble_set_adv_data(s_adv_idx, adv_data, adv_len, ble_cmd_cb);
    if (err != BK_ERR_BLE_SUCCESS) {
        BK_LOGE(TAG, "bk_ble_set_adv_data failed: %d\r\n", (int)err);
        return BK_FAIL;
    }
    if (wait_ble_cmd("set_adv_data") != BK_OK) {
        return BK_FAIL;
    }

    /* Scan response payload (15 bytes <= 31B): Complete Local Name */
    uint8_t scan_rsp[31];
    size_t rsp_name_len = strlen(BLE_GATT_UART_DEVICE_NAME);
    if (rsp_name_len > 29U) {
        rsp_name_len = 29U;
    }
    uint8_t rsp_len = 0;
    scan_rsp[rsp_len++] = (uint8_t)(rsp_name_len + 1U);
    scan_rsp[rsp_len++] = 0x09U; /* Complete Local Name */
    memcpy(&scan_rsp[rsp_len], BLE_GATT_UART_DEVICE_NAME, rsp_name_len);
    rsp_len = (uint8_t)(rsp_len + rsp_name_len);

    (void)rtos_get_semaphore(&s_ble_sema, 0);
    err = bk_ble_set_scan_rsp_data(s_adv_idx, scan_rsp, rsp_len, ble_cmd_cb);
    if (err != BK_ERR_BLE_SUCCESS) {
        BK_LOGE(TAG, "bk_ble_set_scan_rsp_data failed: %d\r\n", (int)err);
        return BK_FAIL;
    }
    if (wait_ble_cmd("set_scan_rsp_data") != BK_OK) {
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
        BK_LOGE(TAG, "bk_bluetooth_init failed: %d\r\n", (int)bt_ret);
        return BK_FAIL;
    }

    bk_ble_set_notice_cb(ble_notice_cb);
    (void)bk_ble_set_max_mtu(BLE_MAX_ATT_MTU);

    struct bk_ble_db_cfg ble_db_cfg;
    memset(&ble_db_cfg, 0, sizeof(ble_db_cfg));
    ble_db_cfg.prf_task_id = SIG_PRF_TASK_ID;
    memcpy(ble_db_cfg.uuid, s_sig_svc_uuid128, sizeof(s_sig_svc_uuid128));
    ble_db_cfg.att_db_nb = SIG_IDX_NB;
    ble_db_cfg.start_hdl = 0;
    ble_db_cfg.att_db = (ble_attm_desc_t *)s_sig_gatt_db;
    ble_db_cfg.svc_perm = BK_BLE_PERM_SET(SVC_UUID_LEN, UUID_128);

    ble_err_t err = BK_ERR_BLE_FAIL;
    uint32_t waited_ms = 0;
    (void)rtos_get_semaphore(&s_ble_sema, 0);
    while (waited_ms <= BLE_STACK_WAIT_MAX_MS) {
        err = bk_ble_create_db(&ble_db_cfg);
        if (err != BK_ERR_BLE_BLE_STATUS) {
            break;
        }
        rtos_delay_milliseconds(BLE_STACK_WAIT_STEP_MS);
        waited_ms += BLE_STACK_WAIT_STEP_MS;
    }

    if (err != BK_ERR_BLE_SUCCESS) {
        BK_LOGE(TAG, "bk_ble_create_db failed: %d\r\n", (int)err);
        return BK_FAIL;
    }
    if (wait_ble_cmd("create_db") != BK_OK) {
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

        /* Drain any stale TX completion token before sending */
        (void)rtos_get_semaphore(&s_notify_sema, 0);

        ble_err_t err = bk_ble_send_noti_value(s_conn_idx,
                                               (uint32_t)chunk,
                                               (uint8_t *)(data + offset),
                                               SIG_PRF_TASK_ID,
                                               SIG_IDX_TX_VAL);
        if (err != BK_ERR_BLE_SUCCESS) {
            BK_LOGE(TAG, "bk_ble_send_noti_value err=%d\r\n", (int)err);
            result = BK_FAIL;
            break;
        }

        uint32_t wait_ms = (timeout_ms > 0U) ? timeout_ms : BLE_SYNC_TIMEOUT_MS;
        if (rtos_get_semaphore(&s_notify_sema, wait_ms) != kNoErr) {
            BK_LOGW(TAG, "wait BLE notify tx_done timeout\r\n");
            result = BK_ERR_TIMEOUT;
            break;
        }

        if (!ble_gatt_uart_is_ready() || s_notify_status != 0U) {
            result = BK_FAIL;
            break;
        }

        offset += chunk;
    }

    rtos_unlock_mutex(&s_tx_mutex);
    return result;
}
