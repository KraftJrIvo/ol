#include "demo/menu.h"
#include "engine/assets.h"
#include "demo/school_worlds.h"

#include <algorithm>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace ol {
namespace {

constexpr Color ivory{255, 247, 221, 255};
constexpr Color brass{245, 189, 104, 255};
constexpr Color sage{154, 207, 186, 255};
constexpr Color ink{16, 32, 35, 255};
constexpr Color panel{22, 43, 45, 255};
constexpr Color line{86, 118, 113, 255};
constexpr float menu_base_w = 760.0f;
constexpr float menu_base_h = 640.0f;
constexpr float pause_base_w = 1100.0f;
constexpr float pause_base_h = 730.0f;

constexpr int indirect_sample_options[] = {4, 8, 16, 32, 64};
constexpr int shadow_sample_options[] = {1, 2, 4, 8, 16};
constexpr int temporal_frame_options[] = {0, 4, 16, 64, 256};

struct MenuLayout {
    float scale = 1.0f;
    Vector2 origin{};
    Rectangle player{};
    Rectangle session{};
    Rectangle session_arrow{};
    Rectangle session_list{};
    Rectangle world{};
    Rectangle world_arrow{};
    Rectangle world_list{};
    Rectangle host{};
    Rectangle join{};
    Rectangle picker_panel{};
    Rectangle color_slider[3]{};
    Vector2 color_center{};
    float color_radius = 24.0f;
    Vector2 status_pos{};
};

struct PauseLayout {
    float scale = 1.0f;
    Vector2 origin{};
    Rectangle fov_slider{};
    Rectangle scale_slider{};
    Rectangle render_radius_slider{};
    Rectangle lighting_probe_slider{};
    Rectangle lighting_iterations_slider{};
    Rectangle lighting_indirect_slider{};
    Rectangle lighting_shadow_slider{};
    Rectangle lighting_temporal_slider{};
    Rectangle lighting_radius_slider{};
    Rectangle fullscreen_button{};
    Rectangle fps_counter_button{};
    Rectangle head_bob_button{};
    Rectangle editor_button{};
    Rectangle fast_button{}, cascades_button{};
    Rectangle lighting_enabled_button{};
    Rectangle lighting_jitter_button{};
    Rectangle lighting_corner_button{};
    Rectangle continue_button{};
    Rectangle first_menu_button{};
};

static float ui_scale(float screen_w, float screen_h, float base_w, float base_h) {
    float s = fminf(screen_w / base_w, screen_h / base_h);
    return fminf(s, 2.5f);
}

static Rectangle scaled_rect(Vector2 origin, float scale, Rectangle r) {
    return {
        origin.x + r.x * scale,
        origin.y + r.y * scale,
        r.width * scale,
        r.height * scale
    };
}

static Vector2 scaled_point(Vector2 origin, float scale, Vector2 p) {
    return {origin.x + p.x * scale, origin.y + p.y * scale};
}

static MenuLayout make_menu_layout() {
    const float screen_w = static_cast<float>(GetScreenWidth());
    const float screen_h = static_cast<float>(GetScreenHeight());
    MenuLayout layout{};
    layout.scale = ui_scale(screen_w, screen_h, menu_base_w, menu_base_h);
    layout.origin = {screen_w * .078f, (screen_h - menu_base_h * layout.scale) * .5f};
    auto rect = [&](float x, float y, float w, float h) {
        return scaled_rect(layout.origin, layout.scale, {x, y, w, h});
    };
    layout.color_center = scaled_point(layout.origin, layout.scale, {302, 193});
    layout.color_radius = 17 * layout.scale;
    layout.player = rect(0, 167, 264, 52);
    layout.session = rect(0, 260, 264, 52);
    layout.session_arrow = rect(274, 260, 54, 52);
    layout.session_list = rect(0, 317, 328, 220);
    layout.world = rect(0, 353, 264, 52);
    layout.world_arrow = rect(274, 353, 54, 52);
    layout.world_list = rect(0, 410, 464, 220);
    layout.host = rect(0, 438, 328, 56);
    layout.join = rect(0, 506, 328, 48);
    layout.picker_panel = rect(0, 225, 328, 187);
    for (int i = 0; i < 3; ++i) layout.color_slider[i] = rect(21, 270 + 55 * i, 286, 7);
    layout.status_pos = scaled_point(layout.origin, layout.scale, {0, 574});
    return layout;
}

static PauseLayout make_pause_layout() {
    const float screen_w = static_cast<float>(GetScreenWidth());
    const float screen_h = static_cast<float>(GetScreenHeight());
    PauseLayout layout{};
    layout.scale = ui_scale(screen_w, screen_h, pause_base_w, pause_base_h);
    layout.origin = {
        (screen_w - pause_base_w * layout.scale) * 0.5f,
        (screen_h - pause_base_h * layout.scale) * 0.5f
    };
    layout.fov_slider = scaled_rect(layout.origin, layout.scale, {70.0f, 100.0f, 400.0f, 8.0f});
    layout.scale_slider = scaled_rect(layout.origin, layout.scale, {70.0f, 200.0f, 400.0f, 8.0f});
    layout.render_radius_slider = scaled_rect(layout.origin, layout.scale, {70.0f, 300.0f, 400.0f, 8.0f});
    layout.fullscreen_button = scaled_rect(layout.origin, layout.scale, {70.0f, 385.0f, 190.0f, 52.0f});
    layout.head_bob_button = scaled_rect(layout.origin, layout.scale, {70.0f, 455.0f, 190.0f, 52.0f});
    layout.editor_button = scaled_rect(layout.origin, layout.scale, {280.0f, 455.0f, 190.0f, 52.0f});
    layout.fast_button = scaled_rect(layout.origin, layout.scale, {70.0f, 555.0f, 190.0f, 52.0f});
    layout.cascades_button = scaled_rect(layout.origin, layout.scale, {280.0f, 555.0f, 190.0f, 52.0f});
    layout.fps_counter_button = scaled_rect(layout.origin, layout.scale, {280.0f, 385.0f, 190.0f, 52.0f});

    layout.lighting_probe_slider = scaled_rect(layout.origin, layout.scale, {630.0f, 90.0f, 400.0f, 8.0f});
    layout.lighting_iterations_slider = scaled_rect(layout.origin, layout.scale, {630.0f, 170.0f, 400.0f, 8.0f});
    layout.lighting_indirect_slider = scaled_rect(layout.origin, layout.scale, {630.0f, 250.0f, 400.0f, 8.0f});
    layout.lighting_shadow_slider = scaled_rect(layout.origin, layout.scale, {630.0f, 330.0f, 400.0f, 8.0f});
    layout.lighting_temporal_slider = scaled_rect(layout.origin, layout.scale, {630.0f, 410.0f, 400.0f, 8.0f});
    layout.lighting_radius_slider = scaled_rect(layout.origin, layout.scale, {630.0f, 490.0f, 400.0f, 8.0f});
    layout.lighting_enabled_button = scaled_rect(layout.origin, layout.scale, {630.0f, 535.0f, 125.0f, 52.0f});
    layout.lighting_jitter_button = scaled_rect(layout.origin, layout.scale, {767.0f, 535.0f, 125.0f, 52.0f});
    layout.lighting_corner_button = scaled_rect(layout.origin, layout.scale, {904.0f, 535.0f, 126.0f, 52.0f});

    layout.continue_button = scaled_rect(layout.origin, layout.scale, {70.0f, 640.0f, 400.0f, 58.0f});
    layout.first_menu_button = scaled_rect(layout.origin, layout.scale, {630.0f, 640.0f, 400.0f, 58.0f});
    return layout;
}

static bool point_in_rect(Vector2 p, Rectangle r) {
    return p.x >= r.x && p.x <= r.x + r.width && p.y >= r.y && p.y <= r.y + r.height;
}

static bool point_in_circle(Vector2 p, Vector2 center, float radius) {
    const Vector2 d = p - center;
    return Vector2Length(d) <= radius;
}

static Vector2 measure_ui_text(RenderState* renderer, const char* text, float size) {
    if (renderer && renderer->font_ready) {
        return MeasureTextEx(renderer->font, text, size, 1.0f);
    }
    return {static_cast<float>(MeasureText(text, static_cast<int>(size))), size};
}

static void draw_ui_text(RenderState* renderer, const char* text, Vector2 pos, float size, Color color) {
    if (renderer && renderer->font_ready) {
        DrawTextEx(renderer->font, text, pos, size, 1.0f, color);
    } else {
        DrawText(text, static_cast<int>(pos.x), static_cast<int>(pos.y), static_cast<int>(size), color);
    }
}

static float fit_text_size(RenderState* renderer, const char* text, float wanted, float max_width) {
    float size = wanted;
    while (size > 12.0f && measure_ui_text(renderer, text, size).x > max_width) {
        size -= 1.0f;
    }
    return size;
}

static void draw_centered_text(RenderState* renderer, const char* text, Rectangle rect, float wanted_size, Color color) {
    const float size = fit_text_size(renderer, text, wanted_size, rect.width - 24.0f);
    const Vector2 m = measure_ui_text(renderer, text, size);
    draw_ui_text(renderer, text, {rect.x + (rect.width - m.x) * 0.5f, rect.y + (rect.height - m.y) * 0.5f - 1.0f}, size, color);
}

static void draw_button(RenderState* renderer, Rectangle rect, const char* label, bool hot, bool primary = false) {
    const Color fill = primary ? (hot ? ivory : brass) : (hot ? Color{47, 76, 74, 255} : panel);
    DrawRectangleRounded(rect, .14f, 6, fill);
    if (!primary) DrawRectangleRoundedLinesEx(rect, .14f, 6, 1.5f, hot ? sage : line);
    draw_centered_text(renderer, label, rect, rect.height * .50f, primary ? ink : ivory);
}

static void draw_toggle_button(RenderState* renderer, Rectangle rect, const char* label, bool enabled, bool hot) {
    const Color accent{115, 216, 170, 255};
    DrawRectangleRounded(rect, .14f, 6, enabled ? Color{28, 74, 61, 255} : panel);
    DrawRectangleRoundedLinesEx(rect, .14f, 6, 1.5f, hot ? ivory : (enabled ? accent : line));
    char text[64]{};
    std::snprintf(text, sizeof(text), "%s %s", label, enabled ? "on" : "off");
    draw_centered_text(renderer, text, rect, rect.height * .43f, enabled ? accent : ivory);
}

static void draw_arrow_button(Rectangle rect, bool open, bool hot) {
    DrawRectangleRounded(rect, .14f, 6, hot ? Color{47, 76, 74, 255} : panel);
    DrawRectangleRoundedLinesEx(rect, .14f, 6, 1.5f, open || hot ? brass : line);
    const float x = rect.x + rect.width * .5f, y = rect.y + rect.height * .5f;
    const float w = rect.height * .15f, h = w * (open ? -.35f : .35f);
    DrawLineEx({x-w,y-h}, {x,y+h}, w*.32f, ivory);
    DrawLineEx({x,y+h}, {x+w,y-h}, w*.32f, ivory);
}

static void append_caret(char* dst, size_t cap, const char* src, bool active) {
    std::snprintf(dst, cap, "%s", src ? src : "");
    if (!active) return;
    const bool caret_on = fmod(GetTime(), 1.0) < 0.55;
    const size_t len = std::strlen(dst);
    if (caret_on && len + 1 < cap) {
        dst[len] = '_';
        dst[len + 1] = 0;
    }
}

static void draw_text_field(RenderState* renderer, Rectangle rect, const char* value, const char* placeholder, bool active, bool hot) {
    DrawRectangleRounded(rect, .14f, 6, hot || active ? Color{30, 54, 56, 255} : panel);
    DrawRectangleRoundedLinesEx(rect, .14f, 6, active ? 2.f : 1.5f, active ? brass : (hot ? sage : line));
    char text[80]{};
    const bool has_value = value && value[0];
    append_caret(text, sizeof(text), has_value || active ? value : placeholder, active);
    const float pad = rect.height * .29f;
    const float size = fit_text_size(renderer, text, rect.height * .53f, rect.width - 2 * pad);
    const auto m = measure_ui_text(renderer, text, size);
    const float x = rect.x + fminf(pad, rect.width - pad - m.x);
    BeginScissorMode(int(rect.x + pad * .5f), int(rect.y), int(rect.width - pad), int(rect.height));
    draw_ui_text(renderer, text, {x, rect.y + (rect.height - m.y) * .5f}, size, has_value || active ? ivory : sage);
    EndScissorMode();
}

static const char* world_label(const char* name) {
    if (!name || !*name) return "Choose a world";
    if (std::strcmp(name, "hub") == 0) return "Hub";
    if (std::strcmp(name, "playground") == 0) return "Playground";
    if (std::strcmp(name, "hills") == 0) return "Hills";
    if (std::strcmp(name, "cave") == 0) return "Cave";
    if (std::strncmp(name, "school-", 7) == 0) {
        for (int i = 0; i < school_world_count(); ++i)
            if (std::strcmp(name, school_world_name(i)) == 0) return school_world_title(i);
    }
    return name;
}

static void draw_slider(RenderState* renderer, Rectangle track, const char* label, int value, int min_value, int max_value, Color accent) {
    const float label_size = 24.0f * (track.height / 8.0f);
    char text[48]{};
    std::snprintf(text, sizeof(text), "%s %d", label, value);
    draw_ui_text(renderer, text, {track.x, track.y - 34.0f * (track.height / 8.0f)}, label_size, WHITE);

    DrawRectangleRounded({track.x, track.y, track.width, track.height}, 0.8f, 8, Color{76, 82, 92, 255});
    const float t = max_value > min_value ? static_cast<float>(value - min_value) / static_cast<float>(max_value - min_value) : 0.0f;
    DrawRectangleRounded({track.x, track.y, track.width * clampf(t, 0.0f, 1.0f), track.height}, 0.8f, 8, accent);
    const Vector2 thumb = {track.x + track.width * clampf(t, 0.0f, 1.0f), track.y + track.height * 0.5f};
    DrawCircleV(thumb, 11.0f * (track.height / 8.0f), BLACK);
    DrawCircleLinesV(thumb, 11.0f * (track.height / 8.0f), WHITE);
}

template <size_t N>
static int closest_option_index(int value, const int (&options)[N]) {
    int best = 0;
    int best_distance = std::abs(value - options[0]);
    for (size_t i = 1; i < N; ++i) {
        const int distance = std::abs(value - options[i]);
        if (distance < best_distance) {
            best = static_cast<int>(i);
            best_distance = distance;
        }
    }
    return best;
}

static void draw_choice_slider(
    RenderState* renderer,
    Rectangle track,
    const char* label,
    const char* value,
    int option_index,
    int option_count,
    Color accent
) {
    const float unit = track.height / 8.0f;
    char text[64]{};
    std::snprintf(text, sizeof(text), "%s %s", label, value);
    draw_ui_text(renderer, text, {track.x, track.y - 30.0f * unit}, 21.0f * unit, WHITE);

    const float t = option_count > 1
        ? clampf(static_cast<float>(option_index) / static_cast<float>(option_count - 1), 0.0f, 1.0f)
        : 0.0f;
    DrawRectangleRounded(track, 0.8f, 8, Color{76, 82, 92, 255});
    DrawRectangleRounded({track.x, track.y, track.width * t, track.height}, 0.8f, 8, accent);
    for (int i = 0; i < option_count; ++i) {
        const float tick_t = option_count > 1 ? static_cast<float>(i) / static_cast<float>(option_count - 1) : 0.0f;
        DrawCircleV(
            {track.x + track.width * tick_t, track.y + track.height * 0.5f},
            (i == option_index ? 3.0f : 1.5f) * unit,
            i == option_index ? WHITE : Color{176, 183, 194, 255});
    }
    const Vector2 thumb = {track.x + track.width * t, track.y + track.height * 0.5f};
    DrawCircleV(thumb, 9.0f * unit, BLACK);
    DrawCircleLinesV(thumb, 9.0f * unit, WHITE);
}

static int color_component(Color color, u32 control) {
    if (control == menu_control_color_r) return color.r;
    if (control == menu_control_color_g) return color.g;
    return color.b;
}

static Color slider_accent(u32 control) {
    if (control == menu_control_color_r) return {238, 44, 56, 255};
    if (control == menu_control_color_g) return {68, 207, 101, 255};
    return {82, 151, 255, 255};
}

static const char* slider_label(u32 control) {
    if (control == menu_control_color_r) return "R";
    if (control == menu_control_color_g) return "G";
    return "B";
}

static void draw_color_picker(RenderState* renderer, const MenuLayout& layout, Color color) {
    DrawRectangleRounded(layout.picker_panel, 0.08f, 8, ink);
    DrawRectangleRoundedLinesEx(layout.picker_panel, 0.08f, 8, 2.0f, line);

    const u32 controls[3] = {menu_control_color_r, menu_control_color_g, menu_control_color_b};
    for (int i = 0; i < 3; ++i) {
        const Rectangle track = layout.color_slider[i];
        const u32 control = controls[i];
        const int value = color_component(color, control);
        draw_slider(renderer, track, slider_label(control), value, 0, 255, slider_accent(control));

    }
}

static Rectangle session_row_rect(const MenuLayout& layout, int visible_index) {
    const float pad = 6.0f * layout.scale;
    const float row_h = 42.0f * layout.scale;
    return {
        layout.session_list.x + pad,
        layout.session_list.y + pad + static_cast<float>(visible_index) * row_h,
        layout.session_list.width - pad * 2.0f,
        row_h - 4.0f * layout.scale
    };
}

static Rectangle world_row_rect(const MenuLayout& layout, int visible_index) {
    const float pad = 6.0f * layout.scale;
    const float row_h = 42.0f * layout.scale;
    const float column_width = (layout.world_list.width - pad) * .5f;
    constexpr int rows = max_visible_world_rows / 2;
    return {layout.world_list.x + pad + (visible_index / rows) * column_width,
            layout.world_list.y + pad + (visible_index % rows) * row_h,
            column_width - pad, row_h - 4 * layout.scale};
}

static Rectangle session_delete_rect(Rectangle row, float scale) {
    const float size = fminf(30.0f * scale, row.height - 6.0f * scale);
    return {row.x + row.width - size - 6.0f * scale, row.y + (row.height - size) * 0.5f, size, size};
}

static void draw_session_dropdown(const MenuScreen& menu, const MenuLayout& layout) {
    if (!menu.sessions_open) return;

    DrawRectangleRounded(layout.session_list, 0.06f, 8, ink);
    DrawRectangleRoundedLinesEx(layout.session_list, 0.06f, 8, 1.5f, line);

    const int scroll = menu.session_scroll < 0 ? 0 : menu.session_scroll;
    const u32 visible = menu.session_count > static_cast<u32>(scroll)
        ? static_cast<u32>(fminf(static_cast<float>(max_visible_session_rows), static_cast<float>(menu.session_count - static_cast<u32>(scroll))))
        : 0;

    if (visible == 0) {
        draw_ui_text(menu.renderer, "no previous sessions", {layout.session_list.x + 14.0f * layout.scale, layout.session_list.y + 18.0f * layout.scale}, 20.0f * layout.scale, Color{155, 164, 176, 255});
        return;
    }

    const Vector2 mouse = GetMousePosition();
    for (u32 i = 0; i < visible; ++i) {
        const int session_index = scroll + static_cast<int>(i);
        Rectangle row = session_row_rect(layout, static_cast<int>(i));
        const bool hot = point_in_rect(mouse, row);
        DrawRectangleRounded(row, 0.08f, 6, hot ? Color{45, 77, 75, 255} : panel);

        Rectangle del = session_delete_rect(row, layout.scale);
        const bool deleting = session_index == menu.deleting_session_index;
        if (deleting) {
            DrawRectangleRounded({del.x, del.y + del.height * (1.0f - menu.delete_progress), del.width, del.height * menu.delete_progress}, 0.18f, 8, Color{165, 42, 50, 255});
        }
        DrawRectangleRoundedLinesEx(del, 0.18f, 8, 2.0f, deleting ? Color{255, 130, 138, 255} : Color{190, 198, 208, 255});
        draw_centered_text(menu.renderer, "X", del, 19.0f * layout.scale, WHITE);

        const char* name = (menu.session_names && menu.session_names[session_index]) ? menu.session_names[session_index] : "";
        const float size = fit_text_size(menu.renderer, name, 22.0f * layout.scale, row.width - del.width - 28.0f * layout.scale);
        const Vector2 m = measure_ui_text(menu.renderer, name, size);
        draw_ui_text(menu.renderer, name, {row.x + 12.0f * layout.scale, row.y + (row.height - m.y) * 0.5f - 1.0f}, size, WHITE);
    }

    if (menu.session_count > max_visible_session_rows) {
        const float track_h = layout.session_list.height - 16.0f * layout.scale;
        const float max_scroll = static_cast<float>(menu.session_count - max_visible_session_rows);
        const float thumb_h = fmaxf(24.0f * layout.scale, track_h * (static_cast<float>(max_visible_session_rows) / static_cast<float>(menu.session_count)));
        const float t = max_scroll > 0.0f ? clampf(static_cast<float>(scroll) / max_scroll, 0.0f, 1.0f) : 0.0f;
        Rectangle thumb{
            layout.session_list.x + layout.session_list.width - 9.0f * layout.scale,
            layout.session_list.y + 8.0f * layout.scale + (track_h - thumb_h) * t,
            4.0f * layout.scale,
            thumb_h
        };
        DrawRectangleRounded(thumb, 0.8f, 4, Color{185, 193, 204, 255});
    }
}

static void draw_world_dropdown(const MenuScreen& menu, const MenuLayout& layout) {
    if (!menu.worlds_open) return;

    DrawRectangleRounded(layout.world_list, 0.06f, 8, ink);
    DrawRectangleRoundedLinesEx(layout.world_list, 0.06f, 8, 1.5f, line);

    const u32 scroll = std::min(menu.world_count, static_cast<u32>(std::max(menu.world_scroll, 0)));
    const u32 visible = std::min(max_visible_world_rows, menu.world_count - scroll);
    const Vector2 mouse = GetMousePosition();
    for (u32 i = 0; i < visible; ++i) {
        Rectangle row = world_row_rect(layout, static_cast<int>(i));
        const bool hot = point_in_rect(mouse, row);
        DrawRectangleRounded(row, 0.08f, 6, hot ? Color{45, 77, 75, 255} : panel);

        const u32 index = scroll + i;
        const char* key = menu.world_names ? menu.world_names[index] : nullptr;
        const char* name = world_label(key);
        const bool selected = key && menu.world_name && std::strcmp(key, menu.world_name) == 0;
        const float size = fit_text_size(menu.renderer, name, 22.0f * layout.scale, row.width - 24.0f * layout.scale);
        const Vector2 m = measure_ui_text(menu.renderer, name, size);
        draw_ui_text(menu.renderer, name, {row.x + 12.0f * layout.scale, row.y + (row.height - m.y) * 0.5f - 1.0f}, size, selected ? brass : ivory);
    }
    if (menu.world_count > max_visible_world_rows) {
        const float height = layout.world_list.height - 16 * layout.scale;
        const float thumb = height * max_visible_world_rows / menu.world_count;
        const float t = static_cast<float>(menu.world_scroll) / (menu.world_count - max_visible_world_rows);
        DrawRectangleRounded({layout.world_list.x + layout.world_list.width - 9 * layout.scale,
            layout.world_list.y + 8 * layout.scale + (height - thumb) * t, 4 * layout.scale, thumb},
            0.8f, 4, Color{185,193,204,255});
    }
}

static Rectangle slider_hit_rect(Rectangle track) {
    const float unit = track.height / 8.f;
    return {track.x - 14 * unit, track.y - 18 * unit, track.width + 28 * unit, track.height + 36 * unit};
}

static int value_from_slider(Rectangle track, Vector2 mouse, int min_value, int max_value, bool discrete) {
    const float t = clampf((mouse.x - track.x) / track.width, 0.0f, 1.0f);
    const float raw = static_cast<float>(min_value) + t * static_cast<float>(max_value - min_value);
    const int rounded = static_cast<int>(floorf(raw + 0.5f));
    if (!discrete) return rounded;
    return rounded < min_value ? min_value : (rounded > max_value ? max_value : rounded);
}

} // namespace

Texture2D demo_load_menu_backdrop() {
    const auto data = embedded_asset("menu_hub.png");
    if (data.empty()) return {};
    Image image = LoadImageFromMemory(".png", data.data(), static_cast<int>(data.size()));
    if (!IsImageValid(image)) return {};
    const Texture2D texture = LoadTextureFromImage(image);
    UnloadImage(image);
    if (IsTextureValid(texture)) SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    return texture;
}

void demo_draw_menu_contents(const MenuScreen& menu) {
    ClearBackground(ink);
    const MenuLayout layout = make_menu_layout();
    const Vector2 mouse = GetMousePosition();
    const float unit = layout.scale;
    const float width = float(GetScreenWidth()), height = float(GetScreenHeight());
    if (IsTextureValid(menu.backdrop)) {
        // Keep the arch in frame when the window changes aspect ratio.
        const float cover = fmaxf(width / menu.backdrop.width, height / menu.backdrop.height);
        const float w = menu.backdrop.width * cover, h = menu.backdrop.height * cover;
        DrawTextureEx(menu.backdrop, {(width - w) * .66f, (height - h) * .5f}, 0, cover, WHITE);
        const int solid = int(layout.world_arrow.x + layout.world_arrow.width + 15 * unit);
        DrawRectangle(0, 0, solid, int(height), {11, 29, 33, 246});
        DrawRectangleGradientH(solid, 0, int(width * .26f), int(height), {11, 29, 33, 246}, {11, 29, 33, 0});
    }
    // The title echoes the nested arches in the concourse.
    auto at = [&](float x, float y) { return scaled_point(layout.origin, unit, {x, y}); };
    const auto center = at(39, 78);
    DrawRing(center, 28 * unit, 38 * unit, 0, 360, 80, ivory);
    DrawRing(center, 18 * unit, 23 * unit, 0, 360, 64, brass);
    DrawRectanglePro({center.x, center.y, 10 * unit, 10 * unit}, {5 * unit, 5 * unit}, 45, brass);
    DrawRectangleRec(scaled_rect(layout.origin, unit, {91, 42, 11, 72}), ivory);
    DrawRectangleRec(scaled_rect(layout.origin, unit, {102, 103, 43, 11}), ivory);
    draw_ui_text(menu.renderer, "PLAYER", at(0, 141), 19 * unit, sage);
    draw_ui_text(menu.renderer, "SESSION", at(0, 234), 19 * unit, sage);
    draw_ui_text(menu.renderer, "WORLD", at(0, 327), 19 * unit, sage);
    draw_text_field(menu.renderer, layout.player, menu.player_name, "Your name", menu.active_field == menu_input_player, point_in_rect(mouse, layout.player));
    draw_text_field(menu.renderer, layout.session, menu.session_name, "Session name", menu.active_field == menu_input_session, point_in_rect(mouse, layout.session));
    draw_arrow_button(layout.session_arrow, menu.sessions_open, point_in_rect(mouse, layout.session_arrow));
    draw_text_field(menu.renderer, layout.world, world_label(menu.world_name), "", false, point_in_rect(mouse, layout.world));
    draw_arrow_button(layout.world_arrow, menu.worlds_open, point_in_rect(mouse, layout.world_arrow));
    draw_button(menu.renderer, layout.host, "Host session", point_in_rect(mouse, layout.host), true);
    if (menu.steam_available)
        draw_button(menu.renderer, layout.join, "Join from clipboard", point_in_rect(mouse, layout.join));
    DrawCircleV(layout.color_center, layout.color_radius, menu.player_color);
    DrawRing(layout.color_center, 20 * unit, 22 * unit, 0, 360, 48,
             menu.color_picker_open || point_in_circle(mouse, layout.color_center, layout.color_radius + 5) ? brass : ivory);
    if (menu.status && menu.status[0]) {
        const bool local = std::strcmp(menu.status, "Offline build; Steamworks disabled") == 0;
        const char* status = local ? "Local play" : menu.status;
        const Vector2 position = menu.steam_available ? layout.status_pos : at(0, 514);
        const float size = fit_text_size(menu.renderer, status, 20 * unit, layout.host.width);
        draw_ui_text(menu.renderer, status, position, size, sage);
    }
    if (menu.color_picker_open) draw_color_picker(menu.renderer, layout, menu.player_color);
    draw_session_dropdown(menu, layout);
    draw_world_dropdown(menu, layout);
}

void demo_draw_menu_screen(const MenuScreen& menu) {
    BeginDrawing();
    demo_draw_menu_contents(menu);
    EndDrawing();
}

MenuHit demo_menu_hit_test(bool color_picker_open, bool sessions_open, bool worlds_open, int session_scroll, u32 session_count, u32 world_count, Vector2 mouse) {
    const MenuLayout layout = make_menu_layout();
    if (color_picker_open) {
        if (point_in_rect(mouse, slider_hit_rect(layout.color_slider[0]))) return {menu_control_color_r};
        if (point_in_rect(mouse, slider_hit_rect(layout.color_slider[1]))) return {menu_control_color_g};
        if (point_in_rect(mouse, slider_hit_rect(layout.color_slider[2]))) return {menu_control_color_b};
        if (point_in_rect(mouse, layout.picker_panel)) return {};
    }
    if (worlds_open && point_in_rect(mouse, layout.world_list)) {
        const u32 visible = static_cast<u32>(fminf(
            static_cast<float>(max_visible_world_rows),
            static_cast<float>(world_count)));
        for (u32 i = 0; i < visible; ++i) {
            if (point_in_rect(mouse, world_row_rect(layout, static_cast<int>(i)))) {
                return {menu_control_world_item, -1, static_cast<int>(i)};
            }
        }
        return {};
    }
    if (sessions_open && point_in_rect(mouse, layout.session_list)) {
        const int scroll = session_scroll < 0 ? 0 : session_scroll;
        const u32 visible = session_count > static_cast<u32>(scroll)
            ? static_cast<u32>(fminf(static_cast<float>(max_visible_session_rows), static_cast<float>(session_count - static_cast<u32>(scroll))))
            : 0;
        for (u32 i = 0; i < visible; ++i) {
            const int session_index = scroll + static_cast<int>(i);
            Rectangle row = session_row_rect(layout, static_cast<int>(i));
            if (!point_in_rect(mouse, row)) continue;
            if (point_in_rect(mouse, session_delete_rect(row, layout.scale))) return {menu_control_session_delete, session_index};
            return {menu_control_session_item, session_index};
        }
        return {};
    }
    if (point_in_circle(mouse, layout.color_center, layout.color_radius + 5.0f)) return {menu_control_color};
    if (point_in_rect(mouse, layout.player)) return {menu_control_player};
    if (point_in_rect(mouse, layout.session)) return {menu_control_session};
    if (point_in_rect(mouse, layout.session_arrow)) return {menu_control_session_dropdown};
    if (point_in_rect(mouse, layout.world) || point_in_rect(mouse, layout.world_arrow)) return {menu_control_world_dropdown};
    if (point_in_rect(mouse, layout.host)) return {menu_control_host};
    if (point_in_rect(mouse, layout.join)) return {menu_control_join};
    return {};
}

int demo_menu_color_value_from_mouse(u32 control, Vector2 mouse) {
    const MenuLayout layout = make_menu_layout();
    if (control == menu_control_color_r) return value_from_slider(layout.color_slider[0], mouse, 0, 255, true);
    if (control == menu_control_color_g) return value_from_slider(layout.color_slider[1], mouse, 0, 255, true);
    if (control == menu_control_color_b) return value_from_slider(layout.color_slider[2], mouse, 0, 255, true);
    return 0;
}

static void draw_pause_controls(const PauseScreen& pause) {
    const PauseLayout layout = make_pause_layout();

    draw_ui_text(
        pause.renderer,
        "DISPLAY",
        scaled_point(layout.origin, layout.scale, {70.0f, 25.0f}),
        24.0f * layout.scale,
        sage);
    const bool fast=pause.renderer && pause.renderer->fast_lighting;
    draw_ui_text(pause.renderer,"LIGHTING MODE",scaled_point(layout.origin,layout.scale,{70,520}),22*layout.scale,sage);
    draw_ui_text(
        pause.renderer,
        fast || !pause.lighting.enabled ? "CASCADE SETTINGS   /   INACTIVE" : "RADIANCE CASCADES",
        scaled_point(layout.origin, layout.scale, {630.0f, 25.0f}),
        24.0f * layout.scale,
        sage);

    draw_slider(pause.renderer, layout.fov_slider, "Field of view", pause.fov, 60, 120, Color{86, 167, 255, 255});

    char scale_label[32]{};
    std::snprintf(scale_label, sizeof(scale_label), "Render scale  1/%d", 1 << pause.scale_power);
    draw_ui_text(pause.renderer, scale_label, {layout.scale_slider.x, layout.scale_slider.y - 34.0f * layout.scale}, 24.0f * layout.scale, WHITE);
    DrawRectangleRounded(layout.scale_slider, 0.8f, 8, Color{76, 82, 92, 255});
    const float t = static_cast<float>(pause.scale_power) / 4.0f;
    DrawRectangleRounded({layout.scale_slider.x, layout.scale_slider.y, layout.scale_slider.width * t, layout.scale_slider.height}, 0.8f, 8, Color{103, 218, 151, 255});
    const Vector2 scale_thumb = {layout.scale_slider.x + layout.scale_slider.width * t, layout.scale_slider.y + layout.scale_slider.height * 0.5f};
    DrawCircleV(scale_thumb, 11.0f * layout.scale, BLACK);
    DrawCircleLinesV(scale_thumb, 11.0f * layout.scale, WHITE);

    draw_slider(
        pause.renderer,
        layout.render_radius_slider,
        "Render radius",
        pause.render_radius,
        pause_render_radius_min,
        pause_render_radius_max,
        Color{226, 183, 91, 255});

    char probe_value[16]{};
    const int probe_index = static_cast<int>(clampf(static_cast<float>(pause.lighting.probe_extra_levels), 0.0f, 2.0f));
    std::snprintf(probe_value, sizeof(probe_value), "%d^3", 8 << probe_index);
    draw_choice_slider(
        pause.renderer, layout.lighting_probe_slider, "Finest probes", probe_value,
        probe_index, 3, Color{174, 112, 231, 255});

    char iteration_value[16]{};
    const int iterations = static_cast<int>(clampf(static_cast<float>(pause.lighting.cascade_iterations), 1.0f, 3.0f));
    std::snprintf(iteration_value, sizeof(iteration_value), "%d", iterations);
    draw_choice_slider(
        pause.renderer, layout.lighting_iterations_slider, "Cascade passes", iteration_value,
        iterations - 1, 3, Color{154, 122, 230, 255});

    char indirect_value[16]{};
    const int indirect_index = closest_option_index(pause.lighting.indirect_samples, indirect_sample_options);
    std::snprintf(indirect_value, sizeof(indirect_value), "%d", indirect_sample_options[indirect_index]);
    draw_choice_slider(
        pause.renderer, layout.lighting_indirect_slider, "Indirect rays", indirect_value,
        indirect_index, 5, Color{116, 153, 236, 255});

    char shadow_value[16]{};
    const int shadow_index = closest_option_index(pause.lighting.shadow_samples, shadow_sample_options);
    std::snprintf(shadow_value, sizeof(shadow_value), "%d", shadow_sample_options[shadow_index]);
    draw_choice_slider(
        pause.renderer, layout.lighting_shadow_slider, "Shadow rays", shadow_value,
        shadow_index, 5, Color{89, 180, 230, 255});

    char temporal_value[16]{};
    const int temporal_index = closest_option_index(pause.lighting.temporal_frames, temporal_frame_options);
    if (temporal_frame_options[temporal_index] == 0) std::snprintf(temporal_value, sizeof(temporal_value), "off");
    else std::snprintf(temporal_value, sizeof(temporal_value), "%d", temporal_frame_options[temporal_index]);
    draw_choice_slider(
        pause.renderer, layout.lighting_temporal_slider, "Temporal frames", temporal_value,
        temporal_index, 5, Color{89, 199, 195, 255});

    char lighting_radius_value[16]{};
    const int lighting_radius = static_cast<int>(clampf(
        static_cast<float>(pause.lighting.lighting_radius_chunks),
        static_cast<float>(pause_lighting_radius_min),
        static_cast<float>(pause_lighting_radius_max)));
    std::snprintf(lighting_radius_value, sizeof(lighting_radius_value), "%d", lighting_radius);
    draw_choice_slider(
        pause.renderer, layout.lighting_radius_slider, "Lighting radius", lighting_radius_value,
        lighting_radius - pause_lighting_radius_min,
        pause_lighting_radius_max - pause_lighting_radius_min + 1,
        Color{103, 218, 151, 255});

    const Vector2 mouse = GetMousePosition();
    draw_toggle_button(pause.renderer, layout.fullscreen_button, "Fullscreen", pause.fullscreen, point_in_rect(mouse, layout.fullscreen_button));
    draw_toggle_button(pause.renderer, layout.head_bob_button, "Head bob", pause.head_bob, point_in_rect(mouse, layout.head_bob_button));
    draw_toggle_button(pause.renderer, layout.fps_counter_button, "FPS", pause.show_fps, point_in_rect(mouse, layout.fps_counter_button));
    draw_button(pause.renderer,layout.editor_button,"Edit world  F2",point_in_rect(mouse,layout.editor_button));
    draw_button(pause.renderer,layout.fast_button,"Fast",point_in_rect(mouse,layout.fast_button),pause.lighting.enabled && fast);
    draw_button(pause.renderer,layout.cascades_button,"Cascades",point_in_rect(mouse,layout.cascades_button),pause.lighting.enabled && !fast);
    draw_toggle_button(pause.renderer,layout.lighting_enabled_button,"Light",pause.lighting.enabled,point_in_rect(mouse,layout.lighting_enabled_button));
    draw_toggle_button(pause.renderer, layout.lighting_jitter_button, "Jitter", pause.lighting.jitter, point_in_rect(mouse, layout.lighting_jitter_button));
    draw_toggle_button(pause.renderer, layout.lighting_corner_button, "Corners", pause.lighting.corner_merge, point_in_rect(mouse, layout.lighting_corner_button));
    draw_button(pause.renderer, layout.continue_button, "Resume", point_in_rect(mouse, layout.continue_button), true);
    draw_button(pause.renderer, layout.first_menu_button, "Leave session", point_in_rect(mouse, layout.first_menu_button));
}

void demo_draw_pause_contents(const PauseScreen& pause) {
    ClearBackground(ink);
    draw_pause_controls(pause);
}

void demo_draw_pause_screen(const PauseScreen& pause) {
    BeginDrawing();
    demo_draw_pause_contents(pause);
    EndDrawing();
}

void demo_draw_pause_overlay_screen(const PauseScreen& pause) {
    BeginDrawing();
    renderer_draw_target_to_screen(pause.renderer);
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{8, 25, 28, 211});
    draw_pause_controls(pause);
    if (pause.show_fps) DrawFPS(10, 10);
    EndDrawing();
}

PauseHit demo_pause_hit_test(Vector2 mouse) {
    const PauseLayout layout = make_pause_layout();
    if (point_in_rect(mouse, slider_hit_rect(layout.fov_slider))) return {pause_control_fov};
    if (point_in_rect(mouse, slider_hit_rect(layout.scale_slider))) return {pause_control_scale};
    if (point_in_rect(mouse, slider_hit_rect(layout.render_radius_slider))) return {pause_control_render_radius};
    if (point_in_rect(mouse, slider_hit_rect(layout.lighting_probe_slider))) return {pause_control_lighting_probe_levels};
    if (point_in_rect(mouse, slider_hit_rect(layout.lighting_iterations_slider))) return {pause_control_lighting_iterations};
    if (point_in_rect(mouse, slider_hit_rect(layout.lighting_indirect_slider))) return {pause_control_lighting_indirect_samples};
    if (point_in_rect(mouse, slider_hit_rect(layout.lighting_shadow_slider))) return {pause_control_lighting_shadow_samples};
    if (point_in_rect(mouse, slider_hit_rect(layout.lighting_temporal_slider))) return {pause_control_lighting_temporal_frames};
    if (point_in_rect(mouse, slider_hit_rect(layout.lighting_radius_slider))) return {pause_control_lighting_radius};
    if (point_in_rect(mouse, layout.fullscreen_button)) return {pause_control_fullscreen};
    if (point_in_rect(mouse, layout.head_bob_button)) return {pause_control_head_bob};
    if (point_in_rect(mouse, layout.editor_button)) return {pause_control_editor};
    if (point_in_rect(mouse, layout.fast_button)) return {pause_control_fast};
    if (point_in_rect(mouse, layout.cascades_button)) return {pause_control_cascades};
    if (point_in_rect(mouse, layout.fps_counter_button)) return {pause_control_fps_counter};
    if (point_in_rect(mouse, layout.lighting_enabled_button)) return {pause_control_lighting_enabled};
    if (point_in_rect(mouse, layout.lighting_jitter_button)) return {pause_control_lighting_jitter};
    if (point_in_rect(mouse, layout.lighting_corner_button)) return {pause_control_lighting_corner_merge};
    if (point_in_rect(mouse, layout.continue_button)) return {pause_control_continue};
    if (point_in_rect(mouse, layout.first_menu_button)) return {pause_control_first_menu};
    return {};
}

int demo_pause_value_from_mouse(u32 control, Vector2 mouse) {
    const PauseLayout layout = make_pause_layout();
    if (control == pause_control_fov) return value_from_slider(layout.fov_slider, mouse, 60, 120, true);
    if (control == pause_control_scale) return value_from_slider(layout.scale_slider, mouse, 0, 4, true);
    if (control == pause_control_render_radius) return value_from_slider(layout.render_radius_slider, mouse, pause_render_radius_min, pause_render_radius_max, true);
    if (control == pause_control_lighting_probe_levels) return value_from_slider(layout.lighting_probe_slider, mouse, 0, 2, true);
    if (control == pause_control_lighting_iterations) return value_from_slider(layout.lighting_iterations_slider, mouse, 1, 3, true);
    if (control == pause_control_lighting_indirect_samples) {
        return indirect_sample_options[value_from_slider(layout.lighting_indirect_slider, mouse, 0, 4, true)];
    }
    if (control == pause_control_lighting_shadow_samples) {
        return shadow_sample_options[value_from_slider(layout.lighting_shadow_slider, mouse, 0, 4, true)];
    }
    if (control == pause_control_lighting_temporal_frames) {
        return temporal_frame_options[value_from_slider(layout.lighting_temporal_slider, mouse, 0, 4, true)];
    }
    if (control == pause_control_lighting_radius) {
        return value_from_slider(
            layout.lighting_radius_slider, mouse, pause_lighting_radius_min, pause_lighting_radius_max, true);
    }
    return 0;
}

} // namespace ol
