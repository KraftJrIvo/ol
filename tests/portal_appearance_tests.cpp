#include "demo/demo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace ol;

// Use the same presentation boundary as play. A hidden window still needs
// to retire the previous frame when the next view swaps the whole scene.
// Without presentation the warmup loop can queue hundreds of frames.
static void appearance_frame(RenderState* renderer,Dimension* room,CameraView view,u32 player,World* world) {
  renderer_render_dimension_to_target(renderer,room,view,player,world);
  BeginDrawing();
  renderer_draw_target_to_screen(renderer);
  EndDrawing();
}

static bool preview_ready(const RenderState& renderer, const Dimension& room) {
  for (const auto& parked : renderer.inactive_dimensions)
    if (parked.dimension_instance == room.instance_id && !parked.alternate_view)
      return !parked.resources.warming_destination_surfaces;
  return false;
}

static Image capture(RenderState *renderer, World *world, Dimension *dim,
                     WorldPos eye, Vector3 direction, u32 player,
                     int frames = 16, float height = 1.45f,
                     const Dimension* settle_preview = nullptr) {
  // Keep the same upright eye/feet convention as the first-person controller.
  const CameraView view = {
      worldpos_offset(eye, {0, -height, 0}, dim->chunk_size_m), height,
      std::atan2(direction.x, -direction.z),
      std::asin(clampf(direction.y, -1, 1))};
  for (int i = 0; i < frames; ++i)
    appearance_frame(renderer,dim,view,player,world);
  if (settle_preview) {
    // At least one new face is admitted per frame even when the wall-clock
    // budget is exhausted. The corridor alone has over 750 candidate faces.
    size_t remaining = 0;
    for (const auto& parked : renderer->inactive_dimensions)
      if (parked.dimension_instance == settle_preview->instance_id && !parked.alternate_view)
        remaining = parked.resources.lighting_surfaces.size() + 1;
    for (size_t i = 0; i < remaining && !preview_ready(*renderer, *settle_preview); ++i)
      appearance_frame(renderer,dim,view,player,world);
  }
  Image image = LoadImageFromTexture(renderer->target.texture);
  ImageFlipVertical(&image);
  return image;
}

static bool paint_visible(DemoApp& app, const Portal& corridor) {
  // The second view looks down through a real recessed door onto the
  // receiving floor. Use the ordinary player brush and both lighting modes.
  bool ok = true;
  auto* hub = world_get_dimension(&app.world,app.hub_dimension);
  const bool lighting = app.renderer.lighting.enabled;
  for (bool through : {false,true}) {
    const WorldPos eye = through ? worldpos_offset(corridor.source.center,{0,0,.35f},hub->chunk_size_m)
                                 : make_world_pos(app.hub_dimension,{1,1.4f,2.5f},hub->chunk_size_m);
    const float pitch = through ? -.75f : -1.15f;
    const auto direction = forward_from_angles(0,pitch);
    auto* receiver = world_get_dimension(&app.world,through ? corridor.destination.center.dimension : app.hub_dimension);
    for (bool lit : {false,true}) {
      app.renderer.lighting.enabled = lit;
      auto before = capture(&app.renderer,&app.world,hub,eye,direction,app.local_player_id,8);
      CameraView brush{eye,0,0,pitch};
      for (int y=-3; y<=3; ++y) {
        app.last_drag_pixel_valid = false;
        for (int x=-4; x<=4; ++x) {
          brush.yaw = x*.035f;
          brush.pitch = pitch+y*.025f;
          demo_paint_at_view(&app,brush,{10,250,20,255});
        }
      }
      auto after = capture(&app.renderer,&app.world,hub,eye,direction,app.local_player_id,8);
      int changed = 0;
      for(int y=before.height/3;y<2*before.height/3;++y)
        for(int x=before.width/3;x<2*before.width/3;++x) {
          const Color a=GetImageColor(before,x,y), b=GetImageColor(after,x,y);
          if(int(b.g)-std::max(b.r,b.b)>int(a.g)-std::max(a.r,a.b)+12) ++changed;
        }
      std::printf("PAINT_VIEW %s lighting=%d marks=%zu green_pixels=%d\n",through?"through":"local",
                  int(lit),receiver->painted_pixels.size(),changed);
      ok &= receiver->painted_pixels.size()>5 && changed>=12;
      ExportImage(after,TextFormat("test-output/paint-%s-%s.png",through?"through":"local",lit?"lit":"unlit"));
      UnloadImage(before);
      UnloadImage(after);
      for(int y=-3;y<=3;++y) for(int x=-4;x<=4;++x) {
        brush.yaw=x*.035f; brush.pitch=pitch+y*.025f;
        demo_erase_at_view(&app,brush);
      }
      ok &= receiver->painted_pixels.empty();
    }
  }
  app.renderer.lighting.enabled = lighting;
  return ok;
}

int run_portal_appearance_tests() {
  SetTraceLogLevel(LOG_WARNING);
  SetConfigFlags(FLAG_WINDOW_HIDDEN);
  InitWindow(480, 270, "matched portal lighting");
  SetTargetFPS(120);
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
    const bool ready = preview_ready(app->renderer, *room);
    Image arrivalImage =
        capture(&app->renderer, &app->world, room, after,
                safe_norm(portal_map_vector(*gate, -toward)), invalid_id, 1);
    // Keep the first crossing at frame 16 even on software drivers. The
    // separate settled comparison needs both sides of the cut fully lit,
    // since the renderer budgets new lightmaps by elapsed time each frame.
    Color *approach = LoadImageColors(beforeImage);
    if (!ready) {
      UnloadImage(beforeImage);
      beforeImage = capture(&app->renderer, &app->world, hub, source,
                            -toward, app->local_player_id, 1, 1.45f, room);
      ok &= preview_ready(app->renderer, *room);
    }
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
        const Color last = approach[y * beforeImage.width + x];
        arrival_error += (std::abs(last.r - first.r) + std::abs(last.g - first.g) +
                          std::abs(last.b - first.b)) /
                         3.;
        differences.push_back(std::max({dr, dg, db}));
        error += (dr + dg + db) / 3.;
        signal += std::max({b.r, b.g, b.b});
      }
    UnloadImageColors(arrival);
    UnloadImageColors(approach);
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

  // These two cuts on the 003 staircase used to pull a distant column into
  // the lighting volume and allocate dozens of lightmaps in a single frame.
  auto *steps = world_get_dimension(&app->world, app->structure_dimensions[3]);
  const auto step_frame = [&](Vector3 feet) {
    const auto pos = make_world_pos(app->structure_dimensions[3], feet, steps->chunk_size_m);
    appearance_frame(&app->renderer, steps, {pos,1.45f,-PI/2,0}, invalid_id, &app->world);
    return app->renderer.radiance_scene_signature;
  };
  for (auto landing : {Vector3{16,-6,0}, Vector3{3.29f,0,0}}) {
    const Vector3 delta = landing.y < 0 ? Vector3{.08f,0,0} : Vector3{0,-.08f,0};
    step_frame(landing + delta);
    const auto before = step_frame(landing + delta);
    const auto after = step_frame(landing - delta);
    ok &= before && after == before && chunk_equal(app->renderer.radiance_anchor_chunk, {}) &&
          app->renderer.debug_radiance_surface_allocations <= 8;
  }

  // Terrain streaming outside the gate's radius must leave Hub lighting
  // intact. A new mesh at the exit must still invalidate that same field.
  auto *hills = world_get_dimension(&app->world, app->hills_dimension);
  const auto gate = std::find_if(hub->portals.begin(), hub->portals.end(), [&](const Portal &p) {
    return p.destination.center.dimension == app->hills_dimension;
  });
  if (gate == hub->portals.end() || !hills || !hills->meshes.count) {
    ok = false;
  } else {
    const auto hub_light = [&] {
      const auto pos = make_world_pos(app->hub_dimension, {0,0,2}, hub->chunk_size_m);
      appearance_frame(&app->renderer, hub, {pos,1.45f,0,0}, app->local_player_id, &app->world);
      return app->renderer.portal_transport_signature;
    };
    hub_light();
    const auto original = hub_light();
    MeshInstance mesh = hills->meshes.data[0];
    mesh.origin = gate->destination.center;
    mesh.origin.chunk.x += hills->render_radius_chunks + 3;
    const u32 distant = dimension_add_mesh(hills, mesh);
    ok &= id_valid(distant) && original && hub_light() == original;
    ok &= dimension_remove_mesh(hills, distant) && hub_light() == original;
    mesh.origin = gate->destination.center;
    const u32 nearby = dimension_add_mesh(hills, mesh);
    ok &= id_valid(nearby) && hub_light() != original;
    ok &= dimension_remove_mesh(hills, nearby);
  }
  // Match views across each cell boundary. Look past the Well's old
  // one-tile opening, above the desert's former lintel, and exactly
  // along a corner where two orthogonal wraps must both be visible.
  struct LoopView { int area; Vector3 before, after, direction; bool corner = false; };
  const LoopView loops[] = {
      {2,{3.2f,1.45f,-19.999f},{3.2f,1.45f,3.999f},{0,0,-1}},
      {3,{8.8f,3.2f,-18.399f},{8.8f,3.2f,7.199f},{0,0,-1}},
      {3,{15.2f,1.45f,-18.4f},{-10.4f,1.45f,7.2f},forward_from_angles(PI*.25f,-.035f),true}
  };
  for (const auto& loop : loops) {
    const auto id = app->school_dimensions[loop.area];
    auto* room = world_get_dimension(&app->world,id);
    const auto at = [&](Vector3 eye) {
      return capture(&app->renderer,&app->world,room,make_world_pos(id,eye,room->chunk_size_m),
                     loop.direction,invalid_id,16);
    };
    for (bool lit : {false,true}) {
      app->renderer.lighting.enabled = lit;
      Image before = at(loop.before), after = at(loop.after);
      double delta = 0, ground = 0;
      int count = 0, dark = 0, ground_count = 0;
      for (int y=before.height/3; y<before.height*5/6; ++y)
        for (int x=before.width/4; x<before.width*3/4; ++x) {
          const Color a=GetImageColor(before,x,y), b=GetImageColor(after,x,y);
          const double error = (std::abs(a.r-b.r)+std::abs(a.g-b.g)+std::abs(a.b-b.b))/3.;
          delta += error;
          if (y>=before.height*7/12) { ground += error; ++ground_count; }
          dark += a.r<90 && a.g<90 && a.b<90;
          ++count;
        }
      std::printf("%s %s wrap, lighting %d, mean channel error %.3f, ground %.3f, dark pixels %d\n",
                  room->name,loop.corner?"corner":"edge",lit,delta/count,ground/ground_count,dark);
      // The exact corner consumes two of the three views before reaching
      // the first tile, so distant silhouettes can change. Its foreground
      // has zero parallax and should match more closely than a walking step.
      ok &= dark > 30 && (loop.corner ? delta/count < 8 && ground/ground_count < 1.5 : delta/count < 6);
      UnloadImage(before);
      UnloadImage(after);
    }
  }
  auto *tunnel = world_get_dimension(&app->world,app->structure_dimensions[1]);
  ok &= structure_x_activate(app.get(),1,"button_for_space_cut/button");
  for (bool lit : {true,false}) {
    app->renderer.lighting.enabled=lit;
    const auto tunnel_frame=[&](float height,int frames) {
      const Vector3 eye{3,height,2};
      const auto origin=make_world_pos(app->structure_dimensions[1],eye,tunnel->chunk_size_m);
      const Vector3 sight=Vector3Normalize(Vector3{0,.58f,2}-eye);
      return capture(&app->renderer,&app->world,tunnel,origin,sight,invalid_id,frames,height);
    };
    auto crouch=tunnel_frame(.82f,8);
    auto standing=tunnel_frame(1.48f,6);
    for (float height : {.82f,1.48f}) {
      auto current=tunnel_frame(height,1);
      const auto& reference=height<1.f ? crouch : standing;
      long total=0;
      int count=0;
      for (int y=current.height*2/5;y<current.height*3/5;++y)
        for (int x=current.width*2/5;x<current.width*3/5;++x) {
          const auto a=GetImageColor(current,x,y), b=GetImageColor(reference,x,y);
          total+=std::abs(a.r-b.r)+std::abs(a.g-b.g)+std::abs(a.b-b.b);
          count+=3;
        }
      const double mean=double(total)/count;
      std::printf("001 tunnel return, lighting %d, eye %.2f m, mean channel error %.3f\n",lit,height,mean);
      ok &= mean<3;
      UnloadImage(current);
    }
    UnloadImage(crouch);
    UnloadImage(standing);
  }
  ok &= paint_visible(*app,hub->portals.front());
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
