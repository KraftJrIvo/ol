#pragma once
#include "engine/workshop.h"
#include "engine/net.h"
#include "engine/render.h"
#include <deque>

namespace ol {
struct DemoApp;
struct EditHistory {
    BuildChange undo;
    BuildObject redo;
};
enum class EditAction { create, undo, redo, play };
struct EditorState {
    BuildScene scene;
    struct Cursor {u64 peer=0; u32 sent=0; bool ready=false, shared=false;};
    std::array<Cursor,max_players> cursors{};
    struct Author {u64 peer; int request;};
    std::vector<Author> authors;
    std::vector<EditHistory> undo, redo;
    bool shared=true, synced=false;
    int pending=0, next_request=0;
    EditAction pending_action=EditAction::create;
    double requested_at=0;
    bool active=false, placing=false, linking=false, dragging=false, looking=false, naming=false;
    bool show_grid=true, drawer=false, show_help=false;
    bool original=false, ghost=false, first_person=false;
    Vector2 cursor_home{};
    CameraView camera{};
    u32 selected=0, selected_version=0;
    BuildObject brush{}, first{}, preview{};
    Vector3 anchor{}, anchor_normal{};
    Vector2 drag_mouse{};
    int tab=0, scroll=0, group=0, step=2;
    u32 room_template=0;
    std::string name, status, field, value;
    double until=0;
};

using EditorSend = bool(*)(NetSession*,u64,NetPacketType,int,const std::string&);
bool editor_change(DemoApp& app, BuildChange change, EditAction action=EditAction::create,
                   EditorSend send=net_send_structure_message);
bool editor_history(DemoApp& app,bool redo,EditorSend send=net_send_structure_message);
void editor_sync(DemoApp& app,EditorSend send=net_send_structure_message);
void editor_restore(DemoApp& app,std::string_view data);
void editor_enter(DemoApp& app,CameraView view);
void editor_load_library(DemoApp& app);
void editor_leave(DemoApp& app);
bool editor_first_person(DemoApp& app,bool enabled);
void editor_follow_player(DemoApp& app);
void editor_update(DemoApp& app);
void editor_pointer(DemoApp& app,Vector2 pixel,bool press,bool held);
void editor_draw(DemoApp& app);
bool editor_use_switch(DemoApp& app);
void editor_status(EditorState& editor,std::string text);
void editor_select(EditorState& state,u32 id);
bool editor_visit(DemoApp& app,u32 id);
} // namespace ol
