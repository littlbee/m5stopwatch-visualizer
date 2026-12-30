// Classic frequency bars built from light segments, with falling peak markers and a mirror image below.
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

constexpr float Floor    = 304.0f;
constexpr float Pitch    = 19.0f;
constexpr float BarWidth = 14.0f;
constexpr int Segment    = 11;  // height of one segment including the gap
constexpr int Gap        = 3;

class BarsScene final : public Scene {
public:
    BarsScene()
    {
        for (std::size_t i = 0; i < BandCount; ++i) {
            _x[i] = Center + (i - (BandCount - 1) * 0.5f) * Pitch;
            // Longest bar that still fits in the round screen.
            const float dx = std::fabs(_x[i] - Center) + BarWidth * 0.5f;
            _max[i]        = Floor - (Center - std::sqrt(222.0f * 222.0f - dx * dx));
        }
    }

    void update(const AudioFeatures& audio, float dt) override
    {
        _hue += dt * 0.025f;
        for (std::size_t i = 0; i < BandCount; ++i) {
            _height[i] = 5.0f + audio.bands[i] * (_max[i] - 5.0f);
            _hold[i] -= dt;
            if (_height[i] >= _peak[i]) {
                _peak[i]  = _height[i];
                _fall[i]  = 0;
                _hold[i]  = 0.35f;
            } else if (_hold[i] <= 0) {
                _fall[i] += 520.0f * dt;
                _peak[i] = std::max(_height[i], _peak[i] - _fall[i] * dt);
            }
        }
        _beat = audio.beat;
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        strip.blob(Center, Floor, 230.0f, rainbow(_hue + 0.55f), 0.10f + 0.16f * _beat, true);
        for (int y = strip.top(); y < strip.bottom(); ++y) {
            const bool mirrored = y >= int(Floor) + 4;
            const float up      = mirrored ? (y - Floor - 4) * 1.6f : Floor - y;
            if (up <= 0.0f || up > 280.0f) continue;
            const float fade = mirrored ? std::max(0.0f, 0.34f - up * 0.0022f) : 1.0f;
            if (fade <= 0.0f) continue;
            const bool lit  = int(up) % Segment >= Gap;
            const float hue = _hue + 0.50f + up * 0.0017f;
            const Rgb color = mix(rainbow(hue), hex(0xFFFFFF), 0.10f);
            for (std::size_t i = 0; i < BandCount; ++i) {
                const float x = _x[i] - BarWidth * 0.5f;
                if (lit && up <= _height[i]) strip.span(y, x, x + BarWidth, color, fade);
                if (std::fabs(up - _peak[i] - 4.0f) < 2.0f) strip.span(y, x, x + BarWidth, hex(0xFFFFFF), fade * 0.95f);
            }
        }
    }

private:
    std::array<float, BandCount> _x{}, _max{}, _height{}, _peak{}, _fall{}, _hold{};
    float _hue  = 0;
    float _beat = 0;
};

}  // namespace

std::unique_ptr<Scene> make_bars_scene()
{
    return std::make_unique<BarsScene>();
}

}  // namespace viz
