#pragma once
#include "audio_features.h"
#include "strip.h"
#include <memory>

namespace viz {

// One visualization. update() moves things once per frame, draw() is then called for every strip of that
// frame and must not change anything.
class Scene {
public:
    virtual ~Scene()                                          = default;
    virtual void update(const AudioFeatures& audio, float dt) = 0;
    virtual void draw(Strip& strip) const                     = 0;
};

std::unique_ptr<Scene> make_eyes_scene();
std::unique_ptr<Scene> make_flask_scene();
std::unique_ptr<Scene> make_bars_scene();
std::unique_ptr<Scene> make_ridges_scene();
std::unique_ptr<Scene> make_scope_scene();
std::unique_ptr<Scene> make_starfield_scene();
std::unique_ptr<Scene> make_vu_meter_scene();
std::unique_ptr<Scene> make_db_meter_scene();

}  // namespace viz
