#include "demo/demo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace ol;

static Image capture(RenderState *renderer, World *world, Dimension *dim,
                     WorldPos eye, Vector3 direction, u32 player,
                     int frames = 16) {
  // Keep the same upright eye/feet convention as the first-person controller.
  const float height = 1.45f;
  const CameraView view = {
      worldpos_offset(eye, {0, -height, 0}, dim->chunk_size_m), height,
      std::atan2(direction.x, -direction.z),
      std::asin(clampf(direction.y, -1, 1))};
  for (int i = 0; i < frames; ++i)
    renderer_render_dimension_to_target(renderer, dim, view, player, world);
  Image image = LoadImageFromTexture(renderer->target.texture);
  ImageFlipVertical(&image);
  return image;
}

int run_portal_appearance_tests() {
  SetTraceLogLevel(LOG_WARNING);
  SetConfigFlags(FLAG_WINDOW_HIDDEN);
  InitWindow(480, 270, "matched portal lighting");
  auto app = std::make_unique<DemoApp>();
  std::snprintf(app->world_name, sizeof(app->world_name), "hub");
  app->in_game = true;
  renderer_init(&app->renderer);
  demo_generate_world(app.get());
  auto *hub = world_get_dimension(&app->world, app->hub_dimension);
  const unsigned routes[] = {app->school_dimensions.front(),
                             app->structure_dimensions[0],
                             app->school_dimensions[2]};
  bool ok = true;
  for (auto destination : routes) {
    const auto gate = std::find_if(
        hub->portals.begin(), hub->portals.end(), [&](const Portal &p) {
          return p.destination.center.dimension == destination;
        });
    if (gate == hub->portals.end()) {
      ok = false;
      break;
    }
    auto *room = world_get_dimension(&app->world, destination);
    // Sample the same physical ray immediately on each side of the real
    // authored threshold. A sphere crosses at its shell, a door at z=0.
    Vector3 toward = safe_norm(
        {gate->source.basis.m8, gate->source.basis.m9, gate->source.basis.m10});
    if (Vector3DotProduct(toward, world_delta_meters(gate->source.center, {},
                                                     hub->chunk_size_m)) > 0)
      toward = -toward;
    const float radius = gate->shape == PortalShape::sphere
                             ? Vector3Length(Vector3{gate->source.basis.m8,
                                                     gate->source.basis.m9,
                                                     gate->source.basis.m10})
                             : 0;
    const float y =
        1.46f -
        world_delta_meters(gate->source.center, {}, hub->chunk_size_m).y;
    const float reach = std::sqrt(std::max(0.f, radius * radius - y * y));
    const auto surface =
        worldpos_offset(gate->source.center, toward * reach + Vector3{0, y, 0},
                        hub->chunk_size_m);
    auto source = worldpos_offset(surface, toward * .001f, hub->chunk_size_m);
    auto after = portal_map_position(
        *gate, worldpos_offset(surface, -toward * .001f, hub->chunk_size_m),
        hub->chunk_size_m, room->chunk_size_m);
    Image beforeImage = capture(&app->renderer, &app->world, hub, source,
                                -toward, app->local_player_id);
    ok &= app->renderer.debug_portal_native_views > 0;
    Image arrivalImage =
        capture(&app->renderer, &app->world, room, after,
                safe_norm(portal_map_vector(*gate, -toward)), invalid_id, 1);
    Image afterImage =
        capture(&app->renderer, &app->world, room, after,
                safe_norm(portal_map_vector(*gate, -toward)), invalid_id);
    const char *name = destination == routes[0]   ? "school"
                       : destination == routes[1] ? "sx000"
                                                  : "well";
    MakeDirectory("test-output");
    if (destination == routes[0])
      for (float distance : {3.f, 13.f}) {
        const auto eye =
            worldpos_offset(surface, toward * distance, hub->chunk_size_m);
        auto image = capture(&app->renderer, &app->world, hub, eye, -toward,
                             app->local_player_id);
        std::printf("PORTAL_APPROACH %s distance=%.0f native_views=%u\n", name,
                    distance, app->renderer.debug_portal_native_views);
        ok &= app->renderer.debug_portal_native_views > 0;
        ExportImage(image, TextFormat("test-output/portal-%s-%dm.png", name,
                                      static_cast<int>(distance)));
        UnloadImage(image);
      }
    ExportImage(beforeImage,
                TextFormat("test-output/portal-%s-before.png", name));
    ExportImage(afterImage,
                TextFormat("test-output/portal-%s-after.png", name));
    Color *before = LoadImageColors(beforeImage);
    Color *direct = LoadImageColors(afterImage);
    Color *arrival = LoadImageColors(arrivalImage);
    double arrival_error = 0;
    double error = 0, signal = 0;
    std::vector<int> differences;
    for (int y = beforeImage.height / 8; y < beforeImage.height * 7 / 8; ++y)
      for (int x = beforeImage.width / 8; x < beforeImage.width * 7 / 8; ++x) {
        if (std::abs(x - beforeImage.width / 2) < 10 &&
            std::abs(y - beforeImage.height / 2) < 10)
          continue;
        const Color a = before[y * beforeImage.width + x],
                    b = direct[y * afterImage.width + x];
        const int dr = std::abs(a.r - b.r), dg = std::abs(a.g - b.g),
                  db = std::abs(a.b - b.b);
        const Color first = arrival[y * arrivalImage.width + x];
        arrival_error += (std::abs(a.r - first.r) + std::abs(a.g - first.g) +
                          std::abs(a.b - first.b)) /
                         3.;
        differences.push_back(std::max({dr, dg, db}));
        error += (dr + dg + db) / 3.;
        signal += std::max({b.r, b.g, b.b});
      }
    UnloadImageColors(arrival);
    UnloadImage(arrivalImage);
    UnloadImageColors(before);
    UnloadImageColors(direct);
    UnloadImage(beforeImage);
    UnloadImage(afterImage);
    std::sort(differences.begin(), differences.end());
    const double mean = error / differences.size();
    const int p95 = differences[differences.size() * 95 / 100];
    std::printf("PORTAL_APPEARANCE %s %s pixels=%zu mean_abs_channel=%.3f "
                "p95_max_channel=%d first_frame_mean=%.3f brightness=%.1f\n",
                name, gate->shape == PortalShape::sphere ? "sphere" : "flat",
                differences.size(), mean, p95,
                arrival_error / differences.size(),
                signal / differences.size());
    ok &= arrival_error / differences.size() < 5 && mean < 5 && p95 < 20 &&
          signal / differences.size() > 20;
  }
  // Flat 207's entrance straddles z=0 and its northernmost room lies more
  // than 50 m away. The entrance shares a probe grid through the crossing,
  // while the far room still gets a volume centered near the player.
  auto *flat = world_get_dimension(&app->world, routes[0]);
  const auto check_grid = [&](Vector3 position, ChunkCoord expected) {
    const auto eye = make_world_pos(routes[0], position, flat->chunk_size_m);
    Image frame = capture(&app->renderer, &app->world, flat, eye, {0,0,-1}, invalid_id, 1);
    UnloadImage(frame);
    return chunk_equal(app->renderer.radiance_anchor_chunk, expected);
  };
  ok &= check_grid({2.85f,1.45f,.1f}, {}) && check_grid({2.85f,1.45f,-.85f}, {}) &&
        check_grid({22.4f,1.45f,-50.4f}, {1,0,-4});
  renderer_shutdown(&app->renderer);
  structure_x_shutdown_audio();
  CloseWindow();
  return ok ? 0 : 1;
}

// Exercise regeneration with the normal game scene, then create a second
// renderer on the same GL context. Keep profile/network I/O out of the fixture.
int run_portal_session_lifecycle_tests() {
  SetTraceLogLevel(LOG_WARNING);
  SetConfigFlags(FLAG_WINDOW_HIDDEN);
  InitWindow(640, 360, "linked session lifecycle");
  bool ok = true;
  for (int lifetime = 0; lifetime < 2; ++lifetime) {
    auto app = std::make_unique<DemoApp>();
    renderer_init(&app->renderer);
    for (int session = 0; session < 2; ++session) {
      app->in_game = false;
      app->input = {};
      demo_draw_menu(app.get());
      const auto previous = session ? world_get_dimension(&app->world,app->hub_dimension)->instance_id : 0;
      std::snprintf(app->world_name, sizeof(app->world_name), "hub");
      app->in_game = true;
      demo_generate_world(app.get());
      ok &= previous != world_get_dimension(&app->world,app->hub_dimension)->instance_id;
      auto *hub = world_get_dimension(&app->world, app->hub_dimension);
      const bool school = (lifetime + session) % 2 == 0;
      const u32 destination = school ? app->school_dimensions.front()
                                     : app->structure_dimensions[0];
      auto gate = std::find_if(
          hub->portals.begin(), hub->portals.end(), [&](const Portal &p) {
            return p.destination.center.dimension == destination;
          });
      if (gate == hub->portals.end()) {
        ok = false;
        break;
      }
      Vector3 mouth =
          world_delta_meters(gate->source.center, {}, hub->chunk_size_m);
      mouth.y = 0;
      const Vector3 direction = safe_norm(mouth);
      const Vector3 start = mouth - direction * 1.2f + Vector3{0, .01f, 0};
      ok &= demo_travel_to(app.get(), app->hub_dimension, start,
                           std::atan2(direction.x, -direction.z), 0);
      bool saw_native = false;
      auto draw = [&] {
        auto *dim = world_get_dimension(&app->world, app->dimension_id);
        const auto *player = arena_get(&dim->players, app->local_player_id);
        CameraView view{player_feet_pos(dim, player),
                        player->eye_height + player->camera_y_offset,
                        player->yaw, player->pitch};
        renderer_draw_dimension(&app->renderer, dim, view, app->local_player_id,
                                &app->world);
        if (app->dimension_id == app->hub_dimension &&
            app->renderer.debug_portal_native_views)
          saw_native = true;
      };
      draw();
      app->input.move = {0, 1};
      for (int n = 0; n < 60 && app->dimension_id == app->hub_dimension; ++n) {
        demo_fixed_step(app.get(), 1.f / 60.f);
        draw();
      }
      app->input.move = {};
      draw();
      Image image = LoadImageFromTexture(app->renderer.target.texture);
      Color *colors = LoadImageColors(image);
      int bright = 0, orange = 0;
      if (colors)
        for (int i = 0; i < image.width * image.height; ++i) {
          const Color c = colors[i];
          bright += std::max({c.r, c.g, c.b}) >= 32;
          orange += int(c.r) > int(c.b) + 18;
        }
      const int pixels = image.width * image.height;
      const bool room_pixels =
          pixels > 0 && bright > pixels / 10 && (school || orange > pixels / 5);
      ok &= saw_native && app->dimension_id == destination && room_pixels &&
            app->renderer.active_dimension_instance ==
                world_get_dimension(&app->world, destination)->instance_id;
      std::printf("PORTAL_SESSION renderer=%d session=%d room=%s walked=%d "
                  "preview=%d valid_pixels=%d/%d\n",
                  lifetime + 1, session + 1, school ? "Flat207" : "SX000",
                  app->dimension_id == destination, saw_native, bright, pixels);
      if (colors)
        UnloadImageColors(colors);
      UnloadImage(image);
    }
    renderer_shutdown(&app->renderer);
    structure_x_shutdown_audio();
  }
  CloseWindow();
  return ok ? 0 : 1;
}
