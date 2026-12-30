#include "scene_player.h"
#include "../scenes/meter_font.h"
#include <cstdio>
#include <algorithm>
#include <hal/hal.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <mooncake_log.h>

namespace view {

namespace {
constexpr std::string_view Tag = "ScenePlayer";
}

ScenePlayer::ScenePlayer(std::unique_ptr<viz::Scene> scene) : _scene(std::move(scene))
{
    _audio_mutex   = xSemaphoreCreateMutex();
    _display_mutex = xSemaphoreCreateMutex();
    _helper_done   = xSemaphoreCreateBinary();
    _stopped       = xSemaphoreCreateBinary();
    for (auto& pixels : _pixels) {
        // Internal RAM is several times faster than PSRAM for blending.
        pixels = static_cast<uint16_t*>(heap_caps_aligned_alloc(4, viz::ScreenSize * Rows * sizeof(uint16_t),
                                                                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        if (!pixels) {
            mclog::tagWarn(Tag, "internal RAM is full, using PSRAM for a strip");
            pixels = static_cast<uint16_t*>(heap_caps_aligned_alloc(4, viz::ScreenSize * Rows * sizeof(uint16_t),
                                                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
    }
    if (!_scene || !_audio_mutex || !_display_mutex || !_helper_done || !_stopped || !_pixels[0] || !_pixels[1]) {
        mclog::tagError(Tag, "out of memory");
        return;
    }

    const BaseType_t app_core = xPortGetCoreID();
    _running                  = true;
    // The helper is optional: without it the main render task draws all strips.
    if (xTaskCreatePinnedToCore([](void* self) { static_cast<ScenePlayer*>(self)->help(); }, "scene-help", StackSize,
                                this, 1, &_helper, app_core) != pdPASS) {
        _helper = nullptr;
        mclog::tagWarn(Tag, "no helper task");
    }
    _started = xTaskCreatePinnedToCore([](void* self) { static_cast<ScenePlayer*>(self)->run(); }, "scene-draw",
                                       StackSize, this, 1, nullptr, 1 - app_core) == pdPASS;
    if (!_started) mclog::tagError(Tag, "cannot start the render task");
}

ScenePlayer::~ScenePlayer()
{
    _running = false;
    if (_started) {
        xSemaphoreTake(_stopped, portMAX_DELAY);
    }
    if (_helper) {
        // The render task is gone, so the helper is idle by now.
        _helper_quit = true;
        xTaskNotifyGive(_helper);
        xSemaphoreTake(_helper_done, portMAX_DELAY);
    }
    for (auto* pixels : _pixels) heap_caps_free(pixels);
    for (auto semaphore : {_audio_mutex, _display_mutex, _helper_done, _stopped}) {
        if (semaphore) vSemaphoreDelete(semaphore);
    }
    // The launcher has to repaint everything.
    GetHAL().invalidateMooncakeFrame();
}

void ScenePlayer::setAudio(const viz::AudioFeatures& audio)
{
    if (!_started) return;
    xSemaphoreTake(_audio_mutex, portMAX_DELAY);
    _audio = audio;
    xSemaphoreGive(_audio_mutex);
}

void ScenePlayer::draw_sensitivity(viz::Strip& strip, int value)
{
    using namespace viz;
    if (!strip.touches(318, 430)) return;
    char text[24];
    std::snprintf(text, sizeof(text), "SENSITIVITY %d", value);
    strip.round_rect(Center - 146, 320, 292, 98, 30, hex(0x10141C), 0.88f);
    draw_text(strip, LabelFont, text, int(Center), 347, hex(0xFFFFFF));
    draw_text(strip, LabelFont, "A -    B +", int(Center), 391, hex(0x9AA4B2));
}

void ScenePlayer::draw_strips(uint16_t* pixels)
{
    auto& display = GetHAL().getDisplay();
    for (int index = _next_strip++; index < StripCount; index = _next_strip++) {
        const int top  = index * Rows;
        const int rows = std::min(Rows, viz::ScreenSize - top);
        viz::Strip strip(pixels, top, rows);
        _scene->draw(strip);
        if (const int value = _sensitivity) draw_sensitivity(strip, value);

        // The panel wants the high byte first.
        using Pair __attribute__((may_alias)) = uint32_t;
        auto* pair                            = reinterpret_cast<Pair*>(pixels);
        for (int i = 0; i < viz::ScreenSize * rows / 2; ++i) {
            const uint32_t p = pair[i];
            pair[i]          = ((p & 0x00FF00FFu) << 8) | ((p >> 8) & 0x00FF00FFu);
        }

        xSemaphoreTake(_display_mutex, portMAX_DELAY);
        display.pushImage(0, top, viz::ScreenSize, rows, reinterpret_cast<const lgfx::swap565_t*>(pixels));
        xSemaphoreGive(_display_mutex);
    }
}

void ScenePlayer::run()
{
    auto& hal         = GetHAL();
    int64_t last      = esp_timer_get_time();
    int64_t next      = last;
    int64_t log_start = last;
    int64_t busy      = 0;
    int frames        = 0;
    while (_running) {
        const int64_t start = esp_timer_get_time();
        if (start < next) {
            vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS((next - start) / 1000)));
            continue;
        }
        next           = std::max(next + int64_t(FrameMs) * 1000, start);
        const float dt = std::clamp((start - last) * 1e-6f, 0.001f, 0.1f);
        last           = start;

        viz::AudioFeatures audio;
        xSemaphoreTake(_audio_mutex, portMAX_DELAY);
        audio = _audio;
        xSemaphoreGive(_audio_mutex);
        _scene->update(audio, dt);

        hal.beginDisplayFrame();
        _next_strip = 0;
        if (_helper) xTaskNotifyGive(_helper);
        draw_strips(_pixels[0]);
        if (_helper) xSemaphoreTake(_helper_done, portMAX_DELAY);
        hal.presentDisplayFrame();

        const int64_t end = esp_timer_get_time();
        busy += end - start;
        ++frames;
        if (end - log_start >= 5000000) {
            mclog::tagInfo(Tag, "{:.1f} fps, {:.1f} ms per frame", frames * 1e6f / (end - log_start),
                           busy / 1000.0f / frames);
            log_start = end;
            busy      = 0;
            frames    = 0;
        }
        vTaskDelay(1);  // let the idle task run
    }
    xSemaphoreGive(_stopped);
    vTaskDelete(nullptr);
}

void ScenePlayer::help()
{
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (_helper_quit) break;
        draw_strips(_pixels[1]);
        xSemaphoreGive(_helper_done);
    }
    xSemaphoreGive(_helper_done);
    vTaskDelete(nullptr);
}

}  // namespace view
