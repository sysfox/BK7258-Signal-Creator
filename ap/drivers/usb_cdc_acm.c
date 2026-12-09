#include "usb_cdc_acm.h"

#include <string.h>
#include <os/os.h>
#include <components/log.h>
#include <components/usb.h>
#include <components/cherryusb/usbd_core.h>
#include <components/cherryusb/usb_cdc.h>

#define TAG "usb_cdc"

#define CDC_IN_EP           0x81U
#define CDC_OUT_EP          0x02U
#define CDC_INT_EP          0x83U
#define CDC_MAX_MPS         64U

#define USBD_VID            0x2FFEU
#define USBD_PID            0x7258U
#define USBD_MAX_POWER_MA   100U
#define USBD_LANGID_EN_US   0x0409U

#define USB_CDC_CONFIG_DESC_SIZ (9U + CDC_ACM_DESCRIPTOR_LEN)

#define CDC_RX_RING_SIZE    2048U
#define CDC_TX_BUF_SIZE     512U

static const uint8_t s_cdc_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, USBD_VID, USBD_PID, 0x0100, 0x01),
    USB_CONFIG_DESCRIPTOR_INIT(USB_CDC_CONFIG_DESC_SIZ, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER_MA),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, CDC_MAX_MPS, 0x02),

    /* String 0: LangID */
    USB_LANGID_INIT(USBD_LANGID_EN_US),

    /* String 1: Manufacturer "BK7258-LAB" */
    0x16, USB_DESCRIPTOR_TYPE_STRING,
    'B', 0x00, 'K', 0x00, '7', 0x00, '2', 0x00, '5', 0x00,
    '8', 0x00, '-', 0x00, 'L', 0x00, 'A', 0x00, 'B', 0x00,

    /* String 2: Product "BK7258 SignalGen CDC" */
    0x2A, USB_DESCRIPTOR_TYPE_STRING,
    'B', 0x00, 'K', 0x00, '7', 0x00, '2', 0x00, '5', 0x00,
    '8', 0x00, ' ', 0x00, 'S', 0x00, 'i', 0x00, 'g', 0x00,
    'n', 0x00, 'a', 0x00, 'l', 0x00, 'G', 0x00, 'e', 0x00,
    'n', 0x00, ' ', 0x00, 'C', 0x00, 'D', 0x00, 'C', 0x00,

    /* String 3: Serial "BKSIGP01" */
    0x12, USB_DESCRIPTOR_TYPE_STRING,
    'B', 0x00, 'K', 0x00, 'S', 0x00, 'I', 0x00,
    'G', 0x00, 'P', 0x00, '0', 0x00, '1', 0x00,

    0x00
};

static struct cdc_line_coding s_line_coding = {
    .dwDTERate   = 115200U,
    .bCharFormat = 0U,
    .bParityType = 0U,
    .bDataBits   = 8U,
};

static volatile bool s_usb_configured = false;
static volatile bool s_dtr = false;
static volatile bool s_rts = false;
static volatile bool s_tx_busy = false;
static bool s_inited = false;

static beken_semaphore_t s_rx_sem = NULL;
static beken_semaphore_t s_tx_sem = NULL;
static beken_mutex_t s_tx_mutex = NULL;

__attribute__((aligned(4))) static uint8_t s_rx_ep_buf[CDC_MAX_MPS];
__attribute__((aligned(4))) static uint8_t s_tx_buf[CDC_TX_BUF_SIZE];

static uint8_t s_rx_ring[CDC_RX_RING_SIZE];
static volatile uint32_t s_rx_head = 0;
static volatile uint32_t s_rx_tail = 0;

static void rx_ring_push_isr(const uint8_t *buf, uint32_t len)
{
    uint32_t head = s_rx_head;
    uint32_t tail = s_rx_tail;
    for (uint32_t i = 0; i < len; i++) {
        if ((head - tail) >= CDC_RX_RING_SIZE) {
            break;
        }
        s_rx_ring[head & (CDC_RX_RING_SIZE - 1U)] = buf[i];
        head++;
    }
    __asm__ volatile("dsb" ::: "memory");
    s_rx_head = head;
}

static int cdc_class_interface_handler(struct usb_setup_packet *setup, uint8_t **data, uint32_t *len)
{
    switch (setup->bRequest) {
    case CDC_REQUEST_SET_LINE_CODING:
        if (*data && setup->wLength >= sizeof(s_line_coding)) {
            memcpy(&s_line_coding, *data, sizeof(s_line_coding));
        }
        break;

    case CDC_REQUEST_GET_LINE_CODING:
        if (*data) {
            memcpy(*data, &s_line_coding, sizeof(s_line_coding));
            *len = sizeof(s_line_coding);
        }
        break;

    case CDC_REQUEST_SET_CONTROL_LINE_STATE:
        s_dtr = (setup->wValue & 0x0001U) != 0U;
        s_rts = (setup->wValue & 0x0002U) != 0U;
        break;

    case CDC_REQUEST_SEND_BREAK:
        break;

    default:
        return -1;
    }

    return 0;
}

static void cdc_notify_handler(uint8_t event, void *arg)
{
    (void)arg;

    switch (event) {
    case USBD_EVENT_CONFIGURED:
        s_usb_configured = true;
        s_tx_busy = false;
        s_rx_head = 0;
        s_rx_tail = 0;
        usbd_ep_start_read(CDC_OUT_EP, s_rx_ep_buf, CDC_MAX_MPS);
        break;

    case USBD_EVENT_RESET:
    case USBD_EVENT_DISCONNECTED:
        s_usb_configured = false;
        s_dtr = false;
        s_rts = false;
        if (s_tx_busy) {
            s_tx_busy = false;
            if (s_tx_sem) {
                rtos_set_semaphore(&s_tx_sem);
            }
        }
        break;

    default:
        break;
    }
}

static void cdc_bulk_out_cb(uint8_t ep, uint32_t nbytes)
{
    (void)ep;

    if (nbytes > 0U && nbytes <= CDC_MAX_MPS) {
        rx_ring_push_isr(s_rx_ep_buf, nbytes);
        if (s_rx_sem) {
            rtos_set_semaphore(&s_rx_sem);
        }
    }

    if (s_usb_configured) {
        usbd_ep_start_read(CDC_OUT_EP, s_rx_ep_buf, CDC_MAX_MPS);
    }
}

static void cdc_bulk_in_cb(uint8_t ep, uint32_t nbytes)
{
    (void)ep;
    (void)nbytes;

    s_tx_busy = false;
    if (s_tx_sem) {
        rtos_set_semaphore(&s_tx_sem);
    }
}

static struct usbd_interface s_cdc_ctrl_intf = {
    .class_interface_handler = cdc_class_interface_handler,
    .class_endpoint_handler  = NULL,
    .vendor_handler          = NULL,
    .notify_handler          = cdc_notify_handler,
};

static struct usbd_interface s_cdc_data_intf = {
    .class_interface_handler = NULL,
    .class_endpoint_handler  = NULL,
    .vendor_handler          = NULL,
    .notify_handler          = NULL,
};

static struct usbd_endpoint s_cdc_out_ep = {
    .ep_addr = CDC_OUT_EP,
    .ep_cb   = cdc_bulk_out_cb,
};

static struct usbd_endpoint s_cdc_in_ep = {
    .ep_addr = CDC_IN_EP,
    .ep_cb   = cdc_bulk_in_cb,
};

bk_err_t usb_cdc_acm_init(void)
{
    if (s_inited) {
        return BK_OK;
    }

    bk_err_t ret = rtos_init_semaphore(&s_rx_sem, 1);
    if (ret != BK_OK) {
        return ret;
    }

    ret = rtos_init_semaphore(&s_tx_sem, 1);
    if (ret != BK_OK) {
        return ret;
    }

    ret = rtos_init_mutex(&s_tx_mutex);
    if (ret != BK_OK) {
        return ret;
    }

    usbd_desc_register(s_cdc_descriptor);
    usbd_add_interface(&s_cdc_ctrl_intf);
    usbd_add_interface(&s_cdc_data_intf);
    usbd_add_endpoint(&s_cdc_out_ep);
    usbd_add_endpoint(&s_cdc_in_ep);

    ret = bk_usb_open(USB_DEVICE_MODE);
    if (ret != BK_OK) {
        BK_LOGE(TAG, "bk_usb_open(USB_DEVICE_MODE) failed: %d\r\n", ret);
        return ret;
    }

    s_inited = true;
    BK_LOGI(TAG, "USB CDC-ACM device initialized (VID=0x%04X PID=0x%04X)\r\n",
            USBD_VID, USBD_PID);
    return BK_OK;
}

bool usb_cdc_acm_is_ready(void)
{
    return s_inited && s_usb_configured && usb_device_is_configured();
}

size_t usb_cdc_acm_read(uint8_t *dst, size_t max_len, uint32_t timeout_ms)
{
    if (!s_inited || !dst || max_len == 0U) {
        return 0U;
    }

    if (s_rx_head == s_rx_tail && timeout_ms > 0U) {
        rtos_get_semaphore(&s_rx_sem, timeout_ms);
    }

    uint32_t head = s_rx_head;
    __asm__ volatile("dmb" ::: "memory");
    uint32_t tail = s_rx_tail;

    size_t avail = (size_t)(head - tail);
    size_t to_copy = (avail < max_len) ? avail : max_len;
    for (size_t i = 0; i < to_copy; i++) {
        dst[i] = s_rx_ring[(tail + i) & (CDC_RX_RING_SIZE - 1U)];
    }

    if (to_copy > 0U) {
        __asm__ volatile("dmb" ::: "memory");
        s_rx_tail = tail + (uint32_t)to_copy;
    }
    return to_copy;
}

bk_err_t usb_cdc_acm_write(const uint8_t *data, size_t len, uint32_t timeout_ms)
{
    if (!data || len == 0U || len > CDC_TX_BUF_SIZE) {
        return BK_ERR_PARAM;
    }
    if (!usb_cdc_acm_is_ready()) {
        return BK_ERR_STATE;
    }

    rtos_lock_mutex(&s_tx_mutex);

    if (!usb_cdc_acm_is_ready()) {
        rtos_unlock_mutex(&s_tx_mutex);
        return BK_ERR_STATE;
    }

    /* Drain any prior signal before starting a new IN transfer */
    while (rtos_get_semaphore(&s_tx_sem, 0) == BK_OK) {
    }

    memcpy(s_tx_buf, data, len);
    s_tx_busy = true;

    int rc = -3;
    for (int retry = 0; retry < 20; retry++) {
        rc = usbd_ep_start_write(CDC_IN_EP, s_tx_buf, (uint32_t)len);
        if (rc != -3) {
            break;
        }
        rtos_delay_milliseconds(1);
    }

    if (rc < 0) {
        s_tx_busy = false;
        rtos_unlock_mutex(&s_tx_mutex);
        return BK_FAIL;
    }

    bk_err_t wait_ret = rtos_get_semaphore(&s_tx_sem, timeout_ms);
    if (wait_ret != BK_OK || !s_usb_configured) {
        s_tx_busy = false;
        rtos_unlock_mutex(&s_tx_mutex);
        return BK_ERR_TIMEOUT;
    }

    /* Send ZLP if payload was an exact multiple of 64 bytes */
    if ((len % CDC_MAX_MPS) == 0U) {
        (void)usbd_ep_start_write(CDC_IN_EP, NULL, 0U);
    }

    rtos_unlock_mutex(&s_tx_mutex);
    return BK_OK;
}
