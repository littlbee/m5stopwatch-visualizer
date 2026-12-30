// Backlit analog VU meter with the lazy needle of a tape deck and a peak lamp.
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

constexpr float PivotY = 356.0f;
constexpr float Reach  = 232.0f;
constexpr float Swing  = 0.80f;  // radians to each side

constexpr Rgb Ink  = hex(0x2A2016);
constexpr Rgb Red  = hex(0xC8281E);

// Seven segment style strokes: top, upper right, lower right, bottom, lower left, upper left, middle.
constexpr std::array<uint8_t, 10> Digits{0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

struct Mark {
    float position;  // 0..1 along the scale
    int value;
};
constexpr std::array<Mark, 8> Marks{{{0.0f, 20}, {0.17f, 10}, {0.31f, 7}, {0.43f, 5}, {0.56f, 3}, {0.70f, 0}, {0.85f, 2}, {1.0f, 3}}};

class VuMeterScene final : public Scene {
public:
    void update(const AudioFeatures& audio, float dt) override
    {
        // Needle as a slightly underdamped mass on a spring, about 300 ms to settle.
        const float goal = std::clamp(audio.level * 0.93f + audio.beat * 0.10f * audio.level, 0.0f, 1.0f);
        const float step = std::min(dt, 0.05f) * 0.5f;
        for (int i = 0; i < 2; ++i) {
            _speed += ((goal - _needle) * 190.0f - _speed * 19.0f) * step;
            _needle = std::clamp(_needle + _speed * step, -0.02f, 1.04f);
        }
        _lamp = _needle > 0.72f ? 1.0f : _lamp * std::exp(-dt / 0.22f);
        _warm += ((0.80f + 0.20f * audio.level) - _warm) * (1.0f - std::exp(-dt / 0.2f));
    }

    void draw(Strip& strip) const override
    {
        // Warm paper, lit from below.
        for (int y = strip.top(); y < strip.bottom(); ++y) {
            const float dy   = y + 0.5f - Center;
            const float half = std::sqrt(std::max(0.0f, 226.0f * 226.0f - dy * dy));
            auto* line       = strip.row(y);
            fill565(line, line + ScreenSize, 0);
            if (half < 2.0f) continue;
            const float light = _warm * (0.80f + 0.20f * (1.0f - std::fabs(y - 250.0f) / 250.0f));
            strip.span(y, Center - half, Center + half, scale(hex(0xF6DFA8), light));
        }
        strip.blob(Center, 300.0f, 230.0f, hex(0xFFF0C0), 0.55f * _warm, false);
        strip.ring(Center, Center, 228.0f, 7.0f, hex(0x6B5B45));
        strip.ring(Center, Center, 224.0f, 2.0f, hex(0x1D160E), 0.7f);

        draw_scale(strip);
        draw_letters(strip);

        // Peak lamp.
        const Rgb lamp = mix(hex(0x5A1410), hex(0xFF3A22), _lamp);
        strip.disc(346.0f, 296.0f, 10.0f, Ink, 0.9f);
        strip.disc(346.0f, 296.0f, 7.5f, lamp);
        if (_lamp > 0.02f) strip.blob(346.0f, 296.0f, 34.0f, hex(0xFF5030), 0.75f * _lamp, false);

        const float angle = needle_angle(_needle);
        const float dx = std::sin(angle), dy = -std::cos(angle);
        strip.line(Center + 5, PivotY + 7, Center + 5 + dx * (Reach + 6), PivotY + 7 + dy * (Reach + 6), 4.5f, Ink, 0.16f);
        strip.line(Center, PivotY, Center + dx * (Reach + 8), PivotY + dy * (Reach + 8), 3.6f, hex(0x16100A));
        // The cover hides the pivot.
        if (strip.bottom() > 330) {
            for (int y = std::max(strip.top(), 330); y < strip.bottom(); ++y) {
                const float ddy  = y + 0.5f - Center;
                const float half = std::sqrt(std::max(0.0f, 221.0f * 221.0f - ddy * ddy));
                strip.span(y, Center - half, Center + half, y < 334 ? hex(0x5B4A36) : scale(hex(0x2B2118), 1.0f - (y - 334) * 0.004f));
            }
            strip.disc(Center, 384.0f, 17.0f, hex(0x8D7A5E));
            strip.disc(Center, 384.0f, 14.0f, hex(0xB9A47F));
            strip.line(Center - 9, 379.0f, Center + 9, 389.0f, 3.5f, hex(0x4A3C2A));
        }
    }

private:
    static float needle_angle(float position)
    {
        return (position * 2.0f - 1.0f) * Swing;
    }

    void draw_scale(Strip& strip) const
    {
        constexpr int Steps = 36;
        for (int i = 0; i < Steps; ++i) {
            const float p  = (i + 0.5f) / Steps;
            const float a0 = needle_angle(float(i) / Steps), a1 = needle_angle(float(i + 1) / Steps);
            const bool hot = p > 0.70f;
            const float r  = Reach + (hot ? 4.0f : 0.0f);
            strip.line(Center + std::sin(a0) * r, PivotY - std::cos(a0) * r, Center + std::sin(a1) * r,
                       PivotY - std::cos(a1) * r, hot ? 9.0f : 3.0f, hot ? Red : Ink);
        }
        for (const auto& mark : Marks) {
            const float a = needle_angle(mark.position), s = std::sin(a), c = std::cos(a);
            const Rgb color = mark.position >= 0.70f ? Red : Ink;
            strip.line(Center + s * (Reach - 2), PivotY - c * (Reach - 2), Center + s * (Reach + 15),
                       PivotY - c * (Reach + 15), 3.4f, color);
            draw_number(strip, mark.value, Center + s * (Reach + 31), PivotY - c * (Reach + 31), color);
        }
    }

    static void draw_segments(Strip& strip, uint8_t bits, float x, float y, float w, float h, float width, Rgb color)
    {
        const float m = y + h * 0.5f;
        if (bits & 0x01) strip.line(x, y, x + w, y, width, color);
        if (bits & 0x02) strip.line(x + w, y, x + w, m, width, color);
        if (bits & 0x04) strip.line(x + w, m, x + w, y + h, width, color);
        if (bits & 0x08) strip.line(x, y + h, x + w, y + h, width, color);
        if (bits & 0x10) strip.line(x, m, x, y + h, width, color);
        if (bits & 0x20) strip.line(x, y, x, m, width, color);
        if (bits & 0x40) strip.line(x, m, x + w, m, width, color);
    }

    static void draw_number(Strip& strip, int value, float cx, float cy, Rgb color)
    {
        constexpr float W = 7.0f, H = 14.0f, Step = 12.0f;
        if (!strip.touches(cy - H, cy + H)) return;
        const bool two = value >= 10;
        float x        = cx - (two ? Step + W : W) * 0.5f;
        if (two) {
            draw_segments(strip, Digits[value / 10], x, cy - H * 0.5f, W, H, 2.4f, color);
            x += Step;
        }
        draw_segments(strip, Digits[value % 10], x, cy - H * 0.5f, W, H, 2.4f, color);
    }

    static void draw_letters(Strip& strip)
    {
        if (!strip.touches(215, 262)) return;
        // "VU"
        strip.line(196, 220, 210, 254, 5.5f, Ink);
        strip.line(224, 220, 210, 254, 5.5f, Ink);
        strip.line(242, 220, 242, 242, 5.5f, Ink);
        strip.line(268, 220, 268, 242, 5.5f, Ink);
        strip.line(242, 242, 247, 251, 5.5f, Ink);
        strip.line(268, 242, 263, 251, 5.5f, Ink);
        strip.line(247, 251, 255, 254, 5.5f, Ink);
        strip.line(263, 251, 255, 254, 5.5f, Ink);
    }

    float _needle = 0, _speed = 0, _lamp = 0, _warm = 0.8f;
};

}  // namespace

std::unique_ptr<Scene> make_vu_meter_scene()
{
    return std::make_unique<VuMeterScene>();
}

}  // namespace viz
