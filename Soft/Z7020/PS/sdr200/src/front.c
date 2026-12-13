/*
 * front.c
 *
 *  Created on: 13 дек. 2026 г.
 *      Author: user
 */

#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "xuartps.h"
#include "xparameters.h"
#include "front.h"
#include "uart_pl.h"

#define UART_LINK_DEV_ID XPAR_UARTLITE_0_DEVICE_ID

static XUartPs s_uart;
static QueueHandle_t s_tx_q = NULL;
static radio_ctrl_t s_gui_snap;
static volatile bool s_gui_dirty = false;

static uint8_t crc8_xor(const uint8_t *p, uint8_t n)
{
    uint8_t c = 0;
    for (uint8_t i = 0; i < n; i++) {
        c ^= p[i];
    }
    return c;
}

int front_link_init(void)
{
    XUartPs_Config *cfg = XUartPs_LookupConfig(UART_LINK_DEV_ID);
    if (!cfg || XUartPs_CfgInitialize(&s_uart, cfg, cfg->BaseAddress) != XST_SUCCESS) {
        return XST_FAILURE;
    }
    XUartPs_SetBaudRate(&s_uart, 115200U);
    s_tx_q = xQueueCreate(8, sizeof(gui_telemetry_t));
    return (s_tx_q != NULL) ? XST_SUCCESS : XST_FAILURE;
}

bool front_link_get_gui(radio_ctrl_t *out)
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

bool front_link_send_tel(const gui_telemetry_t *cmd)
{
    return (s_tx_q != NULL) && (xQueueSend(s_tx_q, cmd, 0) == pdTRUE);
}

static void front_write_all(const uint8_t *data, uint32_t len)
{
    uint32_t sent = 0U;

    while (sent < len) {
        sent += XUartPs_Send(&s_uart, (uint8_t *)&data[sent], len - sent);
        if (sent < len) {
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
}

static void front_send_frame(uint8_t type, const void *payload, uint8_t len)
{
    uint8_t hdr[4] = { 0xAAU, 0x55U, type, len };
    uint8_t crc = (uint8_t)(type ^ len ^ crc8_xor((const uint8_t *)payload, len));

    front_write_all(hdr, 4U);
    front_write_all((const uint8_t *)payload, len);
    front_write_all(&crc, 1U);
}

void front_link_task(void *pvParameters)
{
    (void)pvParameters;
    uint8_t st = 0, type = 0, len = 0, pos = 0, buf[32];
    gui_telemetry_t tx_tel; // Исправлено: было radio_ctrl_t

    for (;;) {
        // Отправка телеметрии (тип 0x01)
        while (xQueueReceive(s_tx_q, &tx_tel, 0) == pdTRUE) {
            front_send_frame(0x01U, &tx_tel, (uint8_t)sizeof(tx_tel));
        }

        // Прием команд управления от GUI (тип 0x02)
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
                // Исправлено: проверяем тип 0x02U и размер radio_ctrl_t
                if (b == (uint8_t)(type ^ len ^ crc8_xor(buf, len)) &&
                    type == 0x02U && len == sizeof(radio_ctrl_t)) {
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

