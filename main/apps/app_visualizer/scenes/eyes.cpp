// A pair of robot eyes in the style of the T-Display critter. One reaction per property of the sound:
//   loudness   how wide the eyes are open, right away
//   intensity  color and expression over the last second: blue, cyan, green, lime, orange
//   beat       a hop, each time to the other side
//   pitch      low notes make them look down, high notes up
//   silence    sleepy after 6 seconds, asleep after 14
#include "../engine/scene.h"
#include <array>

namespace viz {
namespace {

struct Pose {
    float width, height;
    float lid;    // 0..1 how far the upper lid closes
    float tilt;   // slope of the upper lid, positive = determined, negative = worried
    float smile;  // 0..1 how far the cheek pushes up from below
    Rgb color;
};

enum Mood { Asleep, Sleepy, Calm, Happy, Excited, Fierce, Startled, MoodCount };  // Calm to Fierce: louder and louder

constexpr std::array<Pose, MoodCount> Poses{{
    {128, 16, 0.00f, 0.00f, 0.00f, hex(0x2A6BD8)},  // Asleep
    {128, 132, 0.52f, -0.10f, 0.00f, hex(0x2F9BF0)},  // Sleepy
    {124, 148, 0.00f, 0.00f, 0.00f, hex(0x18DCEB)},  // Calm
    {132, 142, 0.00f, 0.00f, 0.42f, hex(0x22F0B4)},  // Happy
    {138, 166, 0.00f, 0.00f, 0.30f, hex(0x7BFF4A)},  // Excited
    {136, 146, 0.20f, 0.42f, 0.12f, hex(0xFF8A2A)},  // Fierce
    {116, 176, 0.00f, 0.00f, 0.00f, hex(0xBDF7FF)},  // Startled
}};

class EyesScene final : public Scene {
public:
    void update(const AudioFeatures& audio, float dt) override
    {
        _time += dt;
        choose_mood(audio, dt);
        const Pose& goal = Poses[_mood];
        const float k    = 1.0f - std::exp(-dt / 0.09f);
        _pose.width += (goal.width - _pose.width) * k;
        _pose.height += (goal.height - _pose.height) * k;
        _pose.lid += (goal.lid - _pose.lid) * k;
        _pose.tilt += (goal.tilt - _pose.tilt) * k;
        _pose.smile += (goal.smile - _pose.smile) * k;
        _pose.color = mix(_pose.color, goal.color, 1.0f - std::exp(-dt / 0.25f));

        if (audio.beats != _beats) {
            _beats = audio.beats;
            _bounce_speed += 330.0f + 260.0f * audio.level;
            _sway_goal = _sway_goal > 0 ? -1.0f : 1.0f;
            if (_mood == Asleep) _wake = 1.0f;
        }
        // Bounce is a damped spring: down on the beat, then back with a bit of overshoot.
        _bounce_speed += (-260.0f * _bounce - 17.0f * _bounce_speed) * dt;
        _bounce += _bounce_speed * dt;
        const float dance = _mood >= Calm ? (12.0f + 22.0f * audio.level) * std::min(1.0f, audio.level * 4.0f) : 0.0f;
        _sway += (_sway_goal * dance - _sway) * (1.0f - std::exp(-dt / 0.10f));

        update_gaze(audio, dt);
        _open += (audio.level - _open) * (1.0f - std::exp(-dt / (audio.level > _open ? 0.03f : 0.12f)));
        update_blink(dt);

        const float breath = _mood == Asleep ? std::sin(_time * 1.6f) * 2.5f : 0.0f;
        for (int side = 0; side < 2; ++side) {
            Eye& eye         = _eyes[side];
            const float flat = std::clamp(_bounce / 170.0f, -0.25f, 0.35f);
            const float grow = _mood == Asleep || _mood == Sleepy ? 1.0f : 0.62f + 0.56f * _open;
            // The eye further away from the gaze direction gets a little smaller.
            const float near = 1.0f + (side == 0 ? -1.0f : 1.0f) * _gaze_x * 0.0016f;
            eye.w            = _pose.width * (1.0f + flat * 0.45f) * near * (0.75f + 0.25f * grow);
            eye.h            = std::max(10.0f, (_pose.height * (1.0f - flat) * near * grow + breath) * (1.0f - _shut));
            eye.x            = Center + (side == 0 ? -86.0f : 86.0f) + _gaze_x + _sway;
            eye.y            = Center + _gaze_y + _bounce + breath * 2.0f;
            eye.radius       = std::min({52.0f, eye.w * 0.5f, eye.h * 0.5f});
        }
        _glow = 0.30f + 0.40f * audio.beat + 0.15f * audio.level;
    }

    void draw(Strip& strip) const override
    {
        strip.clear();
        draw_eye(strip, _eyes[0], 1.0f);
        draw_eye(strip, _eyes[1], -1.0f);
        if (_sleep_time > 1.0f) draw_snore(strip);
    }

private:
    struct Eye {
        float x = Center, y = Center, w = 10, h = 10, radius = 5;
    };

    void choose_mood(const AudioFeatures& audio, float dt)
    {
        _energy += (audio.level - _energy) * (1.0f - std::exp(-dt / 0.9f));
        _mood_time += dt;
        _wake = std::max(0.0f, _wake - dt);

        Mood next = _mood;
        if (audio.level - _energy > 0.50f && _energy < 0.25f && _mood_time > 0.5f) {
            next = Startled;
        } else if (_mood == Startled && _mood_time < 0.8f) {
            next = Startled;
        } else if (audio.silence > 14.0f) {
            next = Asleep;
        } else if (audio.silence > 6.0f) {
            next = Sleepy;
        } else if (_mood_time > 1.6f || _mood == Asleep || _mood == Sleepy || _mood == Startled) {
            // Going back down needs a clearly lower level, so the expression does not flicker.
            const auto above = [this](float limit, Mood mood) { return _energy > limit - (_mood >= mood ? 0.05f : 0.0f); };
            next = above(0.84f, Fierce) ? Fierce : above(0.68f, Excited) ? Excited : above(0.38f, Happy) ? Happy : Calm;
        }
        if (next != _mood) {
            // Close the eyes for a moment while the expression changes, unless they are startled.
            if (next != Startled && next != Asleep) _blink_phase = std::max(_blink_phase, 0.001f);
            _mood      = next;
            _mood_time = 0;
        }
        _sleep_time = _mood == Asleep ? _sleep_time + dt : 0.0f;
    }

    void update_gaze(const AudioFeatures& audio, float dt)
    {
        _look_timer -= dt;
        if (_look_timer <= 0.0f) {
            _look_x     = _random.range(-1.0f, 1.0f);
            _look_x     = _look_x * std::fabs(_look_x) * 34.0f;
            _look_y     = _random.range(-12.0f, 12.0f);
            _look_timer = _random.range(0.7f, 2.8f);
        }
        const bool awake   = _mood != Asleep;
        const float strain = std::min(1.0f, audio.level * 3.0f);
        // Look around only when there is nothing to listen to.
        const float bored  = 1.0f - strain;
        const float x      = awake ? _look_x * bored : 0.0f;
        const float y      = awake ? _look_y * bored + (0.30f - audio.pitch) * 190.0f * strain : 34.0f;
        const float k      = 1.0f - std::exp(-dt / 0.055f);
        _gaze_x += (x - _gaze_x) * k;
        _gaze_y += (std::clamp(y, -52.0f, 46.0f) - _gaze_y) * k * 0.6f;
    }

    void update_blink(float dt)
    {
        _blink_timer -= dt;
        if (_blink_timer <= 0.0f && _mood != Asleep) {
            _blink_phase = 0.001f;
            _blink_timer = _random.next() < 0.2f ? 0.28f : _random.range(2.0f, 5.5f);  // sometimes a double blink
        }
        if (_blink_phase > 0.0f) {
            _blink_phase += dt / 0.17f;
            if (_blink_phase >= 1.0f) _blink_phase = 0.0f;
        }
        _shut = _blink_phase > 0.0f ? std::sin(_blink_phase * Pi) * 0.94f : 0.0f;
    }

    // inner: direction of the nose, +1 for the left eye
    void draw_eye(Strip& strip, const Eye& eye, float inner) const
    {
        constexpr float Halo = 20.0f;
        const float half_w = eye.w * 0.5f, half_h = eye.h * 0.5f;
        if (!strip.touches(eye.y - half_h - Halo, eye.y + half_h + Halo)) return;

        const float lid_y     = -half_h + eye.h * _pose.lid;
        const float lid_slope = _pose.tilt * inner;
        const float lid_norm  = 1.0f / std::sqrt(1.0f + lid_slope * lid_slope);
        const bool has_lid    = _pose.lid > 0.01f || std::fabs(_pose.tilt) > 0.01f;
        const float cheek_r   = eye.w * 0.95f;
        const float cheek_y   = half_h + cheek_r - eye.h * _pose.smile;
        const bool has_cheek  = _pose.smile > 0.02f;

        const int y0 = std::max(strip.top(), int(eye.y - half_h - Halo));
        const int y1 = std::min(strip.bottom() - 1, int(eye.y + half_h + Halo));
        const int x0 = std::max(0, int(eye.x - half_w - Halo));
        const int x1 = std::min(ScreenSize - 1, int(eye.x + half_w + Halo));
        const uint32_t halo = expand565(rgb565(_pose.color));

        for (int y = y0; y <= y1; ++y) {
            const float py = y + 0.5f - eye.y;
            // Slightly brighter in the middle and faint scan lines, like a small robot display.
            const float bright  = 1.0f - 0.28f * (py * py) / (half_h * half_h + 1.0f);
            const Rgb body      = mix(scale(_pose.color, bright), hex(0xFFFFFF), 0.12f * bright);
            const uint16_t fill = rgb565(scale(body, (y % 5) == 0 ? 0.86f : 1.0f));
            const uint32_t over = expand565(fill);
            const float qy      = std::fabs(py) - half_h + eye.radius;
            auto* line          = strip.row(y);
            // Most of the eye is solid. Find that part of the row and fill it at once.
            float left = 1.0f, right = 0.0f;
            const float bend = qy > 0.0f ? (eye.radius - 0.6f) * (eye.radius - 0.6f) - qy * qy : 0.0f;
            if (qy < -1.0f + eye.radius && bend >= 0.0f) {
                right = half_w - (qy > 0.0f ? eye.radius - std::sqrt(bend) : 0.6f);
                left  = -right;
                if (has_lid) {
                    const float room = py - lid_y - 0.6f / lid_norm;  // solid where slope * px <= room
                    if (std::fabs(lid_slope) < 0.001f) {
                        if (room < 0.0f) right = left - 1.0f;
                    } else if (lid_slope > 0.0f) {
                        right = std::min(right, room / lid_slope);
                    } else {
                        left = std::max(left, room / lid_slope);
                    }
                }
                if (has_cheek && std::fabs(py - cheek_y) < cheek_r + 1.0f) right = left - 1.0f;
            }
            const int solid0 = int(std::ceil(eye.x + left)), solid1 = int(std::floor(eye.x + right)) - 1;
            for (int x = x0; x <= x1; ++x) {
                if (x == solid0 && solid1 > solid0) {
                    fill565(line + solid0, line + solid1 + 1, fill);
                    x = solid1;
                    continue;
                }
                const float px = x + 0.5f - eye.x;
                // Signed distance to the visible part of the eye, negative inside.
                const float qx = std::fabs(px) - half_w + eye.radius;
                float d        = qx > 0.0f && qy > 0.0f ? std::sqrt(qx * qx + qy * qy) - eye.radius
                                                        : std::max(qx, qy) - eye.radius;
                if (d >= Halo) continue;
                if (has_lid) d = std::max(d, (lid_y + lid_slope * px - py) * lid_norm);
                if (has_cheek) {
                    const float cy = py - cheek_y;
                    const float r2 = px * px + cy * cy;
                    // Only pay for the square root near or below the edge of the cheek.
                    if (r2 < (cheek_r + 2.0f) * (cheek_r + 2.0f)) d = std::max(d, cheek_r - std::sqrt(r2));
                }
                if (d <= -0.5f) {
                    line[x] = fill;
                    continue;
                }
                if (d >= Halo) continue;
                const float t    = 1.0f - std::max(0.0f, d) * (1.0f / Halo);
                const uint32_t a = std::min<uint32_t>(32, dither_alpha(t * t * t * _glow, x, y));
                if (a) line[x] = add565(line[x], ((halo * a) >> 5) & 0x07E0F81Fu);
                if (d < 0.5f) line[x] = blend565(line[x], over, uint32_t((0.5f - d) * 32.0f));
            }
        }
    }

    void draw_snore(Strip& strip) const
    {
        for (int i = 0; i < 3; ++i) {
            float phase = _sleep_time * 0.28f + i / 3.0f;
            if (phase < 1.0f) continue;  // the first letters appear one after the other
            phase -= std::floor(phase);
            const float size  = 9.0f + phase * 15.0f;
            const float x     = 312.0f + phase * 48.0f + std::sin(phase * 7.0f) * 6.0f;
            const float y     = 196.0f - phase * 112.0f;
            const float alpha = std::sin(phase * Pi) * 0.9f;
            const Rgb color   = hex(0x6FA8FF);
            strip.line(x - size / 2, y - size / 2, x + size / 2, y - size / 2, 3.5f, color, alpha);
            strip.line(x + size / 2, y - size / 2, x - size / 2, y + size / 2, 3.5f, color, alpha);
            strip.line(x - size / 2, y + size / 2, x + size / 2, y + size / 2, 3.5f, color, alpha);
        }
    }

    Random _random;
    Pose _pose = Poses[Calm];
    Mood _mood = Calm;
    std::array<Eye, 2> _eyes;
    float _open       = 0;
    uint32_t _beats   = 0;
    float _time       = 0;
    float _energy     = 0;
    float _mood_time  = 0;
    float _sleep_time = 0;
    float _wake       = 0;
    float _bounce = 0, _bounce_speed = 0;
    float _sway = 0, _sway_goal = 1;
    float _gaze_x = 0, _gaze_y = 0;
    float _look_x = 0, _look_y = 0, _look_timer = 1;
    float _blink_timer = 2, _blink_phase = 0, _shut = 0;
    float _glow = 0.3f;
};

}  // namespace

std::unique_ptr<Scene> make_eyes_scene()
{
    return std::make_unique<EyesScene>();
}

}  // namespace viz
