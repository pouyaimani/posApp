#include "receipt.h"
#include "lvgl.h"
#include "sys/sys.h"
#include "logger.h"
#include "font/myFont.h"
#include "display/display.h"
#include "printer/printer.h"
#include "settings/settings.h"
#include "assets.h"
#include "utility/utility.h"
#include "phrases/phrases.h"

#include <stdint.h>

#define VERTICAL_LINE_TEXT_SPACE    2
#define VERTICAL_TEXT_HEIGHT_OFFSET 4

// #define COLOR_INVERSE 1

#define PRINTER_WIDTH_PIX 384
#define MAX_HEIGHT        300 // dynamic safe max
#define SHAPED_MAX        128

/* =========================
   Internal Helpers
   ========================= */

typedef struct {
    lv_obj_t*     canvas;
    lv_draw_buf_t draw_buf;
    uint8_t*      buf;
    uint8_t*      bitmap;
    Receipt*      owner;
    uint8_t       bgByte;
} ReceiptRenderContext;

static ReceiptRenderContext gRecCtx = {0};

typedef struct {
    uint8_t* bitmap;
    uint16_t width;
    uint16_t height;
} ReceiptCachedSection;

static ReceiptCachedSection footerCache;

/*
 * Returns value unchanged if it is already a power of two.
 * Returns 1 for zero, or 0 if the result exceeds uint32_t.
 */
uint32_t nextPowerOfTwo(uint32_t value) {
    if (value <= 1) {
        return 1;
    }

    if (value > UINT32_C(0x80000000)) {
        return 0;
    }

    --value;

    value |= value >> 1;
    value |= value >> 2;
    value |= value >> 4;
    value |= value >> 8;
    value |= value >> 16;

    return value + 1;
}

static inline void clearReceiptCanvas(Receipt* r) {
    if (r->height == 0) {
        return;
    }

    const size_t size = (size_t)r->draw_buf->header.stride * r->height;

    memset(r->bitmap, gRecCtx.bgByte, size);

    lv_draw_buf_flush_cache(r->draw_buf, NULL);
}

static int safe_shape(const char* in, char* out, size_t max) {
    if (!in || !out) {
        return ERR_BAD_PARAMETER;
    }
    // uint32_t tick = OOP_CALL(sys(), getTick);
    size_t len = strlen(in);
    if (len >= max) {
        LOG_ERROR("Text too long for shaping buffer");
        return ERR_NOK;
    }
    lv_text_ap_proc(in, out);
    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("safe_shape process time = %u ms", elapsed);
    return ERR_OK;
}

static Result_t flushReceipt(Receipt* rec) {
    Result_t res = {.err = ERR_OK};
    RETURN_VALUE_IF_NULL(rec, res.err = ERR_DSC_INVALID_ARG;, res);
    if (rec->height == 0)
        return res;
    // uint32_t tick = OOP_CALL(sys(), getTick);
    // Send current buffer to printer
    res.detail.printer =
        printer()->print(rec->bitmap, rec->width, rec->height, PRINT_BG_WHITE);

    // TODO: handle printer error
    RETURN_VALUE_IF_NOT(
        res.detail.printer, PRNT_ERR_OK, res.err = ERR_DSC_PRINTER;, res);

    // Clear canvas
    // lv_canvas_fill_bg(rec->canvas, lv_color_white(), LV_OPA_COVER);

    // Clear canvas
    clearReceiptCanvas(rec);

    // Reset cursor
    rec->height = 0;

    // Reset cursor
    rec->height = 0;
    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("flushReceipt process time = %u ms", elapsed);
    return res;
}

static bool flushIfNeeded(Receipt* r, uint16_t next_h) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    if (next_h > r->maxHeight) {
        LOG_REC("Receipt: height of object is greater than maximum. max "
                "height = %d, object height = %d",
                r->maxHeight, next_h);
        return false;
    }
    if (r->height + next_h > r->maxHeight) {
        Result_t res = flushReceipt(r);
        return (res.err == ERR_OK);
    }
    return true;
}

static void draw_text_line(lv_layer_t* layer, int x, int y, int w, int height,
                           const char* txt, lv_text_align_t align,
                           const lv_font_t* font) {
    lv_draw_label_dsc_t dsc;
    // uint32_t            tick = OOP_CALL(sys(), getTick);
    lv_draw_label_dsc_init(&dsc);
    dsc.color    = lv_color_black();
    dsc.flag     = 0;
    dsc.bidi_dir = LV_BASE_DIR_AUTO;
    dsc.font     = font;
    dsc.align    = align;
    dsc.text     = txt;

    lv_area_t coords = {
        .x1 = x, .y1 = y, .x2 = x + w - 1, .y2 = y + height - 1};

    lv_draw_label(layer, &dsc, &coords);
    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("draw_text_line process time = %u ms", elapsed);
}

static uint16_t measure_text_height(const char* txt, int width,
                                    const lv_font_t* font) {
    lv_point_t size = {0};

    lv_text_get_size(&size, txt, font, 0, 0, width, LV_TEXT_FLAG_NONE);

    return size.y;
}

static int8_t addText(Receipt* r, RecFont_t font, int count,
                      const RecColumn_t* cols) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);

    lv_font_t* lvFont = font == REC_FONT_REGULAR ? &FONT_16 : &FONT_20;

    // uint32_t tick = OOP_CALL(sys(), getTick);

    int totalWeight = 0;
    if (count > MAX_CULOMN_CNT) {
        LOG_ERROR("Too many columns");
        count = MAX_CULOMN_CNT;
    }
    if (count == 0) {
        return ERR_NOK;
    }
    if (!cols) {
        return ERR_NOK;
    }
    for (int i = 0; i < count; i++)
        totalWeight += cols[i].weight;
    RETURN_VALUE_IF_NOT((totalWeight <= 0), false, ;, ERR_NOK);
    uint16_t height    = 0;
    int      remaining = PRINTER_WIDTH_PIX;
    for (int i = 0; i < count; i++) {
        int w = (i == count - 1)
                    ? remaining
                    : (PRINTER_WIDTH_PIX * cols[i].weight) / totalWeight;
        remaining -= w;
        RETURN_VALUE_IF_NOT(safe_shape(cols[i].src, r->shaped[i], SHAPED_MAX),
                            ERR_OK,
                            ;, ERR_NOK);
        uint16_t h = measure_text_height(r->shaped[i], w, lvFont);
        if (h > height)
            height = h;
    }

    RETURN_VALUE_IF_NOT(flushIfNeeded(r, height), true, ;, ERR_NOK);

    int        x = 0;
    lv_layer_t layer;
    lv_canvas_init_layer(r->canvas, &layer);
    remaining = PRINTER_WIDTH_PIX;
    for (int i = 0; i < count; i++) {
        int w = (i == count - 1)
                    ? remaining
                    : (PRINTER_WIDTH_PIX * cols[i].weight) / totalWeight;

        remaining -= w;
        draw_text_line(&layer, x, r->height, w, height, r->shaped[i],
                       cols[i].align, lvFont);

        x += w;
    }
    lv_canvas_finish_layer(r->canvas, &layer);
    r->height += height;

    r->lastWasTable = false;

    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("addText process time = %u ms", elapsed);
    return ERR_OK;
}

#define TABLE_PAD_X 2
#define TABLE_PAD_Y 1

static int8_t addTable(Receipt* r, RecFont_t font, int count,
                       const RecColumn_t* cols) {
    if (!r || !r->buf || !r->canvas || !cols)
        return ERR_BAD_PARAMETER;

    if (count <= 0 || count > MAX_CULOMN_CNT)
        return ERR_BAD_PARAMETER;

    const lv_font_t* lvFont = font == REC_FONT_REGULAR ? &FONT_16 : &FONT_20;

    uint32_t totalWeight = 0;

    for (int i = 0; i < count; i++)
        totalWeight += cols[i].weight;

    if (totalWeight == 0)
        return ERR_BAD_PARAMETER;

    /*
     * Calculate column widths once.
     */
    uint16_t colWidth[MAX_CULOMN_CNT];
    int      remaining = PRINTER_WIDTH_PIX;

    for (int i = 0; i < count; i++) {
        int w = (i == count - 1)
                    ? remaining
                    : (PRINTER_WIDTH_PIX * cols[i].weight) / totalWeight;

        if (w <= TABLE_PAD_X * 2)
            return ERR_BAD_PARAMETER;

        colWidth[i] = (uint16_t)w;
        remaining -= w;
    }

    /*
     * Shape text and calculate required height.
     */
    uint16_t maxTextHeight = lv_font_get_line_height(lvFont);

    for (int i = 0; i < count; i++) {
        if (!cols[i].src)
            return ERR_BAD_PARAMETER;

        if (safe_shape(cols[i].src, r->shaped[i], SHAPED_MAX) != ERR_OK)
            return ERR_NOK;

        uint16_t h = measure_text_height(r->shaped[i],
                                         colWidth[i] - TABLE_PAD_X * 2, lvFont);

        if (h > maxTextHeight)
            maxTextHeight = h;
    }

    /*
     * Draw top border only for the first row.
     * Consecutive rows share the previous bottom border.
     */
    bool drawTop = !r->lastWasTable;

    /*
     * Reserve:
     * optional top border + padding +
     * text + padding + bottom border.
     */
    uint32_t requiredHeight =
        (drawTop ? 1U : 0U) + TABLE_PAD_Y + maxTextHeight + TABLE_PAD_Y + 1U;

    if (requiredHeight > UINT16_MAX)
        return ERR_BAD_PARAMETER;

    uint16_t rowHeight = (uint16_t)requiredHeight;

    if (!flushIfNeeded(r, rowHeight))
        return ERR_NOK;

    /*
     * Initialize drawing.
     */
    lv_layer_t layer;
    lv_canvas_init_layer(r->canvas, &layer);

    int rowTop    = r->height;
    int rowBottom = rowTop + rowHeight - 1;

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color       = lv_color_black();
    line.width       = 1;
    line.dash_width  = 4;
    line.dash_gap    = 2;
    line.round_start = 0;
    line.round_end   = 0;

    /*
     * Top border only when beginning a table.
     */
    if (drawTop) {
        line.p1.x = 0;
        line.p1.y = rowTop;
        line.p2.x = PRINTER_WIDTH_PIX - 1;
        line.p2.y = rowTop;

        lv_draw_line(&layer, &line);
    }

    /*
     * Bottom border for every row.
     * This is the separator for the next row.
     */
    line.p1.x = 0;
    line.p1.y = rowBottom;
    line.p2.x = PRINTER_WIDTH_PIX - 1;
    line.p2.y = rowBottom;

    lv_draw_line(&layer, &line);

    /*
     * Text begins after optional top border
     * and vertical padding.
     */
    int textY = rowTop + (drawTop ? 1 : 0) + TABLE_PAD_Y;

    /*
     * Draw column separators and text.
     */
    int x = 0;

    for (int i = 0; i < count; i++) {
        int w = colWidth[i];

        // Left border / separator
        line.p1.x = x;
        line.p1.y = rowTop;
        line.p2.x = x;
        line.p2.y = rowBottom;

        lv_draw_line(&layer, &line);

        // Column content
        draw_text_line(&layer, x + TABLE_PAD_X, textY, w - TABLE_PAD_X * 2,
                       maxTextHeight, r->shaped[i], cols[i].align, lvFont);

        x += w;
    }

    /*
     * Right border.
     */
    line.p1.x = PRINTER_WIDTH_PIX - 1;
    line.p1.y = rowTop;
    line.p2.x = PRINTER_WIDTH_PIX - 1;
    line.p2.y = rowBottom;

    lv_draw_line(&layer, &line);

    lv_canvas_finish_layer(r->canvas, &layer);

    r->height += rowHeight;
    r->lastWasTable = true;

    return ERR_OK;
}

/* -------- IMAGE -------- */
static int8_t addImage(Receipt* r, int count, const RecColumn_t* cols) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(cols, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NOT((count <= 0), false, ;, ERR_BAD_PARAMETER);
    // uint32_t tick = OOP_CALL(sys(), getTick);
    if (count > MAX_CULOMN_CNT) {
        LOG_ERROR("Too many columns");
        count = MAX_CULOMN_CNT;
    }

    int totalWeight = 0;

    for (int i = 0; i < count; i++) {
        totalWeight += cols[i].weight;
    }
    RETURN_VALUE_IF_NOT((totalWeight <= 0), false, ;, ERR_NOK);

    /*--------------------------------------------------
     * Determine row height
     *--------------------------------------------------*/

    uint16_t maxHeight = 0;

    for (int i = 0; i < count; i++) {

        const lv_image_dsc_t* img = (const lv_image_dsc_t*)cols[i].src;

        if (!img) {
            continue;
        }
        LOG_REC("column %d image height = %d", i, img->header.h);
        if (img->header.h > maxHeight) {
            maxHeight = img->header.h;
        }
    }

    RETURN_VALUE_IF_NOT((maxHeight == 0), false, ;, ERR_NOK);

    RETURN_VALUE_IF_NOT(flushIfNeeded(r, maxHeight), true, ;, ERR_NOK);

    /*--------------------------------------------------
     * Draw images
     *--------------------------------------------------*/

    lv_layer_t layer;
    lv_canvas_init_layer(r->canvas, &layer);

    int x         = 0;
    int remaining = PRINTER_WIDTH_PIX;

    for (int i = 0; i < count; i++) {

        int w = (i == count - 1)
                    ? remaining
                    : (PRINTER_WIDTH_PIX * cols[i].weight) / totalWeight;

        remaining -= w;

        const lv_image_dsc_t* img = (const lv_image_dsc_t*)cols[i].src;

        if (img) {

            int drawX;

            switch (cols[i].align) {

            case LV_ALIGN_LEFT_MID:
                drawX = x;
                break;

            case LV_ALIGN_CENTER:
                drawX = x + (w - img->header.w) / 2;
                break;

            case LV_ALIGN_RIGHT_MID:
                drawX = x + w - img->header.w;
                break;

            default:
                drawX = x;
                break;
            }

            int drawY = r->height + (maxHeight - img->header.h) / 2;

            lv_area_t coords = {
                .x1 = drawX,
                .y1 = drawY,
                .x2 = drawX + img->header.w - 1,
                .y2 = drawY + img->header.h - 1,
            };

            lv_draw_image_dsc_t img_dsc;
            lv_draw_image_dsc_init(&img_dsc);
            img_dsc.src = img;

            lv_draw_image(&layer, &img_dsc, &coords);
        }

        x += w;
    }

    lv_canvas_finish_layer(r->canvas, &layer);

    r->height += maxHeight;

    r->lastWasTable = false;

    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("addImage process time = %u ms", elapsed);
    return ERR_OK;
}

static int8_t addTextWithBorder(Receipt* r, RecFont_t font, int count,
                                const RecColumn_t* cols) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(cols, ;, ERR_BAD_PARAMETER);
    // uint32_t tick = OOP_CALL(sys(), getTick);
    if (count <= 0) {
        return ERR_BAD_PARAMETER;
    }

    if (count > MAX_CULOMN_CNT) {
        LOG_ERROR("Too many columns");
        count = MAX_CULOMN_CNT;
    }

    int totalWeight = 0;

    for (int i = 0; i < count; i++) {
        totalWeight += cols[i].weight;
    }

    RETURN_VALUE_IF_NOT((totalWeight <= 0), false, ;, ERR_NOK);

    lv_font_t* lvFont = font == REC_FONT_REGULAR ? &FONT_16 : &FONT_20;

    uint16_t max_h = 0;

    for (int i = 0; i < count; i++) {

        uint32_t w = (PRINTER_WIDTH_PIX * cols[i].weight) / totalWeight;
        RETURN_VALUE_IF_NOT(safe_shape(cols[i].src, r->shaped[i], SHAPED_MAX),
                            ERR_OK,
                            ;, ERR_NOK);

        uint16_t h = measure_text_height(r->shaped[i], w - 4, lvFont);

        if (h > max_h) {
            max_h = h;
        }
    }

    max_h += VERTICAL_LINE_TEXT_SPACE;

    RETURN_VALUE_IF_NOT(flushIfNeeded(r, max_h), true, ;, ERR_NOK);

    lv_layer_t layer;
    lv_canvas_init_layer(r->canvas, &layer);

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);

    line.color       = lv_color_black();
    line.width       = 1;
    line.dash_width  = 4;
    line.dash_gap    = 2;
    line.round_start = 0;
    line.round_end   = 0;

    int row_y1 = r->height;
    int row_y2 = r->height + max_h - 1;

    // Top border
    line.p1.x = 0;
    line.p1.y = row_y1;
    line.p2.x = PRINTER_WIDTH_PIX - 1;
    line.p2.y = row_y1;
    lv_draw_line(&layer, &line);

    // Bottom border
    line.p1.y = row_y2;
    line.p2.y = row_y2;
    lv_draw_line(&layer, &line);

    int x         = 0;
    int remaining = PRINTER_WIDTH_PIX;

    for (int i = 0; i < count; i++) {

        int w = (i == count - 1)
                    ? remaining
                    : (PRINTER_WIDTH_PIX * cols[i].weight) / totalWeight;

        remaining -= w;

        // Vertical separator
        line.p1.x = x;
        line.p1.y = row_y1;
        line.p2.x = x;
        line.p2.y = row_y2;
        lv_draw_line(&layer, &line);

        // Text
        draw_text_line(&layer, x + 3, r->height, w - 6, max_h - 6, r->shaped[i],
                       cols[i].align, lvFont);

        x += w;
    }

    // Right border
    line.p1.x = PRINTER_WIDTH_PIX - 1;
    line.p1.y = row_y1;
    line.p2.x = PRINTER_WIDTH_PIX - 1;
    line.p2.y = row_y2;
    lv_draw_line(&layer, &line);

    lv_canvas_finish_layer(r->canvas, &layer);

    r->height += max_h;
    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("addTextWithBorder process time = %u ms", elapsed);
    return ERR_OK;
}

/* -------- SPACE -------- */
static int8_t addSpace(Receipt* r, uint16_t h) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NOT(flushIfNeeded(r, h), true, ;, ERR_NOK);
    // uint32_t tick = OOP_CALL(sys(), getTick);
    r->height += h;

    r->lastWasTable = false;

    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("addSpace process time = %u ms", elapsed);
    return ERR_OK;
}

static int8_t addHighlightedText(Receipt* r, const char* text, RecFont_t font,
                                 lv_text_align_t align) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);

    lv_font_t* lvFont = font == REC_FONT_REGULAR ? &FONT_16 : &FONT_20;

    // uint32_t tick = OOP_CALL(sys(), getTick);

    // Measure text ---
    uint16_t text_h = measure_text_height(text, PRINTER_WIDTH_PIX, lvFont);

    // TODO: add pading based on font
    uint16_t padding_top    = 4;
    uint16_t padding_bottom = 4;
    uint16_t height         = text_h + padding_top + padding_bottom;

    // Flush if needed ---
    RETURN_VALUE_IF_NOT(flushIfNeeded(r, height), true, ;, ERR_NOK);

    // Start drawing ---
    lv_layer_t layer;
    lv_canvas_init_layer(r->canvas, &layer);

    // Draw BLACK background ---
    lv_draw_rect_dsc_t rect_dsc;
    lv_draw_rect_dsc_init(&rect_dsc);
    rect_dsc.bg_color =
        settings()->terminal.printModel ? lv_color_black() : lv_color_white();
    rect_dsc.bg_opa = LV_OPA_COVER;

    lv_area_t bg = {.x1 = 0,
                    .y1 = r->height,
                    .x2 = PRINTER_WIDTH_PIX - 1,
                    .y2 = r->height + height - 1};

    lv_draw_rect(&layer, &rect_dsc, &bg);

    // Draw WHITE text ---
    lv_draw_label_dsc_t label_dsc;
    lv_draw_label_dsc_init(&label_dsc);
    label_dsc.color =
        settings()->terminal.printModel ? lv_color_white() : lv_color_black();
    label_dsc.font  = lvFont;
    label_dsc.align = align;
    label_dsc.flag |= LV_TEXT_FLAG_EXPAND;
    label_dsc.bidi_dir = LV_BASE_DIR_AUTO;
    if (safe_shape(text, r->shaped[0], SHAPED_MAX) != ERR_OK) {
        lv_canvas_finish_layer(r->canvas, &layer);
        return ERR_NOK;
    }
    label_dsc.text = r->shaped[0];

    lv_area_t txt_area = {.x1 = 0,
                          .y1 = r->height + padding_top,
                          .x2 = PRINTER_WIDTH_PIX - 1,
                          .y2 = r->height + padding_top + text_h - 1};

    lv_draw_label(&layer, &label_dsc, &txt_area);

    // Finish ---
    lv_canvas_finish_layer(r->canvas, &layer);

    r->height += height;

    r->lastWasTable = false;
    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("addHighlightedText process time = %u ms", elapsed);
    return ERR_OK;
}

static int8_t addAmount(Receipt* r, const char* amount) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);
    if (!amount) {
        return ERR_BAD_PARAMETER;
    }
    char buf[64];
    snprintf(buf, sizeof(buf), " %s: %s %s ", phraseGetDef(PHRASE_AMOUNT),
             amount, phraseGetDef(PHRASE_RIAL));

    return addHighlightedText(r, buf, REC_FONT_BOLD, LV_TEXT_ALIGN_CENTER);
}

/* -------- HEADER -------- */
static int8_t addHeader(Receipt* r, uint32_t date, uint32_t time) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);

    RecColumn_t row1[] = {
        {"TODO", LV_TEXT_ALIGN_LEFT, 1},
        {phraseGetDef(PHRASE_PSP_GREEN_PAYMENT), LV_TEXT_ALIGN_RIGHT, 1}};
    if (addText(r, REC_FONT_REGULAR, 2, row1) != ERR_OK) {
        return ERR_NOK;
    }
    DEFINE_STRING(dt, 64);
    dateTimeToStr(date, time, dt, sizeof(dt));

    DEFINE_STRING(buf, 64);
    snprintf(buf, sizeof(buf), "%s - %s", dt, "TODO");

    RecColumn_t row2[] = {{buf, LV_TEXT_ALIGN_LEFT, 1}};

    return addHighlightedText(r, buf, &FONT_16, row2);
}

static int8_t addLineHorizontal(Receipt* r, uint16_t thickness,
                                uint16_t paddingTop, uint16_t paddingBottom) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);
    // uint32_t tick = OOP_CALL(sys(), getTick);
    if (thickness == 0) {
        thickness = 1;
    }

    uint16_t total_h = paddingTop + thickness + paddingBottom;

    RETURN_VALUE_IF_NOT(flushIfNeeded(r, total_h), true, ;, ERR_NOK);

    lv_layer_t layer;
    lv_canvas_init_layer(r->canvas, &layer);

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);

    line.color       = lv_color_white();
    line.width       = thickness;
    line.dash_width  = 4;
    line.dash_gap    = 2;
    line.round_start = 0;
    line.round_end   = 0;

    int y = r->height + paddingTop;

    line.p1.x = 0;
    line.p1.y = y;

    line.p2.x = PRINTER_WIDTH_PIX - 1;
    line.p2.y = y;

    lv_draw_line(&layer, &line);

    lv_canvas_finish_layer(r->canvas, &layer);

    r->height += total_h;

    r->lastWasTable = false;

    // uint32_t elapsed = OOP_CALL(sys(), getTick) - tick;
    // LOG_DEBUG("addLineHorizontal process time = %u ms", elapsed);
    return ERR_OK;
}

/* -------- FOOTER -------- */
static int8_t addFooter(Receipt* r) {
    RETURN_VALUE_IF_NULL(r, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->buf, ;, ERR_BAD_PARAMETER);
    RETURN_VALUE_IF_NULL(r->canvas, ;, ERR_BAD_PARAMETER);

    addLineHorizontal(r, 3, 10, 10);

    RecColumn_t row1[] = {{ICON_EOP, LV_ALIGN_CENTER, 1}};

    return addImage(r, 1, row1);
}

PrinterErr_t receiptTestLines(Receipt* r) {
    if (!r || !r->canvas || !r->bitmap)
        return PRNT_ERR_INPUT;

    const uint16_t height = 180;
    const uint32_t stride = r->draw_buf->header.stride;

    if (r->maxHeight < height || r->width != 384 || stride != 48)
        return PRNT_ERR_INPUT;

    // Reset canvas using your original color configuration.
    lv_canvas_fill_bg(r->canvas, lv_color_white(), LV_OPA_COVER);

    r->height       = 0;
    r->lastWasTable = false;

    // Detect actual bitmap polarity instead of assuming it.
    uint8_t bg = r->bitmap[0];

    if (bg != 0x00 && bg != 0xFF)
        return PRNT_ERR_NOK;

    uint8_t fg = (uint8_t)~bg;

    LOG_REC("TEST: bg=%02X, fg=%02X, stride=%lu", bg, fg,
            (unsigned long)stride);

    /* TEST A: Solid lines (100%) */
    for (int y = 10; y <= 30; y += 10) {
        memset(r->bitmap + y * stride, fg, stride);
    }

    /* TEST B: 75% density */
    for (int y = 50; y <= 70; y += 10) {
        memset(r->bitmap + y * stride, bg ^ 0xEE, stride);
    }

    /* TEST C: 50% density */
    for (int y = 90; y <= 110; y += 10) {
        memset(r->bitmap + y * stride, bg ^ 0xAA, stride);
    }

    /* TEST D: Interleaved two-row lines */
    for (int y = 130; y <= 150; y += 10) {
        memset(r->bitmap + y * stride, bg ^ 0xAA, stride);

        memset(r->bitmap + (y + 1) * stride, bg ^ 0x55, stride);
    }

    r->height = height;

    lv_draw_buf_flush_cache(r->draw_buf, NULL);

    /*
     * Inspect each line and its neighboring rows.
     * Count pixels different from the background.
     */
    for (int y = 10; y <= 170; y += 20) {
        for (int dy = -1; dy <= 1; dy++) {

            int row  = y + dy;
            int dots = 0;

            for (uint32_t x = 0; x < stride; x++) {
                uint8_t value = r->bitmap[row * stride + x] ^ bg;

                while (value) {
                    dots += value & 1U;
                    value >>= 1;
                }
            }

            LOG_REC("TEST: row=%d, dots=%d", row, dots);
        }
    }

    // Use the original printer interface.
    Printer* p = printer();

    PrinterErr_t err = p->print(r->bitmap, r->width, r->height, PRINT_BG_WHITE);

    if (err != PRNT_ERR_OK)
        return err;

    // Do not clear the bitmap during printing.
    err = OOP_CALL(p, waitDone, 10000U);

    if (err == PRNT_ERR_OK) {
        r->height = 0;
    }

    return err;
}

static void destroyReceipt(Receipt* r) {
    if (!r || gRecCtx.owner != r) {
        return;
    }

    printer()->finish();

    clearReceiptCanvas(r);

    r->height       = 0;
    r->lastWasTable = false;

    r->canvas   = NULL;
    r->buf      = NULL;
    r->bitmap   = NULL;
    r->draw_buf = NULL;

    gRecCtx.owner = NULL;
}

int8_t deinitReceiptResources(void) {
    if (gRecCtx.owner) {
        LOG_ERROR("Receipt: resources are in use");
        return ERR_NOK;
    }

    if (gRecCtx.canvas) {
        LV_DELETE(gRecCtx.canvas);
    }

    if (gRecCtx.buf) {
        MEM_FREE(gRecCtx.buf);
    }

    memset(&gRecCtx, 0, sizeof(gRecCtx));

    return ERR_OK;
}

static int8_t initReceiptResources(void) {
    if (gRecCtx.canvas) {
        return ERR_OK;
    }

    uint32_t stride = (PRINTER_WIDTH_PIX + 7) / 8;

    uint32_t paletteSize = LV_COLOR_INDEXED_PALETTE_SIZE(LV_COLOR_FORMAT_I1) *
                           sizeof(lv_color32_t);

    uint32_t bufSize = stride * MAX_HEIGHT + LV_DRAW_BUF_ALIGN + paletteSize;

    bufSize = nextPowerOfTwo(bufSize);

    gRecCtx.buf = MEM_ALLOC(bufSize);

    if (!gRecCtx.buf) {
        LOG_ERROR("Receipt: buffer allocation failed");
        return ERR_MEMORY_ALLOCATION;
    }

    memset(gRecCtx.buf, 0, bufSize);

    if (lv_draw_buf_init(&gRecCtx.draw_buf, PRINTER_WIDTH_PIX, MAX_HEIGHT,
                         LV_COLOR_FORMAT_I1, stride, gRecCtx.buf,
                         bufSize) != LV_RESULT_OK) {

        MEM_FREE(gRecCtx.buf);
        gRecCtx.buf = NULL;

        return ERR_NOK;
    }

    gRecCtx.bitmap = gRecCtx.draw_buf.data + paletteSize;

    gRecCtx.canvas = lv_canvas_create(NULL);

    if (!gRecCtx.canvas) {
        MEM_FREE(gRecCtx.buf);
        memset(&gRecCtx, 0, sizeof(gRecCtx));

        return ERR_MEMORY_ALLOCATION;
    }

    lv_canvas_set_draw_buf(gRecCtx.canvas, &gRecCtx.draw_buf);

    lv_canvas_fill_bg(gRecCtx.canvas, lv_color_white(), LV_OPA_COVER);

    gRecCtx.bgByte = gRecCtx.bitmap[0];

    LOG_REC("Receipt: shared resources initialized");

    return ERR_OK;
}

OOP_CTOR(Receipt) {
    self->vtable.addText            = addText;
    self->vtable.addSpace           = addSpace;
    self->vtable.addTable           = addTable;
    self->vtable.addImage           = addImage;
    self->vtable.addTextWithBorder  = addTextWithBorder;
    self->vtable.addHeader          = addHeader;
    self->vtable.addFooter          = addFooter;
    self->vtable.addHighlightedText = addHighlightedText;
    self->vtable.destroy            = destroyReceipt;
    self->vtable.flush              = flushReceipt;
    self->vtable.addAmount          = addAmount;
    self->vtable.addLineHorizontal  = addLineHorizontal;

    self->maxHeight    = MAX_HEIGHT;
    self->height       = 0;
    self->width        = PRINTER_WIDTH_PIX;
    self->lastWasTable = false;

    self->canvas   = gRecCtx.canvas;
    self->buf      = gRecCtx.buf;
    self->bitmap   = gRecCtx.bitmap;
    self->draw_buf = &gRecCtx.draw_buf;
}

int8_t createReceipt(Receipt* receipt) {
    if (!receipt) {
        return ERR_BAD_PARAMETER;
    }

    if (gRecCtx.owner) {
        LOG_ERROR("Receipt: another receipt is active");
        return ERR_NOK;
    }
    CALL_ONCE(

        int8_t err = initReceiptResources();

        if (err != ERR_OK) { return err; });

    OOP_CALL_CTOR(Receipt, receipt);

    // lv_canvas_fill_bg(receipt->canvas, lv_color_white(), LV_OPA_COVER);

    gRecCtx.owner = receipt;

    return ERR_OK;
}