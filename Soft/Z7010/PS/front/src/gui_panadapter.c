#include <stdint.h>
#include <string.h>
#include "FreeRTOS.h"
#include "lvgl.h"

#define PAN_BG_COLOR        0x00000000U
#define PAN_GRID_COLOR      0x00242C36U
#define PAN_LINE_COLOR      0x00FFE066U
#define PAN_FILL_COLOR      0x003B3214U /* уже смешанный цвет, без alpha-blend */
#define PAN_PEAK_COLOR      0x005CE1E6U

typedef struct {
    lv_obj_t *spec_canvas;
    lv_obj_t *wf_canvas;
    lv_draw_buf_t *spec_buf;
    lv_draw_buf_t *wf_buf;
    int32_t w;
    int32_t spec_h;
    int32_t wf_h;
    uint8_t peak_db[1024]; /* хватает под ширину до 1024 px */
    uint32_t lut[256];
} panadapter_t;

static panadapter_t s_pan;

static void pan_build_lut(uint32_t lut[256])
{
    for (int i = 0; i < 256; i++) {
        uint32_t r = 0, g = 0, b = 0;
        if (i < 64) {
            b = (uint32_t)(i * 4);
        } else if (i < 128) {
            b = 255;
            g = (uint32_t)((i - 64) * 4);
        } else if (i < 192) {
            b = (uint32_t)(255 - (i - 128) * 4);
            g = 255;
            r = (uint32_t)((i - 128) * 4);
        } else {
            r = 255;
            g = (uint32_t)(255 - (i - 192) * 3);
        }
        lut[i] = (r << 16) | (g << 8) | b; /* XRGB8888 */
    }
}

void panadapter_init(lv_obj_t *parent, int32_t x, int32_t y,
                     int32_t w, int32_t spec_h, int32_t wf_h)
{
    configASSERT(w > 0 && w <= 1024);
    configASSERT(spec_h > 16 && wf_h > 1);

    memset(&s_pan, 0, sizeof(s_pan));
    s_pan.w = w;
    s_pan.spec_h = spec_h;
    s_pan.wf_h = wf_h;
    pan_build_lut(s_pan.lut);

    s_pan.spec_buf = lv_draw_buf_create((uint32_t)w, (uint32_t)spec_h,
                                        LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
    s_pan.wf_buf   = lv_draw_buf_create((uint32_t)w, (uint32_t)wf_h,
                                        LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
    configASSERT(s_pan.spec_buf != NULL);
    configASSERT(s_pan.wf_buf != NULL);

    s_pan.spec_canvas = lv_canvas_create(parent);
    lv_canvas_set_draw_buf(s_pan.spec_canvas, s_pan.spec_buf);
    lv_obj_set_pos(s_pan.spec_canvas, x, y);

    s_pan.wf_canvas = lv_canvas_create(parent);
    lv_canvas_set_draw_buf(s_pan.wf_canvas, s_pan.wf_buf);
    lv_obj_set_pos(s_pan.wf_canvas, x, y + spec_h + 2);

    lv_canvas_fill_bg(s_pan.wf_canvas, lv_color_black(), LV_OPA_COVER);
}

/* bins_db: массив значений 0..100 (0 = низ, 100 = верх), count = число бинов */
void panadapter_update(const uint8_t *bins_db, uint32_t count, uint8_t wf_floor_db)
{
    if (!s_pan.spec_buf || !s_pan.wf_buf || !bins_db || count == 0) {
        return;
    }

    const uint32_t spec_stride_px = s_pan.spec_buf->header.stride / 4U;
    uint32_t *spec_px = (uint32_t *)s_pan.spec_buf->data;

    /* 1. Очистка спектра и сетка */
    for (int32_t y = 0; y < s_pan.spec_h; y++) {
        uint32_t *row = spec_px + (uint32_t)y * spec_stride_px;
        uint32_t bg = (y % (s_pan.spec_h / 4) == 0) ? PAN_GRID_COLOR : PAN_BG_COLOR;
        for (int32_t x = 0; x < s_pan.w; x++) {
            row[x] = bg;
        }
    }
    for (int32_t x = s_pan.w / 8; x < s_pan.w; x += s_pan.w / 8) {
        for (int32_t y = 0; y < s_pan.spec_h; y++) {
            spec_px[(uint32_t)y * spec_stride_px + (uint32_t)x] = PAN_GRID_COLOR;
        }
    }

    /* 2. Сдвиг водопада вниз на 1 строку */
    const uint32_t wf_stride = s_pan.wf_buf->header.stride;
    uint8_t *wf_base = s_pan.wf_buf->data;
    if (s_pan.wf_h > 1) {
        memmove(wf_base + wf_stride, wf_base, (size_t)(s_pan.wf_h - 1) * wf_stride);
    }
    uint32_t *wf_top = (uint32_t *)wf_base;


    /* Вычисляем границы центральных 80% спектра (обрезаем по 10% с краёв) */
    const uint32_t trim = count / 10U;               /* 102 бина при count = 1024 */
    const uint32_t visible_count = count - 2U * trim; /* 820 центральных бинов */

    /* 3. Ресэмплинг бинов на ширину экрана: спектр + пик + верхняя строка водопада */
    int32_t prev_y = -1;
    for (int32_t x = 0; x < s_pan.w; x++) {

        /* 1. Индекс внутри обрезанного окна [trim .. count - trim - 1] */
        uint32_t vis_idx = trim + ((uint32_t)x * visible_count) / (uint32_t)s_pan.w;

        /* 2. Разворот спектра (если I и Q инвертированы; если уже исправили в ПЛИС — закомментируйте) */
//       vis_idx = (count - 1U) - vis_idx;

        /* 3. fftshift: перенос центра (DC) в середину массива */
        uint32_t idx = (vis_idx + (count / 2U)) % count;

        uint8_t db = bins_db[idx];
        if (db > 100U) {
            db = 100U;
        }
#if 0
        uint32_t idx = ((uint32_t)x * count) / (uint32_t)s_pan.w;
        // Разворачиваем спектр (инверсия I/Q) + fftshift
        uint32_t rev_idx = (count - 1U) - idx;
        uint32_t shifted_idx = (rev_idx + (count / 2U)) % count;
        uint8_t db = bins_db[shifted_idx];

        if (db > 100U) {
            db = 100U;
        }
#endif
        if (db >= s_pan.peak_db[x]) {
            s_pan.peak_db[x] = db;
        } else if (s_pan.peak_db[x] > 0U) {
            s_pan.peak_db[x]--;
        }

        int32_t y = s_pan.spec_h - 1 - ((int32_t)db * (s_pan.spec_h - 1)) / 100;
        for (int32_t fy = y + 1; fy < s_pan.spec_h; fy++) {
            spec_px[(uint32_t)fy * spec_stride_px + (uint32_t)x] = PAN_FILL_COLOR;
        }

        /* Соединяем соседние столбцы по вертикали, чтобы линия не рвалась */
        int32_t y0 = (prev_y < 0) ? y : prev_y;
        int32_t y1 = y;
        if (y0 > y1) {
            int32_t t = y0;
            y0 = y1;
            y1 = t;
        }
        for (int32_t ly = y0; ly <= y1; ly++) {
            spec_px[(uint32_t)ly * spec_stride_px + (uint32_t)x] = PAN_LINE_COLOR;
        }
        prev_y = y;

        int32_t py = s_pan.spec_h - 1 - ((int32_t)s_pan.peak_db[x] * (s_pan.spec_h - 1)) / 100;
        spec_px[(uint32_t)py * spec_stride_px + (uint32_t)x] = PAN_PEAK_COLOR;

        int32_t norm = (int32_t)db - (int32_t)wf_floor_db;
        if (norm < 0) norm = 0;
        uint32_t lut_idx = (uint32_t)((norm * 255) / (100 - wf_floor_db + 1));
        if (lut_idx > 255U) lut_idx = 255U;
        wf_top[x] = s_pan.lut[lut_idx];
    }

    lv_obj_invalidate(s_pan.spec_canvas);
    lv_obj_invalidate(s_pan.wf_canvas);
}
