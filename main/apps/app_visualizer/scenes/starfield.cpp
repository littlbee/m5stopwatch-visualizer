// Flight through the stars. Loudness sets the speed and every beat fires the warp drive.
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

constexpr int Stars   = 190;
constexpr float Depth = 1000.0f;

class StarfieldScene final : public Scene {
public:
    StarfieldScene()
    {
        for (auto& star : _stars) {
            respawn(star);
            star.z = _random.range(40, Depth);
        }
    }

    void update(const AudioFeatures& audio, float dt) override
    {
        _hue += dt * 0.02f;
        _beat = audio.beat;
        _bass += (audio.bass - _bass) * (1.0f - std::exp(-dt / 0.07f));
        const float goal = 70.0f + 720.0f * audio.level + 1500.0f * audio.beat * audio.level;
        _speed += (goal - _speed) * (1.0f - std::exp(-dt / (goal > _speed ? 0.05f : 0.30f)));
        _spin += dt * (0.05f + 0.5f * (audio.treble - 0.1f) * audio.level);
        const float c = std::cos(_spin), s = std::sin(_spin);

        for (auto& star : _stars) {
            star.z -= _speed * dt;
            if (star.z < 30.0f) respawn(star);
            const float x = star.x * c - star.y * s, y = star.x * s + star.y * c;
            const float near = 1.0f / star.z;
            const float far  = 1.0f / (star.z + 6.0f + _speed * 0.055f);  // the tail grows with the speed
            star.x0 = Center + x * far, star.y0 = Center + y * far;
            star.x1 = Center + x * near, star.y1 = Center + y * near;
            star.bright = std::clamp((Depth - star.z) / 420.0f, 0.0f, 1.0f);
            star.width  = 1.3f + 3.4f * star.bright * star.bright * (1.0f - star.z / Depth);
        }
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        strip.blob(Center, Center, 120.0f + 90.0f * _bass, rainbow(_hue + 0.66f), 0.22f + 0.30f * _bass, true);
        strip.blob(Center, Center, 34.0f + 40.0f * _beat, hex(0xFFFFFF), 0.25f + 0.55f * _beat, true);
        for (const auto& star : _stars) {
            if (star.bright <= 0.02f) continue;
            const Rgb color = mix(hex(0xFFFFFF), rainbow(_hue + star.tint), 0.55f);
            strip.line(star.x0, star.y0, star.x1, star.y1, star.width, color, star.bright);
        }
    }

private:
    struct Star {
        float x, y, z, tint;
        float x0, y0, x1, y1, bright, width;
    };

    void respawn(Star& star)
    {
        const float angle  = _random.range(0, 2.0f * Pi);
        const float radius = 9000.0f + 78000.0f * std::sqrt(_random.next());
        star.x             = std::cos(angle) * radius;
        star.y             = std::sin(angle) * radius;
        star.z             = Depth + _random.range(0, 120);
        star.tint          = _random.range(0.45f, 0.95f);
        star.bright        = 0;
    }

    Random _random;
    std::array<Star, Stars> _stars{};
    float _hue = 0, _beat = 0, _bass = 0, _speed = 70, _spin = 0;
};

}  // namespace

std::unique_ptr<Scene> make_starfield_scene()
{
    return std::make_unique<StarfieldScene>();
}

}  // namespace viz
