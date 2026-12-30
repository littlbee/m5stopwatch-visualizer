#include "badge_gif.h"
#include "hal.h"
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/task.h>
#include <mooncake_log.h>
#include <algorithm>
#include <cstdio>

using namespace mcui::render;

namespace badge {
namespace {

constexpr std::string_view Tag = "Badge-GIF";

class GifAllocator final : public IAllocator {
public:
    void* Allocate(const AllocRequest& request) override
    {
        const auto alignment = std::max(request.alignment, sizeof(void*));
        // The decoder state is small and used for every pixel, so it goes to the fast internal RAM.
        if (request.domain == MemoryDomain::kDefault) {
            if (void* fast = heap_caps_aligned_alloc(alignment, request.bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) {
                return fast;
            }
        }
        return heap_caps_aligned_alloc(alignment, request.bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    void Deallocate(void* ptr, const AllocRequest&) override
    {
        heap_caps_free(ptr);
    }
};

GifAllocator allocator;

uint16_t swap(uint16_t p)
{
    return uint16_t((p << 8) | (p >> 8));
}

}  // namespace

GifPlayback::~GifPlayback()
{
    close();
}

bool GifPlayback::open_player(bool with_backup)
{
    _player.Close();
    _position = 0;
    ReadStream stream;
    if (_data) {
        stream = {
            .read = +[](void* self, uint8_t* out, std::size_t bytes) -> int32_t {
                auto& gif = *static_cast<GifPlayback*>(self);
                bytes     = std::min(bytes, gif._size - gif._position);
                std::copy_n(gif._data + gif._position, bytes, out);
                gif._position += bytes;
                return int32_t(bytes);
            },
            .seek = +[](void* self, std::size_t offset) {
                auto& gif = *static_cast<GifPlayback*>(self);
                if (offset > gif._size) return false;
                gif._position = offset;
                return true;
            },
            .user_data = this,
        };
    } else {
        if (std::fseek(_file.get(), 0, SEEK_SET) != 0) return false;
        stream = {
            .read = +[](void* file, uint8_t* out, std::size_t bytes) -> int32_t {
                const auto count = std::fread(out, 1, bytes, static_cast<FILE*>(file));
                return std::ferror(static_cast<FILE*>(file)) ? -1 : int32_t(count);
            },
            .seek = +[](void* file, std::size_t offset) {
                return std::fseek(static_cast<FILE*>(file), long(offset), SEEK_SET) == 0;
            },
            .user_data = _file.get(),
        };
    }
    _with_backup      = with_backup;
    const auto status = _player.Open(allocator, stream,
                                     {.format                 = PixelFormat::kRgb565,
                                      .canvas_domain          = MemoryDomain::kPsramRequired,
                                      .enable_disposal_backup = with_backup,
                                      .clear_color            = Color::FromHex(_view.background)});
    if (status != CodecStatus::kOk) {
        mclog::tagError(Tag, "cannot open GIF, status {}", int(status));
        return false;
    }
    return true;
}

bool GifPlayback::start(const std::string& path, const config_ap::ImageView& view)
{
    close();
    _view = view;
    _file = {std::fopen(path.c_str(), "rb"), std::fclose};
    if (!_file) return false;
    std::fseek(_file.get(), 0, SEEK_END);
    const long size = std::ftell(_file.get());
    std::rewind(_file.get());
    if (size <= 0) return false;
    _size = std::size_t(size);

    // Reading from PSRAM is much faster than from flash. Leave room for the decoded picture.
    constexpr std::size_t Reserve = 3500 * 1024;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) > _size + Reserve) {
        _data = static_cast<uint8_t*>(heap_caps_malloc(_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (_data) {
        if (std::fread(_data, 1, _size, _file.get()) != _size) {
            close();
            return false;
        }
        _file.reset();
    }
    _strip = static_cast<uint16_t*>(heap_caps_malloc_prefer(GifScaler::Size * StripRows * sizeof(uint16_t), 2,
                                                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT,
                                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!_strip || !open_player(false)) {
        close();
        return false;
    }
    const auto& info = _player.Info();
    const auto bg    = _view.background;
    _scaler.setup(info.width, info.height, _view.scale, _view.x, _view.y,
                  uint16_t(((bg >> 8) & 0xF800) | ((bg >> 5) & 0x07E0) | ((bg >> 3) & 0x001F)));
    _still = false;
    _frame = {};
    // Decode the first frame here, so a broken file is reported right away.
    if (!next_frame()) {
        close();
        return false;
    }
    mclog::tagInfo(Tag, "{}: {}x{}, {} KB {}", path, info.width, info.height, _size / 1024,
                   _data ? "in PSRAM" : "streamed from flash");
    return resume();
}

bool GifPlayback::resume()
{
    if (!isOpen() || _task_alive) return false;
    if (!_stopped) _stopped = xSemaphoreCreateBinary();
    if (!_stopped) return false;
    _running    = true;
    _task_alive = xTaskCreatePinnedToCore([](void* self) { static_cast<GifPlayback*>(self)->run(); }, "gif", 6144,
                                          this, 1, nullptr, 1 - xPortGetCoreID()) == pdPASS;
    if (!_task_alive) mclog::tagError(Tag, "cannot start the player task");
    return _task_alive;
}

void GifPlayback::stop()
{
    if (!_task_alive) return;
    _running = false;
    xSemaphoreTake(_stopped, portMAX_DELAY);
    _task_alive = false;
}

void GifPlayback::close()
{
    stop();
    _player.Close();
    _file.reset();
    heap_caps_free(_data);
    heap_caps_free(_strip);
    _data  = nullptr;
    _strip = nullptr;
    if (_stopped) vSemaphoreDelete(_stopped);
    _stopped = nullptr;
}

bool GifPlayback::next_frame()
{
    for (int attempt = 0; attempt < 3; ++attempt) {
        const auto status = _player.Step(&_frame);
        if (status == GifStepStatus::kFrameReady) return true;
        if (status == GifStepStatus::kUnsupportedFormat && !_with_backup) {
            // This GIF restores earlier frames, which needs a second buffer.
            if (!open_player(true)) return false;
            continue;
        }
        // End of the animation. A damaged end is treated the same way: play the good frames again.
        _still = status == GifStepStatus::kEndOfStream && _frame.frame_index == 0;
        if (_player.Rewind() != CodecStatus::kOk) return false;
    }
    return false;
}

void GifPlayback::show_frame(const Rect& dirty)
{
    int first = 0, last = 0;
    _scaler.affected_rows(dirty.y, dirty.y + dirty.height, first, last);
    if (first >= last) return;
    _scaler.forget();
    const auto image   = _player.View();
    const auto* pixels = reinterpret_cast<const uint16_t*>(image.RowBytes(0));
    const int stride   = image.stride_bytes / 2;

    auto& hal     = GetHAL();
    auto& display = hal.getDisplay();
    hal.beginDisplayFrame();
    for (int top = first; top < last; top += StripRows) {
        const int rows = std::min(StripRows, last - top);
        for (int y = 0; y < rows; ++y) _scaler.render_row(pixels, stride, top + y, _strip + y * GifScaler::Size);
        std::transform(_strip, _strip + rows * GifScaler::Size, _strip, swap);
        display.pushImage(0, top, GifScaler::Size, rows, reinterpret_cast<const lgfx::swap565_t*>(_strip));
    }
    hal.presentDisplayFrame();
}

bool GifPlayback::snapshot(OwnedSurface& target, PixelFormat format)
{
    if (!isOpen() || _task_alive) return false;
    if (format != PixelFormat::kRgb565 && format != PixelFormat::kRgb565Swapped) return false;
    if (target.Create(allocator, GifScaler::Size, GifScaler::Size, format, MemoryDomain::kPsramRequired) !=
        RenderStatus::kOk) {
        return false;
    }
    const auto image   = _player.View();
    const auto* pixels = reinterpret_cast<const uint16_t*>(image.RowBytes(0));
    const int stride   = image.stride_bytes / 2;
    auto surface = target.MutableSurface();
    _scaler.forget();
    for (int y = 0; y < GifScaler::Size; ++y) {
        auto* row = reinterpret_cast<uint16_t*>(surface.RowBytes(y));
        _scaler.render_row(pixels, stride, y, row);
        if (format == PixelFormat::kRgb565Swapped) std::transform(row, row + GifScaler::Size, row, swap);
    }
    target.MarkDirty();
    return true;
}

void GifPlayback::run()
{
    int64_t due = esp_timer_get_time();
    // Repaint everything first, something else may have been on the screen.
    Rect dirty{0, -4096, 0, 16384};
    while (_running) {
        show_frame(dirty);
        // Browsers play very short delays at 10 frames per second, and many GIFs rely on that.
        const uint32_t delay_ms = _frame.delay_ms <= 10 ? 100 : _frame.delay_ms;
        due                     = std::max(due + int64_t(delay_ms) * 1000, esp_timer_get_time() - 50000);
        // Decode ahead, then wait until it is time to show the frame.
        if (!_still) {
            if (!next_frame()) {
                mclog::tagError(Tag, "playback stopped, the file is damaged");
                break;
            }
            dirty = _frame.dirty_rect;
        }
        if (_still) {
            while (_running) vTaskDelay(pdMS_TO_TICKS(20));
            break;
        }
        do {
            const int64_t wait_ms = (due - esp_timer_get_time()) / 1000;
            vTaskDelay(pdMS_TO_TICKS(std::clamp<int64_t>(wait_ms, 1, 20)));
        } while (_running && esp_timer_get_time() < due);
    }
    xSemaphoreGive(_stopped);
    vTaskDelete(nullptr);
}

}  // namespace badge
