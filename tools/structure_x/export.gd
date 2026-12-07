extends SceneTree
# Run with Godot 4 on the original Structure-X project to export its authored geometry.
var result := {}
var room: Node3D

func _initialize():
    call_deferred("export_levels")

func vec(v):
    return [v.x, v.y, v.z]

func basis_data(t: Transform3D):
    return [vec(t.basis.x), vec(t.basis.y), vec(t.basis.z), vec(t.origin)]

func strip_scripts(n):
    if n is RigidBody3D: n.freeze = true
    n.set_script(null)
    for c in n.get_children():
        strip_scripts(c)

func material_info(m: Material) -> Dictionary:
    var d = {"path":"", "color":[1,1,1], "tex":""}
    if not m: return d
    d.path = m.resource_path
    if m is BaseMaterial3D:
        var c = m.albedo_color
        d.color = [c.r,c.g,c.b]
        d.uv_scale = vec(m.uv1_scale)
        d.uv_offset = vec(m.uv1_offset)
        d.triplanar = m.uv1_triplanar
        d.world_triplanar = m.uv1_world_triplanar
        if m.albedo_texture: d.tex = m.albedo_texture.resource_path
    elif m is ShaderMaterial:
        if not m.shader: return d
        d.shader = m.shader.resource_path
        for u in m.shader.get_shader_uniform_list():
            var param = m.get_shader_parameter(u.name)
            if d.shader.ends_with("/noise_base.gdshader"):
                if not d.has("noise"): d.noise={}
                if param is Color: d.noise[str(u.name)] = [param.r,param.g,param.b]
                elif param is float or param is bool: d.noise[str(u.name)] = param
                elif param is Vector2: d.noise[str(u.name)] = [param.x,param.y]
            if param is Texture2D and not (param is ViewportTexture) and not d.tex and param.resource_path.ends_with(".png"):
                d.tex = param.resource_path
            if param is Color and str(u.name) in ["tint", "albedo_col", "color", "water_color"]:
                d.color = [param.r,param.g,param.b]
    return d

func emit_node(n: Node, data: Dictionary):
    if n is SubViewport: return
    var path = str(room.get_path_to(n))
    var rec = {"path":path,"type":n.get_class(),"scene":n.scene_file_path}
    if n is Node3D: rec.transform = basis_data(n.global_transform)
    if n is CollisionShape3D and n.shape is BoxShape3D:
        rec.box = vec(n.shape.size)
        rec.static_collision = n.get_parent() is StaticBody3D
    if n is Light3D:
        rec.color = [n.light_color.r,n.light_color.g,n.light_color.b]
        rec.energy = n.light_energy
        if n is OmniLight3D: rec.range = n.omni_range
        if n is SpotLight3D: rec.range = n.spot_range; rec.angle = n.spot_angle
    if n is MeshInstance3D and n.mesh is PrimitiveMesh: rec.primitive = n.mesh.get_class()
    if n is Node3D: data.nodes.append(rec)
    var mesh: Mesh
    if n is CSGShape3D and n.is_root_shape(): mesh=n.bake_static_mesh()
    elif n is MeshInstance3D and n.is_visible_in_tree() and n.cast_shadow != GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY:
        # Godot's supplementary shadow-map blocker planes are inside the
        # closed CSG shell. OL already traces both sides of that shell.
        mesh=n.mesh
    if mesh:
        for s in mesh.get_surface_count():
            var a=mesh.surface_get_arrays(s)
            if a.is_empty() or a[Mesh.ARRAY_VERTEX]==null: continue
            var faces=[]
            var inds=a[Mesh.ARRAY_INDEX]
            var vertices=a[Mesh.ARRAY_VERTEX]
            var uv=a[Mesh.ARRAY_TEX_UV]
            var count=inds.size() if inds!=null else vertices.size()
            if mesh is ArrayMesh and mesh.surface_get_primitive_type(s)!=Mesh.PRIMITIVE_TRIANGLES: continue
            for i in count:
                var ix=inds[i] if inds!=null else i
                var p=n.global_transform * vertices[ix]
                var st=uv[ix] if uv!=null else Vector2.ZERO
                faces.append([p.x,p.y,p.z,st.x,st.y])
            var mat=mesh.surface_get_material(s)
            if n is MeshInstance3D and n.get_active_material(s): mat=n.get_active_material(s)
            data.surfaces.append({"path":path,"material":material_info(mat),"csg":n is CSGShape3D,"faces":faces})
    for child in n.get_children(): emit_node(child,data)

func export_levels():
    for tag in ["lvl0","test0","yn0","liminal0","neu","fs0"]:
        room=load("res://lvl/"+tag+".tscn").instantiate()
        strip_scripts(room)
        root.add_child(room)
        await process_frame
        await process_frame
        var data={"nodes":[],"surfaces":[]}
        emit_node(room,data)
        result[tag]=data
        print(tag," surfaces=",data.surfaces.size()," nodes=",data.nodes.size())
        room.free()
    var f=FileAccess.open(OS.get_environment("OL_STRUCTURE_EXPORT"),FileAccess.WRITE)
    f.store_string(JSON.stringify(result))
    quit()
