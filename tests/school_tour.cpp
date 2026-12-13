#include "world_tour.h"

#include <cmath>

namespace ol {

void tour_school(WorldTour& tour) {
    const auto& areas = tour.app->school_dimensions;
    // Turn towards a landmark from the actual stopping point. This keeps the
    // crosshair on the artwork if the controller's braking distance changes.
    const auto inspect = [&](Vector3 point, int ticks) {
        const auto* dim = world_get_dimension(&tour.app->world, tour.app->dimension_id);
        const auto* player = arena_get(&dim->players, tour.app->local_player_id);
        const Vector3 delta = point - tour.feet() - Vector3{0,player->eye_height,0};
        const float yaw = std::atan2(delta.x, -delta.z);
        const float pitch = std::atan2(delta.y, std::hypot(delta.x, delta.z));
        tour.walk(ticks, 0, 0, std::remainder(yaw - player->yaw, 2*PI), pitch - player->pitch);
    };

    tour.stage("school-flat", areas[0], {0,.04f,0}, PI, -.12f);
    tour.walk(48);
    tour.walk(22, 0, 0, PI*.5f, -.26f);
    tour.check(tour.feet().z > 5 && tour.feet().z < 6.4f, "Walk down the bedroom aisle");
    tour.shot("school-bedroom");
    tour.check(tour.paint(), "Paint and erase on the mattress");

    // The first doorway turns the player around within Dream Hub. Sidestep
    // to the neighbouring hatch on the landing, then return to Flat 207.
    tour.stage("school-dream", areas[1], {-3.2f,.04f,0}, 0, -.09f);
    tour.walk(48);
    tour.shot("school-dream-door");
    tour.walk(50);
    tour.walk(32, 0, 0, PI);
    tour.check(tour.feet().z < -26 && tour.feet().z > -29, "Reach the Dream Hub landing");
    tour.walk(14, 0, -1);
    tour.walk(8, 0);
    tour.shot("school-dream-hatches");
    tour.walk(31);
    tour.walk(7, 0);
    tour.check(tour.app->dimension_id == areas[0] && std::abs(tour.feet().x + 17.6f) < .5f,
               "Step through the garden hatch");
    inspect({-19.075f,3.65f,-26.8f}, 14);
    tour.shot("school-mushroom");
    tour.check(tour.paint(true), "Paint and erase on the large mushroom cap");
    inspect({-10,1,-26}, 24);
    tour.shot("school-garden");

    tour.stage("school-well", areas[2], {.8f,.04f,0}, 0, -.1f);
    tour.walk(48);
    tour.walk(8, 0);
    tour.shot("school-well-rim");
    tour.walk(25, 0, -1);
    tour.walk(7, 0);
    inspect({.8f,.6f,-8.8f}, 12);
    tour.check(tour.feet().x < -1.5f && tour.feet().z < -4.8f, "Circle the well past the flowers");
    tour.shot("school-well-flowers");

    tour.stage("school-white", areas[3], {3.2f,.04f,0}, 0, .03f);
    tour.walk(35);
    tour.walk(7, 0);
    tour.shot("school-ink-arch");
    inspect({8.8f,2.4f,-4}, 22);
    tour.shot("school-ink-cactus");
    tour.check(tour.paint(true), "Paint and erase on the ink cactus");
    inspect({9.6f,1.85f,-10.76f}, 14);
    tour.shot("school-bottles");

    // Follow the path between the buildings and the opening in the fence.
    tour.stage("school-isle", areas[4], {-1,.04f,2}, 0, -.12f);
    tour.walk(69);
    tour.shot("school-isle-path");
    tour.walk(73);
    tour.walk(7, 0);
    tour.check(tour.feet().z < -14 && tour.feet().y > -.1f, "Enter the fenced meadow");
    inspect({.6f,.4f,-19.2f}, 10);
    tour.shot("school-isle-meadow");
    tour.check(tour.paint(true), "Paint and erase on the island slime");
}

} // namespace ol
