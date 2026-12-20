#include "fft_dma.h"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "xaxidma.h"
#include "xil_cache.h"
#include "xparameters.h"

#ifndef FFT_DMA_DEV_ID
#define FFT_DMA_DEV_ID XPAR_AXIDMA_0_DEVICE_ID
#endif
#ifndef FFT_DMA_S2MM_IRQ
#define FFT_DMA_S2MM_IRQ XPAR_FABRIC_AXI_DMA_0_S2MM_INTROUT_INTR
#endif

static XAxiDma s_dma;
static TaskHandle_t s_dma_task = NULL;
extern XScuGic 	xInterruptController;
static uint8_t s_rx_buf[2][FFT_BINS_COUNT] __attribute__((aligned(64)));
static uint8_t s_ready_bins[FFT_BINS_COUNT];
static volatile uint8_t s_wr_idx = 0;
static volatile bool s_has_frame = false;

static void fft_s2mm_isr(void *ctx)
{
    XAxiDma *inst = (XAxiDma *)ctx;
    uint32_t irq = XAxiDma_IntrGetIrq(inst, XAXIDMA_DEVICE_TO_DMA);
    XAxiDma_IntrAckIrq(inst, irq, XAXIDMA_DEVICE_TO_DMA);

    if ((irq & (XAXIDMA_IRQ_IOC_MASK | XAXIDMA_IRQ_ERROR_MASK)) == 0U) {
        return;
    }
    BaseType_t woken = pdFALSE;
    if (s_dma_task != NULL) {
        vTaskNotifyGiveFromISR(s_dma_task, &woken);
    }
    portYIELD_FROM_ISR(woken);
}

int fft_dma_init(XScuGic *gic)
{
    XAxiDma_Config *cfg = XAxiDma_LookupConfig(FFT_DMA_DEV_ID);
    if (!cfg || XAxiDma_CfgInitialize(&s_dma, cfg) != XST_SUCCESS) {
        return XST_FAILURE;
    }
    if (XAxiDma_HasSg(&s_dma)) {
        return XST_FAILURE; /* рассчитано на Simple DMA */
    }
    XAxiDma_IntrDisable(&s_dma, XAXIDMA_IRQ_ALL_MASK, XAXIDMA_DEVICE_TO_DMA);
    const uint32_t irq_mask = (uint32_t)XAXIDMA_IRQ_IOC_MASK |
                              (uint32_t)(XAXIDMA_IRQ_ERROR_MASK);

    XAxiDma_IntrEnable(&s_dma, irq_mask, XAXIDMA_DEVICE_TO_DMA);

    XScuGic_SetPriorityTriggerType(gic, FFT_DMA_S2MM_IRQ, 0xA0U, 0x3U);
    if (XScuGic_Connect(gic, FFT_DMA_S2MM_IRQ, fft_s2mm_isr, &s_dma) != XST_SUCCESS) {
        return XST_FAILURE;
    }
    XScuGic_Enable(gic, FFT_DMA_S2MM_IRQ);
    return XST_SUCCESS;
}

void fft_dma_task(void *pvParameters)
{
    (void)pvParameters;
    s_dma_task = xTaskGetCurrentTaskHandle();

    fft_dma_init(&xInterruptController);

    for (;;) {
        uint8_t idx = s_wr_idx;
        Xil_DCacheInvalidateRange((UINTPTR)s_rx_buf[idx], FFT_BINS_COUNT);
        if (XAxiDma_SimpleTransfer(&s_dma, (UINTPTR)s_rx_buf[idx],
                                   FFT_BINS_COUNT, XAXIDMA_DEVICE_TO_DMA) != XST_SUCCESS) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        Xil_DCacheInvalidateRange((UINTPTR)s_rx_buf[idx], FFT_BINS_COUNT);

        taskENTER_CRITICAL();
        memcpy(s_ready_bins, s_rx_buf[idx], FFT_BINS_COUNT);
        s_has_frame = true;
        taskEXIT_CRITICAL();

        s_wr_idx = idx ^ 1U;
    }
}

bool fft_dma_fetch(uint8_t dst[FFT_BINS_COUNT])
{
    if (!s_has_frame) {
        return false;
    }
    taskENTER_CRITICAL();
    memcpy(dst, s_ready_bins, FFT_BINS_COUNT);
    s_has_frame = false;
    taskEXIT_CRITICAL();
    return true;
}
