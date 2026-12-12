#include "font_padding.h"

static bool getGlyphDsc(const lv_font_t* font, lv_font_glyph_dsc_t* dsc,
                        uint32_t letter, uint32_t letterNext) {
    (void)font;
    (void)letterNext;

    uint16_t width;

    switch (letter) {
    case 0x200A:
        width = 1;
        break;
    case 0x2009:
        width = 2;
        break;
    case 0x2006:
        width = 4;
        break;
    case 0x2002:
        width = 8;
        break;
    case 0x2003:
        width = 16;
        break;

    default:
        return false;
    }

    *dsc = (lv_font_glyph_dsc_t){0};

    dsc->adv_w          = width;
    dsc->box_w          = 0;
    dsc->box_h          = 0;
    dsc->ofs_x          = 0;
    dsc->ofs_y          = 0;
    dsc->is_placeholder = false;

    return true;
}

const lv_font_t FONT_PADDING = {
    .get_glyph_dsc    = getGlyphDsc,
    .get_glyph_bitmap = NULL,
    .line_height      = 1,
    .base_line        = 0,
    .fallback         = NULL,
};