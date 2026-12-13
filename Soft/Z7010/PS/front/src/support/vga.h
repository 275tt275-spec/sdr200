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

#include <stdint.h>

#define FB_PIXELS       (SCREEN_WIDTH * SCREEN_HEIGHT)
#define FB_GUARD_WORDS  256U
#define FB_CANARY       0xA55A5AA5U

typedef struct {
    uint32_t head[FB_GUARD_WORDS];
    uint32_t fb1[FB_PIXELS];
    uint32_t mid[FB_GUARD_WORDS];
    uint32_t fb2[FB_PIXELS];
    uint32_t tail[FB_GUARD_WORDS];
} __attribute__((aligned(64))) fb_guarded_t;

extern fb_guarded_t s_fb;
extern uint32_t *lv_buf_1;
extern uint32_t *lv_buf_2;

void fb_canary_init(void);
void fb_canary_check(const char *tag);
int fb_mem_selftest(uint32_t *buf, uint32_t words, const char *name);

void vdma_start(uint32_t fb_addr);
int vdma_init_with_irq(XScuGic *IntcInstancePtr, uint32_t* initial_fb_addr);
void vdma_lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map);

#endif

