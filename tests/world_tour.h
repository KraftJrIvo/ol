#pragma once

#include "demo/demo.h"
#include <cstdio>
#include <string>

namespace ol {

// Explicit staging points keep unrelated excursions replayable if a doorway breaks.
struct WorldTour {
    DemoApp* app;
    void stage(const char* label, u32 dim, Vector3 feet, float yaw, float pitch);
    void walk(int ticks, float forward = 1, float strafe = 0, float turn = 0, float tilt = 0,
              bool jump = false, bool crouch = false);
    bool paint(bool sprite = false);
    Vector3 feet() const;
    void shot(const char* label);
    void check(bool ok, const char* detail);

    void tick();
    std::string route;
    std::FILE* frames = nullptr;
    u32 query = 0;
    int frame = 0, failed = 0, checks = 0, crossings = 0, captures = 0;
    bool warming = false, brush = false;
};

void tour_school(WorldTour& tour);
} // namespace ol
