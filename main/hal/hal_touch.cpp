/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "hal.h"
#include "drivers/cst820/cst820.h"
#include "drivers/cst9217/cst9217.h"
#include "display_probe/round_screen_mask.h"
#include <algorithm>
#include <memory>
#include <mooncake_log.h>
#include <string_view>
#include <utility>

namespace {

constexpr std::string_view Tag         = "HAL-Touch";
constexpr gpio_num_t TouchInterruptPin = GPIO_NUM_13;
std::unique_ptr<Cst820> cst820;
std::unique_ptr<Cst9217> cst9217;

template <class Point>
void flip(Point& point)
{
    constexpr int Last = display_probe::ScreenHeight - 1;
    if (point.x < 0 || point.y < 0) return;
    point.x = std::clamp(Last - point.x, 0, Last);
    point.y = std::clamp(Last - point.y, 0, Last);
}

}  // namespace

void Hal::touchpad_init()
{
    ioe_tp_reset();
    const auto bus = i2c_bus_get_internal_bus_handle(_i2c_bus);

    auto legacy = std::make_unique<Cst820>();
    if (legacy->begin(bus)) {
        cst820 = std::move(legacy);
        mclog::tagInfo(Tag, "CST820 detected");
        return;
    }
    legacy.reset();

    auto v11 = std::make_unique<Cst9217>();
    if (v11->begin(bus, TouchInterruptPin)) {
        cst9217 = std::move(v11);
        mclog::tagInfo(Tag, "CST9217 detected");
        return;
    }

    mclog::tagError(Tag, "no supported touch controller found");
}

bool Hal::supportsMultiTouch() const
{
    return static_cast<bool>(cst9217);
}

bool Hal::sample_touch(TouchSample& sample)
{
    if (cst820) {
        if (!cst820->read()) return false;
        const int count = cst820->getFingerNum();
        if (count > 0) sample.point = {count, cst820->getX(), cst820->getY()};
        if (isDisplayFlipped()) flip(sample.point);
        return true;
    }

    Cst9217::Point contact;
    if (!cst9217 || !cst9217->read(contact, sample.contacts)) return false;
    if (contact.id >= 0) sample.point = {1, contact.x, contact.y};
    if (isDisplayFlipped()) {
        flip(sample.point);
        for (auto& finger : sample.contacts) flip(finger);
    }
    return true;
}
