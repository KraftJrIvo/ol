#include "engine/render.h"

#include <cmath>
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
    src->portals[id].shape=PortalShape::sphere;
    ok&=check(portal_first_crossing(src,source({0,0,3}),source({0,0,-3}),&t) && std::abs(t-1.f/3)<1e-5f,"sphere entry with both segment ends outside");
    ok&=check(!portal_first_crossing(src,source({0,0,0}),source({0,0,3})),"sphere exit cannot immediately return");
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
    add_box(dst,exit({40,0,-1.5f}),{8,8,.25f},BLACK,false);
    ok&=check(sample().g+25<rc_spot.g,"destination geometry shadows the transported punctual light");
    std::printf("portal receiver closed %d %d %d, open %d %d %d\n",closed.r,closed.g,closed.b,open.r,open.g,open.b);
    renderer_shutdown(renderer.get());
    CloseWindow();
    return ok?0:1;
}
