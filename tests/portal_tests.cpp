#include "engine/render.h"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <memory>

using namespace ol;

static bool check(bool ok, const char* detail) {
    if (!ok) std::fprintf(stderr,"Portal regression: %s\n",detail);
    return ok;
}

static u32 add_box(Dimension* dim, WorldPos center, Vector3 size, Color color, bool luminous) {
    MeshInstance mesh{};
    mesh.geometry=dimension_add_geometry(dim,make_box_geometry("test box",size));
    mesh.origin=center; mesh.color=color; mesh.draw_edges=false;
    mesh.bounds_radius=Vector3Length(size)*0.5f;
    if(luminous) {
        MaterialLayer layer{};
        layer.has_emission=true; layer.emission_color=color; layer.emission=1;
        material_stack_push(&mesh.materials,layer);
    }
    return dimension_add_mesh(dim,mesh);
}

int main() {
    auto world=std::make_unique<World>();
    world_init(world.get());
    const u32 a=world_add_dimension(world.get(),"source",16,64);
    const u32 b=world_add_dimension(world.get(),"destination",10,64);
    Dimension* src=world_get_dimension(world.get(),a);
    Dimension* dst=world_get_dimension(world.get(),b);
    src->sky_bottom=src->sky_top=dst->sky_bottom=dst->sky_top=BLACK;
    src->ambient=dst->ambient=0;
    src->pixels_per_meter=dst->pixels_per_meter=4;
    auto source=[&](Vector3 p){return make_world_pos(a,p,16);};
    auto exit=[&](Vector3 p){return make_world_pos(b,p,10);};
    Portal portal{};
    portal.source={source({0,0,0}),MatrixScale(1.5f,1.5f,1)};
    portal.destination={exit({40,0,0}),MatrixScale(-1.5f,1.5f,-1)};
    const u32 id=dimension_add_portal(src,portal);
    bool ok=check(id==0,"valid directed link");
    float t=0;
    ok&=check(portal_first_crossing(src,source({0,0,2}),source({0,0,-2}),&t) && std::abs(t-0.5f)<1e-5f,"swept planar crossing");
    ok&=check(!portal_first_crossing(src,source({2,0,2}),source({2,0,-2})),"finite rectangular opening");
    Portal scaled=portal;
    scaled.destination.basis=MatrixMultiply(MatrixScale(3,3,2),MatrixRotateY(PI/2));
    const WorldPos mapped=portal_map_position(scaled,source({1,0,0}),16,10);
    const Vector3 scaled_vector=portal_map_vector(scaled,{1,0,0});
    ok&=check(mapped.dimension==b && Vector3Distance(scaled_vector,{0,0,2})<1e-5f &&
              Vector3Distance(world_delta_meters(mapped,scaled.destination.center,10),scaled_vector)<1e-5f,"rotation, scale and cross-dimension chunk size");
    for (float side : {-.35f,.35f}) for (float height : {.82f,1.62f}) {
        const auto feet=source({side,-.01f,.02f});
        const auto eye=worldpos_offset(feet,{0,height,0},16);
        const auto mapped_eye=portal_map_position(scaled,eye,16,10);
        const auto landing=portal_map_avatar_feet(scaled,feet,mapped_eye,height,16,10);
        const auto expected=portal_map_position(scaled,feet,16,10);
        ok&=check(Vector3Length(world_delta_meters(landing,expected,10))<1e-5f &&
                  landing.chunk.y==-1,"upright scaled doorway keeps off-center crouched and standing feet on the mapped floor");
        Portal tilted=scaled;
        tilted.destination.basis=MatrixMultiply(scaled.destination.basis,MatrixRotateX(PI/2));
        const auto tilted_eye=portal_map_position(tilted,eye,16,10);
        const auto tilted_feet=portal_map_avatar_feet(tilted,feet,tilted_eye,height,16,10);
        ok&=check(Vector3Distance(world_delta_meters(tilted_eye,tilted_feet,10),{0,height,0})<1e-5f,
                  "tilted opening preserves the mapped eye and physical avatar height");
    }
    PortalRaySegment segments[portal_max_crossings+1];
    src->portals[id]=scaled;
    int count=portal_ray_segments(world.get(),source({0,0,1}),{0,0,-1},2.5f,segments);
    ok&=check(count==2 && segments[1].origin.dimension==b && std::abs(segments[1].scale-2.f)<1e-5f &&
              std::abs(segments[1].length-3.f)<.001f &&
              std::abs(segments[1].travelled+segments[1].length/segments[1].scale-2.5f)<1e-5f,
              "interaction reach is measured from the player through a scaled doorway");
    src->portals[id]=portal;
    src->portals[id].shape=PortalShape::sphere;
    ok&=check(portal_first_crossing(src,source({0,0,3}),source({0,0,-3}),&t) && std::abs(t-1.f/3)<1e-5f,"sphere entry with both segment ends outside");
    ok&=check(!portal_first_crossing(src,source({0,0,0}),source({0,0,3})),"sphere exit cannot immediately return");
    src->portals[id].distance_animated=true;
    const auto& iris=src->portals[id];
    ok&=check(std::abs(portal_iris_openness(iris,3.75f)-.5f)<1e-5f &&
              portal_iris_openness(iris,2.5f)==1 && portal_iris_light(iris,2.5f)==.75f &&
              portal_iris_light(iris,1.5f)==1 && portal_iris_light(iris,5.f)==0,
              "sphere reaches its full radius before full brightness and clears before entry");
    Portal held=iris;
    held.iris_min=held.iris_max=.6f;
    ok&=check(portal_iris_light(held,5.f)==.6f && portal_iris_openness(held,1.5f)==.6f,
              "animation constrains both brightness and radius while the gate is held");
    auto enters_iris=[&](float x,float distance) {
        return portal_ray_segments(world.get(),source({x,0,distance}),{0,0,-1},8,segments)==2;
    };
    ok&=check(enters_iris(0,5) && !enters_iris(.65f,5) &&
              enters_iris(.65f,3) && !enters_iris(1.25f,3) && enters_iris(1.25f,1.3f),
              "picking tracks the growing silhouette of a stretched iris");
    ok&=check(portal_first_crossing(src,source({.65f,0,5}),source({.65f,0,-1})),
              "body motion uses the physical shell independently of the visual iris");
    src->portals[id]=portal;
    const u32 emitter=add_box(dst,exit({40,0,-4}),{8,8,0.4f},{255,0,0,255},true);

    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(160,120,"portal regression");
    auto renderer=std::make_unique<RenderState>();
    renderer_init(renderer.get());
    renderer->lighting.lighting_radius_chunks=1;
    renderer->lighting.cascade_iterations=1;
    renderer->lighting.indirect_samples=2;
    renderer->lighting.shadow_samples=2;
    renderer->depth_test_edges=true;
    CameraView view{source({0,0,5}),0,0,0};
    auto sample=[&](int dx=7,int dy=0) {
        renderer_render_dimension_to_target(renderer.get(),src,view,invalid_id,world.get());
        Image image=LoadImageFromTexture(renderer->target.texture);
        const Color color=GetImageColor(image,image.width/2+dx,image.height/2+dy);
        UnloadImage(image);
        return color;
    };
    auto red=[](Color p){return p.r>95 && p.r>p.g+60 && p.r>p.b+60;};
    ok&=check(red(sample()),"visible live remote emitter");
    ok&=check(renderer->portal_shader_ready && renderer->radiance_cascade_shader_ready &&
              renderer->surface_lighting_shader_ready && renderer->pathtrace_comparison_shader_ready,"driver linked portal, cascade, surface, and reference shaders");
    ok&=check(renderer->debug_portal_native_views>0,"near aperture rendered by destination room path");
    renderer->fast_lighting=true;
    ok&=check(red(sample()) && renderer->debug_fast_shadow_passes==6,
              "Fast renders a portal destination with its own lamp cubemap");
    ok&=check(red(sample()) && !renderer->debug_fast_shadow_passes,
              "a stationary Fast view reuses all six shadow faces");
    const u32 before_exit=add_box(dst,exit({40,0,2}),{4,4,0.2f},WHITE,false);
    ok&=check(red(sample()) && renderer->debug_fast_shadow_passes==6,
              "destination edits refresh cached shadows without moving the exit plane");
    renderer->fast_lighting=false;
    ok&=check(red(sample()),"geometry between the virtual camera and flat exit is clipped");
    dimension_remove_mesh(dst,before_exit);
    ok&=check(!red(sample(59)),"outside aperture retains the source scene");
    Image clear=GenImageColor(2,2,BLANK);
    int png_size=0;
    unsigned char* png=ExportImageToMemory(clear,".png",&png_size);
    ok&=check(renderer_register_texture(renderer.get(),64,png,png_size),"registered alpha-tested material");
    MemFree(png); UnloadImage(clear);
    const u32 panel=add_box(dst,exit({40,0,-2}),{6,6,0.1f},WHITE,false);
    MeshInstance* remote_mask=arena_get(&dst->meshes,panel);
    ok&=check(!red(sample()),"opaque destination wall clips the remote emitter");
    remote_mask->texture_id=64;
    ok&=check(red(sample()),"transparent destination texel admits the ray");
    dimension_remove_mesh(dst,panel);
    auto wall=add_box(src,source({0,0,2}),{2,2,0.3f},WHITE,false);
    ok&=check(!red(sample()),"source wall occludes the portal window");
    dimension_remove_mesh(src,wall);
    src->portals[id].shape=PortalShape::sphere;
    src->portals[id].destination.basis=src->portals[id].source.basis;
    ok&=check(red(sample()),"sphere aperture shows the translated destination");
    renderer->fast_lighting=true;
    ok&=check(red(sample()) && !red(sample(58)), "Fast sphere crop stays inside its aperture");
    renderer->fast_lighting=false;
    src->portals[id].distance_animated=true;
    ok&=check(!red(sample()),"a dormant iris shrinks to its visible seed at five metres");
    view.anchor=source({0,0,1.3f});
    ok&=check(red(sample()),"the animated sphere is fully open before crossing");
    view.anchor=source({0,0,5});
    src->portals[id].distance_animated=false;
    const u32 sphere_foreground=add_box(dst,exit({40,0,2}),{3,3,0.1f},WHITE,false);
    ok&=check(red(sample()),"spherical exit clips geometry in front of the mapped shell");
    dimension_remove_mesh(dst,sphere_foreground);
    src->portals[id]=portal;
    renderer->pathtrace_comparison_enabled=true;
    ok&=check(red(sample()),"reference primary rays enter destination dimension");
    dst->fog_end_m=1.0f; dst->fog_color={0,0,255,255};
    const Color pt_fog=sample();
    renderer->pathtrace_comparison_enabled=false;
    const Color rc_fog=sample();
    ok&=check(pt_fog.b>225 && pt_fog.r<30 && rc_fog.b>225 && rc_fog.r<30,"authored destination fog covers the remote primary hit");
    dst->fog_end_m=0;
    // Two front-facing cuts feed the view back to the earlier plane. Geometry
    // behind the cycle is unreachable. Removing the cycle exposes the emitter.
    Portal loop{};
    loop.source={exit({40,0,-1}),portal.source.basis};
    loop.destination={exit({40,0,1}),portal.destination.basis};
    dimension_add_portal(dst,loop);
    count=portal_ray_segments(world.get(),source({0,0,1}),{0,0,-1},20.f,segments);
    ok&=check(count==portal_max_crossings+1 && segments[count-1].length<2.001f,
              "interaction rays stop at the last reachable surface of a recursive portal");
    ok&=check(!red(sample()),"recursive aperture consumes a finite crossing budget");
    dst->portals[0].enabled=false;
    ok&=check(red(sample()),"toggling nested geometry invalidates the view");
    add_box(src,source({0,0,3}),{5,5,0.25f},WHITE,false);
    view={source({0,0,1}),0,PI,0};
    src->portals[id].enabled=false;
    const Color closed=sample();
    src->portals[id].enabled=true;
    const Color open=sample();
    ok&=check(open.r>closed.r+25 && open.r>open.g+20,"destination light enters the source receiver through the aperture");
    renderer->fast_lighting=true;
    const Color indirect=sample();
    ok&=check(indirect.r>closed.r+25 && indirect.r>indirect.g+20 && !renderer->debug_portal_zone_count,
              "Fast transfers light through an offscreen opening without building the portal ray scene");
    renderer->lighting.enabled=false;
    ok&=check(!red(sample()) && !renderer->debug_fast_shadow_passes, "lighting off bypasses Fast");
    renderer->lighting.enabled=true;
    renderer->fast_lighting=false;
    renderer->pathtrace_comparison_enabled=true;
    sample();
    Image reference=LoadImageFromTexture(renderer->target.texture);
    int lit=0;
    for(int y=reference.height/2-15;y<reference.height/2+15;++y) {
        for(int x=reference.width/2+5;x<reference.width/2+30;++x) {
            const Color c=GetImageColor(reference,x,y);
            if(c.r>60 && c.r>c.g+30) ++lit;
        }
    }
    UnloadImage(reference);
    ok&=check(lit>20,"reference diffuse paths carry remote emission to the source receiver");
    arena_get(&dst->meshes,emitter)->visible=false;
    PunctualLight spot{};
    spot.position=exit({40,0,-3}); spot.direction={0,0,1};
    spot.intensity={0,100,0}; spot.range=16; spot.cone_cos=0.92f;
    dst->punctual_lights.push_back(spot);
    const Color reference_spot=sample();
    renderer->pathtrace_comparison_enabled=false;
    const Color rc_spot=sample();
    ok&=check(reference_spot.g>reference_spot.r+30 && rc_spot.g>rc_spot.r+30,
              "delta spot light shines directly through the opening in RC and PT");
    dst->punctual_lights[0].direction={0,0,-1};
    const Color turned=sample();
    ok&=check(turned.g+25<rc_spot.g,"spot cone respects the transported direction");
    dst->punctual_lights[0].cone_cos=-1;
    ok&=check(sample().g>turned.g+25,"omni light survives a portal without a directional restriction");
    renderer->fast_lighting=true;
    const Color fast_light=sample();
    ok&=check(fast_light.g>fast_light.r+30,"Fast transfers a remote point light");
    add_box(dst,exit({40,0,-1.5f}),{8,8,.25f},BLACK,false);
    ok&=check(sample().g+25<fast_light.g,"destination geometry blocks Fast aperture illumination");
    renderer->fast_lighting=false;
    ok&=check(sample().g+25<rc_spot.g,"destination geometry shadows the transported punctual light");
    std::printf("portal receiver closed %d %d %d, open %d %d %d\n",closed.r,closed.g,closed.b,open.r,open.g,open.b);
    // Three small doors are simultaneously visible; only two can get a
    // fresh native render. A stationary eye can display the third exactly.
    const u32 lobby_id=world_add_dimension(world.get(),"three-door lobby",16,64);
    const u32 gallery_id=world_add_dimension(world.get(),"gallery",16,64);
    Dimension* lobby=world_get_dimension(world.get(),lobby_id);
    Dimension* gallery=world_get_dimension(world.get(),gallery_id);
    lobby->sky_bottom=lobby->sky_top=gallery->sky_bottom=gallery->sky_top=BLACK;
    for(int i=0;i<3;++i) {
        Portal gate{};
        gate.source={make_world_pos(lobby_id,{(i-1)*2.f,1,0},16),MatrixScale(.65f,.85f,1)};
        gate.destination={make_world_pos(gallery_id,{i*12.f,1,0},16),MatrixScale(-.65f,.85f,-1)};
        dimension_add_portal(lobby,gate);
        add_box(gallery,make_world_pos(gallery_id,{i*12.f,1,-3},16),{6,6,.2f},i==0?RED:i==1?GREEN:BLUE,true);
        add_box(gallery,make_world_pos(gallery_id,{i*12.f+.4f*(i-1)*2.f+.63f,1,-2},16),{.36f,4,.12f},WHITE,true);
    }
    CameraView gallery_view{make_world_pos(lobby_id,{0,1,5},16),0,0,0};
    auto gallery_frame=[&]{
        renderer_render_dimension_to_target(renderer.get(),lobby,gallery_view,invalid_id,world.get());
    };
    for (int i=0;i<9;++i) gallery_frame();
    ok&=check(renderer->debug_portal_native_views<=2 && renderer->debug_portal_cached_views>=1 &&
              renderer->debug_portal_cached_views+renderer->debug_portal_native_views==3,
              "three visible static doors retain native color within the two-render budget");
    gallery_view.yaw=.01f;
    gallery_frame();
    ok&=check(renderer->debug_portal_cached_views>=1,"an eye rotation reprojects a fully covered native crop");
    Image angled=LoadImageFromTexture(renderer->target.texture);
    const float tangent=std::tan(renderer->fov*DEG2RAD*.5f);
    const float cs=std::cos(gallery_view.yaw),sn=std::sin(gallery_view.yaw);
    for(int i=0;i<3;++i) {
        auto probe=[&](float x) {
            const float projected=(x*cs-5*sn)/(x*sn+5*cs);
            const int column=static_cast<int>(angled.width*.5f+angled.height*.5f*projected/tangent);
            return GetImageColor(angled,column,angled.height/2+5);
        };
        const Color stripe=probe((i-1)*2.f+.45f);
        const Color field=probe((i-1)*2.f-.32f);
        const int rgb[]={field.r,field.g,field.b};
        ok&=check(std::min({stripe.r,stripe.g,stripe.b})>130 && rgb[i]>rgb[(i+1)%3]+40,
                  "retained and live doors preserve reprojected stripe and room color");
    }
    UnloadImage(angled);
    gallery_view.anchor=worldpos_offset(gallery_view.anchor,{.4f,0,0},16);
    gallery_frame();
    ok&=check(renderer->debug_portal_cached_views==0,"translation rejects cached doorway parallax");
    for(int i=0;i<8;++i) gallery_frame();
    ok&=check(renderer->debug_portal_cached_views>=1,"new eye position acquires fresh native crops");
    const auto transport = renderer->portal_transport_signature;
    ++gallery->paint_revision;
    gallery_frame();
    ok&=check(renderer->debug_portal_cached_views==0 && transport &&
              renderer->portal_transport_signature==transport,
              "painting invalidates retained color without rebuilding lighting transport");
    for(int i=0;i<8;++i) gallery_frame();
    ok&=check(renderer->debug_portal_cached_views>=1,"reacquires native crops after painting");
    gallery->fog_color={0,0,255,255}; gallery->fog_end_m=1;
    gallery_frame();
    ok&=check(renderer->debug_portal_cached_views==0,"changing destination fog invalidates displayed snapshots");
    // Beyond the Fast light's 48 m range there is no direct red highlight
    // that could be mistaken for the reflection of the emitter.
    const u32 hall=world_add_dimension(world.get(),"mirror",16,64);
    src=world_get_dimension(world.get(),hall);
    src->sky_top=src->sky_bottom=BLACK;
    src->ambient=0;
    src->quality_render_radius_chunks=src->render_radius_chunks=8;
    const u32 mirror=add_box(src,make_world_pos(hall,{},16),{5,5,.125f},WHITE,false);
    MaterialLayer glass{};
    glass.has_reflectivity=true; glass.reflectivity=.96f;
    material_stack_push(&arena_get(&src->meshes,mirror)->materials,glass);
    add_box(src,make_world_pos(hall,{0,0,56},16),{24,24,.25f},{255,0,0,255},true);
    view={make_world_pos(hall,{0,0,2},16),0,0,0};
    renderer->fast_lighting=true;
    ok&=check(red(sample()),"Fast planar mirror displays geometry behind the player");
    renderer_shutdown(renderer.get());
    CloseWindow();
    return ok?0:1;
}
