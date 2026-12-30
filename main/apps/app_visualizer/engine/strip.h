// Small software renderer that draws the screen in horizontal strips.
//
// A full 466x466 frame does not fit in the fast internal RAM, and blending in PSRAM is slow. Every scene is
// therefore drawn once per strip, and each primitive clips itself to the strip. Colors are native RGB565 and
// get byte swapped right before they go to the display.
// Plain C++ without ESP-IDF dependencies, so the desktop preview tool runs the same code.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace viz {

inline constexpr int ScreenSize = 466;
inline constexpr float Center   = ScreenSize / 2.0f;
inline constexpr float Pi       = 3.14159265f;

struct Rgb {
    float r = 0, g = 0, b = 0;  // 0..255
};

constexpr Rgb hex(uint32_t c)
{
    return {float((c >> 16) & 255), float((c >> 8) & 255), float(c & 255)};
}

constexpr Rgb mix(Rgb a, Rgb b, float t)
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

constexpr Rgb scale(Rgb a, float s)
{
    return {a.r * s, a.g * s, a.b * s};
}

inline uint16_t rgb565(Rgb c)
{
    const int r = std::clamp(int(c.r), 0, 255), g = std::clamp(int(c.g), 0, 255), b = std::clamp(int(c.b), 0, 255);
    return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// hue 0..1, full saturation
inline Rgb rainbow(float hue)
{
    hue -= std::floor(hue);
    const auto channel = [hue](float shift) {
        float k = hue + shift;
        k -= std::floor(k);
        return std::clamp(std::fabs(k * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f) * 255.0f;
    };
    return {channel(0.0f), channel(2.0f / 3.0f), channel(1.0f / 3.0f)};
}

// Spread the 565 channels over 32 bits so all three can be blended with one multiplication.
inline uint32_t expand565(uint32_t c)
{
    return (c | (c << 16)) & 0x07E0F81Fu;
}

inline uint16_t pack565(uint32_t e)
{
    e &= 0x07E0F81Fu;
    return uint16_t(e | (e >> 16));
}

// alpha 0..32
inline uint16_t blend565(uint16_t under, uint32_t over, uint32_t alpha)
{
    const uint32_t u = expand565(under);
    return pack565(u + (((over - u) * alpha) >> 5));
}

inline uint16_t add565(uint16_t under, uint32_t light)
{
    uint32_t s       = expand565(under) + light;
    const uint32_t a = s & 0x00010020u;
    const uint32_t g = s & 0x08000000u;
    s |= (a - (a >> 5)) | (g - (g >> 6));
    return pack565(s);
}

// Ordered dithering hides the banding of 16 bit gradients. Values 0..7.
inline constexpr uint8_t Bayer[4][4] = {{0, 4, 1, 5}, {6, 2, 7, 3}, {1, 5, 0, 4}, {7, 3, 6, 2}};

inline uint32_t dither_alpha(float alpha, int x, int y)
{
    return (uint32_t(alpha * 256.0f) + Bayer[y & 3][x & 3]) >> 3;
}

// Fill with 32 bit writes, twice as fast as one pixel at a time.
inline void fill565(uint16_t* from, uint16_t* to, uint16_t color)
{
    if (from >= to) return;
    if (reinterpret_cast<uintptr_t>(from) & 2) *from++ = color;
    using Pair __attribute__((may_alias)) = uint32_t;
    const uint32_t two = color | (uint32_t(color) << 16);
    const int pairs    = int(to - from) >> 1;
    auto* pair         = reinterpret_cast<Pair*>(from);
    for (int i = 0; i < pairs; ++i) pair[i] = two;
    if ((to - from) & 1) to[-1] = color;
}

class Strip {
public:
    Strip(uint16_t* pixels, int top, int rows) : _pixels(pixels), _top(top), _bottom(top + rows)
    {
    }

    int top() const
    {
        return _top;
    }
    int bottom() const
    {
        return _bottom;
    }
    uint16_t* row(int y)
    {
        return _pixels + (y - _top) * ScreenSize;
    }
    bool touches(float y0, float y1) const
    {
        return y1 >= _top && y0 < _bottom;
    }

    void clear(uint16_t color = 0)
    {
        fill565(_pixels, _pixels + (_bottom - _top) * ScreenSize, color);
    }

    // Horizontal run with soft ends. x0 and x1 are pixel edges.
    void span(int y, float x0, float x1, Rgb color, float alpha = 1.0f)
    {
        if (y < _top || y >= _bottom || alpha <= 0.0f) return;
        x0 = std::max(x0, 0.0f);
        x1 = std::min(x1, float(ScreenSize));
        if (x1 <= x0) return;
        auto* line          = row(y);
        const uint32_t over = expand565(rgb565(color));
        const int first     = int(x0);
        const int last      = std::min(int(x1), ScreenSize - 1);
        alpha               = std::min(alpha, 1.0f);
        if (first == last) {
            line[first] = blend565(line[first], over, uint32_t((x1 - x0) * alpha * 32.0f));
            return;
        }
        line[first] = blend565(line[first], over, uint32_t((first + 1 - x0) * alpha * 32.0f));
        if (alpha >= 1.0f) {
            fill565(line + first + 1, line + last, pack565(over));
        } else {
            for (int x = first + 1; x < last; ++x) line[x] = blend565(line[x], over, dither_alpha(alpha, x, y));
        }
        line[last] = blend565(line[last], over, uint32_t((x1 - last) * alpha * 32.0f));
    }

    void disc(float cx, float cy, float radius, Rgb color, float alpha = 1.0f)
    {
        if (radius <= 0.0f) return;
        const int y0 = std::max(_top, int(std::floor(cy - radius)));
        const int y1 = std::min(_bottom - 1, int(std::ceil(cy + radius)));
        for (int y = y0; y <= y1; ++y) {
            const float dy = y + 0.5f - cy;
            const float h  = radius * radius - dy * dy;
            if (h <= 0.0f) continue;
            const float half = std::sqrt(h);
            span(y, cx - half, cx + half, color, alpha);
        }
    }

    // Circle outline with soft edges.
    void ring(float cx, float cy, float radius, float width, Rgb color, float alpha = 1.0f)
    {
        const float outer = radius + width * 0.5f, inner = std::max(0.0f, radius - width * 0.5f);
        const int y0 = std::max(_top, int(std::floor(cy - outer)));
        const int y1 = std::min(_bottom - 1, int(std::ceil(cy + outer)));
        for (int y = y0; y <= y1; ++y) {
            const float dy = y + 0.5f - cy;
            const float ho = outer * outer - dy * dy;
            if (ho <= 0.0f) continue;
            const float xo = std::sqrt(ho);
            const float hi = inner * inner - dy * dy;
            if (hi <= 0.0f) {
                span(y, cx - xo, cx + xo, color, alpha);
            } else {
                const float xi = std::sqrt(hi);
                span(y, cx - xo, cx - xi, color, alpha);
                span(y, cx + xi, cx + xo, color, alpha);
            }
        }
    }

    // Soft round blob. additive = light, otherwise it covers what is below it like smoke.
    // Integer math with forward differences, two pixels per step: these cover a lot of the screen.
    void blob(float cx, float cy, float radius, Rgb color, float alpha, bool additive)
    {
        if (radius <= 0.5f || alpha <= 0.004f || !touches(cy - radius, cy + radius)) return;
        alpha                = std::min(alpha, 1.0f);
        const int y0         = std::max(_top, int(std::floor(cy - radius)));
        const int y1         = std::min(_bottom - 1, int(std::ceil(cy + radius)));
        const float inv      = 1.0f / (radius * radius);
        const uint32_t cover = expand565(rgb565(color));
        uint32_t light[33]{};
        uint16_t alone[33]{};  // the same light on a black pixel, by far the most common case
        for (uint32_t a = 0; a <= 32; ++a) {
            light[a] = ((cover * a) >> 5) & 0x07E0F81Fu;
            alone[a] = pack565(light[a]);
        }
        const uint32_t strength = uint32_t(alpha * 256.0f);
        constexpr float One     = 16777216.0f;  // 8.24 fixed point
        const int32_t bend      = int32_t(-8.0f * inv * One);
        for (int y = y0; y <= y1; ++y) {
            const float dy = y + 0.5f - cy;
            const float h  = radius * radius - dy * dy;
            if (h <= 0.0f) continue;
            const float half = std::sqrt(h);
            const int x0     = std::max(0, int(cx - half)) & ~1;
            const int x1     = std::min(ScreenSize, int(cx + half) + 1);
            const float dx   = x0 + 1.0f - cx;
            int32_t t        = int32_t((h - dx * dx) * inv * One);
            int32_t step     = int32_t((-4.0f * dx - 4.0f) * inv * One);
            auto* line       = row(y);
            const auto* near = Bayer[y & 3];
            for (int x = x0; x < x1; x += 2, t += step, step += bend) {
                if (t <= 0) continue;
                const uint32_t f = uint32_t(t) >> 12;                      // 0..4096
                const uint32_t a = (((f * f) >> 12) * strength) >> 12;     // 0..256
                const uint32_t a0 = (a + near[x & 3]) >> 3, a1 = (a + near[(x + 1) & 3]) >> 3;
                if (additive) {
                    if ((a0 | a1) == 0) continue;
                    const uint32_t u0 = line[x], u1 = line[x + 1];
                    line[x]     = u0 ? add565(u0, light[a0]) : alone[a0];
                    line[x + 1] = u1 ? add565(u1, light[a1]) : alone[a1];
                } else {
                    if (a0) line[x] = blend565(line[x], cover, a0);
                    if (a1) line[x + 1] = blend565(line[x + 1], cover, a1);
                }
            }
        }
    }

    // Line with round ends and soft edges.
    void line(float x0, float y0, float x1, float y1, float width, Rgb color, float alpha = 1.0f)
    {
        const float half = width * 0.5f;
        const float reach = half + 0.5f;
        const float core  = std::max(0.0f, half - 0.5f);
        const float edge  = 1.0f / (reach * reach - core * core);
        if (!touches(std::min(y0, y1) - reach, std::max(y0, y1) + reach)) return;
        const float dx = x1 - x0, dy = y1 - y0;
        const float length2 = dx * dx + dy * dy;
        const float inv     = length2 > 1e-6f ? 1.0f / length2 : 0.0f;
        // Horizontal reach of the stroke on one row, limited for nearly horizontal lines by the bounding box.
        const float slope   = std::fabs(dy) > 1e-3f ? dx / dy : 0.0f;
        const float spread  = std::fabs(dy) > 1e-3f ? reach * std::sqrt(1.0f + slope * slope) : 1e6f;
        const float box_min = std::min(x0, x1) - reach, box_max = std::max(x0, x1) + reach;
        const uint32_t over = expand565(rgb565(color));
        const float strength = std::min(1.0f, 2.0f * reach) * std::min(1.0f, alpha) * 32.0f;
        const int top       = std::max(_top, int(std::floor(std::min(y0, y1) - reach)));
        const int bottom    = std::min(_bottom - 1, int(std::ceil(std::max(y0, y1) + reach)));
        for (int y = top; y <= bottom; ++y) {
            const float py   = y + 0.5f - y0;
            const float mid  = x0 + py * slope;
            const int left   = std::max(0, int(std::max(box_min, mid - spread)));
            const int right  = std::min(ScreenSize - 1, int(std::min(box_max, mid + spread)) + 1);
            auto* pixels     = row(y);
            for (int x = left; x <= right; ++x) {
                const float px = x + 0.5f - x0;
                const float t  = std::clamp((px * dx + py * dy) * inv, 0.0f, 1.0f);
                const float ex = px - t * dx, ey = py - t * dy;
                const float d2 = ex * ex + ey * ey;
                if (d2 >= reach * reach) continue;
                const float cover = d2 <= core * core ? strength : (reach * reach - d2) * edge * strength;
                pixels[x]         = blend565(pixels[x], over, uint32_t(cover));
            }
        }
    }

    void round_rect(float x, float y, float w, float h, float radius, Rgb color, float alpha = 1.0f)
    {
        radius       = std::min({radius, w * 0.5f, h * 0.5f});
        const int y0 = std::max(_top, int(std::floor(y)));
        const int y1 = std::min(_bottom - 1, int(std::ceil(y + h)) - 1);
        for (int py = y0; py <= y1; ++py) {
            const float c = py + 0.5f;
            // Coverage of the first and last row, so slow vertical movement stays smooth.
            const float cover = std::clamp(std::min(c + 0.5f - y, y + h - c + 0.5f), 0.0f, 1.0f);
            const float d     = std::max({y + radius - c, c - (y + h - radius), 0.0f});
            const float inset = d > 0.0f ? radius - std::sqrt(std::max(0.0f, radius * radius - d * d)) : 0.0f;
            span(py, x + inset, x + w - inset, color, alpha * cover);
        }
    }

private:
    uint16_t* _pixels;
    int _top;
    int _bottom;
};

// Tiny deterministic random generator, cheap enough for particles.
class Random {
public:
    float next()  // 0..1
    {
        _state = _state * 1664525u + 1013904223u;
        return float(_state >> 8) * (1.0f / 16777216.0f);
    }
    float range(float low, float high)
    {
        return low + (high - low) * next();
    }

private:
    uint32_t _state = 0x5EED1234u;
};

}  // namespace viz
