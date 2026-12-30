/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "hal.h"
#include "badge_gif.h"
#include "badge_image.h"
#include "utils/config_ap/config_ap.h"

#include <esp_heap_caps.h>
#include <esp_vfs_fat.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

#include <mooncake_log.h>

static const std::string_view _tag = "HAL-Badge";

namespace {

constexpr const char* _badge_dir            = "/spiflash/badge";
constexpr const char* _active_slot_file     = "/spiflash/badge/active_slot.txt";
constexpr std::size_t _max_badge_slot_count = 12;
constexpr std::string_view _image_extensions[]{"jpg", "jpeg", "gif"};
constexpr std::string_view _view_extension{"cfg"};       // zoom and position of a GIF
constexpr std::string_view _thumbnail_extension{"thb"};  // small JPEG for the upload page
constexpr int _max_gif_pixels = 800 * 800;

using namespace mcui::render;

class BadgeAllocator final : public IAllocator {
public:
    void* Allocate(const AllocRequest& request) override
    {
        const auto alignment = std::max(request.alignment, sizeof(void*));
        return heap_caps_aligned_alloc(alignment, request.bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }

    void Deallocate(void* ptr, const AllocRequest&) override
    {
        heap_caps_free(ptr);
    }
};

BadgeAllocator badge_allocator;

std::string slot_image_path(std::size_t slot, std::string_view extension)
{
    char path[96] = {};
    snprintf(path, sizeof(path), "%s/slot_%u.%.*s", _badge_dir, static_cast<unsigned>(slot),
             static_cast<int>(extension.size()), extension.data());
    return std::string(path);
}

bool ensure_badge_dir()
{
    if (mkdir(_badge_dir, 0775) == 0 || errno == EEXIST) {
        return true;
    }

    mclog::tagError(_tag, "failed to create badge dir: {}, errno={}", _badge_dir, errno);
    return false;
}

bool write_text_file(const std::string& path, std::string_view text)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (file == nullptr) {
        mclog::tagError(_tag, "failed to open file for write: {}", path);
        return false;
    }

    const size_t written = fwrite(text.data(), 1, text.size(), file);
    fclose(file);
    if (written != text.size()) {
        mclog::tagError(_tag, "failed to write file: {}", path);
        return false;
    }

    return true;
}

// Streams an upload into a file. A half finished file is removed again.
bool write_upload(const std::string& path, const badge::config_ap::UploadRequest& request,
                  const badge::config_ap::UploadReader& read)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (file == nullptr) {
        mclog::tagError(_tag, "failed to open file for write: {}", path);
        return false;
    }

    constexpr std::size_t chunk_bytes = 16 * 1024;
    std::vector<uint8_t> chunk(chunk_bytes);
    std::size_t total = 0;
    bool ok           = true;
    while (ok && total < request.size) {
        // Fill the chunk first: many small writes are slow on flash.
        std::size_t filled = 0;
        while (filled < chunk.size() && total + filled < request.size) {
            const int bytes = read(chunk.data() + filled, chunk.size() - filled);
            if (bytes <= 0) {
                ok = false;
                break;
            }
            filled += static_cast<std::size_t>(bytes);
        }
        ok = ok && fwrite(chunk.data(), 1, filled, file) == filled;
        total += filled;
    }
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        mclog::tagError(_tag, "failed to write file: {}", path);
        unlink(path.c_str());
    }
    return ok;
}

std::string read_text_file(const std::string& path)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return {};
    }

    char buffer[96]   = {};
    const size_t size = fread(buffer, 1, sizeof(buffer) - 1, file);
    fclose(file);

    std::string text(buffer, size);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

std::size_t read_active_slot()
{
    const std::string text = read_text_file(_active_slot_file);
    if (text.empty()) {
        return 0;
    }

    const unsigned long slot = strtoul(text.c_str(), nullptr, 10);
    if (slot >= _max_badge_slot_count) {
        mclog::tagWarn(_tag, "invalid active badge slot: {}", slot);
        return 0;
    }

    return static_cast<std::size_t>(slot);
}

std::string find_slot_image(std::size_t slot)
{
    for (const auto extension : _image_extensions) {
        std::string path = slot_image_path(slot, extension);
        if (access(path.c_str(), R_OK) == 0) {
            return path;
        }
    }

    return {};
}

std::size_t file_size(const std::string& path)
{
    struct stat info{};
    return stat(path.c_str(), &info) == 0 ? static_cast<std::size_t>(info.st_size) : 0;
}

std::size_t free_storage()
{
    uint64_t total = 0, available = 0;
    return esp_vfs_fat_info("/spiflash", &total, &available) == ESP_OK ? static_cast<std::size_t>(available) : 0;
}

bool is_gif(const std::string& path)
{
    return path.ends_with(".gif");
}

badge::config_ap::ImageView read_view(std::size_t slot)
{
    badge::config_ap::ImageView view;
    const std::string text = read_text_file(slot_image_path(slot, _view_extension));
    unsigned background    = 0;
    if (sscanf(text.c_str(), "%f %f %f %x", &view.scale, &view.x, &view.y, &background) == 4) {
        view.background = background;
    }
    return view;
}

bool is_slot_available(std::size_t slot)
{
    return !find_slot_image(slot).empty();
}

bool persist_active_slot(std::size_t slot)
{
    if (slot >= _max_badge_slot_count) {
        return false;
    }

    return write_text_file(_active_slot_file, std::to_string(slot));
}

bool clear_active_slot()
{
    if (unlink(_active_slot_file) == 0 || errno == ENOENT) {
        return true;
    }
    return false;
}

std::size_t find_first_available_slot()
{
    for (std::size_t slot = 0; slot < _max_badge_slot_count; ++slot) {
        if (is_slot_available(slot)) {
            return slot;
        }
    }

    return _max_badge_slot_count;
}

bool load_badge_slot(OwnedSurface& image, badge::GifPlayback& animation, PixelFormat format, std::size_t slot)
{
    const std::string path = find_slot_image(slot);
    if (path.empty()) return false;
    animation.close();
    if (is_gif(path)) {
        image.Destroy();
        if (!animation.start(path, read_view(slot))) {
            mclog::tagWarn(_tag, "could not play GIF in slot {}", slot);
            return false;
        }
        persist_active_slot(slot);
        return true;
    }

    const std::unique_ptr<FILE, decltype(&fclose)> file(fopen(path.c_str(), "rb"), fclose);
    if (!file) return false;

    const ReadStream stream{
        .read = +[](void* source, uint8_t* dst, std::size_t size) -> int32_t {
            auto* input      = static_cast<FILE*>(source);
            const auto bytes = fread(dst, 1, size, input);
            return ferror(input) ? -1 : static_cast<int32_t>(bytes);
        },
        .user_data = file.get(),
    };
    ImageInfo info{};
    if (ProbeJpegHeader(stream, info) != CodecStatus::kOk || std::fseek(file.get(), 0, SEEK_SET) != 0) {
        mclog::tagWarn(_tag, "invalid badge image header, slot={}", slot);
        return false;
    }

    const auto crop = badge::visible_image(info.width, info.height);
    OwnedSurface candidate;
    if (candidate.Create(badge_allocator, crop.width, crop.height, format, MemoryDomain::kPsramRequired) !=
        RenderStatus::kOk) {
        return false;
    }

    const auto scratch_bytes = JpegStreamDecoderScratchBytes(info.width);
    const std::unique_ptr<void, decltype(&heap_caps_free)> scratch(
        heap_caps_malloc(scratch_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT), heap_caps_free);
    if (!scratch) return false;
    const auto status = badge::decode_jpeg(stream, {scratch.get(), scratch_bytes}, candidate.MutableSurface(), crop);
    if (status != CodecStatus::kOk) {
        mclog::tagWarn(_tag, "could not decode badge slot {}, status={}", slot, static_cast<int>(status));
        return false;
    }
    image = std::move(candidate);
    persist_active_slot(slot);
    mclog::tagInfo(_tag, "load badge image from {}, slot={}", path, slot);
    return true;
}

badge::config_ap::BadgeState make_badge_state()
{
    badge::config_ap::BadgeState state;
    state.slotCount  = _max_badge_slot_count;
    state.activeSlot = read_active_slot();
    state.freeBytes  = free_storage();
    state.slots.reserve(_max_badge_slot_count);

    for (std::size_t slot = 0; slot < _max_badge_slot_count; ++slot) {
        const std::string path = find_slot_image(slot);
        const bool has_image   = !path.empty();
        state.slots.push_back({
            .slot       = slot,
            .hasImage   = has_image,
            .isActive   = has_image && slot == state.activeSlot,
            .isAnimated = is_gif(path),
            .size       = has_image ? file_size(path) : 0,
        });
    }

    return state;
}

bool get_badge_image(std::size_t slot, std::string& path, std::string& mime, std::string& message)
{
    path = slot < _max_badge_slot_count ? find_slot_image(slot) : std::string{};
    if (path.empty()) {
        message = "badge image not found";
        return false;
    }
    mime = is_gif(path) ? "image/gif" : "image/jpeg";

    const std::string thumbnail = slot_image_path(slot, _thumbnail_extension);
    if (access(thumbnail.c_str(), R_OK) == 0) {
        path = thumbnail;
        mime = "image/jpeg";
    }
    return true;
}

bool set_active_badge_slot(std::size_t slot, std::string& message)
{
    if (slot >= _max_badge_slot_count) {
        message = "invalid badge slot";
        return false;
    }
    if (!is_slot_available(slot)) {
        message = "badge image not found";
        return false;
    }
    if (!persist_active_slot(slot)) {
        message = "failed to update active slot";
        return false;
    }

    message = "active slot updated";
    return true;
}

bool delete_badge_slot(std::size_t slot, std::string& message)
{
    if (slot >= _max_badge_slot_count) {
        message = "invalid badge slot";
        return false;
    }

    bool deleted = false;
    for (const auto extension : _image_extensions) {
        const std::string path = slot_image_path(slot, extension);
        if (unlink(path.c_str()) == 0) {
            deleted = true;
        }
    }

    unlink(slot_image_path(slot, _view_extension).c_str());
    unlink(slot_image_path(slot, _thumbnail_extension).c_str());

    if (!deleted) {
        message = "badge image not found";
        return false;
    }

    if (read_active_slot() == slot) {
        const std::size_t next_slot = find_first_available_slot();
        if (next_slot < _max_badge_slot_count) {
            persist_active_slot(next_slot);
        } else {
            clear_active_slot();
        }
    }

    message = "badge image deleted";
    return true;
}

// Reads the header of a stored upload, so a file that cannot be shown never replaces a good one.
bool check_upload(const std::string& path, bool gif, std::string& message)
{
    const std::unique_ptr<FILE, decltype(&fclose)> file(fopen(path.c_str(), "rb"), fclose);
    std::array<uint8_t, 16> head{};
    const std::size_t bytes = file ? fread(head.data(), 1, head.size(), file.get()) : 0;
    if (gif) {
        const std::string_view magic(reinterpret_cast<const char*>(head.data()), 6);
        const int width  = head[6] | (head[7] << 8);
        const int height = head[8] | (head[9] << 8);
        if (bytes < 13 || (magic != "GIF87a" && magic != "GIF89a") || width == 0 || height == 0) {
            message = "this is not a valid GIF";
            return false;
        }
        if (width * height > _max_gif_pixels) {
            message = "GIF is too large, resize it to 800x800 pixels or less";
            return false;
        }
        return true;
    }

    if (bytes == 0) {
        message = "failed to read the stored image";
        return false;
    }
    rewind(file.get());
    const ReadStream stream{
        .read = +[](void* source, uint8_t* dst, std::size_t size) -> int32_t {
            return static_cast<int32_t>(fread(dst, 1, size, static_cast<FILE*>(source)));
        },
        .user_data = file.get(),
    };
    ImageInfo info{};
    if (ProbeJpegHeader(stream, info) != CodecStatus::kOk) {
        message = "only baseline JPEG images are supported";
        return false;
    }
    return true;
}

bool replace_file(const std::string& from, const std::string& to)
{
    if (unlink(to.c_str()) != 0 && errno != ENOENT) return false;
    return rename(from.c_str(), to.c_str()) == 0;
}

bool save_badge_upload(const badge::config_ap::UploadRequest& request, const badge::config_ap::UploadReader& read,
                       std::string& message)
{
    using badge::config_ap::UploadKind;
    if (request.slot >= _max_badge_slot_count) {
        message = "invalid badge slot";
        return false;
    }
    if (request.size == 0) {
        message = "empty upload body";
        return false;
    }
    if (!ensure_badge_dir()) {
        message = "failed to create badge directory";
        return false;
    }
    const std::size_t available = free_storage();
    if (request.size + 32 * 1024 > available) {
        message = "not enough storage: " + std::to_string(request.size / 1024) + " KB needed, " +
                  std::to_string(available / 1024) + " KB free. Delete another image first";
        return false;
    }

    const bool gif              = request.kind == UploadKind::Gif;
    const std::string temp_path = slot_image_path(request.slot, "tmp");
    if (!write_upload(temp_path, request, read)) {
        message = "failed to store image";
        return false;
    }
    if (request.kind == UploadKind::Thumbnail) {
        const bool stored = is_slot_available(request.slot) &&
                            replace_file(temp_path, slot_image_path(request.slot, _thumbnail_extension));
        if (!stored) unlink(temp_path.c_str());
        message = stored ? "thumbnail stored" : "failed to store thumbnail";
        return stored;
    }
    if (!check_upload(temp_path, gif, message)) {
        unlink(temp_path.c_str());
        return false;
    }

    // The slot may hold a file of the other type, so clear all of them.
    for (const auto extension : _image_extensions) unlink(slot_image_path(request.slot, extension).c_str());
    unlink(slot_image_path(request.slot, _thumbnail_extension).c_str());
    unlink(slot_image_path(request.slot, _view_extension).c_str());
    if (gif) {
        char view[96] = {};
        snprintf(view, sizeof(view), "%.5f %.3f %.3f %06x", request.view.scale, request.view.x, request.view.y,
                 static_cast<unsigned>(request.view.background));
        write_text_file(slot_image_path(request.slot, _view_extension), view);
    }
    const std::string final_path = slot_image_path(request.slot, gif ? "gif" : "jpg");
    if (!replace_file(temp_path, final_path)) {
        unlink(temp_path.c_str());
        message = "failed to finalize image";
        return false;
    }

    if (!persist_active_slot(request.slot)) {
        message = "failed to store active slot";
        return false;
    }

    mclog::tagInfo(_tag, "badge image saved, slot={}, path={}", request.slot, final_path);
    message = "upload success";
    return true;
}

}  // namespace

bool Hal::loadBadgeImage(OwnedSurface& image, badge::GifPlayback& animation, PixelFormat format, int direction)
{
    const int active = read_active_slot();
    const int slots  = _max_badge_slot_count;
    if (direction == 0 && load_badge_slot(image, animation, format, active)) return true;

    for (int step = 0; step < slots; ++step) {
        // On open select the saved slot then scan from the beginning. A/B wrap from the saved slot.
        const int slot = direction == 0 ? step : (active + direction * (step + 1) + slots) % slots;
        if (slot == active && direction == 0) continue;
        if (load_badge_slot(image, animation, format, slot)) return true;
    }

    animation.close();
    image.Destroy();
    return false;
}

void Hal::startBadgeEditModeViaAp(std::function<void(std::string_view)> onLog)
{
    mclog::tagInfo(_tag, "start badge edit mode via AP");

    if (!ensure_badge_dir()) {
        if (onLog) {
            onLog("Failed to create badge storage directory");
        }
        return;
    }

    wifi_enter_badge_ap();
    badge::config_ap::run(onLog, {
                                     .onUpload    = save_badge_upload,
                                     .onGetState  = make_badge_state,
                                     .onGetImage  = get_badge_image,
                                     .onSetActive = set_active_badge_slot,
                                     .onDelete    = delete_badge_slot,
                                 });
    wifi_exit_badge_ap();
}
