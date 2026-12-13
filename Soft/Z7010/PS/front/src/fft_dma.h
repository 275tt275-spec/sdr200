#ifndef FFT_DMA_H
#define FFT_DMA_H

#include <stdint.h>
#include <stdbool.h>
#include "xscugic.h"

#define FFT_BINS_COUNT 1024U

int  fft_dma_init(XScuGic *gic);
void fft_dma_task(void *pvParameters);
bool fft_dma_fetch(uint8_t dst[FFT_BINS_COUNT]);

#endif
