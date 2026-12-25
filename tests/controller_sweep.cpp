#include "demo/demo.h"
#include "engine/player_controller.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

// Isolate controller collisions from portal transfers and scripted movement.
// Some spawns are on raised platforms, so stop each excursion after walking
// off the level. The world tour covers actual crossings and respawns.
int run_controller_sweep() {
    using namespace ol;
    auto app = std::make_unique<DemoApp>();
    std::snprintf(app->world_name,sizeof(app->world_name),"hub");
    app->in_game = true;
    demo_generate_world(app.get());
    constexpr int headings = 32;
    u32 total = 0, failures = 0;
    if (!app->linked_worlds || !app->world.dimensions.count) return 1;
    for (u32 i=0; i<app->world.dimensions.count; ++i) {
        auto& d = app->world.dimensions.data[i];
        const u32 id = arena_id_at_slot(&app->world.dimensions,i);
        if (!demo_travel_to(app.get(),id,{0,.1f,0},0,0) || !demo_respawn_player(app.get())) {
            std::fprintf(stderr,"Could not stage %s\n",d.name);
            return 1;
        }
        auto* player = arena_get(&d.players,app->local_player_id);
        if (!player) return 1;
        const PlayerEntity original = *player;
        const auto spawn = player_feet_pos(&d,player);
        u32 ticks = 0, blocked = 0;
        const auto begin = std::chrono::steady_clock::now();
        for (int direction=0; direction<headings; ++direction) {
            *player = original;
            player_sync_masses_to_pose(&d,player,spawn);
            player->yaw = direction*(2*PI/headings);
            PlayerControllerInput input{};
            input.move.y = 1;
            for (int n=0; n<240; ++n) {
                input.sprint = n < 180;
                input.jump_pressed = n == 40 || n == 160;
                input.jump_held = (n>=40 && n<65) || (n>=160 && n<195);
                input.crouch = n>=95 && n<128;
                if (n > 125) player->yaw += .01f;
                player_controller_step(&d,player,input,1.f/60);
                const auto feet = player_feet_pos(&d,player);
                const auto local = world_delta_meters(feet,spawn,d.chunk_size_m);
                if (!std::isfinite(Vector3LengthSqr(local))) return 1;
                if (local.y < -10.f) break;
                ++ticks;
                if (!player_can_use_height(&d,player,feet,player->current_height)) {
                    if (blocked++ == 0) {
                        const auto at = world_delta_meters(feet,{},d.chunk_size_m);
                        std::fprintf(stderr,"%s blocked on heading %d tick %d at %.4f %.4f %.4f\n",
                                     d.name,direction,n,at.x,at.y,at.z);
                    }
                }
            }
        }
        if (!ticks) return 1;
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        const double us = std::chrono::duration<double,std::micro>(elapsed).count()/ticks;
        std::printf("%s ticks=%u blocked=%u us_per_tick_and_clearance=%.3f\n",d.name,ticks,blocked,us);
        failures += blocked;
        total += ticks;
    }
    std::printf("Controller sweep areas=%u ticks=%u blocked=%u\n",app->world.dimensions.count,total,failures);
    return failures ? 1 : 0;
}
