// Circular oscilloscope: the real waveform bent into a ring, with echoes that drift outwards.
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

constexpr int Points  = WaveCount;
constexpr int Echoes  = 4;

struct Point {
    float x = Center, y = Center;
};

class ScopeScene final : public Scene {
public:
    ScopeScene()
    {
        for (int i = 0; i < Points; ++i) {
            const float angle = i * (2.0f * Pi / Points) - Pi * 0.5f;
            _direction[i]     = {std::cos(angle), std::sin(angle)};
        }
    }

    void update(const AudioFeatures& audio, float dt) override
    {
        _hue += dt * (0.03f + 0.05f * audio.level);
        _beat   = audio.beat;
        _level  = audio.level;
        _radius = 112.0f + 26.0f * audio.bass + 12.0f * audio.beat;
        _core += ((0.35f + 0.65f * audio.bass) - _core) * (1.0f - std::exp(-dt / 0.08f));

        _echo_time += dt;
        if (_echo_time > 0.11f) {
            _echo_time = 0;
            for (int e = Echoes - 1; e > 0; --e) _echo[e] = _echo[e - 1];
            _echo[0] = _shape;
        }
        for (int i = 0; i < Points; ++i) {
            float wave = audio.wave[i];
            // Cross-fade the end into the start so the ring closes.
            constexpr int Fade = 20;
            if (i >= Points - Fade) {
                const float t = float(i - (Points - Fade)) / Fade;
                wave          = wave * (1.0f - t) + audio.wave[0] * t;
            }
            _shape[i] += (wave - _shape[i]) * (1.0f - std::exp(-dt / 0.025f));
        }
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        const Rgb color = rainbow(_hue + 0.45f);
        strip.blob(Center, Center, 96.0f * _core + 20.0f, rainbow(_hue + 0.62f), 0.35f + 0.45f * _beat, true);
        const float drift = _echo_time / 0.11f;
        for (int e = Echoes - 1; e >= 0; --e) {
            const float age = e + drift;
            draw_ring(strip, _echo[e], _radius + 13.0f + age * 15.0f, 48.0f, 1.8f,
                      rainbow(_hue + 0.45f + age * 0.06f), 0.55f * (1.0f - age / Echoes));
        }
        draw_ring(strip, _shape, _radius, 62.0f, 9.0f, color, 0.30f);
        draw_ring(strip, _shape, _radius, 62.0f, 3.8f, mix(color, hex(0xFFFFFF), 0.55f), 1.0f);
    }

private:
    void draw_ring(Strip& strip, const std::array<float, Points>& shape, float radius, float swing, float width,
                   Rgb color, float alpha) const
    {
        const auto at = [&](int i) {
            const float r = radius + shape[i] * swing;
            return Point{Center + _direction[i].x * r, Center + _direction[i].y * r};
        };
        Point last = at(Points - 1);
        for (int i = 0; i < Points; ++i) {
            const Point next = at(i);
            strip.line(last.x, last.y, next.x, next.y, width, color, alpha);
            last = next;
        }
    }

    std::array<Point, Points> _direction{};
    std::array<float, Points> _shape{};
    std::array<std::array<float, Points>, Echoes> _echo{};
    float _echo_time = 0;
    float _hue       = 0;
    float _radius    = 112;
    float _core      = 0.35f;
    float _beat      = 0;
    float _level     = 0;
};

}  // namespace

std::unique_ptr<Scene> make_scope_scene()
{
    return std::make_unique<ScopeScene>();
}

}  // namespace viz
