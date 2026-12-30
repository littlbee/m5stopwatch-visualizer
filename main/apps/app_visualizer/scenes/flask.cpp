// The mad scientist's flask: fluorescent liquid that boils, splashes and smokes with the music.
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

constexpr float LipY     = 158.0f;
constexpr float NeckEnd  = 226.0f;
constexpr float BaseY    = 412.0f;
constexpr float NeckHalf = 27.0f;
constexpr float BaseHalf = 124.0f;
constexpr float Corner   = 26.0f;
constexpr int Columns    = 64;   // resolution of the liquid surface
constexpr float ColumnW  = 2.0f * BaseHalf / (Columns - 1);
constexpr int Shades     = 32;

constexpr std::array Fluorescent{hex(0x4DFF1A), hex(0x00FFD0), hex(0xFF2BD0), hex(0xFF7A00),
                                 hex(0xE4FF00), hex(0x9A4DFF), hex(0x19A8FF)};

class FlaskScene final : public Scene {
public:
    FlaskScene()
    {
        for (int y = 0; y < ScreenSize; ++y) _half[y] = half_width(y + 0.5f);
    }

    void update(const AudioFeatures& audio, float dt) override
    {
        _time += dt;
        _level += (audio.level - _level) * (1.0f - std::exp(-dt / 0.12f));
        _heat += (audio.level - _heat) * (1.0f - std::exp(-dt / 0.7f));
        _flash = audio.beat;

        const bool beat = audio.beats != _beats;
        _beats          = audio.beats;
        update_color(beat, dt);
        update_surface(audio, beat, dt);
        update_bubbles(audio, dt);
        update_smoke(audio, beat, dt);
        update_drops(beat, dt);

        for (int i = 0; i < Shades; ++i) {
            const float t = float(i) / (Shades - 1);
            // Dark at the glass, the pure color in the middle, almost white where it glows.
            const Rgb c = t < 0.7f ? scale(_color, 0.16f + 0.84f * (t / 0.7f))
                                   : mix(_color, hex(0xFFFFFF), (t - 0.7f) / 0.3f * 0.62f);
            _shades[i]  = rgb565(c);
        }
        for (int i = 0; i < 128; ++i) _swirl[i] = std::sin(i * (2.0f * Pi / 128.0f)) * (0.03f + 0.05f * _heat);
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        // Light of the liquid on the surroundings.
        strip.blob(Center, 330.0f, 205.0f, _color, 0.20f + 0.10f * _level + 0.13f * _flash, true);
        draw_liquid(strip);
        for (const auto& bubble : _bubbles) {
            if (bubble.radius <= 0.0f) continue;
            const float r = bubble.radius;
            strip.disc(bubble.x, bubble.y, r, mix(_color, hex(0xFFFFFF), 0.55f), 0.34f);
            if (r > 3.0f) {
                strip.ring(bubble.x, bubble.y, r - 0.5f, 1.4f, mix(_color, hex(0xFFFFFF), 0.8f), 0.75f);
                strip.disc(bubble.x - r * 0.35f, bubble.y - r * 0.35f, r * 0.22f + 0.4f, hex(0xFFFFFF), 0.9f);
            }
        }
        draw_smoke(strip, true);
        draw_glass(strip);
        for (const auto& drop : _drops) {
            if (drop.life <= 0.0f) continue;
            strip.blob(drop.x, drop.y, drop.radius * 2.6f, _color, 0.6f, true);
            strip.disc(drop.x, drop.y, drop.radius, mix(_color, hex(0xFFFFFF), 0.35f));
        }
        draw_smoke(strip, false);
    }

private:
    struct Bubble {
        float x = 0, y = 0, radius = 0, speed = 0, phase = 0;
    };
    struct Puff {
        float x = 0, y = 0, vx = 0, vy = 0, radius = 0, life = 0, span = 1, phase = 0, dense = 0;
        Rgb color{};
    };
    struct Drop {
        float x = 0, y = 0, vx = 0, vy = 0, radius = 0, life = 0;
    };

    // Half of the inside width of the flask at a height.
    static float half_width(float y)
    {
        if (y < LipY || y > BaseY) return 0.0f;
        float half = NeckHalf;
        if (y > NeckEnd) {
            const float t = y - NeckEnd;
            constexpr float Slope = (BaseHalf - NeckHalf) / (BaseY - NeckEnd);
            constexpr float Bend  = 26.0f;  // round shoulder between neck and body
            half += t < Bend ? Slope * t * t / (2.0f * Bend) : Slope * (t - Bend * 0.5f);
        }
        const float d = y - (BaseY - Corner);
        if (d > 0.0f) half -= Corner - std::sqrt(std::max(0.0f, Corner * Corner - d * d));
        return half;
    }

    float surface_at(float x) const
    {
        const float c = std::clamp((x - (Center - BaseHalf)) / ColumnW, 0.0f, float(Columns) - 1.001f);
        const int i   = int(c);
        return _surface_y + _wave[i] + (_wave[i + 1] - _wave[i]) * (c - i);
    }

    void kick_surface(float x, float force)
    {
        const int i = std::clamp(int((x - (Center - BaseHalf)) / ColumnW), 1, Columns - 2);
        _wave_speed[i] += force;
        _wave_speed[i - 1] += force * 0.6f;
        _wave_speed[i + 1] += force * 0.6f;
    }

    void update_color(bool beat, float dt)
    {
        _color_time += dt;
        if (beat) ++_color_beats;
        if ((_color_beats >= 16 && _color_time > 6.0f) || _color_time > 16.0f) {
            _from        = _color;
            _index       = (_index + 1) % Fluorescent.size();
            _blend       = 0.0f;
            _color_beats = 0;
            _color_time  = 0.0f;
        }
        _blend = std::min(1.0f, _blend + dt / 1.8f);
        // Blending two neon colors directly passes through a dull brown, so keep the brightness up.
        Rgb c            = mix(_from, Fluorescent[_index], _blend);
        const float peak = std::max({c.r, c.g, c.b, 1.0f});
        _color           = scale(c, 255.0f / peak);
    }

    void update_surface(const AudioFeatures& audio, bool beat, float dt)
    {
        const float goal = 306.0f - 34.0f * audio.level - 8.0f * audio.bass;
        _surface_y += (goal - _surface_y) * (1.0f - std::exp(-dt / 0.35f));
        if (beat) {
            for (int i = 0; i < 5; ++i) {
                kick_surface(Center + _random.range(-62, 62), _random.range(-300, -120) * (0.5f + audio.level));
            }
        }
        // Boiling: random small kicks, more of them when it is loud.
        if (_random.next() < _level * 1.4f) kick_surface(Center + _random.range(-68, 68), _random.range(-130, 90) * _level);
        // Two small steps keep the wave equation stable at low frame rates.
        const float step = std::min(dt, 0.05f) * 0.5f;
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < Columns; ++i) {
                const float left  = _wave[std::max(0, i - 1)];
                const float right = _wave[std::min(Columns - 1, i + 1)];
                _wave_speed[i] += ((left + right - 2.0f * _wave[i]) * 620.0f - _wave[i] * 60.0f) * step;
                _wave_speed[i] *= 1.0f - 2.6f * step;
            }
            for (int i = 0; i < Columns; ++i) _wave[i] = std::clamp(_wave[i] + _wave_speed[i] * step, -26.0f, 26.0f);
        }
    }

    void update_bubbles(const AudioFeatures& audio, float dt)
    {
        _bubble_credit += dt * (1.2f + 46.0f * _level * _level + 20.0f * audio.bass * _level);
        for (auto& bubble : _bubbles) {
            if (bubble.radius <= 0.0f) {
                if (_bubble_credit < 1.0f) continue;
                _bubble_credit -= 1.0f;
                bubble.y      = BaseY - _random.range(8, 26);
                bubble.x      = Center + _random.range(-1, 1) * 92.0f;
                bubble.radius = 1.6f + _random.next() * _random.next() * (4.0f + 9.0f * _level);
                bubble.speed  = _random.range(38, 70) + 95.0f * _level;
                bubble.phase  = _random.range(0, 6.28f);
                continue;
            }
            bubble.speed += 34.0f * dt;
            bubble.y -= bubble.speed * dt;
            bubble.radius += 1.1f * dt;
            bubble.x += std::sin(_time * 6.0f + bubble.phase) * 16.0f * dt;
            // The body gets narrower towards the neck.
            const float room = _half[std::clamp(int(bubble.y), 0, ScreenSize - 1)] - bubble.radius - 5.0f;
            bubble.x         = std::clamp(bubble.x, Center - room, Center + room);
            if (bubble.y - bubble.radius * 0.4f < surface_at(bubble.x)) {
                kick_surface(bubble.x, -16.0f * bubble.radius);
                if (_random.next() < 0.35f) emit_smoke(bubble.x, bubble.y - 6.0f, 0.4f, true);
                bubble.radius = 0.0f;
            }
        }
        _bubble_credit = std::min(_bubble_credit, 3.0f);
    }

    void emit_smoke(float x, float y, float force, bool inside)
    {
        for (auto& puff : _puffs) {
            if (puff.life > 0.0f) continue;
            puff.x      = x + _random.range(-10, 10);
            puff.y      = y;
            puff.vx     = _random.range(-16, 16) * (0.5f + force);
            puff.vy     = inside ? -34.0f : -_random.range(42, 64) - 120.0f * force;
            puff.radius = inside ? 7.0f : _random.range(9, 14);
            puff.span = puff.life = inside ? 1.1f : _random.range(1.5f, 2.4f);
            puff.phase            = _random.range(0, 6.28f);
            puff.dense            = inside ? 0.16f : 0.30f + 0.22f * std::min(1.0f, force + _level);
            puff.color            = mix(hex(0xD8E4EA), _color, inside ? 0.5f : _random.range(0.25f, 0.6f));
            return;
        }
    }

    void update_smoke(const AudioFeatures& audio, bool beat, float dt)
    {
        _smoke_credit += dt * (0.8f + 17.0f * _heat);
        if (_smoke_credit >= 1.0f) {
            _smoke_credit = std::min(_smoke_credit - 1.0f, 1.0f);
            emit_smoke(Center, LipY - 2.0f, 0.15f * audio.level, false);
        }
        if (beat) {
            for (int i = 0; i < 4; ++i) emit_smoke(Center, LipY - 2.0f, 0.5f + 0.7f * audio.level, false);
        }
        for (auto& puff : _puffs) {
            if (puff.life <= 0.0f) continue;
            puff.life -= dt;
            const bool inside = puff.y > LipY;
            puff.vy += (-46.0f - puff.vy) * (1.0f - std::exp(-dt / 0.45f));
            puff.vx += std::sin(_time * 1.9f + puff.phase + puff.y * 0.02f) * 70.0f * dt;
            puff.x += puff.vx * dt;
            puff.y += puff.vy * dt;
            puff.radius += (inside ? 5.0f : 19.0f) * dt;
            if (inside) {
                const float room = std::max(2.0f, _half[std::clamp(int(puff.y), 0, ScreenSize - 1)] - puff.radius * 0.6f);
                puff.x           = std::clamp(puff.x, Center - room, Center + room);
            }
        }
    }

    void update_drops(bool beat, float dt)
    {
        if (beat && _level > 0.35f) {
            const int count = 2 + int(_level * 4.0f);
            int made        = 0;
            for (auto& drop : _drops) {
                if (drop.life > 0.0f || made >= count) continue;
                drop.x      = Center + _random.range(-14, 14);
                drop.y      = LipY + 6.0f;
                drop.vx     = _random.range(-95, 95);
                drop.vy     = _random.range(-300, -170) * (0.65f + 0.45f * _level);
                drop.radius = _random.range(2.0f, 5.2f);
                drop.life   = 2.0f;
                ++made;
            }
        }
        for (auto& drop : _drops) {
            if (drop.life <= 0.0f) continue;
            drop.life -= dt;
            drop.vy += 430.0f * dt;
            drop.x += drop.vx * dt;
            drop.y += drop.vy * dt;
            if (drop.y > BaseY + 20.0f) drop.life = 0.0f;
        }
    }

    void draw_liquid(Strip& strip) const
    {
        const int y0      = std::max(strip.top(), int(_surface_y - 32.0f));
        const int y1      = std::min(strip.bottom() - 1, int(BaseY));
        const Rgb foam    = mix(_color, hex(0xFFFFFF), 0.72f);
        const auto foam32 = expand565(rgb565(foam));
        const int drift   = int(_time * 46.0f);
        for (int y = y0; y <= y1; ++y) {
            const float half = _half[y];
            if (half <= 1.0f) continue;
            const int x0      = int(Center - half);
            const int x1      = int(Center + half);
            const float depth = std::clamp((y - _surface_y) / (BaseY - _surface_y), 0.0f, 1.0f);
            const float base  = 0.74f - 0.34f * depth + 0.13f * _flash + 0.10f * _level;
            const float inv   = 1.0f / half;
            auto* line        = strip.row(y);
            const bool crest  = y < _surface_y + 34.0f;
            const float swirl_row = _swirl[(y * 3 + drift) & 127];
            for (int x = x0; x <= x1; ++x) {
                float below = 100.0f;
                if (crest) {
                    below = y + 0.5f - surface_at(x + 0.5f);
                    if (below <= -0.5f) continue;
                }
                const float u  = (x + 0.5f - Center) * inv;
                const float u2 = u * u;
                float shade    = base - 0.42f * u2 * u2 + swirl_row + _swirl[(x * 2 + y - drift) & 127];
                int index      = int(shade * (Shades - 1) + Bayer[y & 3][x & 3] * 0.125f);
                index          = std::clamp(index, 0, Shades - 1);
                uint16_t color = _shades[index];
                if (below < 9.0f) {  // bright line of foam at the surface
                    const float f = below < 3.0f ? 0.95f : 0.95f * (9.0f - below) / 6.0f;
                    color         = blend565(color, foam32, uint32_t(f * 32.0f));
                    if (below < 0.5f) {
                        line[x] = blend565(line[x], expand565(color), uint32_t((below + 0.5f) * 32.0f));
                        continue;
                    }
                }
                line[x] = color;
            }
        }
    }

    void draw_smoke(Strip& strip, bool inside) const
    {
        for (const auto& puff : _puffs) {
            if (puff.life <= 0.0f || (puff.y > LipY + 4.0f) != inside) continue;
            const float age  = 1.0f - puff.life / puff.span;
            const float fade = std::min(1.0f, age * 8.0f) * (1.0f - age);
            strip.blob(puff.x, puff.y, puff.radius, puff.color, puff.dense * fade * 1.5f, false);
        }
    }

    void draw_glass(Strip& strip) const
    {
        const Rgb glass = hex(0xBFD9E6);
        const int y0    = std::max(strip.top(), int(LipY));
        const int y1    = std::min(strip.bottom() - 1, int(BaseY) + 3);
        for (int y = y0; y <= y1; ++y) {
            const float half = _half[std::min(y, int(BaseY) - 1)];
            if (y >= int(BaseY)) {
                strip.span(y, Center - half, Center + half, glass, 0.8f);
                continue;
            }
            // Keep the wall equally thick on the slope and around the corner.
            const float change = y + 1 < int(BaseY) ? std::fabs(_half[y + 1] - half) : 9.0f;
            const float wall   = 3.4f * std::sqrt(1.0f + std::min(change * change, 40.0f));
            strip.span(y, Center - half - 1.5f, Center - half - 1.5f + wall, glass, 0.8f);
            strip.span(y, Center + half + 1.5f - wall, Center + half + 1.5f, glass, 0.8f);
            // Reflections.
            if (y > LipY + 18 && y < BaseY - 34) {
                const float edge = std::min({1.0f, (y - LipY - 18) / 14.0f, (BaseY - 34 - y) / 26.0f});
                strip.span(y, Center - half * 0.80f, Center - half * 0.80f + 4.0f + half * 0.055f, hex(0xFFFFFF),
                           0.30f * edge);
                strip.span(y, Center + half * 0.84f, Center + half * 0.84f + 2.5f, hex(0xFFFFFF), 0.18f * edge);
            }
        }
        strip.round_rect(Center - NeckHalf - 11, LipY - 7, NeckHalf * 2 + 22, 11, 5.5f, glass, 0.92f);
        strip.round_rect(Center - NeckHalf - 5, LipY - 5, NeckHalf * 2 + 6, 3, 1.5f, hex(0xFFFFFF), 0.75f);
        // Measuring marks.
        for (int i = 0; i < 5; ++i) {
            const float y    = 382.0f - i * 24.0f;
            const float half = _half[int(y)];
            const float len  = i % 2 == 0 ? 25.0f : 15.0f;
            strip.round_rect(Center + half - 17 - len, y, len, 3, 1.5f, hex(0xFFFFFF), 0.55f);
        }
    }

    Random _random;
    std::array<float, ScreenSize> _half{};
    std::array<uint16_t, Shades> _shades{};
    std::array<float, 128> _swirl{};
    std::array<float, Columns> _wave{};
    std::array<float, Columns> _wave_speed{};
    std::array<Bubble, 44> _bubbles{};
    std::array<Puff, 34> _puffs{};
    std::array<Drop, 16> _drops{};
    Rgb _color = Fluorescent[0], _from = Fluorescent[0];
    std::size_t _index  = 0;
    float _blend        = 1;
    float _color_time   = 0;
    int _color_beats    = 0;
    uint32_t _beats     = 0;
    float _time         = 0;
    float _level        = 0;
    float _heat         = 0;
    float _flash        = 0;
    float _surface_y    = 306;
    float _bubble_credit = 0;
    float _smoke_credit  = 0;
};

}  // namespace

std::unique_ptr<Scene> make_flask_scene()
{
    return std::make_unique<FlaskScene>();
}

}  // namespace viz
