/*
 * vga.h
 *
 *  Created on: 1 Jun 2018
 *      Author: peterb
 */
#ifndef VGA_H_INCLUDED
#define VGA_H_INCLUDED

#include "xdebug.h"
#include "xil_exception.h"
#include "xil_cache.h"
#include "xparameters.h"
#include "xscugic.h"
#include "xreg_cortexa9.h"
#include "lvgl.h"

#define SCREEN_WIDTH        1024
#define SCREEN_HEIGHT       600
#define BYTES_PER_PIXEL     4

void vdma_start(uint32_t fb_addr);
int vdma_init_with_irq(XScuGic *IntcInstancePtr, uint32_t* initial_fb_addr);
void vdma_lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map);

#endif

