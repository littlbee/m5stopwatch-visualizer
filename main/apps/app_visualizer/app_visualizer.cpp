#include "app_visualizer.h"
#include <icon_fft.h>
#include <hal/utils/settings/settings.h>
#include <mooncake_log.h>
#include <algorithm>
#include <array>

namespace {

struct Mode {
    const char* name;
    std::unique_ptr<viz::Scene> (*make)();  // nullptr = the original FFT graphic
};

// The order of the A/B buttons. Reorder or remove lines to change the selection.
constexpr std::array Modes{
    Mode{"Spectrum", nullptr},
    Mode{"Eyes", viz::make_eyes_scene},
    Mode{"Flask", viz::make_flask_scene},
    Mode{"Bars", viz::make_bars_scene},
    Mode{"Ridges", viz::make_ridges_scene},
    Mode{"Scope", viz::make_scope_scene},
    Mode{"Starfield", viz::make_starfield_scene},
    Mode{"VU meter", viz::make_vu_meter_scene},
    Mode{"dB meter", viz::make_db_meter_scene},
};
constexpr int ModeCount = Modes.size();

constexpr const char* SettingsNamespace = "visualizer";
constexpr const char* ModeKey           = "mode";
constexpr const char* CalibrationKey    = "db_offset";
constexpr const char* SensitivityKey    = "sensitivity";

// Estimated from typical part data: sound level that reaches full scale at the highest microphone gain.
// Every watch differs, the calibration of the dB meter corrects the rest.
constexpr float FullScaleSpl          = 99.0f;
constexpr int MaxCalibration          = 40;
constexpr int MaxSensitivity          = 10;
constexpr uint32_t AdjustHoldMs       = 2000;
constexpr uint32_t SensitivityQuietMs = 6000;
constexpr uint32_t CalibrationQuietMs = 15000;

static_assert(viz::BandCount == Hal::AudioSpectrumFrame::bandCount);
static_assert(viz::WaveCount == Hal::AudioSpectrumFrame::waveCount);

bool isDbMeter(int mode)
{
    return Modes[mode].make == viz::make_db_meter_scene;
}

}  // namespace

AppVisualizer::AppVisualizer()
{
    setAppInfo().name = "Visualizer";
    setAppInfo().icon = const_cast<mcui::render::SurfaceView*>(&stopwatch_assets::icon_fft);
}

void AppVisualizer::onCreate()
{
    mclog::tagInfo(getAppInfo().name, "on create");
}

void AppVisualizer::onOpen()
{
    mclog::tagInfo(getAppInfo().name, "on open");
    auto& hal = GetHAL();

    // The button beep would show up in the picture, so mute it while this app is open.
    _button_config    = hal.getButtonConfig();
    auto quiet        = _button_config;
    quiet.sfxEnabled  = false;
    hal.setButtonConfig(quiet);

    _key_manager   = std::make_unique<input::KeyManager>();
    _analyzer      = {};
    _sequence      = hal.getAudioSpectrum().sequence;
    _last_audio_ms = hal.millis();
    {
        Settings settings(SettingsNamespace, false);
        _saved_mode  = settings.GetInt(ModeKey, 0);
        _calibration = std::clamp<int>(settings.GetInt(CalibrationKey, 0), -MaxCalibration, MaxCalibration);
        _sensitivity = std::clamp<int>(settings.GetInt(SensitivityKey, 5), 1, MaxSensitivity);
    }
    _analyzer.setSensitivity(_sensitivity);
    show(_saved_mode >= 0 && _saved_mode < ModeCount ? _saved_mode : 0);
}

void AppVisualizer::onRunning()
{
    const auto event = _key_manager->update();
    if (event == input::KeyEvent::GoHome) {
        close();
        return;
    }
    if (updateAdjustment(event)) {
        // A and B change the calibration or sensitivity for the moment.
    } else if (event == input::KeyEvent::GoPrevious) {
        show((_mode + ModeCount - 1) % ModeCount);
    } else if (event == input::KeyEvent::GoNext) {
        show((_mode + 1) % ModeCount);
    }

    auto& hal = GetHAL();
    hal.updateAudioSpectrum();
    const auto& frame = hal.getAudioSpectrum();
    if (_spectrum) {
        auto bands = frame.bands;
        for (auto& band : bands) band = _analyzer.boost(std::clamp(band, 0.0f, 1.0f));
        _spectrum->update(bands);
    }
    if (frame.sequence != _sequence) {
        const auto now = hal.millis();
        _analyzer.update(frame.bands, frame.rawBands, frame.rms, frame.wave, frame.weightedRms,
                         FullScaleSpl + _calibration, (now - _last_audio_ms) * 0.001f);
        _sequence      = frame.sequence;
        _last_audio_ms = now;
        if (_player) {
            auto features        = _analyzer.features();
            features.calibrating = _adjusting;
            features.calibration = _calibration;
            _player->setAudio(features);
        }
    }
}

// Holding the screen opens the calibration in the dB meter and the sensitivity everywhere else.
bool AppVisualizer::updateAdjustment(input::KeyEvent event)
{
    const auto now      = GetHAL().millis();
    const bool touching = GetHAL().getTouchPoint().num > 0;
    if (!touching) {
        _touch_since = now;
        _touch_used  = false;
    }
    const bool held = touching && !_touch_used && now - _touch_since >= AdjustHoldMs;
    if (held) _touch_used = true;

    if (!_adjusting) {
        if (held) {
            _adjusting   = true;
            _adjusted_at = now;
            showSensitivity();
        }
        return false;
    }
    const bool meter = isDbMeter(_mode);
    if (event == input::KeyEvent::GoPrevious || event == input::KeyEvent::GoNext) {
        const int step = event == input::KeyEvent::GoNext ? 1 : -1;
        if (meter) {
            _calibration = std::clamp(_calibration + step, -MaxCalibration, MaxCalibration);
        } else {
            _sensitivity = std::clamp(_sensitivity + step, 1, MaxSensitivity);
            _analyzer.setSensitivity(_sensitivity);
            showSensitivity();
        }
        _adjusted_at = now;
    }
    if (held || now - _adjusted_at >= (meter ? CalibrationQuietMs : SensitivityQuietMs)) {
        finishAdjustment();
    }
    return true;
}

void AppVisualizer::showSensitivity()
{
    const int value = _adjusting && !isDbMeter(_mode) ? _sensitivity : 0;
    if (_player) _player->showSensitivity(value);
    if (_spectrum) _spectrum->showSensitivity(value);
}

void AppVisualizer::finishAdjustment()
{
    if (!_adjusting) return;
    _adjusting = false;
    showSensitivity();
    Settings settings(SettingsNamespace, true);
    settings.SetInt(CalibrationKey, _calibration);
    settings.SetInt(SensitivityKey, _sensitivity);
}

void AppVisualizer::onClose()
{
    mclog::tagInfo(getAppInfo().name, "on close");
    finishAdjustment();
    _player.reset();
    _spectrum.reset();
    _key_manager.reset();
    GetHAL().setButtonConfig(_button_config);

    if (_mode != _saved_mode) {
        Settings settings(SettingsNamespace, true);
        settings.SetInt(ModeKey, _mode);
    }
}

void AppVisualizer::show(int mode)
{
    mclog::tagInfo(getAppInfo().name, "show {}", Modes[mode].name);
    // Only one of the two may own the display, so stop the old one before starting the new one.
    _player.reset();
    _spectrum.reset();
    _mode = mode;
    if (Modes[mode].make) {
        _player = std::make_unique<view::ScenePlayer>(Modes[mode].make());
        _player->setAudio(_analyzer.features());
    } else {
        _spectrum = std::make_unique<view::SpectrumView>();
    }
}
