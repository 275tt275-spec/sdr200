#include "uart_link.h"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "xuartps.h"
#include "xparameters.h"

#ifndef UART_LINK_DEV_ID
#ifdef XPAR_XUARTPS_1_DEVICE_ID
#define UART_LINK_DEV_ID XPAR_PS7_UART_0_DEVICE_ID
#else
#define UART_LINK_DEV_ID XPAR_XUARTPS_0_BASEADDR
#endif
#endif

static XUartPs s_uart;
static QueueHandle_t s_tx_q = NULL;
static gui_telemetry_t s_gui_snap;
static volatile bool s_gui_dirty = false;

static uint8_t crc8_xor(const uint8_t *p, uint8_t n)
{
    uint8_t c = 0;
    for (uint8_t i = 0; i < n; i++) {
        c ^= p[i];
    }
    return c;
}

int uart_link_init(void)
{
    XUartPs_Config *cfg = XUartPs_LookupConfig(UART_LINK_DEV_ID);
    if (!cfg || XUartPs_CfgInitialize(&s_uart, cfg, cfg->BaseAddress) != XST_SUCCESS) {
        return XST_FAILURE;
    }
    XUartPs_SetBaudRate(&s_uart, 115200U);
    s_tx_q = xQueueCreate(8, sizeof(radio_ctrl_t));
    return (s_tx_q != NULL) ? XST_SUCCESS : XST_FAILURE;
}

bool uart_link_get_gui(gui_telemetry_t *out)
{
    if (!s_gui_dirty) {
        return false;
    }
    taskENTER_CRITICAL();
    *out = s_gui_snap;
    s_gui_dirty = false;
    taskEXIT_CRITICAL();
    return true;
}

bool uart_link_send_ctrl(const radio_ctrl_t *cmd)
{
    return (s_tx_q != NULL) && (xQueueSend(s_tx_q, cmd, 0) == pdTRUE);
}

static void uart_write_all(const uint8_t *data, uint32_t len)
{
    uint32_t sent = 0U;

    while (sent < len) {
        sent += XUartPs_Send(&s_uart, (uint8_t *)&data[sent], len - sent);
        if (sent < len) {
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
}

static void uart_send_frame(uint8_t type, const void *payload, uint8_t len)
{
    uint8_t hdr[4] = { 0xAAU, 0x55U, type, len };
    uint8_t crc = (uint8_t)(type ^ len ^ crc8_xor((const uint8_t *)payload, len));

    uart_write_all(hdr, 4U);
    uart_write_all((const uint8_t *)payload, len);
    uart_write_all(&crc, 1U);
}

void uart_link_task(void *pvParameters)
{
    (void)pvParameters;
    uint8_t st = 0, type = 0, len = 0, pos = 0, buf[32];
    radio_ctrl_t tx_cmd;

    for (;;) {
        while (xQueueReceive(s_tx_q, &tx_cmd, 0) == pdTRUE) {
            uart_send_frame(0x02U, &tx_cmd, (uint8_t)sizeof(tx_cmd));
        }

        uint8_t b = 0;
        while (XUartPs_Recv(&s_uart, &b, 1U) == 1U) {
            if (st == 0U)      { st = (b == 0xAAU) ? 1U : 0U; }
            else if (st == 1U) { st = (b == 0x55U) ? 2U : 0U; }
            else if (st == 2U) { type = b; st = 3U; }
            else if (st == 3U) { len = b; pos = 0U; st = (len <= sizeof(buf)) ? 4U : 0U; }
            else if (st == 4U) {
                buf[pos++] = b;
                if (pos == len) { st = 5U; }
            } else {
                if (b == (uint8_t)(type ^ len ^ crc8_xor(buf, len)) &&
                    type == 0x01U && len == sizeof(gui_telemetry_t)) {
                    taskENTER_CRITICAL();
                    memcpy(&s_gui_snap, buf, sizeof(s_gui_snap));
                    s_gui_dirty = true;
                    taskEXIT_CRITICAL();
                }
                st = 0U;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
