/*
 * gui_main.c
 *
 *  Created on: 29 апр. 2026 г.
 *      Author: VictorT
 */

#include <gui_parts.h>
#include <gui_parts.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "vga.h"
#include "lvgl.h"

#include "gui_vfo.h"
#include "gui_left_bar.h"
#include "gui_meter.h"
#include "fft_dma.h"
#include "uart_link.h"

#define VFO_HEIGHT  (gui_dev.screenHeight / 5)
#define VFO_X  112
#define VFO_Y  150
#define LBAR_W  5
#define LBAR_H  150
#define SPECTRUM_X  VFO_X
#define SPECTRUM_Y  (150 + VFO_HEIGHT + 2)
#define SPECTRUM_W  (gui_dev.screenWidth - SPECTRUM_X)
#define SPECTRUM_H  200

const lv_font_t* font_large = &lv_font_montserrat_48;
const lv_font_t* font_normal = &lv_font_montserrat_20;

static lv_obj_t* ltr_freqH = NULL;
static char strFreq[32];

s_gui gui_dev;
static lv_display_t* 		display;

lv_indev_t* encoder_indev_t = 0;
lv_group_t* button_group = 0;
lv_obj_t* bar_view;
lv_obj_t* tabview_mid;
int tunerHeight = 100;
int barHeight = 80;	// 90;
const int bottomHeight = 40;
const int topHeight = 35;
int tabHeight;
int screenfontthresshold_2 = 1024;
int screenfontthresshold_1 = 800;
const int buttonHeight = 100;
lv_obj_t* tab[8];
lv_obj_t* tab_buttons;
static lv_style_t background_style;

char str_band[] = "80M";
char str_mode[] = "USB";
static uint8_t wf_floor = 5U;
static gui_telemetry_t tele;

uint32_t freq = 14074000;
extern uint32_t *lv_buf_1;
extern uint32_t *lv_buf_2;
extern XScuGic 	xInterruptController;
extern TaskHandle_t	xLvglHandle;
extern TaskHandle_t	xGuiHandle;
extern TaskHandle_t	xFFTHandle;
static SemaphoreHandle_t s_lvgl_mutex = NULL;
extern void panadapter_init(lv_obj_t *parent, int32_t x, int32_t y,
                     int32_t w, int32_t spec_h, int32_t wf_h);
extern void panadapter_update(const uint8_t *bins_db, uint32_t count, uint8_t wf_floor_db);

static uint8_t bins_db[1024];

#include <stdint.h>
#include "xil_printf.h"
#include "vga.h"

void fb_canary_init(void)
{
    for (uint32_t i = 0; i < FB_GUARD_WORDS; i++) {
        s_fb.head[i] = FB_CANARY;
        s_fb.mid[i]  = FB_CANARY;
        s_fb.tail[i] = FB_CANARY;
    }
}

void fb_canary_check(const char *tag)
{
    for (uint32_t i = 0; i < FB_GUARD_WORDS; i++) {
        if (s_fb.head[i] != FB_CANARY ||
            s_fb.mid[i]  != FB_CANARY ||
            s_fb.tail[i] != FB_CANARY) {
            xil_printf("[MEM FAIL] %s: canary broken at %lu (H=%08lx M=%08lx T=%08lx)\r\n",
                       tag,
                       (unsigned long)i,
                       (unsigned long)s_fb.head[i],
                       (unsigned long)s_fb.mid[i],
                       (unsigned long)s_fb.tail[i]);
            configASSERT(0);
        }
    }
}

#include "xil_cache.h"

static uint32_t mem_pattern(uint32_t idx, uint32_t seed)
{
    return (idx * 2654435761U) ^ seed;
}

int fb_mem_selftest(uint32_t *buf, uint32_t words, const char *name)
{
    const uint32_t bytes = words * (uint32_t)sizeof(uint32_t);
    const uint32_t seeds[2] = { 0x13579BDFU, 0xECA86420U };

    for (uint32_t s = 0; s < 2U; s++) {
        for (uint32_t i = 0; i < words; i++) {
            buf[i] = mem_pattern(i, seeds[s]);
        }

        Xil_DCacheFlushRange((UINTPTR)buf, bytes);
        Xil_DCacheInvalidateRange((UINTPTR)buf, bytes);

        for (uint32_t i = 0; i < words; i++) {
            uint32_t got = buf[i];
            uint32_t exp = mem_pattern(i, seeds[s]);
            if (got != exp) {
                xil_printf("[MEM FAIL] %s @ %p + 0x%lx: got=%08lx exp=%08lx\r\n",
                           name,
                           (void *)buf,
                           (unsigned long)(i * 4U),
                           (unsigned long)got,
                           (unsigned long)exp);
                return -1;
            }
        }
    }

    xil_printf("[MEM OK] %s @ %p (%lu bytes)\r\n",
               name, (void *)buf, (unsigned long)bytes);
    return 0;
}

static void log_lvgl_mem(const char *tag)
{
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);

    xil_printf("[LVGL %s] free=%lu/%lu max_blk=%lu frag=%u%%\r\n",
               tag,
               (unsigned long)mon.free_size,
               (unsigned long)mon.total_size,
               (unsigned long)mon.max_used,
               (unsigned)mon.frag_pct);
}


static void fill_test_bins(uint8_t *buf, uint32_t count, uint32_t phase)
{
    for (uint32_t i = 0; i < count; i++) {
        uint8_t v = (uint8_t)(15U + ((i * 7U + phase * 3U) & 0x0FU)); /* пол 15..30 */

        int32_t dist = (int32_t)i - (int32_t)(count / 2U);
        if (dist < 0) {
            dist = -dist;
        }
        if (dist < 40) {
            v = (uint8_t)(v + (uint32_t)(40 - dist) * 3U / 2U); /* пик в центре */
        }

        buf[i] = (v > 100U) ? 100U : v;
    }
}

static uint32_t freertos_tick_get_cb(void)
{
    return (uint32_t)((uint64_t)xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void process_gui_msg_q( lv_timer_t *timer ) {

}

void lvgl_task(void *pvParameters)
{
	vPortTaskUsesFPU();
	uint32_t time_till_next;

	fb_canary_init();
	configASSERT(fb_mem_selftest(lv_buf_1, FB_PIXELS, "lv_buf_1") == 0);
	configASSERT(fb_mem_selftest(lv_buf_2, FB_PIXELS, "lv_buf_2") == 0);
	fb_canary_check("after_selftest");

	if (vdma_init_with_irq(&xInterruptController, lv_buf_1) != XST_SUCCESS) {
	        vTaskDelete(NULL); // Ѕезопасное удаление задачи вместо return!
	    }

    s_lvgl_mutex = xSemaphoreCreateMutex();
    configASSERT(s_lvgl_mutex != NULL);

	/* initialize LVGL framework */
	lv_init();

	// !!! –≈√»—“–»–”≈ћ  ќ––≈ “Ќќ≈ ¬–≈ћя !!!
	lv_tick_set_cb(freertos_tick_get_cb);

	display = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
	lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(
	    display,
	    (void *)lv_buf_1,
	    (void *)lv_buf_2,
	    (uint32_t)SCREEN_WIDTH * SCREEN_HEIGHT * sizeof(uint32_t),
	    LV_DISPLAY_RENDER_MODE_DIRECT
	);
	lv_display_set_flush_cb(display, vdma_lvgl_flush_cb);

	lv_timer_create((lv_timer_cb_t)process_gui_msg_q, 20, NULL);	// Check for GUI thread messages every 20ms

	gui_start(display);
    if (xGuiHandle != NULL) {
        xTaskNotifyGive(xGuiHandle);
    }

    log_lvgl_mem("after_gui_start");
    fb_canary_check("after_gui_start");

	while(1) {
        xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY);
        time_till_next = lv_timer_handler();


        if (time_till_next > 30) {
            time_till_next = 30;
        }

        TickType_t delay_ticks = pdMS_TO_TICKS(time_till_next);
        if (delay_ticks < 1) {
            delay_ticks = 1; /* при 100 √ц минимум = 10 мс */
        }

        if (uart_link_get_gui(&tele)) {
            gui_set_vfo(0, tele.vfo_hz);
            gui_set_rssi((float)tele.rssi_db10 * 0.1f);
 //           wf_floor = tele.wf_floor_db;
            wf_floor = 0;
            gui_tick();
        }
        if (fft_dma_fetch(bins_db)) {
            panadapter_update(bins_db, FFT_BINS_COUNT, wf_floor);
        }

        xSemaphoreGive(s_lvgl_mutex);

//       fb_canary_check("loop");
        vTaskDelay(delay_ticks);
	}
}


void gui_start(lv_display_t* display)
{
    gui_dev.display = display;
    lv_display_set_default(gui_dev.display);
    gui_dev.main_screen = lv_display_get_screen_active(gui_dev.display);
    gui_dev.screenWidth = lv_display_get_horizontal_resolution(gui_dev.display);
    gui_dev.screenHeight = lv_display_get_vertical_resolution(gui_dev.display);
    gui_dev.active_vfo = 0;
    gui_dev.waterfallgain = 1;
    gui_dev.isTx = 0;
#if 0
    if (screenWidth < 1200)
    {
        tunerHeight = (screenHeight * 22) / 100;
        barHeight = (screenHeight * 22) / 100;
    }
    else
    {
        tunerHeight = (screenHeight * 18) / 100;
        barHeight = (screenHeight * 18) / 100;
    }
#endif
    tabHeight = gui_dev.screenHeight - topHeight - tunerHeight - barHeight;

//    lv_obj_clean(gui_dev.main_screen);
    lv_obj_remove_style_all(gui_dev.main_screen);
    lv_obj_set_style_bg_opa(gui_dev.main_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(gui_dev.main_screen, lv_color_white(), 0);
    lv_obj_set_style_bg_color(gui_dev.main_screen, lv_color_black(), 0);
#if 1
    button_group = lv_group_create();
    if (encoder_indev_t != NULL) {
        lv_indev_set_group(encoder_indev_t, button_group);
    }

    lv_theme_t* th;
    if (gui_dev.screenWidth > 1440)
    {
        th = lv_theme_default_init(gui_dev.display, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_CYAN), LV_THEME_DEFAULT_DARK, &lv_font_montserrat_18);
    }
    else if (gui_dev.screenWidth > 1280)
    {
        th = lv_theme_default_init(gui_dev.display, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_CYAN), LV_THEME_DEFAULT_DARK, &lv_font_montserrat_16);
    }
    else
    {
        th = lv_theme_default_init(gui_dev.display, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_CYAN), LV_THEME_DEFAULT_DARK, &lv_font_montserrat_14);
    }

    screenfontthresshold_2 = 1024;
    screenfontthresshold_1 = 800;

    lv_display_set_theme(gui_dev.display, th);

    lv_style_init(&background_style);
    lv_style_set_radius(&background_style, 0);
    lv_style_set_bg_color(&background_style, lv_palette_main(LV_PALETTE_RED));
#if 0
    lv_obj_t* obj1;
    bar_view = lv_obj_create(lv_scr_act());
    lv_obj_set_style_radius(bar_view, 0, 0);
    lv_obj_set_pos(bar_view, 0, topHeight + tunerHeight);
    lv_obj_set_size(bar_view, LV_HOR_RES - 3, barHeight);

    tabview_mid = lv_tabview_create(main_screen);
    lv_tabview_set_tab_bar_position(tabview_mid, LV_DIR_LEFT);

    lv_tabview_set_tab_bar_size(tabview_mid, buttonHeight);
    lv_obj_add_event_cb(tabview_mid, tabview_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
//    lv_obj_set_pos(tabview_mid, 5, topHeight + tunerHeight + barHeight);
    lv_obj_set_pos(tabview_mid, 5, 200);
    lv_obj_set_size(tabview_mid, LV_HOR_RES - 3, tabHeight);

    tab[0] = lv_tabview_add_tab(tabview_mid, "Spectrum");
    tab[1] = lv_tabview_add_tab(tabview_mid, "Band");
    tab[2] = lv_tabview_add_tab(tabview_mid, "RX");
    tab[3] = lv_tabview_add_tab(tabview_mid, "AGC");
    tab[4] = lv_tabview_add_tab(tabview_mid, "TX");
    tab[5] = lv_tabview_add_tab(tabview_mid, "Sdr");
    tab[7] = lv_tabview_add_tab(tabview_mid, LV_SYMBOL_SETTINGS);

    lv_obj_clear_flag(lv_tabview_get_content(tabview_mid), (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLL_CHAIN | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ONE));
    tab_buttons = lv_tabview_get_tab_btns(tabview_mid);

    static lv_style_t style_btn;
    lv_style_init(&style_btn);
    lv_style_set_radius(&style_btn, 0);
    lv_style_set_border_width(&style_btn, 1);
    lv_style_set_border_opa(&style_btn, LV_OPA_50);
    lv_style_set_border_color(&style_btn, lv_color_black());
    lv_style_set_border_side(&style_btn, LV_BORDER_SIDE_INTERNAL);
    lv_style_set_radius(&style_btn, 0);
    lv_obj_add_style(tab_buttons, &style_btn, LV_PART_ITEMS);
#endif

    gui_left_bar_init(gui_dev.main_screen, button_group, 0, LBAR_W, LBAR_H);
    gui_vfo_init(gui_dev.main_screen, VFO_X, VFO_Y, gui_dev.screenWidth - VFO_X, VFO_HEIGHT, NULL);
#endif
    panadapter_init(gui_dev.main_screen, SPECTRUM_X, SPECTRUM_Y,
    		SPECTRUM_W, SPECTRUM_H, 100);

//    gui_spectrum_init(gui_dev.main_screen, SPECTRUM_X, SPECTRUM_Y, SPECTRUM_W, SPECTRUM_H, ifrate);
}

static void tabview_event_cb(lv_event_t* e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t* obj = (lv_obj_t*)lv_event_get_target(e);
    int i = lv_tabview_get_tab_act(tabview_mid);
}

void gui_tick(void)
{
	static int frame = 0;
//    gui_spectrum_draw_display();
	/* bins_db: массив значений 0..100 (0 = низ, 100 = верх), count = число бинов */
//	fill_test_bins(bins_db, 1024, frame++);
//	panadapter_update(bins_db, 1024, 5);

//    gui_spectrum_set_freq(gui_dev.vfoA);
    gui_vfo_set(0, gui_dev.vfoA, 1, 0, 0, 0);
}

void gui_set_vfo(int vfo, uint32_t value)
{
    if(vfo == 0)
        gui_dev.vfoA = value;
    else
        gui_dev.vfoB = value;
}

void gui_set_rssi(float value)
{
    gui_dev.RXArssi = value;
    gui_meter_update();
}


