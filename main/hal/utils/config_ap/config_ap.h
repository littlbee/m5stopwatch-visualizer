/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace badge::config_ap {

struct SlotState {
    std::size_t slot = 0;
    bool hasImage    = false;
    bool isActive    = false;
    bool isAnimated  = false;
    std::size_t size = 0;
};

struct BadgeState {
    std::size_t slotCount  = 0;
    std::size_t activeSlot = 0;
    std::size_t freeBytes  = 0;
    std::vector<SlotState> slots;
};

enum class UploadKind {
    Jpeg,       // picture, already cropped to the screen by the browser
    Gif,        // original GIF file, placed on the screen with the view below
    Thumbnail,  // small JPEG for the slot overview
};

// Where the browser placed the image on the 466x466 screen.
struct ImageView {
    float scale         = 1.0f;
    float x             = 0.0f;
    float y             = 0.0f;
    uint32_t background = 0;
};

struct UploadRequest {
    std::size_t slot = 0;
    std::size_t size = 0;
    UploadKind kind  = UploadKind::Jpeg;
    ImageView view;
};

// Uploads are streamed to flash, a GIF can be larger than the free RAM. Fills the buffer and returns the
// number of bytes, 0 at the end and -1 on errors.
using UploadReader     = std::function<int(uint8_t*, std::size_t)>;
using UploadHandler    = std::function<bool(const UploadRequest&, const UploadReader&, std::string&)>;
using StateHandler     = std::function<BadgeState()>;
// Returns the path of the thumbnail if there is one, otherwise of the image itself.
using ImageHandler     = std::function<bool(std::size_t, std::string& path, std::string& mime, std::string&)>;
using SetActiveHandler = std::function<bool(std::size_t, std::string&)>;
using DeleteHandler    = std::function<bool(std::size_t, std::string&)>;

struct Callbacks {
    UploadHandler onUpload;
    StateHandler onGetState;
    ImageHandler onGetImage;
    SetActiveHandler onSetActive;
    DeleteHandler onDelete;
};

bool run(const std::function<void(std::string_view)>& onLog, const Callbacks& callbacks);

}  // namespace badge::config_ap
