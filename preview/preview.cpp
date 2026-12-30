// Desktop preview: renders a scene with the same code as the watch, driven by a WAV file or a built-in test beat.
//
//   g++ -O2 -std=c++20 -I../main/apps/app_visualizer preview.cpp ../main/apps/app_visualizer/scenes/*.cpp -o preview
//   ./preview flask 12 30 out.rgb [mono_44100_16bit.wav]
//   ffmpeg -f rawvideo -pix_fmt rgb24 -s 466x466 -r 30 -i out.rgb flask.mp4
#include "engine/scene.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace viz;

namespace {

constexpr int Rate = 44100, FftSize = 512, Hop = 256;

// Same steps as main/hal/hal_audio.cpp, with a plain DFT instead of esp-dsp.
struct Spectrum {
    std::array<float, FftSize> time{}, window{};
    std::array<int, BandCount + 1> edges{};
    std::array<float, BandCount> raw{}, floor{}, smooth{}, bands{};
    std::array<float, WaveCount> wave{};
    float norm = 0.03f, rms = 0;

    Spectrum()
    {
        for (int i = 0; i < FftSize; ++i) window[i] = 0.5f * (1 - std::cos(2 * Pi * i / (FftSize - 1)));
        const float lo = std::log10(float(Rate) / FftSize), hi = std::log10(Rate * 0.5f);
        edges[0] = 1;
        for (int i = 1; i < int(BandCount); ++i) {
            const float hz = std::pow(10.0f, lo + (hi - lo) * i / BandCount);
            edges[i]       = std::clamp(int(std::lround(hz * FftSize / Rate)), edges[i - 1] + 1, FftSize / 2 - (int(BandCount) - i));
        }
        edges[BandCount] = FftSize / 2;
    }

    void push(const float* samples)
    {
        std::copy(time.begin() + Hop, time.end(), time.begin());
        std::copy(samples, samples + Hop, time.end() - Hop);
        float mean = 0;
        for (float s : time) mean += s;
        mean /= FftSize;
        float power = 0;
        for (float s : time) power += (s - mean) * (s - mean);
        rms = std::sqrt(power / FftSize);

        float top1 = 0, top2 = 0, top3 = 0;
        for (std::size_t b = 0; b < BandCount; ++b) {
            float energy = 0, peak = 0;
            for (int k = edges[b]; k < edges[b + 1]; ++k) {
                const float w = 2 * Pi * k / FftSize, c = 2 * std::cos(w);
                float s1 = 0, s2 = 0;
                for (int i = 0; i < FftSize; ++i) {
                    const float s0 = (time[i] - mean) * window[i] + c * s1 - s2;
                    s2 = s1, s1 = s0;
                }
                const float mag = std::sqrt(std::max(0.0f, s1 * s1 + s2 * s2 - c * s1 * s2)) * 2 / FftSize;
                peak            = std::max(peak, mag);
                energy += mag * mag;
            }
            float v = std::sqrt(energy / (edges[b + 1] - edges[b])) * 0.48f + peak * 0.52f;
            v *= 1.12f - 0.22f * b / (BandCount - 1);
            floor[b] += (v - floor[b]) * (v < floor[b] ? 0.45f : 0.004f);
            v      = std::max(v - (floor[b] * 2.2f + 0.0018f), 0.0f);
            raw[b] = v;
            if (v >= top1) top3 = top2, top2 = top1, top1 = v;
            else if (v >= top2) top3 = top2, top2 = v;
            else if (v > top3) top3 = v;
        }
        const float ref = std::max(top1 * 0.8f + top2 * 0.14f + top3 * 0.06f, 0.0015f);
        norm            = std::clamp(norm + (ref - norm) * (ref > norm ? 0.44f : 0.16f), 0.0015f, 100.0f);
        for (std::size_t b = 0; b < BandCount; ++b) {
            float n = std::clamp(std::pow(raw[b] / norm, 0.55f), 0.0f, 1.0f);
            if (n < 0.035f) n = 0;
            smooth[b] += (n - smooth[b]) * (n > smooth[b] ? 0.82f : 0.40f);
            bands[b] = smooth[b];
        }
        int start = 0;
        for (int i = 1; i < FftSize - int(WaveCount) * 2; ++i) {
            if (time[i - 1] < mean && time[i] >= mean) {
                start = i;
                break;
            }
        }
        for (std::size_t i = 0; i < WaveCount; ++i) wave[i] = (time[start + i * 2] + time[start + i * 2 + 1]) * 0.5f - mean;
    }
};

// Test track: quiet intro, a beat that builds up, a break, and silence at the end.
std::vector<float> test_track(float seconds)
{
    std::vector<float> out(std::size_t(seconds * Rate));
    Random random;
    constexpr float Notes[] = {220.0f, 261.6f, 329.6f, 392.0f, 440.0f, 523.3f, 659.3f, 784.0f};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const float t = float(i) / Rate, beat = t * 2.0f, phase = beat - std::floor(beat);
        const float loud = t < 1.5f ? 0.0f : t < 4 ? 0.12f : 0.55f;
        const float kick = std::exp(-phase * 7) * std::sin(2 * Pi * (52 * phase + 6 * (1 - std::exp(-phase * 14)))) * 0.8f;
        const float eighth = beat * 2 - std::floor(beat * 2);
        const float hat    = std::exp(-eighth * 16) * (random.next() - 0.5f) * 0.25f;
        const int step     = int(beat * 2) * 5 % 8;
        const float tone   = std::exp(-eighth * 2.5f) * (std::sin(2 * Pi * Notes[step] * t) + 0.4f * std::sin(4 * Pi * Notes[step] * t)) * 0.22f;
        out[i]             = (kick + hat + tone) * loud + (random.next() - 0.5f) * 0.0015f;
        if (t > seconds * 0.55f + 3 && seconds > 25) out[i] = (random.next() - 0.5f) * 0.0015f;
    }
    return out;
}

std::vector<float> read_wav(const char* path)
{
    std::vector<float> out;
    if (FILE* f = std::fopen(path, "rb")) {
        std::fseek(f, 44, SEEK_SET);
        int16_t s;
        while (std::fread(&s, 2, 1, f) == 1) out.push_back(s / 32768.0f);
        std::fclose(f);
    }
    return out;
}

std::unique_ptr<Scene> make(const std::string& name)
{
    if (name == "eyes") return make_eyes_scene();
    if (name == "flask") return make_flask_scene();
    if (name == "bars") return make_bars_scene();
    if (name == "ridges") return make_ridges_scene();
    if (name == "scope") return make_scope_scene();
    if (name == "stars") return make_starfield_scene();
    if (name == "vu") return make_vu_meter_scene();
    if (name == "db") return make_db_meter_scene();
    return nullptr;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 5) {
        std::puts("usage: preview eyes|flask|bars|ridges|scope|stars|vu|db <seconds> <fps> <out.rgb> [mono 44.1 kHz wav] [sensitivity 1-10]");
        return 1;
    }
    auto scene = make(argv[1]);
    if (!scene) return 1;
    const float seconds = std::atof(argv[2]);
    const int fps       = std::atoi(argv[3]);
    const auto audio    = argc > 5 ? read_wav(argv[5]) : test_track(seconds);
    FILE* file          = std::fopen(argv[4], "wb");
    if (!file) return 1;

    Spectrum spectrum;
    AudioAnalyzer analyzer;
    analyzer.setSensitivity(argc > 6 ? std::atoi(argv[6]) : 5);
    constexpr int Rows = 32;
    std::vector<uint16_t> pixels(ScreenSize * Rows);
    std::vector<uint8_t> rgb(ScreenSize * ScreenSize * 3);
    std::size_t position = 0;
    double draw_time     = 0;
    int frames           = 0;
    int histogram[10]{};  // loudness distribution after the first 10 seconds
    for (; frames < int(seconds * fps); ++frames) {
        while (position + Hop <= audio.size() && position < std::size_t((frames + 1.0) / fps * Rate)) {
            spectrum.push(&audio[position]);
            position += Hop;
            analyzer.update(spectrum.bands, spectrum.raw, spectrum.rms, spectrum.wave, spectrum.rms, 108.0f, float(Hop) / Rate);
        }
        if (frames > 10 * fps) {
            const float l = analyzer.features().level;
            ++histogram[std::min(9, int(l * 10))];
        }
        const auto start = std::chrono::steady_clock::now();
        scene->update(analyzer.features(), 1.0f / fps);
        for (int y = 0; y < ScreenSize; y += Rows) {
            Strip strip(pixels.data(), y, std::min(Rows, ScreenSize - y));
            scene->draw(strip);
            for (int r = y; r < strip.bottom(); ++r) {
                for (int x = 0; x < ScreenSize; ++x) {
                    const uint16_t p = strip.row(r)[x];
                    const float dx = x + 0.5f - Center, dy = r + 0.5f - Center;
                    const bool visible = dx * dx + dy * dy < Center * Center;  // round glass
                    uint8_t* o         = &rgb[(r * ScreenSize + x) * 3];
                    o[0] = visible ? (p >> 11) * 255 / 31 : 40;
                    o[1] = visible ? ((p >> 5) & 63) * 255 / 63 : 40;
                    o[2] = visible ? (p & 31) * 255 / 31 : 44;
                }
            }
        }
        draw_time += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::fwrite(rgb.data(), 1, rgb.size(), file);
    }
    std::fclose(file);
    std::fprintf(stderr, "%s: %.2f ms per frame, %u beats, level %.2f\n", argv[1], draw_time / frames,
                 unsigned(analyzer.features().beats), analyzer.features().level);
    std::fprintf(stderr, "level 0..1:");
    for (const int count : histogram) std::fprintf(stderr, " %d%%", count * 100 / std::max(1, frames - 10 * fps));
    std::fprintf(stderr, "\n");
}
