/*
 * front.c
 */

#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "xuartlite.h"
#include "xintc.h"
#include "xparameters.h"
#include "front.h"

#define UART_LINK_DEV_ID        XPAR_UARTLITE_0_DEVICE_ID
#define UARTLITE0_INTC_VEC_ID   XPAR_INTC_0_UARTLITE_0_VEC_ID

#define TX_QUEUE_LEN            8U
#define RX_QUEUE_LEN            64U

static XUartLite s_uart;
static QueueHandle_t s_tx_q = NULL;
static QueueHandle_t s_rx_q = NULL;
static QueueSetHandle_t s_event_set = NULL;
static SemaphoreHandle_t s_tx_done_sem = NULL;

static uint8_t s_rx_isr_byte; /* Буфер на 1 байт для драйвера XUartLite */

static radio_ctrl_t s_gui_snap;
static volatile bool s_gui_dirty = false;

extern XIntc AxiIntcInstance;

static uint8_t crc8_xor(const uint8_t *p, uint8_t n)
{
    uint8_t c = 0;
    for (uint8_t i = 0; i < n; i++) {
        c ^= p[i];
    }
    return c;
}

/* Обработчик прерывания по завершению отправки */
static void front_uart_send_handler(void *CallBackRef, unsigned int EventData)
{
    (void)CallBackRef;
    (void)EventData;
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    if (s_tx_done_sem != NULL) {
        xSemaphoreGiveFromISR(s_tx_done_sem, &xHigherPriorityTaskWoken);
    }
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/* Обработчик прерывания по приему байта */
static void front_uart_recv_handler(void *CallBackRef, unsigned int EventData)
{
    (void)CallBackRef;
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    if (EventData > 0U && s_rx_q != NULL) {
        xQueueSendFromISR(s_rx_q, &s_rx_isr_byte, &xHigherPriorityTaskWoken);
    }
    /* Перезапускаем прием следующего байта */
    XUartLite_Recv(&s_uart, &s_rx_isr_byte, 1U);

    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

int front_link_init(void)
{
    int Status = XUartLite_Initialize(&s_uart, UART_LINK_DEV_ID);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    Status = XUartLite_SelfTest(&s_uart);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    /* Создаем примитивы синхронизации FreeRTOS ДО включения прерываний */
    s_tx_q        = xQueueCreate(TX_QUEUE_LEN, sizeof(gui_telemetry_t));
    s_rx_q        = xQueueCreate(RX_QUEUE_LEN, sizeof(uint8_t));
    s_tx_done_sem = xSemaphoreCreateBinary();
    s_event_set   = xQueueCreateSet(TX_QUEUE_LEN + RX_QUEUE_LEN);

    if (!s_tx_q || !s_rx_q || !s_tx_done_sem || !s_event_set) {
        return XST_FAILURE;
    }

    xQueueAddToSet(s_tx_q, s_event_set);
    xQueueAddToSet(s_rx_q, s_event_set);

    /* Подключаем UART к AXI_INTC_0 */
    Status = XIntc_Connect(&AxiIntcInstance, UARTLITE0_INTC_VEC_ID,
                           (XInterruptHandler)XUartLite_InterruptHandler,
                           (void *)&s_uart);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    XIntc_Enable(&AxiIntcInstance, UARTLITE0_INTC_VEC_ID);

    XUartLite_SetSendHandler(&s_uart, front_uart_send_handler, NULL);
    XUartLite_SetRecvHandler(&s_uart, front_uart_recv_handler, NULL);

    XUartLite_EnableInterrupt(&s_uart);

    /* Запускаем ожидание первого байта по прерыванию */
    XUartLite_Recv(&s_uart, &s_rx_isr_byte, 1U);

    return XST_SUCCESS;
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

bool front_link_send_tel(const gui_telemetry_t *tel)
{
    return (s_tx_q != NULL) && (xQueueSend(s_tx_q, tel, 0) == pdTRUE);
}

static void front_send_frame(uint8_t type, const void *payload, uint8_t len)
{
    /* Собираем весь кадр в один буфер (4 байта заголовок + payload + 1 байт CRC) */
    uint8_t frame[4U + sizeof(gui_telemetry_t) + 1U];
    uint32_t total_len = 4U + len + 1U;

    frame[0] = 0xAAU;
    frame[1] = 0x55U;
    frame[2] = type;
    frame[3] = len;
    memcpy(&frame[4], payload, len);
    frame[4U + len] = (uint8_t)(type ^ len ^ crc8_xor((const uint8_t *)payload, len));

    /* Сбрасываем семафор на случай ложного срабатывания и запускаем отправку */
    xSemaphoreTake(s_tx_done_sem, 0);
    XUartLite_Send(&s_uart, frame, total_len);

    /* Задача спит (0% CPU), пока прерывание не сообщит об окончании передачи */
    xSemaphoreTake(s_tx_done_sem, pdMS_TO_TICKS(50));
}

void front_link_task(void *pvParameters)
{
    (void)pvParameters;
    uint8_t st = 0, type = 0, len = 0, pos = 0, buf[32];
    gui_telemetry_t tx_tel;
    uint8_t b = 0;

    if (front_link_init() != XST_SUCCESS) {
        vTaskDelete(NULL);
    }

    for (;;) {
        /* Задача полностью засыпает до прихода байта по UART или телеметрии в очередь */
        QueueSetMemberHandle_t active_member = xQueueSelectFromSet(s_event_set, portMAX_DELAY);

        if (active_member == s_tx_q) {
            if (xQueueReceive(s_tx_q, &tx_tel, 0) == pdTRUE) {
                front_send_frame(0x01U, &tx_tel, (uint8_t)sizeof(tx_tel));
            }
        }
        else if (active_member == s_rx_q) {
            if (xQueueReceive(s_rx_q, &b, 0) == pdTRUE) {
                if (st == 0U)      { st = (b == 0xAAU) ? 1U : 0U; }
                else if (st == 1U) { st = (b == 0x55U) ? 2U : 0U; }
                else if (st == 2U) { type = b; st = 3U; }
                else if (st == 3U) { len = b; pos = 0U; st = (len <= sizeof(buf)) ? 4U : 0U; }
                else if (st == 4U) {
                    buf[pos++] = b;
                    if (pos == len) { st = 5U; }
                } else {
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
        }
    }
}
