#include "engine/workshop.h"
#include "engine/render.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <sstream>

namespace ol {
using K = BuildKind;
const char* build_name(K kind) {
    static constexpr const char* names[] = {
        "Remove", "Block", "Floor", "Wall", "Door wall", "Room", "Stairs", "Ramp", "Pillar", "Arcade",
        "House", "Tree", "Bridge", "Lamp", "Mirror", "Billboard", "Water", "Orb", "Collider",
        "Doorway", "Sphere", "Loop", "Spawn", "Sky", "New area", "Switch", "Gate", "Original", "Asset",
        "Point light", "Hatch floor"
    };
    static_assert(std::size(names)==size_t(K::count));
    return kind < K::count ? names[u32(kind)] : "?";
}
bool build_portal(K k) { return k==K::portal || k==K::sphere; }
bool build_switch(const BuildObject& o) {return o.kind==K::button || (o.kind==K::asset && o.channel);}
Matrix build_orientation(const BuildObject& o,bool exit) {
    Matrix basis=MatrixRotateY((exit?o.exit_yaw:o.yaw)*DEG2RAD);
    if (o.kind!=K::portal) return basis;
    // Two independent three-way selectors. The unrotated aperture faces +Z.
    const u32 axis=exit?(o.count-1)/3:(o.count-1)%3;
    return axis?MatrixMultiply(MatrixRotateX(axis==1?-PI*.5f:PI*.5f),basis):basis;
}

BuildObject build_brush(K k) {
    BuildObject o;
    o.kind=k;
    switch (k) {
    case K::slab: o.size={4,.25f,4}; o.texture=render_texture_stone; o.outline=false; break;
    case K::wall: o.size={4,3,.25f}; break;
    case K::door_wall: o.size={5,3,.25f}; break;
    case K::room: o.size={8,3.5f,8}; o.outline=false; break;
    case K::stairs: o.size={2,1.5f,3}; o.outline=false; break;
    case K::ramp: o.size={2,1.5f,4}; break;
    case K::column: o.size={.75f,3,.75f}; break;
    case K::arch: o.size={4,4,.75f}; break;
    case K::house: o.size={6,4,6}; o.color={214,159,102,255}; o.outline=false; break;
    case K::tree: o.size={2.5f,4,2.5f}; o.color={103,153,101,255}; break;
    case K::bridge: o.size={3,1.25f,8}; break;
    case K::lamp: o.size={.5f,.5f,.5f}; o.color={255,208,128,255}; o.solid=false; break;
    case K::mirror: o.size={2,2,.125f}; break;
    case K::sprite: o.size={1,1,.0625f}; o.texture=400; o.color=WHITE; o.solid=false; o.count=2; break;
    case K::asset: o.color=WHITE; o.solid=false; o.outline=false; break;
    case K::water: o.size={6,.0625f,6}; o.solid=false; break;
    case K::portal: o.size={1.5f,2.25f,.125f}; o.count=1; break;
    case K::light: o.color={255,214,165,255}; o.size={.25f,.25f,12}; o.solid=false; o.intensity=8; break;
    case K::hatch: o.size={4,.25f,4}; o.texture=render_texture_stone; o.outline=false; break;
    case K::sphere: o.size={2.25f,2.25f,2.25f}; break;
    case K::loop: o.size={16,8,16}; o.count=3; break;
    case K::spawn: o.size={.5f,.125f,.5f}; break;
    case K::sky: o.color={116,164,209,255}; o.intensity=1; o.size={1,1,64}; break;
    case K::area: o.name="Studio"; break;
    case K::button: o.color={255,160,69,255}; o.size={.375f,.375f,.125f}; o.channel=1; o.count=1; break;
    case K::gate: o.size={1.45f,2.25f,.125f}; o.channel=1; o.color={85,150,149,255}; break;
    default: break;
    }
    return o;
}

const BuildRecord* build_record(const BuildScene& scene, u32 id) {
    return id && id<=scene.records.size() ? &scene.records[id-1] : nullptr;
}
u32 build_pick(const BuildScene& scene,u32 dimension,u32 mesh,u32 sprite) {
    for (u32 id=1; id<=scene.records.size(); ++id) {
        const auto& r=scene.records[id-1];
        if (r.object.dimension!=dimension || r.object.kind==K::erase) continue;
        if (id_valid(sprite) && r.sprite==sprite) return id;
        if (id_valid(mesh) && (std::find(r.meshes.begin(),r.meshes.end(),mesh)!=r.meshes.end() ||
            (r.object.kind==K::source && r.object.destination==mesh))) return id;
    }
    return 0;
}
bool build_spawn(const BuildScene& scene,u32 id,Vector3& point) {
    const auto* r=id<max_dimensions ? build_record(scene,scene.spawns[id]) : nullptr;
    if (!r) return false;
    point=r->object.center;
    return true;
}

// Only expose spatial edits when a single cuboid owns its complete
// collider. Imported triangle batches may share a hull with other meshes.
static u32 matching_box(const Dimension& d,const MeshInstance& m) {
    auto* g=arena_get(&d.geometries,m.geometry);
    if (!g || g->vertex_count!=8 || g->triangle_count!=12) return invalid_id;
    for (u32 i=0;i<d.physics.boxes.count;++i) {
        const auto& box=d.physics.boxes.data[i];
        if (Vector3LengthSqr(world_delta_meters(box.pos,m.origin,d.chunk_size_m))>.000001f ||
            !box.fixed || !box.filter.mask || box.half.x<.03125f || box.half.y<.03125f || box.half.z<.03125f ||
            std::abs(box.rotation.x)+std::abs(box.rotation.z)>.0001f) continue;
        const auto inv=QuaternionInvert(box.rotation);
        unsigned corners=0;
        for (u32 v=0;v<8;++v) {
            const auto p=Vector3RotateByQuaternion(Vector3Transform(g->vertices[v],m.se3),inv);
            if (Vector3Distance({std::abs(p.x),std::abs(p.y),std::abs(p.z)},box.half)>.001f) break;
            corners|=1u<<((p.x>0)+2*(p.y>0)+4*(p.z>0));
        }
        if (corners==255) return arena_id_at_slot(&d.physics.boxes,i);
    }
    return invalid_id;
}
bool build_source_brush(const Dimension& d,u32 id,BuildObject& out) {
    const auto* m=arena_get(&d.meshes,id);
    if (!m || m->dynamic || m->ray_only) return false;
    out=build_brush(K::source);
    out.dimension=m->origin.dimension;
    out.destination=id;
    out.center=world_delta_meters(m->origin,{},d.chunk_size_m);
    out.color=resolve_mesh_color(m);
    out.outline=m->draw_edges;
    if (auto* b=arena_get(&d.physics.boxes,matching_box(d,*m))) {
        out.channel=1;
        out.size=b->half*2;
        out.yaw=std::atan2(b->rotation.y,b->rotation.w)*2*RAD2DEG;
    }
    return true;
}

// Stable line format shared by session storage and reliable edit messages.
// No enum layout, process pointers, native padding or locale on the wire.
std::string build_encode(const BuildChange& change) {
    auto& o=change.object;
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<std::setprecision(9)<<"B1 "<<change.id<<' '<<change.expected<<' '<<u32(o.kind)<<' '<<o.dimension
     <<' '<<o.center<<' '<<o.size<<' '<<o.yaw<<' '<<unsigned(o.color.r)<<' '<<unsigned(o.color.g)
     <<' '<<unsigned(o.color.b)<<' '<<o.texture<<' '<<o.solid<<' '<<o.outline<<' '<<o.intensity
     <<' '<<o.count<<' '<<o.destination<<' '<<o.exit<<' '<<o.exit_yaw<<' '<<o.channel<<' '<<std::quoted(o.name);
    return s.str();
}
bool build_decode(std::string_view text,BuildChange& change) {
    if (text.empty() || text.size()>400 || text.find_first_of("\r\n")!=text.npos) return false;
    std::istringstream s{std::string(text)};
    s.imbue(std::locale::classic());
    std::string version;
    BuildChange c;
    auto& o=c.object;
    u32 kind,r,g,b;
    if (!(s>>version>>c.id>>c.expected>>kind>>o.dimension>>o.center.x>>o.center.y>>o.center.z
          >>o.size.x>>o.size.y>>o.size.z>>o.yaw>>r>>g>>b>>o.texture>>o.solid>>o.outline>>o.intensity
          >>o.count>>o.destination>>o.exit.x>>o.exit.y>>o.exit.z>>o.exit_yaw>>o.channel>>std::quoted(o.name)) ||
          version!="B1" || kind>=u32(K::count) || r>255 || g>255 || b>255 || !(s>>std::ws).eof()) return false;
    o.kind=K(kind);
    o.color={u8(r),u8(g),u8(b),255};
    change=std::move(c);
    return true;
}

namespace {
struct Part {
    Vector3 offset,size;
    Color color;
    u32 shape = 0;
    bool collision = true;
    float rotation = 0;
};

// Parametric pieces share unit meshes. Dimensions and offsets are in metres.
std::vector<Part> parts_for(const BuildObject& o) {
    std::vector<Part> parts;
    const auto [w,h,d]=o.size;
    const float bottom=-h*.5f, top=h*.5f;
    const auto add=[&](Vector3 p,Vector3 s) {parts.push_back({p,s,o.color});};
    const auto door=[&](float z,float depth,float height) {
        const float opening=std::min(1.5f,w*.6f);
        const float lintel=std::max(.125f,height-2.25f);
        for (int side:{-1,1})
            add({side*(w+opening)*.25f,bottom+height*.5f,z},{(w-opening)*.5f,height,depth});
        add({0,bottom+height-lintel*.5f,z},{opening,lintel,depth});
    };
    switch(o.kind) {
    case K::door_wall: door(0,d,h); break;
    case K::hatch:
        for (float side:{-1.f,1.f}) {
            add({side*(w+1.5f)*.25f,0,0},{(w-1.5f)*.5f,h,d});
            add({0,0,side*(d+2.25f)*.25f},{1.5f,h,(d-2.25f)*.5f});
        }
        break;
    case K::room: case K::house: {
        const float t=.2f;
        const bool roof=o.kind==K::house;
        const float rise=roof?h*.25f:0;
        const float wall=h-rise;
        door((d-t)*.5f,t,wall);
        add({0,bottom+wall*.5f,-(d-t)*.5f},{w,wall,t});
        for (int side:{-1,1}) add({side*(w-t)*.5f,bottom+wall*.5f,0},{t,wall,d-2*t});
        add({0,bottom+.03f,0},{w-2*t,.06f,d-2*t});
        if (roof) {
            for (int side:{-1,1})
                parts.push_back({{0,top-rise*.5f,-side*d*.25f},{w,rise,d*.5f},{147,73,56,255},1,true,side==1?0.f:PI});
        } else add({0,top-.075f,0},{w-2*t,.15f,d-2*t});
        break;
    }
    case K::stairs:
        for (u32 i=0;i<o.count;++i) {
            float y=h*(i+1)/o.count;
            add({0,bottom+y*.5f,d*((i+.5f)/o.count-.5f)},{w,y,d/o.count});
        }
        break;
    case K::column:
        add({},{w*.77f,h*.86f,d*.77f});
        for (int side:{-1,1}) add({0,side*h*.465f,0},{w,.07f*h,d});
        break;
    case K::arch:
        for (int side:{-1,1}) add({side*.43f*w,-.07f*h,0},{.14f*w,.86f*h,d});
        add({0,.43f*h,0},{w,.14f*h,d});
        break;
    case K::tree:
        parts.push_back({{0,-.205f*h,0},{w*.18f,h*.59f,d*.18f},{127,87,62,255}});
        parts.push_back({{0,.2f*h,0},{w,h*.6f,d},o.color,2,false});
        break;
    case K::bridge:
        add({0,-.4f*h,0},{w,.2f*h,d});
        for (int side:{-1,1}) add({.47f*w*side,.1f*h,0},{.06f*w,.8f*h,d});
        break;
    case K::ramp: case K::orb: parts.push_back({{},o.size,o.color,o.kind==K::ramp?1u:2u}); break;
    case K::wall: case K::block: case K::slab: case K::lamp: case K::mirror:
    case K::button: case K::gate: case K::collider: add({},o.size); break;
    default: break;
    }
    return parts;
}

u32 shape_id(Dimension& d,u32 shape) {
    auto& id=d.build_geometry[shape];
    if (!id_valid(id)) {
        auto mesh=shape==0 ? make_box_geometry("Block",{1,1,1}) :
                  shape==1 ? make_wedge_geometry("Wedge",{1,1,1}) : make_sphere_geometry();
        id=dimension_add_geometry(&d,mesh);
        if (id_valid(id)) arena_get(&d.geometries,id)->lod_geometry=id;
    }
    return id;
}

void create_parts(Dimension& d,BuildRecord& r,const std::vector<Part>& parts,bool active) {
    const auto& o=r.object;
    const auto basis=MatrixRotateY(o.yaw*DEG2RAD);
    r.triangle_start=static_cast<u32>(d.static_triangles.size());
    for (const Part& p:parts) {
        const float yaw=o.yaw*DEG2RAD+p.rotation;
        MeshInstance m;
        m.origin=make_world_pos(o.dimension,o.center+Vector3Transform(p.offset,basis),d.chunk_size_m);
        m.color=p.color;
        m.se3=MatrixMultiply(MatrixScale(p.size.x,p.size.y,p.size.z),MatrixRotateY(yaw));
        m.bounds_radius=Vector3Length(p.size)*.5f;
        m.geometry=shape_id(d,p.shape);
        m.texture_id=o.texture;
        m.draw_edges=o.outline;
        std::snprintf(m.name,sizeof(m.name),"%s",build_name(o.kind));
        if (o.kind==K::lamp || o.kind==K::mirror || o.kind==K::button) {
            MaterialLayer layer;
            layer.has_reflectivity=o.kind==K::mirror;
            layer.reflectivity=.96f;
            layer.has_emission=!layer.has_reflectivity;
            layer.emission_color=p.color;
            layer.emission=o.kind==K::button ? (active?2.f:.25f) :
                o.kind==K::lamp && o.channel && !active ? 0.f : o.intensity;
            material_stack_push(&m.materials,layer);
        }
        if (o.kind!=K::collider) r.meshes.push_back(dimension_add_mesh(&d,m));
        if ((!o.solid && o.kind!=K::collider) || !p.collision) continue;
        if (p.shape) {
            auto& g=*arena_get(&d.geometries,m.geometry);
            const auto point=[&](u16 index){return Vector3Transform(g.vertices[index],m.se3);};
            for (u32 i=0;i<g.triangle_count;++i) {
                auto t=g.triangles[i];
                dimension_add_static_triangle(&d,m.origin,point(t.a),point(t.b),point(t.c));
            }
        } else {
            BoxCollider box{};
            box.pos=m.origin;
            box.half=p.size*.5f;
            box.axis_aligned=yaw==0;
            box.rotation=QuaternionFromAxisAngle({0,1,0},yaw);
            box.color=p.color;
            r.boxes.push_back(physics_add_box(&d.physics,box));
        }
    }
    r.triangle_count=static_cast<u32>(d.static_triangles.size())-r.triangle_start;
}

void remove_triangles(Dimension& d,BuildScene& scene,const BuildRecord& r) {
    if (!r.triangle_count) return;
    auto old=std::move(d.static_triangles);
    d.static_triangles.clear();
    d.triangle_chunks.clear();
    d.large_triangles.clear();
    for (size_t i=0;i<old.size();++i) {
        if (i>=r.triangle_start && i<r.triangle_start+r.triangle_count) continue;
        const auto& t=old[i];
        dimension_add_static_triangle(&d,t.origin,t.a,t.b,t.c);
    }
    for (auto& other:scene.records)
        if (other.object.dimension==r.object.dimension && other.triangle_start>r.triangle_start)
            other.triangle_start-=r.triangle_count;
    physics_wake_contacts(&d.physics);
}
} // namespace

void build_start_floor(Dimension& dim, u32 id) {
    BuildRecord base;
    base.object=build_brush(K::slab);
    base.object.dimension=id;
    base.object.center={0,-.125f,0};
    base.object.size={16,.25f,16};
    base.object.texture=render_texture_grid;
    create_parts(dim,base,parts_for(base.object),false);
}

namespace {
void set_environment(Dimension& dim,const BuildScene::Environment& env) {
    dim.sky_top=env.top;
    dim.sky_bottom=env.horizon;
    dim.fog_color=env.fog;
    dim.diffuse_fill=env.fill;
    dim.fog_end_m=env.distance;
    dim.sky_texture_id=env.texture;
}
void set_gate(Dimension& dim,BuildRecord& r,bool open) {
    for (auto id:r.meshes) {
        if (auto* mesh=arena_get(&dim.meshes,id)) mesh->visible=!open;
    }
    for (auto id:r.boxes) {
        if (auto* box=arena_get(&dim.physics.boxes,id)) {
            auto copy=*box;
            copy.filter.mask=open ? 0 : ~u32(0);
            physics_update_box(&dim.physics,id,copy);
        }
    }
    ++dim.mesh_topology_revision;
}
void switch_channel(World& world,BuildScene& scene,u32 channel,bool on) {
    if (scene.channels[channel]==on) return;
    scene.channels[channel]=on;
    for (auto& r:scene.records) {
        auto& o=r.object;
        if (o.channel!=channel) continue;
        auto* d=world_get_dimension(&world,o.dimension);
        if (o.kind==K::gate) set_gate(*d,r,on);
        if (o.kind==K::button || o.kind==K::lamp) {
            for (auto id:r.meshes)
                if (auto* m=arena_get(&d->meshes,id)) m->materials.layers[0].emission=
                    o.kind==K::lamp ? (on?o.intensity:0.f) : (on?2.f:.25f);
            ++d->mesh_topology_revision;
        }
        if (build_portal(o.kind)) {
            const u32 owner=u32(&r-scene.records.data())+1;
            for (auto id:{o.dimension,o.destination})
                for (auto& p:world_get_dimension(&world,id)->portals)
                    if (p.build_id==owner) p.enabled=on;
        }
    }
}
void replace_source(Dimension& d,u32 id,MeshInstance mesh) {
    auto* old=arena_get(&d.meshes,id);
    if (!old) return;
    if (!chunk_equal(old->origin.chunk,mesh.origin.chunk)) {
        // The just-released ID is the first one reused. Re-index both chunks.
        dimension_remove_mesh(&d,id);
        dimension_add_mesh(&d,mesh);
    } else {
        *old=mesh;
        ++d.mesh_topology_revision;
    }
}

void remove_object(World& world,BuildScene& scene,u32 id,BuildRecord& r) {
    const auto& o=r.object;
    if (o.kind==K::erase) return;
    auto& d=*world_get_dimension(&world,o.dimension);
    if (o.kind==K::spawn) scene.spawns[o.dimension]=0;
    if (o.kind==K::sky) {
        set_environment(d,scene.original_sky[o.dimension]);
        scene.skies[o.dimension]=0;
    }
    if (o.kind==K::water) {
        d.water={};
        scene.water_owner[o.dimension]=0;
    }
    if (o.kind==K::source) {
        replace_source(d,o.destination,r.original);
        if (id_valid(r.source_box)) physics_update_box(&d.physics,r.source_box,r.original_box);
        ++d.mesh_topology_revision;
    }
    if (o.kind==K::light) {
        std::erase_if(d.punctual_lights,[&](const PunctualLight& l){return l.build_id==id;});
        ++d.mesh_topology_revision;
    }
    if (build_portal(o.kind) || o.kind==K::loop) {
        const auto owned=[&](const Portal& p){return p.build_id==id;};
        std::erase_if(d.portals,owned);
        if (build_portal(o.kind) && o.destination!=o.dimension)
            std::erase_if(world_get_dimension(&world,o.destination)->portals,owned);
    }
    remove_triangles(d,scene,r);
    for (auto it=r.meshes.rbegin();it!=r.meshes.rend();++it) dimension_remove_mesh(&d,*it);
    for (auto b:r.boxes) physics_remove_box(&d.physics,b);
    if (id_valid(r.sprite)) {
        dimension_remove_sprite(&d,r.sprite);
        if (id_valid(o.destination)) dimension_add_sprite(&d,r.original_sprite);
    }
    if (build_switch(o)) switch_channel(world,scene,o.channel,false);
}
void put_portal(World& world,BuildScene& scene,const BuildObject& o,u32 id) {
    auto& a=*world_get_dimension(&world,o.dimension);
    auto& b=*world_get_dimension(&world,o.destination);
    const bool sphere=o.kind==K::sphere;
    const auto frame=[&](u32 room,Vector3 pos,bool exit) {
        const auto scale=MatrixScale(.5f*o.size.x,.5f*o.size.y,sphere?.5f*o.size.z:1);
        return PortalFrame{make_world_pos(room,pos,world_get_dimension(&world,room)->chunk_size_m),
                           MatrixMultiply(scale,build_orientation(o,exit))};
    };
    Portal p{sphere?PortalShape::sphere:PortalShape::flat,frame(o.dimension,o.center,false),
             frame(o.destination,o.exit,true)};
    p.build_id=id;
    p.enabled=!o.channel || scene.channels[o.channel];
    p.distance_animated=sphere && o.outline;
    dimension_add_portal(&a,p);
    std::swap(p.source,p.destination);
    dimension_add_portal(&b,p);
}
bool finite_point(Vector3 p) {
    return std::abs(p.x)<=1000000 && std::abs(p.y)<=1000000 && std::abs(p.z)<=1000000;
}

// Convert surface paint to local coordinates before returning handles to
// the arena. The same part can receive a different mesh ID after resizing.
std::vector<PaintedPixel> take_paint(Dimension& d,BuildRecord& r) {
    auto result=std::move(r.removed_paint);
    const bool source=r.object.kind==K::source;
    if (!source && r.meshes.empty() && !id_valid(r.sprite)) return result;
    const auto removed=std::erase_if(d.painted_pixels,[&](PaintedPixel p){
        if (id_valid(p.sprite_id)) {
            if (p.sprite_id!=r.sprite) return false;
        } else {
            u32 part=0;
            if (source) {
                if (p.mesh_id!=r.object.destination) return false;
            } else {
                const auto it=std::find(r.meshes.begin(),r.meshes.end(),p.mesh_id);
                if (it==r.meshes.end()) return false;
                part=u32(it-r.meshes.begin());
            }
            auto* m=arena_get(&d.meshes,p.mesh_id);
            if (!m || std::abs(MatrixDeterminant(m->se3))<1e-12f) return false;
            const auto inv=MatrixInvert(m->se3);
            p.center.local=Vector3Transform(world_delta_meters(p.center,m->origin,d.chunk_size_m),inv);
            p.normal=Vector3Transform(p.normal,MatrixTranspose(m->se3));
            p.tangent=Vector3Transform(p.tangent,inv);
            p.mesh_id=part;
        }
        result.push_back(p);
        return true;
    });
    if (removed) dimension_touch_paint(&d);
    return result;
}
void put_paint(Dimension& d,BuildRecord& r,std::vector<PaintedPixel> paint,u32 source_mesh) {
    if (paint.empty()) return;
    if (r.object.kind==K::erase && !id_valid(source_mesh)) {
        r.removed_paint=std::move(paint);
        return;
    }
    for (auto p:paint) {
        if (id_valid(p.sprite_id)) {
            if (id_valid(r.sprite)) p.sprite_id=r.sprite;
            auto* sprite=arena_get(&d.sprites,p.sprite_id);
            if (!sprite) continue;
            p.center=sprite->origin;
        } else {
            if (id_valid(source_mesh)) p.mesh_id=source_mesh;
            else if (p.mesh_id<r.meshes.size()) p.mesh_id=r.meshes[p.mesh_id];
            else continue;
            auto* m=arena_get(&d.meshes,p.mesh_id);
            if (!m) continue;
            p.center=worldpos_offset(m->origin,Vector3Transform(p.center.local,m->se3),d.chunk_size_m);
            p.normal=safe_norm(Vector3Transform(p.normal,MatrixTranspose(MatrixInvert(m->se3))));
            p.tangent=safe_norm(Vector3Transform(p.tangent,m->se3));
        }
        d.painted_pixels.push_back(p);
    }
    dimension_touch_paint(&d);
}
} // namespace

bool build_apply(World& world,BuildScene& scene,BuildChange& change) {
    scene.error.clear();
    const auto fail=[&](const char* reason){scene.error=reason;return false;};
    const bool create=change.id==0;
    const u32 id=create ? u32(scene.records.size()+1) : change.id;
    const auto* prior=build_record(scene,id);
    if ((!create && !prior) || (prior ? prior->version : 0)!=change.expected)
        return fail("Object changed. Select it again.");
    const auto& o=change.object;
    auto* d=world_get_dimension(&world,o.dimension);
    const auto k=o.kind;
    if (!d || k>=K::count || !finite_point(o.center) || !finite_point(o.exit) ||
        !(std::abs(o.yaw)<=360 && std::abs(o.exit_yaw)<=360 && o.intensity>=0 && o.intensity<=64) ||
        o.channel>=scene.channels.size() || o.count<1 || o.count>32 || o.name.size()>24 ||
        std::any_of(o.name.begin(),o.name.end(),[](unsigned char c){return c<32 || c>=127;}))
        return fail("Invalid edit");
    for (float length:{o.size.x,o.size.y,o.size.z})
        if (!(length>=.0625f && length<=256)) return fail("Choose a size between 1/16 and 256 m");
    if (k==K::erase && (!prior || prior->object.kind==K::erase)) return fail("Already removed");
    if (prior && prior->object.dimension!=o.dimension) return fail("Choose the original area");
    if (prior && (prior->object.kind==K::area || k==K::area ||
        (prior->object.kind!=K::erase && k!=K::erase &&
         (prior->object.kind!=k || prior->object.dimension!=o.dimension))))
        return fail("Choose a matching object");
    if (scene.journal.size()>=65536 || id>16384) return fail("Session edit capacity reached");
    if (k==K::hatch && (o.size.x<2 || o.size.z<2.5f)) return fail("Allow space for the hatch");
    if (k==K::portal && o.count>9) return fail("Unknown doorway orientation");
    if (k==K::light && d->punctual_lights.size()>=128 && !prior) return fail("Light capacity reached");
    if ((k==K::door_wall || k==K::room || k==K::house) &&
        (o.size.x<2 || o.size.y<2.5f || (k!=K::door_wall && o.size.z<2))) return fail("Allow space for the doorway");
    if (k==K::area) {
        if (o.channel && (!scene.populate || o.channel>scene.template_count)) return fail("Unknown template");
        if (world.dimensions.next_id>=max_dimensions || o.name.empty()) return fail("Choose a name or free an area");
        for (u32 i=0;i<world.dimensions.count;++i)
            if (o.name==world.dimensions.data[i].name) return fail("That area name is in use");
    }
    if (k==K::sky && scene.skies[o.dimension] && scene.skies[o.dimension]!=id) return fail("Edit the existing sky");
    if (k==K::spawn && scene.spawns[o.dimension] && scene.spawns[o.dimension]!=id) return fail("Edit the existing spawn");
    if (k==K::water && !d->water.vertices.empty() && scene.water_owner[o.dimension]!=id)
        return fail("This area already has a water surface");
    if (k==K::loop) {
        if (o.size.x<2 || o.size.y<2 || o.size.z<2 || o.count>3 || o.yaw!=0) return fail("Use an axis-aligned loop of 2 m or more");
        for (const auto& p:d->portals)
            if (p.periodic && p.build_id!=id) return fail("This area already has a loop");
    }
    if (build_portal(k)) {
        auto* exit=world_get_dimension(&world,o.destination);
        if (!exit || (d==exit && Vector3Distance(o.center,o.exit)<.1f)) return fail("Choose a different exit");
        const auto capacity=[&](const Dimension& room) {
            const auto other=std::count_if(room.portals.begin(),room.portals.end(),[&](auto& p){return p.build_id!=id;});
            return other+(d==exit?2:1)<=32;
        };
        if (!capacity(*d) || !capacity(*exit)) return fail("Portal capacity reached");
    }
    if ((k==K::gate || k==K::button) && !o.channel) return fail("Choose a signal channel");
    if (k==K::sprite) {
        if (!((o.texture>=400 && o.texture<=427) || o.texture==1 || o.texture==2) || o.count>3)
            return fail("Choose sprite artwork");
        if (id_valid(o.destination)) {
            auto* sprite=arena_get(&d->sprites,o.destination);
            const u32 owner=build_pick(scene,o.dimension,invalid_id,o.destination);
            if (!sprite || (owner && owner!=id) || sprite->texture_id!=o.texture ||
                (prior && prior->object.kind==K::sprite && prior->object.destination!=o.destination))
                return fail("Select original artwork");
        } else if (d->sprites.count>=max_sprites && !(prior && id_valid(prior->sprite))) return fail("Sprite capacity reached");
    } else if (o.texture!=invalid_id && (o.texture<3 || o.texture>6)) return fail("Unknown finish");
    if (k==K::source) {
        const auto* m=arena_get(&d->meshes,o.destination);
        if (!m || m->dynamic || m->ray_only || (prior && prior->object.kind!=K::erase && prior->object.destination!=o.destination))
            return fail("Select static architecture");
        const u32 owner=build_pick(scene,o.dimension,o.destination,invalid_id);
        if (owner && owner!=id) return fail("Already edited");
        if (o.channel==1) {
            const u32 box=prior && prior->object.kind==K::source && prior->object.channel==1 ?
                prior->source_box:matching_box(*d,*m);
            if (!arena_has(&d->physics.boxes,box)) return fail("Select a solid box");
        } else if (o.channel || Vector3Distance(world_delta_meters(m->origin,{},d->chunk_size_m),o.center)>.005f)
            return fail("Original mesh has moved");
    }
    const BuildAsset* asset=nullptr;
    if (k==K::asset) {
        if (!scene.library || o.destination>=scene.library->size()) return fail("Missing library item");
        asset=&(*scene.library)[o.destination];
        if (asset->parts.empty() || asset->parts.size()>48 ||
            d->geometries.count+asset->parts.size()>max_mesh_geometries ||
            d->meshes.count+asset->parts.size()>max_meshes ||
            d->chunks.count+asset->parts.size()>max_chunks ||
            (o.solid && d->physics.boxes.count>=max_boxes)) return fail("Area capacity reached");
    }
    const auto parts=parts_for(o);
    const auto boxes=std::count_if(parts.begin(),parts.end(),[&](const Part& part){
        return !part.shape && part.collision && (o.solid || k==K::collider);
    });
    if (d->meshes.count+parts.size()>max_meshes+(prior?prior->meshes.size():0) ||
        d->physics.boxes.count+boxes>max_boxes+(prior?prior->boxes.size():0) ||
        d->chunks.count+parts.size()+unsigned(k==K::sprite)>max_chunks ||
        d->geometries.count+3>max_mesh_geometries)
        return fail("Area capacity reached");
    if (create) scene.records.emplace_back();
    auto& r=scene.records[id-1];
    std::vector<PaintedPixel> paint;
    const auto original=r.object.kind==K::source || r.object.kind==K::sprite ? r.object.destination:invalid_id;
    if (!create) paint=take_paint(*d,r);
    if (!create) remove_object(world,scene,id,r);
    r={};
    r.object=o;
    r.version=u32(scene.journal.size()+1);
    const auto pos=make_world_pos(o.dimension,o.center,d->chunk_size_m);
    const Matrix basis=MatrixRotateY(o.yaw*DEG2RAD);
    if (k==K::area) {
        const auto new_id=world_add_dimension(&world,o.name.c_str(),16,64);
        r.object.destination=new_id;
        if (o.channel) {
            if (!scene.populate(scene.owner,new_id,o.channel)) {
                auto& dims=world.dimensions;
                --dims.count;
                dims.slot_of_id[new_id]=invalid_id;
                --dims.next_id;
                scene.records.pop_back();
                return fail("Could not load template");
            }
            scene.templates[new_id]=o.channel;
        } else build_start_floor(*world_get_dimension(&world,new_id),new_id);
    } else if (k==K::spawn) {
        scene.spawns[o.dimension]=id;
    } else if (k==K::sky) {
        scene.original_sky[o.dimension]={d->sky_top,d->sky_bottom,d->fog_color,d->diffuse_fill,d->fog_end_m,d->sky_texture_id};
        const Color horizon=ColorLerp(o.color,WHITE,.54f);
        set_environment(*d,{o.color,horizon,horizon,o.intensity*.05f,o.size.z,invalid_id});
        scene.skies[o.dimension]=id;
    } else if (build_portal(k)) {
        put_portal(world,scene,o,id);
    } else if (k==K::loop) {
        dimension_add_loop(d,pos,o.size,(o.count&1)!=0,(o.count&2)!=0,id);
    } else if (k==K::light) {
        PunctualLight light;
        light.build_id=id;
        light.position=pos;
        light.range=o.size.z;
        light.intensity=Vector3{float(o.color.r),float(o.color.g),float(o.color.b)}*(o.intensity/255.f);
        d->punctual_lights.push_back(light);
        ++d->mesh_topology_revision;
    } else if (k==K::water) {
        scene.water_owner[o.dimension]=id;
        d->water.origin=pos;
        d->water.basis=basis;
        float x=o.size.x*.5f,z=o.size.z*.5f;
        d->water.vertices={{-x,0,-z},{-x,0,z},{x,0,z},{x,0,z},{x,0,-z},{-x,0,-z}};
    } else if (k==K::sprite) {
        SpriteInstance sprite;
        if (id_valid(o.destination)) {
            r.original_sprite=*arena_get(&d->sprites,o.destination);
            sprite=r.original_sprite;
            dimension_remove_sprite(d,o.destination);
        }
        sprite.origin=pos;
        sprite.visible=o.outline;
        sprite.texture_id=o.texture;
        sprite.color=o.color;
        sprite.billboard=BillboardType(o.count-1);
        sprite.metres={o.size.x,o.size.y};
        sprite.se3=basis;
        std::snprintf(sprite.name,sizeof(sprite.name),"Billboard");
        r.sprite=dimension_add_sprite(d,sprite);
    } else if (asset) {
        if (build_switch(o)) switch_channel(world,scene,o.channel,o.count==2);
        auto& geometry=d->build_asset_geometry[o.destination];
        const auto s=asset->size;
        const auto scale=MatrixScale(o.size.x/std::max(.0625f,s.x),o.size.y/std::max(.0625f,s.y),
                                    o.size.z/std::max(.0625f,s.z));
        const auto transform=MatrixMultiply(scale,basis);
        for (u32 i=0;i<asset->parts.size();++i) {
            auto& p=asset->parts[i];
            if (geometry.size()<=i) geometry.push_back(dimension_add_geometry(d,p.geometry));
            MeshInstance m;
            std::snprintf(m.name,sizeof(m.name),"%s",asset->name.c_str());
            m.geometry=geometry[i];
            m.origin=worldpos_offset(pos,Vector3Transform(p.offset,transform),d->chunk_size_m);
            m.se3=MatrixMultiply(p.transform,transform);
            m.color=ColorTint(p.color,o.color);
            m.texture_id=id_valid(o.texture)?o.texture:p.texture;
            m.draw_edges=o.outline;
            m.bounds_radius=Vector3Length(o.size);
            if (p.emission>0) {
                MaterialLayer layer;
                layer.has_emission=true;
                layer.emission=p.emission;
                layer.emission_color=m.color;
                material_stack_push(&m.materials,layer);
            }
            r.meshes.push_back(dimension_add_mesh(d,m));
        }
        if (o.solid) {
            BoxCollider box;
            box.pos=pos;
            box.half=o.size*.5f;
            box.axis_aligned=o.yaw==0;
            box.rotation=QuaternionFromAxisAngle({0,1,0},o.yaw*DEG2RAD);
            r.boxes.push_back(physics_add_box(&d->physics,box));
        }
    } else if (k==K::source) {
        r.original=*arena_get(&d->meshes,o.destination);
        auto m=r.original;
        if (o.channel==1) {
            r.source_box=matching_box(*d,m);
            r.original_box=*arena_get(&d->physics.boxes,r.source_box);
            auto b=r.original_box;
            const auto ratio=Vector3Divide(o.size,b.half*2);
            auto local=MatrixMultiply(m.se3,MatrixRotateY(-2*std::atan2(b.rotation.y,b.rotation.w)));
            m.se3=MatrixMultiply(MatrixMultiply(local,MatrixScale(ratio.x,ratio.y,ratio.z)),basis);
            m.origin=b.pos=pos;
            b.half=o.size*.5f;
            b.axis_aligned=o.yaw==0;
            b.rotation=QuaternionFromAxisAngle({0,1,0},o.yaw*DEG2RAD);
            m.bounds_radius=Vector3Length(b.half);
            m.visible=o.solid;
            if (!o.solid) b.filter.mask=0;
            physics_update_box(&d->physics,r.source_box,b);
        }
        m.color=o.color;
        m.draw_edges=o.outline;
        if (o.texture!=invalid_id) m.texture_id=o.texture;
        for (u32 i=0;i<m.materials.count;++i) {
            auto& layer=m.materials.layers[i];
            if (layer.has_color) layer.color=o.color;
            if (layer.has_texture && id_valid(o.texture)) layer.texture_id=o.texture;
        }
        replace_source(*d,o.destination,m);
    } else if (k!=K::erase) {
        if (k==K::button) switch_channel(world,scene,o.channel,o.count==2);
        create_parts(*d,r,parts,scene.channels[o.channel]);
        if (k==K::gate) set_gate(*d,r,scene.channels[o.channel]);
    }
    put_paint(*d,r,std::move(paint),k==K::source?o.destination:original);
    // A create stays a create on replay. Every peer assigns IDs in host order.
    scene.journal.push_back(build_encode(change));
    change.id=id;
    return true;
}

bool build_replay(World& world,BuildScene& scene,std::string_view data) {
    while (!data.empty()) {
        const auto end=data.find('\n');
        BuildChange change;
        if (!build_decode(data.substr(0,end),change)) {scene.error="Invalid edit data"; return false;}
        if (!build_apply(world,scene,change)) return false;
        if (end==data.npos) break;
        data.remove_prefix(end+1);
    }
    return true;
}
} // namespace ol
