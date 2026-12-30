// Plays an animated GIF in an endless loop on its own task.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mooncake_ui/render/codecs.h>
#include <mooncake_ui/render/owned_surface.h>
#include "utils/config_ap/config_ap.h"
#include "badge_gif_scaler.h"

namespace badge {

class GifPlayback {
public:
    GifPlayback() = default;
    ~GifPlayback();

    GifPlayback(const GifPlayback&)            = delete;
    GifPlayback& operator=(const GifPlayback&) = delete;

    // Opens the file and shows it from the first frame. The display belongs to the player until stop().
    bool start(const std::string& path, const config_ap::ImageView& view);
    void stop();  // keeps the last frame for snapshot()
    bool resume();
    void close();
    bool isOpen() const
    {
        return _player.Valid();
    }

    // Copies what is on the screen into a surface, to draw a dialog on top. Only while stopped.
    bool snapshot(mcui::render::OwnedSurface& target, mcui::render::PixelFormat format);

private:
    static constexpr int StripRows = 16;

    bool open_player(bool with_backup);
    bool next_frame();
    void show_frame(const mcui::render::Rect& dirty);
    void run();

    mcui::render::GifPlayer _player;
    mcui::render::GifFrameInfo _frame{};
    GifScaler _scaler;
    config_ap::ImageView _view;
    std::unique_ptr<FILE, int (*)(FILE*)> _file{nullptr, nullptr};
    uint8_t* _data = nullptr;  // whole file in PSRAM, if it fits
    std::size_t _size = 0, _position = 0;
    uint16_t* _strip = nullptr;
    SemaphoreHandle_t _stopped = nullptr;
    std::atomic_bool _running{false};
    bool _task_alive     = false;
    bool _with_backup    = false;
    bool _still          = false;  // a GIF with a single frame
};

}  // namespace badge
