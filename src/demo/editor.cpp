#include "demo/demo.h"
#include "demo/school_worlds.h"
#include "demo/structure_x_catalogue.h"
#include "demo/room_templates.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace ol {
using K=BuildKind;
void editor_load_library(DemoApp& a) {
    static const BuildLibrary library=[] {
        BuildLibrary result;
        structure_x_catalogue(result);
        return result;
    }();
    a.editor.scene.library=&library;
    auto& r=a.renderer;
    if (!r.white_ready || !IsWindowReady()) return;
    if (!r.content_textures.contains(400)) register_school_textures(&r);
    if (!r.content_textures.contains(128)) register_structure_x_textures(&r);
}

void editor_enter(DemoApp& a,CameraView view) {
    auto& e=a.editor;
    auto* d=world_get_dimension(&a.world,view.anchor.dimension);
    if (!d || !e.synced || (!e.shared && a.net.mode==net_client)) return;
    editor_load_library(a);
    editor_select(e,0);
    e.active=true;
    e.drawer=e.show_help=e.naming=e.looking=e.first_person=false;
    e.camera=view;
    e.camera.show_crosshair=e.camera.has_lighting_chunk=false;
    e.camera.anchor=worldpos_offset(view.anchor,{0,view.eye_height,0},d->chunk_size_m);
    e.camera.eye_height=0;
    if (e.camera.pitch>-.2f) e.camera.pitch=-.24f;
    a.mouse_captured=false;
    a.input={};
    a.actions={};
    if (IsWindowReady()) EnableCursor();
}
void editor_leave(DemoApp& a) {
    auto& e=a.editor;
    e.active=e.looking=e.first_person=false;
    editor_select(e,0);
    a.mouse_captured=a.suppress_primary_until_release=true;
    a.input={};
    a.actions={};
    a.previous_feet={};
    if (IsWindowReady()) DisableCursor();
}
void editor_follow_player(DemoApp& a) {
    auto& e=a.editor;
    auto* d=world_get_dimension(&a.world,a.dimension_id);
    auto* p=d?arena_get(&d->players,a.local_player_id):nullptr;
    if (!p || !e.first_person) return;
    auto current=demo_player_view(&a,d,p);
    current.show_crosshair=false;
    current.anchor=worldpos_offset(current.anchor,{0,current.eye_height,0},d->chunk_size_m);
    current.eye_height=0;
    if (e.camera.anchor.dimension!=current.anchor.dimension ||
        Vector3Distance(world_delta_meters(current.anchor,e.camera.anchor,d->chunk_size_m),{})>3.f) {
        e.dragging=e.ghost=false;
        if (!e.placing) editor_select(e,0);
    }
    e.camera=current;
}
bool editor_first_person(DemoApp& a,bool enabled) {
    auto& e=a.editor;
    if (!e.active) return false;
    if (enabled && e.camera.anchor.dimension!=a.dimension_id) {
        const auto id=e.camera.anchor.dimension;
        auto* d=world_get_dimension(&a.world,id);
        auto* from=world_get_dimension(&a.world,a.dimension_id);
        auto* p=from?arena_get(&from->players,a.local_player_id):nullptr;
        WorldPos spawn{};
        if (!d || !p || !player_find_spawn(d,p,demo_spawn(&a,id,d->chunk_size_m),&spawn) ||
            !demo_travel_to(&a,id,world_delta_meters(spawn,{},d->chunk_size_m),e.camera.yaw,e.camera.pitch)) {
            editor_status(e,"Set a spawn on a clear floor first");
            return false;
        }
    }
    e.first_person=a.mouse_captured=enabled;
    e.dragging=e.looking=e.drawer=e.show_help=e.naming=e.ghost=false;
    e.field.clear();
    a.input={};
    a.actions={};
    a.suppress_primary_until_release=true;
    editor_follow_player(a);
    if (IsWindowReady()) {
        if (enabled) DisableCursor();
        else {EnableCursor();SetMousePosition(GetScreenWidth()/2,GetScreenHeight()/2);}
    }
    return true;
}
bool editor_visit(DemoApp& a,u32 id) {
    auto* d=world_get_dimension(&a.world,id);
    if (!d) return false;
    auto& e=a.editor;
    if (!e.placing) editor_select(e,0);
    e.camera.anchor=worldpos_offset(demo_spawn(&a,id,d->chunk_size_m),{0,1.65f,0},d->chunk_size_m);
    e.camera.pitch=-.32f;
    e.camera.yaw=0;
    e.drawer=e.dragging=e.ghost=false;
    e.scroll=0;
    return true;
}

namespace {
constexpr K quick[]={K::erase,K::block,K::slab,K::wall,K::door_wall,K::stairs,K::lamp,K::portal,K::sphere};
constexpr Color panel{20,26,32,250},card{35,44,54,255},hover{54,69,81,255};
constexpr Color ink{230,236,237,255},muted{155,174,189,255},mint{127,229,196,255},gold{255,194,114,255};
constexpr float steps[]={.0625f,.125f,.25f,.5f,1,2};
constexpr Color swatch[]={
    {250,244,230,255},{199,194,177,255},{138,135,133,255},{72,82,91,255},{36,39,52,255},{152,124,103,255},
    {227,124,92,255},{246,177,103,255},{244,221,148,255},{158,184,108,255},{77,139,115,255},{115,220,198,255},
    {164,205,225,255},{119,153,205,255},{87,100,163,255},{166,142,215,255},{216,151,190,255},{255,255,255,255}
};
std::string number(float v) {
    char buf[32];
    std::snprintf(buf,sizeof(buf),"%.5g",std::abs(v)<.0001f?0.f:v);
    return buf;
}
Vector3 eye(const DemoApp& a) {
    auto p=a.editor.camera.anchor;
    return world_delta_meters(p,{},world_get_dimension(&a.world,p.dimension)->chunk_size_m);
}
void choose(EditorState& e,BuildObject o) {
    editor_select(e,0);
    e.brush=o;
    e.placing=true;
    e.drawer=e.naming=e.show_help=false;
}
const char* title(const EditorState& e,const BuildObject& o) {
    if (o.kind==K::asset && o.destination<e.scene.library->size())
        return (*e.scene.library)[o.destination].name.c_str();
    return build_name(o.kind);
}
void modify(DemoApp& a,BuildObject o) {
    auto& e=a.editor;
    if (e.placing) {e.brush=o;return;}
    if (e.selected || e.original) editor_change(a,{e.selected,e.selected_version,o});
}
void duplicate(EditorState& e) {
    auto o=e.brush;
    if (o.kind==K::source) {
        if (!o.channel) return;
        o.kind=K::block;
        o.destination=invalid_id;o.channel=0;o.solid=true;
    } else if (!e.selected && !(e.original && o.kind==K::sprite)) return;
    if (o.kind==K::sprite) {o.destination=invalid_id;o.outline=true;}
    choose(e,o);
}
void erase(DemoApp& a) {
    auto& e=a.editor;
    if (!e.selected) return;
    auto o=build_brush(K::erase);
    o.dimension=e.brush.dimension;
    editor_change(a,{e.selected,e.selected_version,o});
}
void focus(DemoApp& a,const BuildObject& o) {
    auto& e=a.editor;
    if (o.kind==K::sky) return;
    auto* d=world_get_dimension(&a.world,o.dimension);
    e.camera.pitch=-.32f;
    const float zoom=o.kind==K::light ? 3.f : std::max(2.f,Vector3Length(o.size)*.95f);
    e.camera.anchor=make_world_pos(o.dimension,o.center-forward_from_angles(e.camera.yaw,e.camera.pitch)*zoom,d->chunk_size_m);
}
void play(DemoApp& a,bool here) {
    auto& e=a.editor;
    auto id=e.camera.anchor.dimension;
    auto* d=world_get_dimension(&a.world,id);
    if (here || id!=a.dimension_id) {
        const auto* source=world_get_dimension(&a.world,a.dimension_id);
        const auto* player=source?arena_get(&source->players,a.local_player_id):nullptr;
        auto requested=here?e.camera.anchor:demo_spawn(&a,id,d->chunk_size_m);
        WorldPos safe{};
        if (!player || !player_find_spawn(d,player,requested,&safe)) {
            editor_status(e,"Move above a clear floor within 8 m");
            return;
        }
        if (!demo_travel_to(&a,id,world_delta_meters(safe,{},d->chunk_size_m),e.camera.yaw,e.camera.pitch)) {
            editor_status(e,"Could not enter this area");
            return;
        }
    }
    editor_leave(a);
}
void create_area(DemoApp& a) {
    auto& e=a.editor;
    if (e.name.find_first_not_of(' ')==std::string::npos) {editor_status(e,"Enter an area name");return;}
    auto o=build_brush(K::area);
    o.dimension=e.camera.anchor.dimension;
    o.name=e.name;
    o.channel=e.room_template;
    if (editor_change(a,{0,0,o})) e.naming=false;
}

// Widgets are evaluated once for input and once for paint. No rendered
// frame queues changes, and a panel click can never stamp into the viewport.
struct UI {
    DemoApp& a;
    EditorState& e;
    bool paint;
    float scale,w,h,right;
    Vector2 mouse;
    bool click;
    explicit UI(DemoApp& app,bool draw):a(app),e(a.editor),paint(draw) {
        scale=std::min(GetScreenWidth()/1160.f,GetScreenHeight()/700.f);
        scale=std::max(.1f,scale);
        w=GetScreenWidth()/scale;
        h=GetScreenHeight()/scale;
        right=w-236;
        mouse=GetMousePosition()/scale;
        click=!paint && !e.looking && !e.dragging && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    }
    bool over(float x,float y,float dx,float dy) const {
        return CheckCollisionPointRec(mouse,{x,y,dx,dy});
    }
    bool viewport() const {return over(220,58,right-220,h-100) && !e.show_help;}
    void box(float x,float y,float width,float height,Color c) const {
        if (paint) DrawRectangleRec({x*scale,y*scale,width*scale,height*scale},c);
    }
    void text(float x,float y,std::string s,Color c=ink,float size=16,float width=0,bool center=false) const {
        if (!paint) return;
        Font font=a.renderer.font_ready?a.renderer.font:GetFontDefault();
        if (a.renderer.font_ready) size*=1.14f;
        float spacing=.65f*scale;
        auto length=[&] {return MeasureTextEx(font,s.c_str(),size*scale,spacing).x/scale;};
        if (width>0 && length()>width-4) {
            while (!s.empty() && length()>width-17) s.pop_back();
            s+="..";
        }
        if (center) x+=(width-length())*.5f;
        DrawTextEx(font,s.c_str(),{std::round(x*scale),std::round(y*scale)},size*scale,spacing,c);
    }
    bool btn(float x,float y,float dx,float dy,const std::string& name,bool on=false,Color fg=ink) const {
        const bool hot=over(x,y,dx,dy) && !e.looking;
        box(x,y,dx,dy,on?mint:hot?hover:card);
        text(x,y+(dy-16)*.5f,name,on?panel:fg,16,dx,true);
        return hot && click;
    }
    int adjust(float y,const std::string& label,const std::string& value) const {
        const float x=right+16;
        text(x,y+6,label,muted,15);
        const bool numeric=label!="Plane" && label!="Repeat" && label!="Facing" && label!="Finish";
        const bool hot=numeric && over(x+99,y,76,28);
        if (hot && click) {
            e.field=label;e.value.clear();
        }
        bool focused=e.field==label;
        box(x+99,y,76,28,focused?mint:hot?hover:Color{13,19,24,255});
        text(x+99,y+6,focused?e.value+"_":value,focused?panel:ink,15,76,true);
        if (btn(x+69,y,28,28,"-")) return -1;
        if (btn(x+177,y,28,28,"+")) return 1;
        return 0;
    }
    void top() {
        box(0,0,w,58,panel);
        box(0,56,w,2,{62,80,89,255});
        text(17,17,"OL",mint,24);
        text(57,22,"STUDIO",ink,16);
        auto* d=world_get_dimension(&a.world,e.camera.anchor.dimension);
        if (btn(134,11,169,35,std::string(d->name)+"   v",e.drawer)) {
            e.drawer=!e.drawer;
            e.naming=false;
            e.scroll=0;
            e.show_help=false;
        }
        if (btn(311,11,63,35,"Undo",false,e.undo.empty()?muted:ink)) editor_history(a,false);
        if (btn(378,11,63,35,"Redo",false,e.redo.empty()?muted:ink)) editor_history(a,true);
        if (btn(449,11,56,35,"Grid",e.show_grid)) e.show_grid=!e.show_grid;
        if (btn(509,11,98,35,number(steps[e.step])+" m")) e.step=(e.step+1)%int(std::size(steps));
        if (btn(615,11,144,35,"First person  Tab",false,mint)) editor_first_person(a,true);
        const bool guest=a.net.mode==net_client && !a.net.lobby_owner;
        if (btn(w-388,11,122,35,e.shared?"Co-edit on":"Host only",false,e.shared?mint:gold) && !guest) {
            e.shared=!e.shared;
            a.profile_dirty=true;
        }
        if (btn(w-258,11,60,35,"Help",e.show_help)) e.show_help=!e.show_help;
        if (btn(w-190,11,93,35,"Play here")) play(a,true);
        if (btn(w-93,11,78,35,"Play",true)) play(a,false);
    }
    void list() {
        box(0,58,220,h-100,panel);
        if (e.drawer) {
            text(15,78,"AREAS",mint);
            if (e.naming) {
                box(14,103,192,34,card);
                text(20,112,e.name+"_",ink,16,184);
                if (btn(14,144,94,30,"Create",true)) create_area(a);
                if (btn(112,144,94,30,"Cancel")) e.naming=false;
                text(14,192,"STARTING LAYOUT",mint,14);
                static const auto names=room_template_names();
                const int rows=std::max(1,int((h-300)/32));
                if (!paint && over(0,58,220,h-100)) e.scroll-=int(GetMouseWheelMove()*3);
                e.scroll=std::clamp(e.scroll,0,std::max(0,int(names.size()+1)-rows));
                for (u32 i=e.scroll;i<=names.size() && i<u32(e.scroll+rows);++i) {
                    if (btn(14,219+32.f*(i-e.scroll),192,29,i?names[i-1]:"Blank   /   16 m",i==e.room_template))
                        e.room_template=i;
                }
                if (btn(14,h-80,94,30,"< Back")) e.scroll=std::max(0,e.scroll-rows);
                if (btn(112,h-80,94,30,"More >")) e.scroll+=rows;
                return;
            }
            if (btn(14,103,192,34,"+  New area",true)) {e.naming=true;e.scroll=0;e.room_template=0;e.name.clear();}
        } else {
            if (btn(14,74,192,34,"Select   /   move",!e.placing)) editor_select(e,0);
            static constexpr const char* tabs[]={"Build","Systems","Sprites","Structure X","Scene"};
            for (int i=0;i<5;++i) {
                if (btn(14+98.f*(i%2),120+34.f*(i/2),i==4?192:94,30,tabs[i],i==e.tab)) {
                    e.tab=i;e.scroll=0;
                }
            }
        }
        const float top=e.drawer?150:238;
        const int rows=std::max(1,int((h-top-86)/35));
        constexpr K architecture[]={K::block,K::slab,K::wall,K::door_wall,K::room,K::stairs,K::ramp,K::column,K::arch,K::house,K::tree,K::bridge,K::orb,K::hatch};
        constexpr K systems[]={K::portal,K::sphere,K::loop,K::spawn,K::sky,K::lamp,K::light,K::water,K::mirror,K::collider,K::button,K::gate};
        std::vector<u32> items;
        if (e.drawer) {
            auto& dims=a.world.dimensions;
            for (u32 i=0;i<dims.count;++i) items.push_back(arena_id_at_slot(&dims,i));
        } else if (e.tab<=1) {
            if (!e.tab) for (K k:architecture) items.push_back(u32(k));
            else for (K k:systems) items.push_back(u32(k));
        } else if (e.tab==2) {
            for (u32 i=400;i<=427;++i) items.push_back(i);
        } else if (e.tab==3) {
            for (u32 i=0;i<e.scene.library->size();++i) items.push_back(i);
        } else {
            for (u32 i=u32(e.scene.records.size());i;--i) {
                auto& o=e.scene.records[i-1].object;
                if (o.kind!=K::erase && o.kind!=K::area &&
                    (o.dimension==e.camera.anchor.dimension || (build_portal(o.kind) && o.destination==e.camera.anchor.dimension))) items.push_back(i);
            }
        }
        const int n=int(items.size());
        if (!paint && over(0,58,220,h-100)) e.scroll-=int(GetMouseWheelMove()*3);
        e.scroll=std::clamp(e.scroll,0,std::max(0,n-rows));
        if (!n) text(15,top+4,"No edits in this area",muted,15);
        for (int i=e.scroll;i<std::min(n,e.scroll+rows);++i) {
            float y=top+35.f*(i-e.scroll);
            u32 id=items[i];
            if (e.drawer) {
                auto* d=world_get_dimension(&a.world,id);
                if (btn(14,y,192,32,d->name,id==e.camera.anchor.dimension)) {editor_visit(a,id);return;}
            } else if (e.tab==4) {
                auto& o=e.scene.records[id-1].object;
                if (btn(14,y,192,32,"#"+std::to_string(id)+"  "+title(e,o),id==e.selected)) {
                    editor_select(e,id);
                    if (o.dimension==e.camera.anchor.dimension) focus(a,o);
                }
            } else {
                BuildObject o;
                std::string label;
                bool current=false;
                float pad=0;
                if (e.tab==2) {
                    static constexpr const char* names[]={"Mushroom","Mushroom B","Mushroom C","Fern","Fern B","Sprout","Flower","Blossom","Boulder","Rock","Blue","Yellow","Laundry","Rod","Chair","Armchair","Sacks","Crate","Slime","Candle","Ink arch","Cactus","Tuft","Grass","Bottles","Fence","Fence gate","Bottles B"};
                    o=build_brush(K::sprite);o.texture=id;
                    label=names[id-400];
                    current=e.brush.texture==id;
                    pad=34;
                    auto it=a.renderer.content_textures.find(id);
                    if (it!=a.renderer.content_textures.end()) {
                        auto t=it->second;
                        o.size.x=std::max(.0625f,float(t.width)/t.height);
                        float f=28*scale/std::max(t.width,t.height);
                        if (paint) DrawTextureEx(t,{(31*scale-t.width*f*.5f),(y+16)*scale-t.height*f*.5f},0,f,WHITE);
                    }
                } else if (e.tab==3) {
                    auto& asset=(*e.scene.library)[id];
                    o=build_brush(K::asset);
                    o.destination=id;o.size=Vector3Clamp(asset.size,{.0625f,.0625f,.0625f},{256,256,256});
                    label=asset.name;
                    current=e.brush.kind==o.kind && e.brush.destination==id;
                } else {
                    o=build_brush(K(id));
                    label=build_name(o.kind);
                    current=e.brush.kind==o.kind;
                }
                if (btn(14+pad,y,192-pad,32,label,current && e.placing)) choose(e,o);
            }
        }
        if (n>rows) {
            if (btn(14,h-81,41,29,"<")) e.scroll=std::max(0,e.scroll-rows);
            if (btn(165,h-81,41,29,">")) e.scroll=std::min(n-rows,e.scroll+rows);
            text(58,h-74,std::to_string(e.scroll+1)+"-"+std::to_string(e.scroll+rows)+" / "+std::to_string(n),muted,14,104,true);
        }
    }
    void inspector() {
        const float x=right+16;
        box(right,58,236,h-100,panel);
        if (!e.placing && !e.selected && !e.original) {
            text(x,79,"INSPECTOR",mint);
            text(x,126,"Select a surface",ink,20);
            text(x,162,"Click a built piece to edit",muted,15);
            text(x,183,"its shape or finish.",muted,15);
            text(x,230,"Use Scene for hidden",muted,15);
            text(x,251,"objects and portal links.",muted,15);
            text(x,298,"Create an area from the",muted,15);
            text(x,319,"area menu above.",muted,15);
            text(x,h-155,"WORLD POSITION",mint,14);
            Vector3 p=eye(a);
            text(x,h-126,number(p.x)+"   "+number(p.y)+"   "+number(p.z),ink,16,204);
            text(x,h-89,std::to_string(e.scene.journal.size())+" session edits",muted,14);
            return;
        }
        auto o=e.brush;
        const K k=o.kind;
        const bool link=build_portal(k);
        const bool source=k==K::source;
        const bool artwork=k==K::sprite && id_valid(o.destination);
        const bool fixed=source && !o.channel;
        const bool light=k==K::light;
        const bool sky=k==K::sky;
        const bool tint=!link && !sky && k!=K::collider && k!=K::water && k!=K::loop && k!=K::spawn;
        text(x,75,e.linking?"SECOND END":e.placing?"PLACE":e.selected?"SELECTION  #"+std::to_string(e.selected):"SURFACE",mint,14);
        text(x,99,title(e,o),ink,22,204);
        float y=136;
        const float step=steps[e.step]*(IsKeyDown(KEY_LEFT_SHIFT)?4.f:1.f);
        auto row=[&](const std::string& label,const std::string& value) {
            int delta=adjust(y,label,value);
            y+=32;
            return delta;
        };
        auto metric=[&](const char* label,float& v,bool size=false) {
            int n=row(label,number(v));
            if (n) v=size?std::clamp(v+step*n,.0625f,256.f):v+step*n;
            return n;
        };
        bool exit=link && e.selected && (e.group!=0);
        if (link && e.selected) {
            if (btn(x,y,99,28,"Entrance",!exit)) e.group=0;
            if (btn(x+104,y,99,28,"Exit",exit)) e.group=1;
            y+=34;
        }
        if (!e.placing && !fixed && !sky) {
            auto& p=exit?o.exit:o.center;
            metric("X",p.x);metric("Y",p.y);metric("Z",p.z);
            y+=4;
        }
        if (!fixed && !sky && k!=K::spawn && !light) {
            metric("Width",o.size.x,true);
            if (k!=K::water) metric("Height",o.size.y,true);
            if (k!=K::sprite && k!=K::portal) metric("Depth",o.size.z,true);
            if (k!=K::loop) {
                auto& yaw=exit?o.exit_yaw:o.yaw;
                yaw=std::fmod(yaw+row("Yaw",number(yaw))*(IsKeyDown(KEY_LEFT_SHIFT)?5:45),360.f);
            }
        }
        if (k==K::portal) {
            const u32 place=exit?(o.count-1)/3:(o.count-1)%3;
            constexpr const char* kind[]={"Wall","Floor","Ceiling"};
            int n=row("Plane",kind[place]);
            if (n) o.count=u32(int(o.count)+((int(place)+3+n)%3-int(place))*(exit?3:1));
        }
        if (light) metric("Reach",o.size.z,true);
        if (sky) {
            int n=row("Fog",number(o.size.z));
            if (n) o.size.z=std::clamp(o.size.z+n*4.f,4.f,256.f);
        }
        if (k==K::lamp || sky || light) {
            int n=row(sky?"Fill":"Power",number(o.intensity));
            if (n) o.intensity=std::clamp(o.intensity+n*(sky?.25f:.5f),0.f,64.f);
        }
        if (k==K::stairs || k==K::sprite || k==K::loop) {
            const char* axes[]={"X","Z","X + Z"};
            const char* billboard[]={"Fixed","Upright","Full"};
            int n=row(k==K::stairs?"Steps":k==K::loop?"Repeat":"Facing",k==K::stairs?std::to_string(o.count):
                std::string(k==K::loop?axes[o.count-1]:billboard[o.count-1]));
            o.count=u32(std::clamp(int(o.count)+n,1,k==K::stairs?32:3));
        }
        if (k==K::button || k==K::gate || k==K::lamp || k==K::asset || link) {
            int n=row("Signal",o.channel?std::to_string(o.channel):k==K::asset?"None":"Always");
            o.channel=u32(std::clamp(int(o.channel)+n,k==K::button || k==K::gate?1:0,31));
        }
        if (tint && k!=K::sprite && !light) {
            constexpr u32 finishes[]={invalid_id,3,4,5,6};
            constexpr const char* names[]={"Base","Grid","Grass","Stone","Roof"};
            int i=0;
            for (int j=1;j<=4;++j) if (o.texture==finishes[j]) i=j;
            int n=row("Finish",names[i]);
            if (n) o.texture=finishes[(i+n+5)%5];
        }
        if (tint || sky) {
            y+=4;
            for (int i=0;i<int(std::size(swatch));++i) {
                float l=x+(i%6)*35.f,t=y+(i/6)*26.f;
                bool hot=over(l,t,29,21);
                if (ColorIsEqual(o.color,swatch[i]) || hot) box(l-2,t-2,33,25,mint);
                box(l,t,29,21,swatch[i]);
                if (click && hot) o.color=swatch[i];
            }
            y+=83;
        }
        if (tint && k!=K::sprite && !light) {
            if (!source && btn(x,y,99,27,"Solid",o.solid)) o.solid=!o.solid;
            if (source && !fixed && btn(x,y,99,27,o.solid?"Visible":"Hidden",o.solid)) o.solid=!o.solid;
            if (btn(x+104,y,99,27,"Outline",o.outline)) o.outline=!o.outline;
            y+=32;
        }
        if (k==K::sphere && btn(x,y,204,28,"Animate arrival",o.outline)) o.outline=!o.outline;
        if (artwork && btn(x,y,204,28,o.outline?"Visible":"Hidden",o.outline)) o.outline=!o.outline;
        if (e.placing) {
            if (link) {
                text(x,h-134,e.linking?"Choose the exit point":"Set the first end",gold,16);
                text(x,h-111,"Change areas to link them",muted,14);
            }
            if (k==K::loop) {
                text(x,h-140,"Match the floor footprint.",muted,15);
                text(x,h-116,"Click below to wrap it.",muted,15);
            }
            if ((sky || k==K::loop) && btn(x,h-87,204,32,sky?"Apply to area":"Center at origin",true)) {
                o.dimension=e.camera.anchor.dimension;
                if (!sky) o.center={0,o.size.y*.5f-.25f,0};
                u32 id=sky?e.scene.skies[o.dimension]:0;
                editor_change(a,{id,id?build_record(e.scene,id)->version:0,o});
                editor_select(e,0);
                return;
            }
        } else if (e.selected || e.original) {
            if (!fixed && k!=K::loop && k!=K::spawn && !sky && btn(x,h-88,100,30,"Duplicate")) duplicate(e);
            if (e.selected && btn(x+105,h-88,98,30,source || artwork?"Restore":"Delete",false,gold)) {erase(a);return;}
        }
        if (!paint && build_encode({0,0,o})!=build_encode({0,0,e.brush})) modify(a,o);
    }
    void draw_help() const {
        if (!paint) return;
        float x=w*.5f-288,y=h*.5f-216;
        box(x,y,576,432,panel);
        box(x,y,576,3,mint);
        text(x+24,y+24,"Studio controls",mint,23);
        constexpr const char* lines[]={
            "Tab toggles first person. Use 1-9 or the wheel to pick a tool.",
            "Right drag to look. Fly with WASD and Q / E. Shift speeds up.",
            "Click to place. Drag on a floor to size a room or a wall.",
            "Select a part and drag to move. Page Up / Down lifts it.",
            "R rotates. F frames the selection. Ctrl+D copies a part.",
            "Use [ and ] for snap. Shift changes a property faster.",
            "Ctrl+Z undoes. Ctrl+Y redoes. Delete removes a part.",
            "Place both ends of a doorway or sphere, even in other areas.",
            "Use Door wall for an opening. Rotate the portal to face out.",
            "Match a switch signal to a gate or a portal. E activates it.",
            "Scene lists your edits. Hosts can lock edits with Co-edit.",
            "Esc cancels. F2 returns to your player. Play here moves you."
        };
        for (int i=0;i<int(std::size(lines));++i) text(x+24,y+62+26.f*i,lines[i],ink,16,528);
        text(x+24,y+394,"Click to close",gold,15);
    }
    void panels() {
        if (e.show_help && !paint) {if (click) e.show_help=false;return;}
        top();list();inspector();
        box(0,h-42,w,42,panel);
        bool message=!e.status.empty() && e.until>GetTime();
        std::string hint=e.linking?"Choose an exit in this area or switch areas":e.placing?"Click to place     R  Rotate     Esc  Cancel":"Right drag  Look     WASD  Fly     Q / E  Down / up     F2  Play";
        if (e.ghost && e.preview.dimension!=e.camera.anchor.dimension) {
            if (auto* d=world_get_dimension(&a.world,e.preview.dimension)) hint="Through portal   /   "+std::string(d->name);
        }
        if (e.pending) hint="Waiting for host";
        if (!e.field.empty()) hint="Set "+e.field+"     Enter  Apply     Esc  Cancel";
        text(16,h-29,message?e.status:hint,message?gold:ink,16,w-384);
        if (e.placing || e.selected) {
            auto& o=e.ghost?e.preview:e.brush;
            text(w-372,h-29,number(o.size.x)+" x "+number(o.size.y)+" x "+number(o.size.z)+" m",mint);
        }
        text(w-116,h-29,std::to_string(GetFPS())+" FPS",muted);
        if (e.show_help) draw_help();
    }
    void walking() const {
        auto& brush=e.brush;
        const auto* d=world_get_dimension(&a.world,a.dimension_id);
        const std::string label=e.linking?"Place exit":e.placing?"Place":e.selected || e.original?"Selected":"Select";
        const std::string tool=e.placing || e.selected || e.original?"   /   "+std::string(title(e,brush)):"";
        box(16,16,323,62,panel);
        box(16,16,3,62,mint);
        text(32,25,"STUDIO    /    "+std::string(d->name),mint,15,293);
        text(32,48,label+tool,ink,18,293);
        box(w-322,16,306,40,panel);
        text(w-308,27,"Tab   Tools      F2   Play      "+number(steps[e.step])+" m",ink,16,276);
        const float x=(w-9*112)*.5f;
        const auto& o=e.ghost?e.preview:brush;
        std::string info=e.placing || e.selected || e.original ?
            number(o.size.x)+" x "+number(o.size.y)+" x "+number(o.size.z)+" m     R  Turn     Right click  Select":
            "Click to select or drag      Middle click  Copy      Tab  All parts";
        const bool note=e.until>GetTime() && !e.status.empty();
        if (note) info=e.status;
        if (e.ghost && e.preview.dimension!=a.dimension_id)
            if (auto* target=world_get_dimension(&a.world,e.preview.dimension))
                info="Through portal    /    "+std::string(target->name)+"    /    "+title(e,e.preview);
        if (e.pending) info="Waiting for host";
        box(w*.5f-315,h-102,630,34,panel);
        text(w*.5f-310,h-94,info,note?gold:ink,16,620,true);
        for (int i=0;i<int(std::size(quick));++i) {
            bool on=e.placing?brush.kind==quick[i]:i==0;
            float left=x+112*i;
            box(left,h-62,108,43,on?mint:panel);
            text(left+7,h-49,std::to_string(i+1),on?panel:mint,16);
            text(left+25,h-49,i?build_name(quick[i]):"Select",on?panel:ink,15,80,true);
        }
        const float cx=w*.5f,cy=h*.5f;
        box(cx-9,cy-1.5f,18,3,panel);
        box(cx-1.5f,cy-9,3,18,panel);
        box(cx-8,cy-.75f,16,1.5f,mint);
        box(cx-.75f,cy-8,1.5f,16,mint);
    }
};

struct Projection {
    Vector3 at,forward,right,up;
    Vector2 center;
    float focal;
    Projection(const DemoApp& a) {
        auto& v=a.editor.camera;
        at=eye(a);
        forward=forward_from_angles(v.yaw,v.pitch);
        right=flat_right_from_yaw(v.yaw);
        up=Vector3CrossProduct(right,forward);
        center={GetScreenWidth()*.5f,GetScreenHeight()*.5f};
        focal=center.y/std::tan(a.renderer.fov*.5f*DEG2RAD);
    }
    Vector3 direction(Vector2 pixel) const {
        auto offset=pixel-center;
        return safe_norm(forward*focal+right*offset.x-up*offset.y);
    }
    void line(Vector3 a,Vector3 b,Color c,float thickness=1.6f) const {
        a-=at;b-=at;
        float z1=Vector3DotProduct(a,forward),z2=Vector3DotProduct(b,forward);
        constexpr float near_plane=.08f;
        if (z1<near_plane && z2<near_plane) return;
        if (z1<near_plane) a+=(b-a)*((near_plane-z1)/(z2-z1));
        if (z2<near_plane) b+=(a-b)*((near_plane-z2)/(z1-z2));
        const auto project=[&](Vector3 p) {
            return center+Vector2{Vector3DotProduct(p,right),-Vector3DotProduct(p,up)}*(focal/Vector3DotProduct(p,forward));
        };
        DrawLineEx(project(a),project(b),thickness,c);
    }
    void bounds(BuildObject o,Color c) const {
        auto basis=build_orientation(o);
        if (o.kind==K::light) o.size.z=o.size.x;
        auto p=[&](float x,float y,float z){return o.center+Vector3Transform({x*o.size.x*.5f,y*o.size.y*.5f,z*o.size.z*.5f},basis);};
        if (o.kind==K::sphere || o.kind==K::orb) {
            for (int i=0;i<48;++i) {
                float a=i*PI/24,b=(i+1)*PI/24;
                line(p(cosf(a),sinf(a),0),p(cosf(b),sinf(b),0),c);
                line(p(cosf(a),0,sinf(a)),p(cosf(b),0,sinf(b)),c);
                line(p(0,cosf(a),sinf(a)),p(0,cosf(b),sinf(b)),c);
            }
        } else for (float i:{-1.f,1.f}) for (float j:{-1.f,1.f}) {
            line(p(-1,i,j),p(1,i,j),c);
            line(p(i,-1,j),p(i,1,j),c);
            line(p(i,j,-1),p(i,j,1),c);
        }
        if (build_portal(o.kind) || o.kind==K::stairs || o.kind==K::ramp)
            line(o.center,o.center+Vector3Transform({0,0,1},basis),gold,4);
    }
};
void guides(DemoApp& a) {
    auto& e=a.editor;
    const auto id=e.camera.anchor.dimension;
    Projection p(a);
    if (e.show_grid && !e.first_person) {
        float s=std::max(.25f,steps[e.step]);
        Vector3 base={std::round(p.at.x/s)*s,0,std::round(p.at.z/s)*s};
        for (int i=-24;i<=24;++i) {
            float t=i*s,u=24*s;
            Color c=Fade(mint,i%4?.09f:.23f);
            p.line(base+Vector3{t,0,-u},base+Vector3{t,0,u},c,1.f);
            p.line(base+Vector3{-u,0,t},base+Vector3{u,0,t},c,1.f);
        }
    }
    auto mark=[&](BuildObject o,Color c) {
        if (o.kind==K::sky || (o.kind==K::source && !o.channel)) return;
        if (o.dimension==id) p.bounds(o,c);
        if (build_portal(o.kind) && o.destination==id) {
            o.yaw=o.exit_yaw;o.center=o.exit;
            if (o.kind==K::portal) o.count=1+(o.count-1)/3;
            p.bounds(o,gold);
        }
    };
    if (e.linking) mark(e.first,gold);
    if (e.ghost) mark(e.preview,mint);
    else if (e.selected || e.original) mark(e.brush,mint);
}
void placement(DemoApp& a,BuildObject o) {
    auto& e=a.editor;
    if (build_portal(o.kind)) {
        if (!e.linking) {
            e.first=o;
            e.linking=true;
            e.brush.destination=invalid_id;
            e.brush.yaw=std::fmod(o.yaw+180,360.f);
            editor_status(e,"Entrance set. Pick an exit or switch areas.");
            return;
        }
        auto first=e.first;
        first.exit=o.center;
        first.exit_yaw=o.yaw;
        first.destination=o.dimension;
        first.size=o.size;
        first.channel=o.channel;
        first.outline=o.outline;
        if (o.kind==K::portal) first.count=1+(first.count-1)%3+3*((o.count-1)%3);
        if (editor_change(a,{0,0,first})) e.linking=false;
        return;
    }
    auto id=o.kind==K::spawn?e.scene.spawns[o.dimension]:o.kind==K::sky?e.scene.skies[o.dimension]:0;
    if (editor_change(a,{id,id?build_record(e.scene,id)->version:0,o}) &&
        (o.kind==K::loop || o.kind==K::spawn || o.kind==K::sky)) editor_select(e,0);
}

// Pick the empty aperture itself. A normal surface ray goes through it and
// would otherwise attach the portal to the next wall or the floor behind it.
bool fit_opening(EditorState& e,BuildObject& o,const Projection& view,Vector3 dir,float limit) {
    bool found=false;
    for (const auto& r:e.scene.records) {
        const auto& part=r.object;
        const auto k=part.kind;
        if (part.dimension!=e.camera.anchor.dimension ||
            (k!=K::door_wall && k!=K::room && k!=K::house && k!=K::hatch)) continue;
        const bool floor=k==K::hatch;
        const auto basis=build_orientation(part);
        const float face=k==K::house || k==K::room ? .5f*part.size.z-.1f : 0;
        const auto target=part.center+Vector3Transform(floor?Vector3{0,part.size.y*.5f,0}:
            Vector3{0,1.125f-part.size.y*.5f,face},basis);
        const auto normal=Vector3Transform(floor?Vector3{0,1,0}:Vector3{0,0,1},basis);
        const float dot=Vector3DotProduct(normal,dir);
        if (std::abs(dot)<.001f) continue;
        const float t=Vector3DotProduct(normal,target-view.at)/dot;
        if (t<=0 || t>limit+.01f) continue;
        const auto hit=Vector3Transform(view.at+dir*t-target,MatrixTranspose(basis));
        const float width=floor?1.5f:std::min(1.5f,part.size.x*.6f);
        if (std::abs(hit.x)>.5f*width || std::abs(floor?hit.z:hit.y)>1.125f) continue;
        if (e.linking && (std::abs(e.first.size.x-width)>.01f || std::abs(e.first.size.y-2.25f)>.01f)) continue;
        o.dimension=part.dimension;
        o.center=target;
        o.size={width,2.25f,.125f};
        o.yaw=std::fmod(part.yaw+(!floor && dot>0?180:0),360.f);
        o.count=floor?(dot<0?2:3):1;
        limit=t;
        found=true;
    }
    return found;
}
void aim(DemoApp& a,UI& ui,bool held) {
    auto& e=a.editor;
    e.ghost=false;
    if ((!ui.viewport() && !e.dragging) || e.looking || e.naming) return;
    const Projection view(a);
    auto pixel=ui.mouse*ui.scale;
    auto dir=view.direction(pixel);
    const float step=steps[e.step];
    auto snap=[&](float v){return std::round(v/step)*step;};
    auto o=e.brush;
    if (e.dragging) {
        const bool moving=!e.placing;
        if (std::abs(dir.y)>.001f) {
            float t=(e.anchor.y-view.at.y)/dir.y;
            if (t>0 && t<256 && (e.first_person || Vector2Distance(pixel,e.drag_mouse)>5)) {
                auto diff=view.at+dir*t-e.anchor;
                diff={snap(diff.x),0,snap(diff.z)};
                if (moving) o.center+=diff;
                else if (Vector3LengthSqr(diff)>.000001f) {
                    auto local=Vector3Transform(diff,MatrixRotateY(-o.yaw*DEG2RAD));
                    if (std::abs(local.x)>=step) o.size.x=std::abs(snap(local.x)); else local.x=0;
                    if (std::abs(local.z)>=step && o.kind!=K::wall && o.kind!=K::door_wall) o.size.z=std::abs(snap(local.z));
                    else local.z=0;
                    o.center=e.anchor+Vector3Transform(local*.5f,MatrixRotateY(o.yaw*DEG2RAD));
                    if (o.kind!=K::water) o.center.y+=o.size.y*.5f;
                } else {
                    o.center=e.anchor;
                    if (o.kind!=K::water) o.center.y+=o.size.y*.5f;
                }
                e.preview=o;
            }
        }
        e.ghost=true;
        if (!held) {
            e.dragging=false;
            if (!ui.viewport()) {e.ghost=false;return;}
            if (moving) {
                if (Vector3Distance(e.brush.center,e.preview.center)>.0001f) modify(a,e.preview);
            } else placement(a,e.preview);
        }
        return;
    }
    if (!e.placing && !ui.click) return;
    const auto hit=demo_interaction_ray(&a,e.camera.anchor,dir,128);
    auto id=hit.hit?hit.origin.dimension:e.camera.anchor.dimension;
    auto* d=world_get_dimension(&a.world,id);
    if (!d) return;
    const auto pt=world_delta_meters(hit.origin,{},d->chunk_size_m)+hit.point;
    if (!e.placing) {
        u32 picked=build_pick(e.scene,id,hit.mesh_id,hit.sprite_id);
        editor_select(e,picked);
        e.group=0;
        if (picked) {
            if (!hit.crossings && (e.brush.kind!=K::source || e.brush.channel)) {
                e.dragging=true;
                e.preview=e.brush;
                e.anchor=pt;e.drag_mouse=pixel;
            }
            return;
        }
        if (auto* sprite=arena_get(&d->sprites,hit.sprite_id)) {
            auto it=a.renderer.content_textures.find(sprite->texture_id);
            if (it==a.renderer.content_textures.end() || sprite->texture_id<400 || sprite->texture_id>427) return;
            auto& brush=e.brush;
            brush=build_brush(K::sprite);
            brush.dimension=id;brush.destination=hit.sprite_id;
            brush.center=world_delta_meters(sprite->origin,{},d->chunk_size_m);
            brush.count=u32(sprite->billboard)+1;
            brush.size.x=it->second.width*sprite->size.x/d->pixels_per_meter;
            brush.size.y=it->second.height*sprite->size.y/d->pixels_per_meter;
            brush.texture=sprite->texture_id;
            brush.color=sprite->color;
            brush.yaw=std::atan2(sprite->se3.m8,sprite->se3.m10)*RAD2DEG;
        } else if (id==a.hills_dimension || !build_source_brush(*d,hit.mesh_id,e.brush)) return;
        e.original=true;
        if ((e.brush.channel || e.brush.kind==K::sprite) && !hit.crossings) {
            e.dragging=true;
            e.preview=e.brush;
            e.anchor=pt;e.drag_mouse=pixel;
        }
        return;
    }
    o.dimension=id;
    Vector3 at=pt,n=hit.normal;
    if (!hit.hit) {
        float t=dir.y<-.002f?-view.at.y/dir.y:-1;
        at=view.at+dir*((t>0 && t<128)?t:5.f);
        n={0,1,0};
    }
    Vector3 point{snap(at.x),snap(at.y),snap(at.z)};
    if (std::abs(n.y)>.99f) point.y=at.y;
    if (std::abs(n.x)>.99f) point.x=at.x;
    if (std::abs(n.z)>.99f) point.z=at.z;
    const auto local=Vector3Transform(n,MatrixTranspose(build_orientation(o)));
    float lift=.5f*(std::abs(local.x)*o.size.x+std::abs(local.y)*o.size.y+std::abs(local.z)*o.size.z);
    if (o.kind==K::water || o.kind==K::spawn) lift=.015625f;
    if (o.kind==K::loop) lift-=.25f;
    if (o.kind==K::light) lift=.25f;
    if (o.kind==K::portal && (o.count-1)%3==0 && std::abs(n.y)<.05f) {
        o.yaw=std::atan2(n.x,n.z)*RAD2DEG;
        lift=.375f;
    }
    o.center=point+n*lift;
    if (o.kind==K::portal && !IsKeyDown(KEY_LEFT_ALT)) {
        float reach=hit.crossings?hit.first_segment_distance:hit.hit?hit.distance:128.f;
        fit_opening(e,o,view,dir,reach);
    }
    e.preview=o;
    e.ghost=true;
    if (!ui.click || e.pending) return;
    const auto k=o.kind;
    const bool stretch=k==K::slab || k==K::wall || k==K::block || k==K::house || k==K::door_wall ||
        k==K::room || k==K::water || k==K::collider || k==K::ramp || k==K::stairs;
    if (stretch && !hit.crossings && n.y>.99f) {
        e.dragging=true;
        e.anchor=point;
        e.drag_mouse=pixel;
        e.brush.dimension=id;
    } else placement(a,o);
}
} // namespace

void editor_pointer(DemoApp& a,Vector2 pixel,bool press,bool held) {
    UI ui(a,false);
    ui.mouse=pixel/ui.scale;
    ui.click=press && !a.editor.dragging && !a.editor.looking;
    if (ui.click) a.editor.field.clear();
    const bool modal=a.editor.show_help;
    if (!a.editor.first_person) ui.panels();
    else ui.mouse={ui.w*.5f,ui.h*.5f};
    if (modal || !a.editor.active || a.editor.show_help || a.editor.naming) return;
    aim(a,ui,held);
}

void editor_update(DemoApp& a) {
    auto& e=a.editor;
    auto& v=e.camera;
    if (IsKeyPressed(KEY_F2) || (a.net.mode==net_client && !a.net.lobby_owner && !e.shared)) {editor_leave(a);return;}
    if (IsKeyPressed(KEY_TAB) && !e.naming && e.field.empty()) {
        editor_first_person(a,!e.first_person);
        return;
    }
    if (IsKeyPressed(KEY_ESCAPE)) {
        if (!e.field.empty()) e.field.clear();
        else if (e.show_help) e.show_help=false;
        else if (e.naming) e.naming=false;
        else if (e.drawer) e.drawer=false;
        else if (e.placing || e.selected || e.original) editor_select(e,0);
        else editor_leave(a);
        return;
    }
    UI ui(a,false);
    const bool modal=e.show_help;
    if (e.first_person) {
        const float wheel=GetMouseWheelMove();
        if (wheel && !e.dragging && !e.linking) {
            int i=0;
            if (e.placing) for (int n=1;n<int(std::size(quick));++n)
                if (e.brush.kind==quick[n]) i=n;
            i=(i+int(std::size(quick))+(wheel>0?-1:1))%int(std::size(quick));
            if (i) choose(e,build_brush(quick[i])); else editor_select(e,0);
        }
        for (int i=0;i<int(std::size(quick));++i) if (IsKeyPressed(KEY_ONE+i)) {
            if (i) choose(e,build_brush(quick[i])); else editor_select(e,0);
        }
        const bool copy=IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE);
        if (copy || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            editor_select(e,0);
            editor_pointer(a,{},true,false);
            e.dragging=false;
            if (copy) duplicate(e);
        } else editor_pointer(a,{},ui.click && !a.suppress_primary_until_release,IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    } else editor_pointer(a,GetMousePosition(),ui.click && !a.suppress_primary_until_release,IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    if (modal || !e.active || e.show_help) return;
    if (!e.field.empty()) {
        for (int c=GetCharPressed();c;c=GetCharPressed()) {
            if (e.value.size()<12 && ((c>='0' && c<='9') || c=='.' || c=='-')) e.value+=char(c);
        }
        if (IsKeyPressed(KEY_BACKSPACE) && !e.value.empty()) e.value.pop_back();
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
            float value=0;
            auto end=e.value.data()+e.value.size();
            auto result=std::from_chars(e.value.data(),end,value);
            if (result.ec!=std::errc{} || result.ptr!=end || std::abs(value)>1000000.f) {
                editor_status(e,"Enter a number");return;
            }
            BuildObject o=e.brush;
            bool exit=e.selected && build_portal(o.kind) && e.group;
            auto& p=exit?o.exit:o.center;
            if (e.field=="X") p.x=value;
            if (e.field=="Y") p.y=value;
            if (e.field=="Z") p.z=value;
            if (e.field=="Yaw") (exit?o.exit_yaw:o.yaw)=std::fmod(value,360.f);
            if (e.field=="Width") o.size.x=std::clamp(value,.0625f,256.f);
            if (e.field=="Height") o.size.y=std::clamp(value,.0625f,256.f);
            if (e.field=="Depth" || e.field=="Fog" || e.field=="Reach") o.size.z=std::clamp(value,.0625f,256.f);
            if (e.field=="Power" || e.field=="Fill") o.intensity=std::clamp(value,0.f,64.f);
            if (e.field=="Steps") o.count=u32(std::clamp(value,1.f,32.f));
            if (e.field=="Signal") o.channel=u32(std::clamp(value,o.kind==K::button || o.kind==K::gate?1.f:0.f,31.f));
            e.field.clear();
            modify(a,o);
        }
        return;
    }
    if (e.naming) {
        for (int ch=GetCharPressed();ch;ch=GetCharPressed())
            if (ch>=32 && ch<127 && e.name.size()<24) e.name+=char(ch);
        if (IsKeyPressed(KEY_BACKSPACE) && !e.name.empty()) e.name.pop_back();
        if (IsKeyPressed(KEY_ENTER)) create_area(a);
        return;
    }
    if (!e.first_person && ui.viewport() && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !e.dragging) {
        e.looking=true;
        e.cursor_home=GetMousePosition();
        DisableCursor();
    }
    if (e.looking) {
        auto delta=GetMouseDelta();
        v.yaw+=delta.x*.003f;
        v.pitch=std::clamp(v.pitch-delta.y*.003f,-1.55f,1.55f);
        if (!IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            EnableCursor();SetMousePosition(int(e.cursor_home.x),int(e.cursor_home.y));
            e.looking=false;
        }
    }
    auto* d=world_get_dimension(&a.world,v.anchor.dimension);
    if (!d) {editor_leave(a);return;}
    if (!d->water.vertices.empty() && a.dimension_id!=v.anchor.dimension) d->water.time+=GetFrameTime();
    bool ctrl=IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    if (ctrl) {
        if (IsKeyPressed(KEY_Z)) editor_history(a,IsKeyDown(KEY_LEFT_SHIFT));
        if (IsKeyPressed(KEY_Y)) editor_history(a,true);
        if (!e.first_person && IsKeyPressed(KEY_D)) duplicate(e);
    } else if (!e.first_person) {
        auto forward=forward_from_angles(v.yaw,v.pitch);
        auto drift=flat_right_from_yaw(v.yaw)*float(IsKeyDown(KEY_D)-IsKeyDown(KEY_A))+
            forward*float(IsKeyDown(KEY_W)-IsKeyDown(KEY_S))+Vector3{0,float(IsKeyDown(KEY_E)-IsKeyDown(KEY_Q)),0};
        auto delta=drift*(std::min(.05f,GetFrameTime())*(IsKeyDown(KEY_LEFT_SHIFT)?16.f:5.f));
        if (ui.viewport()) delta+=forward*GetMouseWheelMove();
        worldpos_add_delta(&v.anchor,delta,d->chunk_size_m);
    }
    if (IsKeyPressed(KEY_LEFT_BRACKET)) e.step=std::max(0,e.step-1);
    if (IsKeyPressed(KEY_RIGHT_BRACKET)) e.step=std::min(int(std::size(steps))-1,e.step+1);
    if (IsKeyPressed(KEY_DELETE)) erase(a);
    if (!e.first_person && IsKeyPressed(KEY_F) && e.selected) focus(a,e.brush);
    if (IsKeyPressed(KEY_R) && (e.placing || e.selected || e.original) && e.brush.kind!=K::loop &&
        (e.brush.kind!=K::source || e.brush.channel)) {
        auto o=e.brush;
        o.yaw=std::fmod(o.yaw+(IsKeyDown(KEY_LEFT_SHIFT)?15:90),360.f);
        modify(a,o);
    }
    if ((e.selected || e.original) && (e.brush.kind!=K::source || e.brush.channel)) {
        auto o=e.brush;
        auto key=[](int k){return int(IsKeyPressed(k) || IsKeyPressedRepeat(k));};
        o.center+=Vector3{float(key(KEY_RIGHT)-key(KEY_LEFT)),float(key(KEY_PAGE_UP)-key(KEY_PAGE_DOWN)),
            float(key(KEY_DOWN)-key(KEY_UP))}*steps[e.step];
        if (Vector3Distance(o.center,e.brush.center)>.0001f) modify(a,o);
    }
}
void editor_draw(DemoApp& a) {
    auto& e=a.editor;
    auto id=e.camera.anchor.dimension;
    auto* d=world_get_dimension(&a.world,id);
    if (!d) return;
    renderer_ensure_target(&a.renderer);
    renderer_render_dimension_to_target(&a.renderer,d,e.camera,id==a.dimension_id?a.local_player_id:invalid_id,&a.world);
    BeginDrawing();
    renderer_draw_target_to_screen(&a.renderer);
    guides(a);
    if (e.first_person) UI(a,true).walking();
    else UI(a,true).panels();
    EndDrawing();
}
} // namespace ol
