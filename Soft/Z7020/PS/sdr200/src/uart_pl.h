#ifndef SRC_UART_PL_H_
#define SRC_UART_PL_H_

#include "xuartlite.h"
#include "semphr.h"
#include "task.h"

#define UARTPL_QUEUE_SIZE			32
#define UARTPL_PACKET_SIZE			256

typedef struct tagUartMsg
{
	uint32_t uart;
	uint8_t* payload;
	uint16_t length;
} sUartMsg;

typedef struct tagUartLite
{
	uint32_t id;
	XUartLite UartLiteInst;
	uint8_t rx_byte;                                      // Прием по 1 байту
	char rcv_data[UARTPL_QUEUE_SIZE][UARTPL_PACKET_SIZE];
	volatile uint16_t m_in_ptr;
	volatile uint16_t m_in_msg;
	uint8_t tx_buffer[UARTPL_PACKET_SIZE]; // или другой максимальный размер TX-пакета
	SemaphoreHandle_t xTxMutex;                           // Защита шины передачи
	SemaphoreHandle_t xTxDoneSem;                         // Сигнал окончания передачи из ISR
} sUartLite;

int uartPL_init(void);
void uartPL_sendDisplay(uint8_t* data, uint32_t bytes);
void uartPL_sendInternal(uint8_t* data, uint32_t bytes);

#endif /* SRC_UART_PL_H_ */
