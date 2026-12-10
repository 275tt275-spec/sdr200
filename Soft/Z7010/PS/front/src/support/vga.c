/*
 * vga.c
 *
 *  Created on: 1 Jun 2018
 *      Author: peterb
 */

#include "FreeRTOS.h"
#include "xscugic.h"
#include "vga.h"
#include "gui_parts.h"
#include "semphr.h"
#include "xil_mmu.h"

// Регистры AXI VDMA (канал MM2S)
#define VDMA_BASE           XPAR_AXI_VDMA_0_BASEADDR
#define MM2S_DMACR          (VDMA_BASE + 0x00)
#define MM2S_DMASR          (VDMA_BASE + 0x04)
#define MM2S_VSIZE          (VDMA_BASE + 0x50)
#define MM2S_HSIZE          (VDMA_BASE + 0x54)
#define MM2S_FRMDLY_STRIDE  (VDMA_BASE + 0x58)
#define MM2S_START_ADDR0    (VDMA_BASE + 0x5C)

// Биты регистров VDMA
#define VDMA_CR_RUN         (1U << 0)
#define VDMA_CR_CIRCULAR    (1U << 1)
#define VDMA_CR_RESET       (1U << 2)
#define VDMA_CR_FRMCNT_IRQ  (1U << 12) // Прерывание по завершению кадра
#define VDMA_SR_FRMCNT_IRQ  (1U << 12) // Флаг прерывания в статусе

// Переменные синхронизации с LVGL
static volatile uint32_t next_fb_addr = 0;
static volatile uint8_t  swap_pending = 0;
static lv_display_t *    lvgl_disp    = NULL;
static SemaphoreHandle_t vsync_sem = NULL;

// Задаем жесткие адреса в DDR, где гарантированно нет кода программы и кучи
#define LV_BUF_1_ADDR    (0x100000 + 200 * 1024 * 1024) // 200 МБ от старта DDR
#define LV_BUF_2_ADDR    (0x100000 + 205 * 1024 * 1024) // 205 МБ от старта DDR

// Размер одного буфера дисплея (1024 * 600 * 4 байта = ~2.45 МБ)
// Округляем вверх до мегабайта: нам нужно разметить по 3 МБ для каждого региона
#define BUF_REMAP_SIZE_MB   3

uint32_t *lv_buf_1 = (uint32_t*)(LV_BUF_1_ADDR);
uint32_t *lv_buf_2 = (uint32_t*)(LV_BUF_2_ADDR);

static void vdma_memory_disable_cache(void)
{
    // Отрезаем кэширование для Буфера 1 (Размечаем 3 Мегабайта построчно)
    for (uint32_t i = 0; i < BUF_REMAP_SIZE_MB; i++) {
        uint32_t addr = LV_BUF_1_ADDR + (i * 1024 * 1024);
        // Флаг 0x14C02 отключает кэш L1/L2 и делает память Strongly Ordered / Shareable Device
        Xil_SetTlbAttributes(addr, 0x14C02);
    }

    // Отрезаем кэширование для Буфера 2 (Размечаем 3 Мегабайта построчно)
    for (uint32_t i = 0; i < BUF_REMAP_SIZE_MB; i++) {
        uint32_t addr = LV_BUF_2_ADDR + (i * 1024 * 1024);
        Xil_SetTlbAttributes(addr, 0x14C02);
    }

    // Принудительно очищаем и инвалидируем кэш инструкций и данных,
    // чтобы процессор применил новую таблицу MMU прямо сейчас
    Xil_DCacheInvalidateRange(LV_BUF_1_ADDR, BUF_REMAP_SIZE_MB * 1024 * 1024);
    Xil_DCacheInvalidateRange(LV_BUF_2_ADDR, BUF_REMAP_SIZE_MB * 1024 * 1024);
}

/**
 * @brief Обработчик прерывания окончания кадра (VSYNC / End of Frame)
 */
void vdma_mm2s_irq_handler(void *CallbackRef)
{
    uint32_t status = Xil_In32(MM2S_DMASR);

    // Сбрасываем флаг прерывания записью 1 в бит 12
    if (status & VDMA_SR_FRMCNT_IRQ) {
        Xil_Out32(MM2S_DMASR, VDMA_SR_FRMCNT_IRQ);

        // Если LVGL подготовил новый кадр — переключаем буфер в момент гашения
        if (swap_pending) {
            Xil_Out32(MM2S_START_ADDR0, next_fb_addr);
            swap_pending = 0;

            // Сообщаем LVGL, что буфер свободен для следующей отрисовки
            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            if (vsync_sem != NULL) {
                xSemaphoreGiveFromISR(vsync_sem, &xHigherPriorityTaskWoken);
                portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
            }
        }
    }
}

/**
 * @brief Инициализация VDMA и регистрация прерывания в GIC
 */
int vdma_init_with_irq(XScuGic *IntcInstancePtr, uint32_t* initial_fb_addr)
{
//	vdma_memory_disable_cache();
	vsync_sem = xSemaphoreCreateBinary();

    // 1. Аппаратный сброс VDMA
    Xil_Out32(MM2S_DMACR, VDMA_CR_RESET);
    while (Xil_In32(MM2S_DMACR) & VDMA_CR_RESET);

    // 2. Регистрация прерывания (тип срабатывания 0x1 = Active High Level!)
    int status = XScuGic_Connect(IntcInstancePtr,
                                 XPAR_FABRIC_AXI_VDMA_0_MM2S_INTROUT_INTR,
                                 (Xil_ExceptionHandler)vdma_mm2s_irq_handler,
                                 NULL);
    if (status != XST_SUCCESS) {
        return status;
    }

    XScuGic_SetPriorityTriggerType(IntcInstancePtr,
                                   XPAR_FABRIC_AXI_VDMA_0_MM2S_INTROUT_INTR,
                                   0xA0, 0x1);
    XScuGic_Enable(IntcInstancePtr, XPAR_FABRIC_AXI_VDMA_0_MM2S_INTROUT_INTR);

    // 3. Настройка параметров кадра (порог IRQ = 1 кадр в битах [23:16])
    uint32_t cr = VDMA_CR_RUN | VDMA_CR_CIRCULAR | VDMA_CR_FRMCNT_IRQ | (1U << 16);
    Xil_Out32(MM2S_DMACR, cr);

    Xil_Out32(MM2S_START_ADDR0,   (uint32_t)initial_fb_addr);
    Xil_Out32(MM2S_FRMDLY_STRIDE, SCREEN_WIDTH * BYTES_PER_PIXEL);
    Xil_Out32(MM2S_HSIZE,         SCREEN_WIDTH * BYTES_PER_PIXEL);

    // 4. Запись VSIZE запускает DMA-движок
    Xil_Out32(MM2S_VSIZE, SCREEN_HEIGHT);

    return XST_SUCCESS;
}

/**
 * @brief Callback отрисовки для LVGL 9 (mode = LV_DISPLAY_RENDER_MODE_DIRECT / FULL)
 */
void vdma_lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    // Если кэш для видеобуферов НЕ отключен в MMU, обязательно сбрасываем его в DDR3:
    Xil_DCacheFlushRange((INTPTR)px_map, SCREEN_WIDTH * SCREEN_HEIGHT * BYTES_PER_PIXEL);

    // Если это не последний кусочек отрисовки в режиме PARTIAL, сразу отпускаем LVGL
    if (!lv_display_flush_is_last(disp)) {
        lv_display_flush_ready(disp);
        return;
    }

    lvgl_disp    = disp;
    next_fb_addr = (uint32_t)px_map;
    swap_pending = 1;
#if 1
    // Спим на семафоре до прихода прерывания окончания кадра (макс. 50 мс)
    xSemaphoreTake(vsync_sem, pdMS_TO_TICKS(50));

    // Освобождаем буфер для следующего кадра LVGL
    lv_display_flush_ready(disp);
#else
    // 2. Переключаем буфер напрямую (для проверки без IRQ)
    Xil_Out32(MM2S_START_ADDR0, (uint32_t)px_map);

    // 3. Проверяем, нет ли аппаратных ошибок в VDMA (биты 4, 5, 6 в MM2S_DMASR)
    uint32_t sr = Xil_In32(MM2S_DMASR);
    if (sr & 0x00000070) {
        xil_printf("VDMA ERROR! DMASR = 0x%08X\r\n", sr);
        Xil_Out32(MM2S_DMASR, sr & 0x00007070); // Сброс ошибок
    }

    lv_display_flush_ready(disp);
#endif
}

void vdma_start(uint32_t fb_addr)
{
    Xil_Out32(MM2S_DMACR, 0x00000004);

    Xil_Out32(MM2S_START_ADDR0,   fb_addr);
    Xil_Out32(MM2S_FRMDLY_STRIDE, SCREEN_WIDTH * BYTES_PER_PIXEL);
    Xil_Out32(MM2S_HSIZE,         SCREEN_WIDTH * BYTES_PER_PIXEL);

    // 4. Запись VSIZE запускает DMA-движок
    Xil_Out32(MM2S_VSIZE, SCREEN_HEIGHT);
}

