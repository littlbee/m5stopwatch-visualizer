// Sound level meter: a big dB(A) number, a colored gauge, the maximum so far and a comment on the party.
#include "../engine/scene.h"
#include "meter_font.h"
#include <cstdio>

namespace viz {
namespace {

constexpr float Low    = 40.0f;
constexpr float High   = 115.0f;
constexpr float Start  = -2.30f;  // radians from the top, clockwise
constexpr float Sweep  = 4.60f;
constexpr int Segments = 50;

struct Comment {
    float below;
    const char* text;
};
constexpr Comment Comments[]{{55, "QUIET"},  {68, "CHATTING"}, {80, "WARMING UP"},
                             {92, "PARTY!"}, {100, "LOUD!"},   {999, "EARPLUGS!"}};

Rgb level_color(float db)
{
    constexpr Rgb Blue = hex(0x28A8FF), Green = hex(0x30F07A), Yellow = hex(0xFFD62A), Red = hex(0xFF3030);
    if (db < 65) return mix(Blue, Green, std::clamp((db - 50) / 15, 0.0f, 1.0f));
    if (db < 85) return mix(Green, Yellow, (db - 65) / 20);
    return mix(Yellow, Red, std::clamp((db - 85) / 13, 0.0f, 1.0f));
}

class DbMeterScene final : public Scene {
public:
    DbMeterScene()
    {
        for (int i = 0; i < Segments; ++i) {
            const float angle = Start + Sweep * (i + 0.5f) / Segments;
            _x[i]             = std::sin(angle);
            _y[i]             = -std::cos(angle);
        }
    }

    void update(const AudioFeatures& audio, float dt) override
    {
        _time += dt;
        _fast = _time < 0.1f ? audio.spl : audio.spl > _fast ? audio.spl : _fast + (audio.spl - _fast) * (1.0f - std::exp(-dt / 0.15f));
        _slow += (audio.spl - _slow) * (_time < 0.1f ? 1.0f : 1.0f - std::exp(-dt / 0.40f));
        // The button press and its vibration are loud too, so the maximum starts a moment later.
        if (_time > 1.0f) _max = std::max(_max, audio.spl);
        if (audio.calibrating || _calibrating) _max = _slow;
        _calibrating = audio.calibrating;

        // A number that changes 30 times per second cannot be read.
        _refresh -= dt;
        if (_refresh <= 0.0f) {
            _refresh = 0.33f;
            std::snprintf(_number, sizeof(_number), "%d", std::clamp(int(std::lround(_slow)), 0, 140));
        }
        std::snprintf(_maximum, sizeof(_maximum), "MAX %d", std::clamp(int(std::lround(_max)), 0, 140));
        std::snprintf(_offset, sizeof(_offset), "CAL %+d", audio.calibration);

        int comment = 0;
        while (_slow >= Comments[comment].below) ++comment;
        // Only change after the level stayed there for a moment.
        _pending = comment == _comment ? 0.0f : _pending + dt;
        if (_pending > 0.7f) _comment = comment, _pending = 0.0f;
        _beat = audio.beat;
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        const Rgb color = level_color(_slow);
        strip.blob(Center, Center - 6, 185.0f, color, 0.10f + 0.10f * _beat, true);

        const float lit  = (_fast - Low) / (High - Low) * Segments;
        const float peak = (_max - Low) / (High - Low) * Segments;
        for (int i = 0; i < Segments; ++i) {
            const Rgb tint  = level_color(Low + (High - Low) * (i + 0.5f) / Segments);
            const bool mark = _time > 1.0f && std::fabs(i + 0.5f - peak) <= 0.5f;
            const float on  = mark ? 1.0f : std::clamp(lit - i, 0.0f, 1.0f);
            const float r0 = 190.0f, r1 = mark ? 226.0f : 218.0f;
            strip.line(Center + _x[i] * r0, Center + _y[i] * r0, Center + _x[i] * r1, Center + _y[i] * r1, 9.0f,
                       mark ? hex(0xFFFFFF) : scale(tint, 0.16f + 0.84f * on));
        }

        draw_text(strip, DigitsFont, _number, int(Center), 212, mix(color, hex(0xFFFFFF), 0.55f));
        draw_text(strip, LabelFont, "dB(A)", int(Center), 304, hex(0x9AA4B2));
        draw_text(strip, LabelFont, _maximum, int(Center), 116, hex(0x9AA4B2));
        if (_calibrating) {
            draw_text(strip, LabelFont, _offset, int(Center), 356, hex(0xFFFFFF));
            draw_text(strip, LabelFont, "A -    B +", int(Center), 402, hex(0x9AA4B2));
        } else {
            draw_text(strip, LabelFont, Comments[_comment].text, int(Center), 362, color);
        }
    }

private:
    float _x[Segments]{}, _y[Segments]{};
    char _number[8]   = "0";
    char _maximum[12] = "";
    char _offset[12]  = "";
    float _time = 0, _fast = 0, _slow = 0, _max = 0, _refresh = 0, _pending = 0, _beat = 0;
    int _comment      = 0;
    bool _calibrating = false;
};

}  // namespace

std::unique_ptr<Scene> make_db_meter_scene()
{
    return std::make_unique<DbMeterScene>();
}

}  // namespace viz
