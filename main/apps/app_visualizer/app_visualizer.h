#pragma once
#include "engine/audio_features.h"
#include "view/scene_player.h"
#include "view/spectrum_view.h"
#include <apps/common/key_manager/key_manager.h>
#include <hal/hal.h>
#include <mooncake.h>
#include <memory>

/**
 * @brief Audio visualizer. A and B switch between the visualizations, holding both returns to the launcher.
 *
 */
class AppVisualizer : public mooncake::AppAbility {
public:
    AppVisualizer();

    void onCreate() override;
    void onOpen() override;
    void onRunning() override;
    void onClose() override;

private:
    void show(int mode);
    bool updateAdjustment(input::KeyEvent event);  // true while A and B change a value instead of the mode
    void showSensitivity();
    void finishAdjustment();

    std::unique_ptr<input::KeyManager> _key_manager;
    std::unique_ptr<view::SpectrumView> _spectrum;
    std::unique_ptr<view::ScenePlayer> _player;
    viz::AudioAnalyzer _analyzer;
    Hal::ButtonConfig _button_config;
    int _mode              = 0;
    int _saved_mode        = 0;
    uint32_t _sequence     = 0;
    uint32_t _last_audio_ms = 0;
    bool _adjusting           = false;
    int _calibration          = 0;  // of the dB meter, in dB
    int _sensitivity          = 5;  // of all other visualizations, 1 to 10
    uint32_t _adjusted_at     = 0;
    uint32_t _touch_since         = 0;
    bool _touch_used              = true;  // ignore the tap that opened the app
};
