/*
 * uart_pl.c
 */

#include "xparameters.h"
#include "xuartlite.h"
#include "xintc.h"      // <--- Добавляем драйвер AXI INTC
#include "xscugic.h"
#include "xil_exception.h"
#include "xil_printf.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "uart_pl.h"
#include <string.h>

#define UARTLITE0_DEVICE_ID     XPAR_UARTLITE_0_DEVICE_ID
#define UARTLITE1_DEVICE_ID     XPAR_UARTLITE_1_DEVICE_ID

// Векторы внутри AXI_INTC_0 (0 и 1)
#define UARTLITE0_INTC_VEC_ID   XPAR_INTC_0_UARTLITE_0_VEC_ID
#define UARTLITE1_INTC_VEC_ID   XPAR_INTC_0_UARTLITE_1_VEC_ID

// Вектор самого AXI_INTC_0 в GIC процессора Zynq (61)
#define AXI_INTC_GIC_INTR_ID    XPS_FPGA0_INT_ID

#define THREAD_STACKSIZE        1024
#define DEFAULT_THREAD_PRIO     2

extern XScuGic xInterruptController;
extern XIntc AxiIntcInstance;

static QueueHandle_t xQueueUart = NULL;
static TaskHandle_t xCreatedTask = NULL;
static sUartLite uart[2];

static void uartPL_thread(void *p);
static void UartLiteSendHandler(void *CallBackRef, unsigned int EventData);
static void UartLiteRecvHandler(void *CallBackRef, unsigned int EventData);

static int uartPL_setup_single(sUartLite *pUart, uint32_t id, u16 deviceId, u16 intcVecId)
{
	int Status;

	pUart->id = id;
	pUart->m_in_ptr = 0;
	pUart->m_in_msg = 0;
	pUart->xTxMutex = xSemaphoreCreateMutex();
	pUart->xTxDoneSem = xSemaphoreCreateBinary();

	if (pUart->xTxMutex == NULL || pUart->xTxDoneSem == NULL) {
		return XST_FAILURE;
	}
	xSemaphoreGive(pUart->xTxDoneSem); // Разрешаем первую передачу

	Status = XUartLite_Initialize(&pUart->UartLiteInst, deviceId);
	if (Status != XST_SUCCESS) {
		return XST_FAILURE;
	}

	Status = XUartLite_SelfTest(&pUart->UartLiteInst);
	if (Status != XST_SUCCESS) {
		return XST_FAILURE;
	}

	// Подключаем UART к AXI_INTC_0 (а НЕ к XScuGic!)
	Status = XIntc_Connect(&AxiIntcInstance, intcVecId,
			       (XInterruptHandler)XUartLite_InterruptHandler,
			       (void *)&pUart->UartLiteInst);
	if (Status != XST_SUCCESS) {
		return XST_FAILURE;
	}

	XIntc_Enable(&AxiIntcInstance, intcVecId);

	XUartLite_SetSendHandler(&pUart->UartLiteInst, UartLiteSendHandler, pUart);
	XUartLite_SetRecvHandler(&pUart->UartLiteInst, UartLiteRecvHandler, pUart);

	XUartLite_EnableInterrupt(&pUart->UartLiteInst);

	return XST_SUCCESS;
}

int uartPL_init(void)
{
	xQueueUart = xQueueCreate(UARTPL_QUEUE_SIZE, sizeof(sUartMsg));
	configASSERT(xQueueUart);

	if (uartPL_setup_single(&uart[0], 0, UARTLITE0_DEVICE_ID, UARTLITE0_INTC_VEC_ID) != XST_SUCCESS) {
		return XST_FAILURE;
	}

	if (uartPL_setup_single(&uart[1], 1, UARTLITE1_DEVICE_ID, UARTLITE1_INTC_VEC_ID) != XST_SUCCESS) {
		return XST_FAILURE;
	}

	xTaskCreate(uartPL_thread, "uartPL thread", THREAD_STACKSIZE, NULL, DEFAULT_THREAD_PRIO, &xCreatedTask);

	return XST_SUCCESS;
}


static void uartPL_send_internal_impl(sUartLite *pUart, uint8_t *data, uint32_t bytes)
{
	if (data == NULL || bytes == 0 || bytes > sizeof(pUart->tx_buffer)) {
		return;
	}

	// 1. Защищаем доступ к буферу и регистрам UART от параллельных задач
	if (xSemaphoreTake(pUart->xTxMutex, pdMS_TO_TICKS(500)) != pdTRUE) {
		return;
	}

	// 2. Ждем, пока прерывание от ПРЕДЫДУЩЕЙ передачи не отдаст семафор
	if (xSemaphoreTake(pUart->xTxDoneSem, pdMS_TO_TICKS(500)) != pdTRUE) {
		// Таймаут аппаратной передачи (опционально можно сделать сброс FIFO)
		xSemaphoreGive(pUart->xTxMutex);
		return;
	}

	// 3. Копируем данные во внутренний статический буфер, чтобы вызывающая
	//    задача могла безопасно освободить/перезаписать свой буфер сразу после возврата
	memcpy(pUart->tx_buffer, data, bytes);

	// 4. Запускаем неблокирующую передачу и НЕ ждем ее окончания
	XUartLite_Send(&pUart->UartLiteInst, pUart->tx_buffer, bytes);

	// 5. Освобождаем мьютекс. Следующий вызов пройдет через него,
	//    но остановится на шаге 2 до срабатывания UartLiteSendHandler
	xSemaphoreGive(pUart->xTxMutex);
}

void uartPL_sendDisplay(uint8_t* data, uint32_t bytes)
{
	uartPL_send_internal_impl(&uart[0], data, bytes);
}

void uartPL_sendInternal(uint8_t* data, uint32_t bytes)
{
	uartPL_send_internal_impl(&uart[1], data, bytes);
}

static void uartPL_thread(void *p)
{
	sUartMsg msg; // Исправлено: теперь размер совпадает с sizeof(sUartMsg)!

	// Запускаем прием первого байта для обоих UART
	XUartLite_Recv(&uart[0].UartLiteInst, &uart[0].rx_byte, 1);
	XUartLite_Recv(&uart[1].UartLiteInst, &uart[1].rx_byte, 1);

	for (;;)
	{
		if (xQueueReceive(xQueueUart, &msg, portMAX_DELAY) == pdPASS)
		{
			if (msg.uart == 0) {
				// Обработка пакета от дисплея (msg.payload — null-terminated строка)
			} else if (msg.uart == 1) {
				// Обработка пакета от внутреннего UART
			}
		}
	}
}

static void UartLiteRecvHandler(void *CallBackRef, unsigned int EventData)
{
	sUartLite *p = (sUartLite *)CallBackRef;
	BaseType_t xHigherPriorityTaskWoken = pdFALSE;

	if (EventData > 0)
	{
		uint8_t ch = p->rx_byte;
		char *current_buf = p->rcv_data[p->m_in_msg];

		if (ch == ';')
		{
			// Завершаем строку нулем для безопасной работы со строковыми функциями
			current_buf[p->m_in_ptr] = '\0';

			sUartMsg msg = {
				.uart = p->id,
				.payload = (uint8_t *)current_buf,
				.length = p->m_in_ptr
			};

			xQueueSendFromISR(xQueueUart, &msg, &xHigherPriorityTaskWoken);

			p->m_in_ptr = 0;
			if (++p->m_in_msg >= UARTPL_QUEUE_SIZE) {
				p->m_in_msg = 0;
			}
		}
		else if (ch != '\r' && ch != '\n') // Игнорируем переводы строк, если они есть
		{
			// Оставляем 1 байт в конце буфера под '\0'
			if (p->m_in_ptr < (UARTPL_PACKET_SIZE - 1)) {
				current_buf[p->m_in_ptr++] = (char)ch;
			} else {
				// Переполнение пакета — сбрасываем индекс во избежание порчи памяти
				p->m_in_ptr = 0;
			}
		}
	}

	// Заряжаем прием следующего 1 байта
	XUartLite_Recv(&p->UartLiteInst, &p->rx_byte, 1);

	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

static void UartLiteSendHandler(void *CallBackRef, unsigned int EventData)
{
	sUartLite *p = (sUartLite *)CallBackRef;
	BaseType_t xHigherPriorityTaskWoken = pdFALSE;

	// EventData содержит количество отправленных байт; когда передача завершена, будим задачу
	if (EventData > 0) {
		xSemaphoreGiveFromISR(p->xTxDoneSem, &xHigherPriorityTaskWoken);
	}

	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}
