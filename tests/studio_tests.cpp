#include "demo/demo.h"
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace {
using namespace ol;
using K=BuildKind;
void require(bool condition,const std::string& msg) {
    if (!condition) throw std::runtime_error(msg);
}
void session(DemoApp& a,const std::filesystem::path& output) {
    std::snprintf(a.world_name,sizeof(a.world_name),"studio");
    std::snprintf(a.session_name,sizeof(a.session_name),"Coastal test");
    require(demo_prepare_host_session(&a),"prepare");
    a.in_game=true;
    a.renderer.fast_lighting=true;
    a.renderer.lighting.enabled=true;
    demo_generate_world(&a);
    auto& e=a.editor;
    const u32 first=a.dimension_id;
    auto* d=world_get_dimension(&a.world,first);
    require(d && std::string(d->name)=="Studio" && d->physics.boxes.count,"starter pad");
    auto* p=arena_get(&d->players,a.local_player_id);
    editor_enter(a,demo_player_view(&a,d,p));
    require(e.active && e.camera.anchor.dimension==first,"enter editor");
    auto click=[&](float x,float y) {
        auto pixel=Vector2{x,y}*(720.f/700);
        editor_pointer(a,pixel,true,true);
        editor_pointer(a,pixel,false,false);
    };
    auto capture=[&](const char* name) {
        editor_draw(a);
        editor_draw(a);
        auto image=LoadImageFromScreen();
        require(IsImageValid(image) && ExportImage(image,(output/name).string().c_str()),"capture");
        UnloadImage(image);
    };
    click(80,250);
    require(e.placing && e.brush.kind==K::block,"block tool");
    click(440,414);
    require(e.scene.records.size()==1,"place");
    click(90,90);
    click(440,414);
    require(e.selected==1,"select built object");
    click(1209,251);
    require(e.scene.records[0].object.size.x>1,"stepper");
    require(editor_history(a,false) && editor_history(a,true),"history");
    const auto& block=e.scene.records[0];
    PaintedPixel stroke;
    stroke.mesh_id=block.meshes[0];
    stroke.center=make_world_pos(first,block.object.center+Vector3{0,.5f,0},16);
    require(dimension_paint_pixel(d,stroke),"paint a built block");
    auto moved=block.object;
    moved.center.x+=2;
    require(editor_change(a,{1,block.version,moved}) && d->painted_pixels.size()==1 &&
        std::abs(world_delta_meters(d->painted_pixels.front().center,stroke.center,16).x-2)<.001f,
        "paint follows edits");
    require(editor_history(a,false),"undo painted move");
    auto remove=build_brush(K::erase);
    remove.dimension=first;
    require(editor_change(a,{1,block.version,remove}) && d->painted_pixels.empty(),"delete painted block");
    require(editor_history(a,false) && d->painted_pixels.size()==1,"undo restores strokes");
    auto put=[&](BuildObject o) {
        require(editor_change(a,{0,0,o}),e.status);
        return u32(e.scene.records.size());
    };
    auto piece=[&](K k,Vector3 center) {
        auto o=build_brush(k);
        o.dimension=first;o.center=center;
        return o;
    };
    auto terrace=piece(K::slab,{0,.15f,-3});
    terrace.size={7,.3f,3};
    put(terrace);
    for (int sign:{-1,1}) {
        put(piece(K::column,{sign*2.25f,1.8f,-3}));
        put(piece(K::lamp,{sign*2.25f,3.55f,-3}));
        put(piece(K::tree,{sign*4.f,2.f,-.5f}));
    }
    auto sprite=piece(K::sprite,{1.8f,.5f,-.1f});
    sprite.texture=406;
    put(sprite);
    auto area=piece(K::area,{});
    area.name="Garden / 2";
    auto dest=e.scene.records[put(area)-1].object.destination;
    require(e.camera.anchor.dimension==dest && a.dimension_id==first,"visit leaves avatar in place");
    auto tree=build_brush(K::tree);
    tree.dimension=dest;
    tree.center={0,2,-4};
    put(tree);
    auto wall=piece(K::door_wall,{0,1.5f,0});
    wall.color={198,151,101,255};
    wall.outline=false;
    put(wall);
    require(editor_visit(a,first),"return to original");
    click(160,132);
    click(80,250);
    require(e.placing && e.brush.kind==K::portal,"choose portal tool");
    e.camera.pitch=-.15f;
    click(622,350);
    require(e.linking && Vector3Distance(e.first.center,{0,1.125f,0})<.001f,"snap to door opening");
    require(editor_visit(a,dest) && e.linking,"keep entrance on area change");
    e.camera.anchor=make_world_pos(dest,{0,1.5f,3},16);
    e.camera.pitch=-std::atan(.5f);
    click(622,350);
    const auto id=u32(e.scene.records.size());
    require(!e.linking && e.scene.records.back().object.kind==K::portal,"create second end");
    require(editor_visit(a,first),"visit entrance");
    editor_select(e,id);
    e.camera.anchor=make_world_pos(first,{0,3.5f,6},16);
    e.camera.pitch=-.39f;
    capture("studio.png");
    e.tab=2;
    capture("sprites.png");
    e.drawer=true;
    capture("areas.png");
    e.drawer=false;
    require(demo_travel_to(&a,first,{0,.05f,1},0,-.48f),"approach");
    click(80,132);
    click(80,250);
    require(e.placing && e.brush.kind==K::block,"choose block from library");
    click(676,24);
    require(e.first_person && a.mouse_captured && e.camera.anchor.dimension==first,"first-person tool");
    const auto before=e.scene.records.size();
    editor_pointer(a,{3,4},true,true);
    editor_pointer(a,{2,4},false,false);
    require(e.scene.records.size()==before+1 && e.scene.records.back().object.dimension==dest,
        "crosshair places a block through a doorway with the cursor offscreen");
    capture("first-person.png");
    require(editor_history(a,false),"undo transmitted placement");
    a.input.move={0,1};
    for (int i=0;i<120 && a.dimension_id==first;++i) {
        demo_fixed_step(&a,1.f/60);
        editor_follow_player(a);
    }
    require(a.dimension_id==dest && e.first_person && e.camera.anchor.dimension==dest,"edit camera crosses portal");
    require(editor_first_person(a,false) && !a.mouse_captured,"return to tools");
    editor_leave(a);
    auto loop=build_brush(K::loop);
    loop.center={0,3.75f,0};
    loop.dimension=dest;
    put(loop);
    require(demo_travel_to(&a,dest,{2,.05f,-7},0,0),"walk to seam");
    a.input.move={0,1};
    for (int i=0;i<55;++i) demo_fixed_step(&a,1.f/60);
    auto* garden=world_get_dimension(&a.world,dest);
    auto* local=arena_get(&garden->players,a.local_player_id);
    auto feet=world_delta_meters(player_feet_pos(garden,local),{},16);
    require(feet.z>0 && feet.y>-.05f && feet.y<.25f,"loop crossing retains floor");
    area.name="Copy of corridor";
    area.channel=2;
    const auto copy=e.scene.records[put(area)-1].object.destination;
    const auto n=world_get_dimension(&a.world,copy)->meshes.count;
    require(n>1 && e.scene.templates[copy]==2,"instantiate layout");
    auto journal=e.scene.journal;
    e.shared=false;
    demo_record_world_state(&a);
    demo_save_profile(&a);
    demo_load_profile(&a);
    demo_generate_world(&a);
    require(a.dimension_id==dest && !e.shared && e.scene.journal==journal,"reopen profile");
    require(world_get_dimension(&a.world,dest)->portals.size()==5,"restore links");
    require(world_get_dimension(&a.world,first)->sprites.count==1,"restore sprites");
    require(world_get_dimension(&a.world,first)->painted_pixels.size()==1,"restore paint");
    require(world_get_dimension(&a.world,copy)->meshes.count==n && e.scene.templates[copy]==2,"restore template");
    // Raylib 6 automation events, using actual input collection and drawing.
    // Keep each key down an extra frame to check for duplicate transitions.
    auto press=[&](int key) {
        PlayAutomationEvent({0,2,{key}});
        require(demo_update_and_draw(&a) && demo_update_and_draw(&a),"key down");
        PlayAutomationEvent({0,1,{key}});
        require(demo_update_and_draw(&a),"key up");
    };
    press(KEY_F2);
    require(e.active && e.first_person,"F2 enters first-person editing");
    press(KEY_SEVEN);
    require(e.placing && e.brush.kind==K::lamp,"numeric toolbar");
    press(KEY_TAB);
    require(e.active && !e.first_person,"Tab opens inspector");
    press(KEY_TAB);
    require(e.first_person && e.brush.kind==K::lamp,"Tab keeps selected tool");
    press(KEY_F2);
    require(!e.active && !a.paused,"F2 leaves first person exactly once");
    press(KEY_F2);
    press(KEY_TAB);
    press(KEY_F2);
    require(!e.active && !a.paused,"F2 leaves inspector exactly once");
    std::printf("Studio passed with %zu edits, %u areas and 2 crossings\n",journal.size(),a.world.dimensions.count);
}
}
int run_studio_tests() {
    namespace fs=std::filesystem;
    auto output=fs::absolute("test-output/studio");
    fs::create_directories(output);
    auto original=fs::current_path();
    auto isolated=fs::temp_directory_path()/("ol-studio-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(isolated)) return 1;
    fs::current_path(isolated);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(1280,720,"OL studio");
    auto app=std::make_unique<ol::DemoApp>();
    ol::renderer_init(&app->renderer);
    int result=0;
    try {session(*app,output);}
    catch (const std::exception& ex) {std::fprintf(stderr,"Studio failed: %s\n",ex.what());result=1;}
    ol::renderer_shutdown(&app->renderer);
    ol::structure_x_shutdown_audio();
    CloseWindow();
    fs::current_path(original);
    fs::remove_all(isolated);
    return result;
}
