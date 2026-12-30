// Neon mountain range: every line is the spectrum of a moment ago, sliding away towards the horizon.
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

constexpr int Lines      = 18;
constexpr int Points     = 80;
constexpr float PointGap = float(ScreenSize) / (Points - 1);
constexpr float LineTime = 0.075f;  // seconds between two lines

class RidgesScene final : public Scene {
public:
    void update(const AudioFeatures& audio, float dt) override
    {
        _hue += dt * 0.03f;
        _beat = audio.beat;
        _scroll += std::min(dt, 0.1f) / LineTime;
        while (_scroll >= 1.0f) {
            _scroll -= 1.0f;
            _newest = (_newest + 1) % Lines;
            capture(audio);
        }
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        strip.blob(Center, 118.0f, 150.0f, rainbow(_hue + 0.86f), 0.20f + 0.25f * _beat, true);
        strip.disc(Center, 122.0f, 58.0f + 5.0f * _beat, mix(rainbow(_hue + 0.95f), hex(0xFFFFFF), 0.25f), 0.95f);
        // Everything below a line is black, so lines behind one that ends above this strip are not visible.
        int first = 0;
        while (first < Lines - 1 && baseline(first) + 4.0f > strip.top()) ++first;
        // From the horizon to the front, so near lines cover far lines.
        for (int age = first; age >= 0; --age) {
            const float depth = depth_of(age);
            const float near  = (1.0f - depth) * (1.0f - depth);
            const float base  = baseline(age);
            const float tall  = 34.0f + 112.0f * near;
            const float width = 1.6f + 2.6f * near;
            if (!strip.touches(base - tall * 1.2f - 4.0f, ScreenSize)) continue;
            const float fade     = std::min(1.0f, (1.0f - depth) * 5.0f) * (0.45f + 0.55f * (1.0f - depth));
            const Rgb color      = scale(mix(rainbow(_hue + 0.52f + depth * 0.38f), hex(0xFFFFFF), 0.18f), fade);
            const uint32_t over  = expand565(rgb565(color));
            const auto& heights  = _history[(_newest - age + Lines) % Lines];
            // The next line paints black below itself, so this one only has to reach down to that line.
            const int floor      = age > 0 ? std::min(strip.bottom(), int(baseline(age - 1)) + 5) : strip.bottom();
            float previous       = base - heights[0] * tall;
            for (int x = 0; x < ScreenSize; ++x) {
                const float p     = (x + 1) / PointGap;
                const int i       = std::min(int(p), Points - 2);
                const float y     = base - (heights[i] + (heights[i + 1] - heights[i]) * (p - i)) * tall;
                // Follow steep slopes without gaps.
                const float upper = std::min(y, previous) - width * 0.5f;
                const float lower = std::max(y, previous) + width * 0.5f;
                previous          = y;
                if (upper >= floor) continue;
                const int from = std::max(strip.top(), int(upper));
                uint16_t* pixel = strip.row(from) + x;
                int row         = from;
                for (; row < floor && row < lower; ++row, pixel += ScreenSize) {
                    const float cover = std::min({1.0f, row + 1.0f - upper, lower - row});
                    // The upper edge blends with the line behind, the lower edge with the black below.
                    *pixel = blend565(row < upper ? *pixel : 0, over, uint32_t(cover * 32.0f));
                }
                for (; row < floor; ++row, pixel += ScreenSize) *pixel = 0;
            }
        }
    }

private:
    float depth_of(int age) const  // 0 = near, 1 = far
    {
        return std::clamp((age + _scroll) / Lines, 0.0f, 1.0f);
    }

    float baseline(int age) const
    {
        const float nearness = 1.0f - depth_of(age);
        return 142.0f + 292.0f * nearness * nearness;
    }

    void capture(const AudioFeatures& audio)
    {
        auto& line = _history[_newest];
        for (int i = 0; i < Points; ++i) {
            // Low notes in the middle, high notes on both sides.
            const float from_center = std::fabs(i / float(Points - 1) - 0.5f) * 2.0f;
            const float band        = from_center * (BandCount - 1);
            const int b             = std::min(int(band), int(BandCount) - 2);
            float t                 = band - b;
            t                       = t * t * (3.0f - 2.0f * t);
            const float height      = audio.bands[b] + (audio.bands[b + 1] - audio.bands[b]) * t;
            const float jitter      = 0.86f + 0.28f * _random.next();
            line[i]                 = height * jitter * (1.0f - 0.55f * from_center * from_center) + 0.012f * _random.next();
        }
    }

    std::array<std::array<float, Points>, Lines> _history{};
    Random _random;
    int _newest   = 0;
    float _scroll = 0;
    float _hue    = 0;
    float _beat   = 0;
};

}  // namespace

std::unique_ptr<Scene> make_ridges_scene()
{
    return std::make_unique<RidgesScene>();
}

}  // namespace viz
