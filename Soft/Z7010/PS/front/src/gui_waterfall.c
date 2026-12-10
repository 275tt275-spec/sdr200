

#include <math.h>
#include "FreeRTOS.h"
#include "task.h"
#include "lvgl.h"
#include "gui_waterfall.h"

static lv_obj_t* canvas, * obj_parent;
static uint8_t* canvas_buffer;
static uint8_t* temp_buffer;
static int NumberOfBins;
static int excludeMargin;
static enum waterfallFlow waterfallflow;
static enum partialspectrum partialSpectrum;
static float max, min;
static float factor;
static int32_t width;//, _x;
static int32_t height;//, _y;

static lv_color_t heatmap(float val, float min, float max);

static lv_draw_buf_t* wf_draw_buf = NULL;

void gui_wf_Init(lv_obj_t* parent,
    lv_coord_t x,
    lv_coord_t y,
    lv_coord_t w,
    lv_coord_t h,
    float resampleRate,
    enum waterfallFlow flow,
    enum partialspectrum p,
    int margin)
{
    obj_parent = parent;
    excludeMargin = margin;
    waterfallflow = flow;
    max = 50.0f;
    min = 0.0f;
    factor = 0.0f;
    width = w;
    height = h;

    configASSERT(w > 0 && h > 1);

    lv_obj_set_style_pad_hor(obj_parent, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(obj_parent, 0, LV_PART_MAIN);

    // Используем штатный выровненный буфер LVGL 9 (исключает проблемы с stride и выравниванием)
    wf_draw_buf = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
    configASSERT(wf_draw_buf != NULL);

    canvas = lv_canvas_create(obj_parent);
    lv_canvas_set_draw_buf(canvas, wf_draw_buf);
    lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_COVER);
    lv_obj_set_pos(canvas, x, y);

    NumberOfBins = w - 2 * excludeMargin;
}

void gui_wf_Draw(float waterfallfloor)
{
    if (canvas == NULL || wf_draw_buf == NULL) return;

    uint32_t stride = wf_draw_buf->header.stride;
    uint32_t h      = wf_draw_buf->header.h;
    uint8_t* base   = wf_draw_buf->data;

    static int z = 1;

    if (h > 1) {
        if (waterfallflow == up) {
            memmove(base, base + stride, (h - 1) * stride);
        } else {
            memmove(base + stride, base, (h - 1) * stride);
        }
    }

    uint32_t target_y = (waterfallflow == up) ? (h - 1) : 0;
    uint32_t* row_ptr = (uint32_t*)(base + target_y * stride); // Исправлено: uint32_t*!

    for (lv_coord_t i = excludeMargin; i < width - excludeMargin; i++)
    {
        lv_color_t c = heatmap(waterfallfloor + 20.0f * log10f((float)z), min, max);
        if (++z > 205)
            z = 1;

        row_ptr[i] = lv_color_to_u32(c);
    }

    lv_obj_invalidate(canvas);
}


void gui_wf_Process(const uint16_t* input)
{

}

void gui_wf_SetMode(int mode)
{

}

void gui_wf_SetMaxMin(float _max, float _min)
{
    max = _max;
    min = _min;
}

void gui_wf_SetPartial(enum partialspectrum p, float factor_, float downMixFrequency)
{

}

void gui_wf_Size(lv_coord_t y, lv_coord_t h)
{

}

static lv_color_t heatmap(float val, float min, float max)
{
    unsigned r = 0;
    unsigned g = 0;
    unsigned b = 0;

    val = (val - min) / (max - min);
    if (val <= 0.2)
    {
        b = (unsigned)((val / 0.2) * 255);
    }
    else if (val > 0.2 && val <= 0.7)
    {
        b = (unsigned)((1.0 - ((val - 0.2) / 0.5)) * 255);
    }
    if (val >= 0.2 && val <= 0.6)
    {
        g = (unsigned)(((val - 0.2) / 0.4) * 255);
    }
    else if (val > 0.6 && val <= 0.9)
    {
        g = (unsigned)((1.0 - ((val - 0.6) / 0.3)) * 255);
    }
    if (val >= 0.5)
    {
        r = (unsigned)(((val - 0.5) / 0.5) * 255);
    }

    return lv_color_make(r, g, b);
}

