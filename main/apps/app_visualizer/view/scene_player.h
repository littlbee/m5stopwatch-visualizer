#pragma once
#include "../engine/scene.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace view {

// Plays one scene. Two tasks, one per CPU core, share the strips of a frame. The app keeps reading the
// microphone and the buttons in the main loop. The player owns the display until it is destroyed.
class ScenePlayer {
public:
    explicit ScenePlayer(std::unique_ptr<viz::Scene> scene);
    ~ScenePlayer();

    ScenePlayer(const ScenePlayer&)            = delete;
    ScenePlayer& operator=(const ScenePlayer&) = delete;

    void setAudio(const viz::AudioFeatures& audio);
    void showSensitivity(int value)  // 0 = hide
    {
        _sensitivity = value;
    }

private:
    static constexpr int Rows           = 24;
    static constexpr int StripCount     = (viz::ScreenSize + Rows - 1) / Rows;
    static constexpr uint32_t FrameMs   = 33;
    static constexpr uint32_t StackSize = 6144;

    void run();
    void help();
    void draw_strips(uint16_t* pixels);
    static void draw_sensitivity(viz::Strip& strip, int value);

    std::unique_ptr<viz::Scene> _scene;
    std::array<uint16_t*, 2> _pixels{};
    viz::AudioFeatures _audio;
    SemaphoreHandle_t _audio_mutex   = nullptr;
    SemaphoreHandle_t _display_mutex = nullptr;
    SemaphoreHandle_t _helper_done   = nullptr;
    SemaphoreHandle_t _stopped       = nullptr;
    TaskHandle_t _helper             = nullptr;
    bool _started                    = false;
    std::atomic_int _next_strip{StripCount};
    std::atomic_int _sensitivity{0};
    std::atomic_bool _running{false};
    std::atomic_bool _helper_quit{false};
};

}  // namespace view
