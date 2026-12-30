// Text for the strip renderer, with glyphs baked by tools/asset_baker/bake_visualizer_font.py.
#pragma once
#include "strip.h"

namespace viz {

struct Glyph {
    char code;
    int16_t width, height, left, top, advance;
    uint32_t offset;
};

struct Font {
    const Glyph* glyphs;
    int count;
    const uint8_t* data;
    int digit_top, digit_bottom;  // vertical extent of the digits, used for centering

    const Glyph* find(char code) const
    {
        for (int i = 0; i < count; ++i) {
            if (glyphs[i].code == code) return &glyphs[i];
        }
        return nullptr;
    }
    int measure(const char* text) const
    {
        int width = 0;
        for (; *text; ++text) {
            if (const Glyph* glyph = find(*text)) width += glyph->advance;
        }
        return width;
    }
};

// Draws text centered on a point.
inline void draw_text(Strip& strip, const Font& font, const char* text, int cx, int cy, Rgb color, float alpha = 1.0f)
{
    const int y0        = cy - (font.digit_top + font.digit_bottom) / 2;
    int x               = cx - font.measure(text) / 2;
    const uint32_t over = expand565(rgb565(color));
    const int strength  = int(std::clamp(alpha, 0.0f, 1.0f) * 32.0f);
    for (; *text; ++text) {
        const Glyph* glyph = font.find(*text);
        if (!glyph) continue;
        const int top    = y0 + glyph->top;
        const int left   = x + glyph->left;
        const int stride = (glyph->width + 1) / 2;
        const int first  = std::max(strip.top(), top), last = std::min(strip.bottom(), top + glyph->height);
        for (int y = first; y < last; ++y) {
            const uint8_t* bits = font.data + glyph->offset + (y - top) * stride;
            auto* line          = strip.row(y);
            for (int i = 0; i < glyph->width; ++i) {
                const int cover = i & 1 ? bits[i / 2] & 15 : bits[i / 2] >> 4;
                const int px    = left + i;
                if (cover == 0 || px < 0 || px >= ScreenSize) continue;
                line[px] = blend565(line[px], over, uint32_t(cover * strength / 15));
            }
        }
        x += glyph->advance;
    }
}

}  // namespace viz
