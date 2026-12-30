// Turns the raw spectrum frames from the HAL into values that are easy to animate with.
// Plain C++ without ESP-IDF dependencies, so the desktop preview tool runs the same code.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace viz {

inline constexpr std::size_t BandCount = 20;
inline constexpr std::size_t WaveCount = 128;

struct AudioFeatures {
    std::array<float, BandCount> bands{};  // 0..1 per frequency band, low to high
    std::array<float, WaveCount> wave{};   // -1..1, starts on a rising zero crossing
    float level   = 0;                     // 0..1 loudness, adapts to the room
    float bass    = 0;                     // 0..1
    float mid     = 0;                     // 0..1
    float treble  = 0;                     // 0..1
    float pitch   = 0.4f;                  // 0..1 where the energy sits, low to high
    float beat    = 0;                     // jumps to 1 on a beat, then decays
    float silence = 0;                     // seconds without sound
    uint32_t beats = 0;                    // number of beats so far
    float spl      = 0;                    // estimated sound level in dB(A), "fast" time weighting

    // Set by the app while the dB meter is being calibrated.
    bool calibrating = false;
    int calibration  = 0;
};

class AudioAnalyzer {
public:
    // bands: normalized bands, raw: band magnitudes, rms: loudness of the raw signal (1 = full scale)
    // weighted: A-weighted rms, offset: dB between full scale and sound pressure
    void update(const std::array<float, BandCount>& bands, const std::array<float, BandCount>& raw, float rms,
                const std::array<float, WaveCount>& wave, float weighted, float offset, float dt)
    {
        dt = std::clamp(dt, 0.001f, 0.1f);

        // Loudness in dB between a slowly moving floor (room noise) and ceiling (loudest recent sound).
        const float db = 20.0f * std::log10(std::max(rms, 1e-5f));
        _smooth_db += (db - _smooth_db) * ease(dt, db > _smooth_db ? 0.02f : 0.09f);
        if (!_primed) {
            _smooth_db = _floor_db = db;
            _primed = true;
        }
        // While something plays, the floor settles 12 dB below it, so steady music still shows about half way up.
        // Without that margin the picture would slowly calm down although the music goes on.
        const float margin = 12.0f * std::clamp((_smooth_db + 58.0f) / 14.0f, 0.0f, 1.0f);
        const float target = _smooth_db - margin;
        _floor_db += (target - _floor_db) * ease(dt, _smooth_db < _floor_db ? 0.25f : target < _floor_db ? 2.0f : 9.0f);
        _floor_db = std::clamp(_floor_db, -80.0f, _ceil_db - 14.0f);
        _ceil_db += _smooth_db > _ceil_db ? (_smooth_db - _ceil_db) * ease(dt, 0.10f) : -1.2f * dt;
        // At a party everything is loud, so the range must be able to move up completely. It never gets narrower
        // than 14 dB, and in a quiet room it stays above the noise of the microphone.
        _ceil_db = std::clamp(_ceil_db, std::max(_floor_db + 14.0f, -38.0f), 45.0f);

        const float quiet = _floor_db + 4.0f;
        const float level = boost(std::clamp((_smooth_db - quiet) / (_ceil_db - quiet), 0.0f, 1.0f));
        _out.level += (level - _out.level) * ease(dt, level > _out.level ? 0.015f : 0.08f);
        _out.silence = level < 0.04f && _smooth_db < -42.0f ? _out.silence + dt : 0.0f;

        _power += (weighted * weighted - _power) * ease(dt, 0.125f);
        _out.spl = 10.0f * std::log10(std::max(_power, 1e-12f)) + offset;

        // Fade the normalized bands out with the loudness, otherwise a whisper looks like a concert.
        const float gate = std::min(1.0f, 0.45f + _out.level * 1.4f) * std::min(1.0f, _out.level * 12.0f);
        for (std::size_t i = 0; i < BandCount; ++i) {
            const float target = boost(std::clamp(bands[i], 0.0f, 1.0f)) * gate;
            _out.bands[i] += (target - _out.bands[i]) * ease(dt, target > _out.bands[i] ? 0.012f : 0.07f);
        }
        _out.bass   = average(0, 5);
        _out.mid    = average(5, 12);
        _out.treble = average(12, BandCount);

        float sum = 0, moment = 0;
        for (std::size_t i = 0; i < BandCount; ++i) {
            sum += _out.bands[i];
            moment += _out.bands[i] * i;
        }
        if (sum > 0.2f) {
            const float pitch = moment / sum / (BandCount - 1);
            _out.pitch += (pitch - _out.pitch) * ease(dt, 0.12f);
        }

        // A beat is a sudden rise of the low bands above their recent average.
        const float low = raw[0] + raw[1] + raw[2] + raw[3] * 0.6f + raw[4] * 0.4f;
        _low_fast += (low - _low_fast) * ease(dt, low > _low_fast ? 0.006f : 0.05f);
        _low_slow += (low - _low_slow) * ease(dt, 0.45f);
        _since_beat += dt;
        const bool above = _low_fast > _low_slow * (1.0f + 0.32f / std::sqrt(_gain)) + 0.0012f / _gain && _out.level > 0.12f;
        if (above && _armed && _since_beat > 0.20f) {
            _out.beat = 1.0f;
            ++_out.beats;
            _since_beat = 0;
            _armed      = false;
        } else {
            _out.beat *= std::exp(-dt / 0.16f);
        }
        if (_low_fast < _low_slow * (1.0f + 0.12f / std::sqrt(_gain)) + 0.0006f / _gain) _armed = true;

        // Scale the waveform by its recent peak so the oscilloscope fills the screen at any volume.
        // The bass is filtered out first: its waves are longer than the ring and would hide all detail.
        std::array<float, WaveCount> detail;
        float peak = 0, bass = wave[0];
        for (std::size_t i = 0; i < WaveCount; ++i) {
            bass += (wave[i] - bass) * 0.09f;
            detail[i] = wave[i] - bass * 0.85f;
            peak      = std::max(peak, std::fabs(detail[i]));
        }
        _wave_peak += (peak - _wave_peak) * ease(dt, peak > _wave_peak ? 0.01f : 0.8f);
        const float gain = std::min(1.0f, _out.level * 2.0f + 0.05f) / std::max(_wave_peak, 0.004f);
        for (std::size_t i = 0; i < WaveCount; ++i) _out.wave[i] = std::clamp(detail[i] * gain, -1.0f, 1.0f);
    }

    // 1 (calm) to 10 (wild), 5 is neutral. Does not touch the dB value.
    void setSensitivity(int sensitivity)
    {
        _gain = std::exp2((sensitivity - 5) / 2.5f);
    }

    // Lifts or lowers a 0..1 value without ever clipping it.
    float boost(float value) const
    {
        return _gain == 1.0f ? value : 1.0f - std::pow(1.0f - value, _gain);
    }

    const AudioFeatures& features() const
    {
        return _out;
    }

private:
    static float ease(float dt, float time_constant)
    {
        return 1.0f - std::exp(-dt / time_constant);
    }

    float average(std::size_t from, std::size_t to) const
    {
        float sum = 0;
        for (std::size_t i = from; i < to; ++i) sum += _out.bands[i];
        return sum / (to - from);
    }

    AudioFeatures _out;
    float _gain       = 1;
    bool _primed      = false;
    bool _armed       = true;
    float _smooth_db  = -60;
    float _floor_db   = -60;
    float _ceil_db    = -30;
    float _power      = 0;
    float _low_fast   = 0;
    float _low_slow   = 0;
    float _since_beat = 1;
    float _wave_peak  = 0;
};

}  // namespace viz
