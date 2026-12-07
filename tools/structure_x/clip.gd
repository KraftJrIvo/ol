extends SceneTree

# Record the authored AnimationPlayer, physics, and display on the live route.
# Run Godot --headless --fixed-fps 60 --path SOURCE --script THIS -- OUT.json.
# For a matched visual reference, omit --headless and append a PNG directory.
func _initialize():
    root.hide()
    call_deferred("sample")

func display_levels(display):
    var levels=[]
    for letter in "abcdefg":
        var piece=display.get_node(str(letter))
        levels.append(piece.get_active_material(0).albedo_color.a if piece.visible else 0.)
    return levels

func sample():
    # Exercise the actual 000 -> 001 route. Both the moving body's collision
    # and the live portal's Area3D participate in the capture.
    var main=load("res://scn/Main.tscn").instantiate()
    root.add_child(main)
    current_scene=main
    var globals=root.get_node("global")
    var args=OS.get_cmdline_user_args()
    var viewport: SubViewport
    var camera: Camera3D
    if args.size()>1:
        DirAccess.make_dir_recursive_absolute(args[1])
        viewport=SubViewport.new()
        viewport.size=Vector2i(640,360)
        viewport.world_3d=root.world_3d
        viewport.render_target_update_mode=SubViewport.UPDATE_ALWAYS
        root.add_child(viewport)
        camera=Camera3D.new()
        camera.fov=52
        viewport.add_child(camera)
    globals.get_gui().set_process(false)
    var player=globals.get_player()
    player.set_process_input(false)
    root.get_node("symbol").initialize_symbols()
    root.get_node("levels").saving_allowed=false
    var profile="ol_clip_"+str(Time.get_ticks_usec())
    player.human_name=profile
    globals.get_fade_overlay().unfaded=true
    globals.get_pauser().unpause()
    globals.get_lvl_manager().load_level("lvl0")
    var room=globals.get_current_level()
    player.global_position=room.org+Vector3(1.9,.1,33)
    player.stop_movement()
    player.set_physics_process(false)
    var cube=room.get_node("port_cube")
    # Exercise the same source display for every possible starting numeral.
    var display_prefab=load(cube.get_node("cube/seg0").scene_file_path)
    var displays=[]
    for digit in 10:
        var display=display_prefab.instantiate()
        display.enabled=true
        display.visible=false
        main.add_child(display)
        var shifter=display.get_node("values")
        shifter.set_value("offset",digit)
        shifter.change_target_val("offset",digit)
        displays.append(display)
    var animation=cube.get_node("animation").get_animation("jump_n_port")
    var hz=Engine.physics_ticks_per_second
    var result={"hz":hz, "length":animation.length, "events":{}, "tracks":[], "live":[], "display":[]}
    for t in animation.get_track_count():
        var kind = animation.track_get_type(t)
        if kind == Animation.TYPE_METHOD:
            for key in animation.track_get_key_count(t):
                result.events[animation.method_track_get_name(t,key)] = animation.track_get_key_time(t,key)
        elif kind == Animation.TYPE_POSITION_3D or kind == Animation.TYPE_SCALE_3D:
            var keys = []
            for key in animation.track_get_key_count(t):
                var v = animation.track_get_key_value(t,key)
                keys.append([animation.track_get_key_time(t,key), v.x,v.y,v.z])
            var frames = []
            for f in range(roundi(animation.length*hz)+1):
                var v = animation.position_track_interpolate(t, float(f)/hz) if kind == Animation.TYPE_POSITION_3D else animation.scale_track_interpolate(t,float(f)/hz)
                frames.append([v.x,v.y,v.z])
            result.tracks.append({"kind":"pos" if kind == Animation.TYPE_POSITION_3D else "scale", "path":str(animation.track_get_path(t)), "keys":keys,"reference":frames})
        elif kind == Animation.TYPE_ROTATION_3D:
            for key in animation.track_get_key_count(t):
                assert(animation.track_get_key_value(t,key).is_equal_approx(Quaternion.IDENTITY))
    # The source extrapolates the rigid body when render FPS exceeds physics FPS.
    # Pace the export below that threshold, including the FPS counter's warm-up.
    # --fixed-fps keeps the simulation step at 1/60 s for both capture backends.
    for n in 90:
        OS.delay_msec(18)
        await process_frame
    cube.get_node("cube/seg2").change_val_offset(1)
    for n in 50:
        OS.delay_msec(18)
        await process_frame
    cube.activate()
    for display in displays:
        display.reset()
        display.lock()
    for n in 1200:
        OS.delay_msec(18)
        await process_frame
        if cube._jumping: break
    if not cube._jumping: quit(1); return
    var frames=roundi(animation.length*hz)+1
    var prior_room=room.tag
    var last_time=0.
    for tick in range(frames+12):
        var room_now=cube.get_parent()
        var player_node=cube.get_node("animation")
        var time=player_node.current_animation_position if player_node.is_playing() else animation.length
        time=maxf(last_time,time)
        last_time=time
        var f=clampi(roundi(time*hz),0,frames-1)
        if room_now.tag!=prior_room: result.events.transfer=time
        prior_room=room_now.tag
        if not cube._jumping and not result.events.has("land"): result.events.land=time
        # Read the visible material. The display applies its ValueShifter in
        # _process before the shifter updates the following frame's values.
        var levels_by_digit=[]
        for index in 3:
            levels_by_digit.append(display_levels(cube.get_node("cube/seg"+str(index))))
        var row=[cube.global_position.y-room_now.org.y-cube.POS_Y,room_now.tag,levels_by_digit]
        if not cube._jumping: row[0]=0
        while result.live.size()<=f: result.live.append(row)
        result.live[f]=row
        var all_numerals=[]
        for display in displays: all_numerals.append(display_levels(display))
        while result.display.size()<=f: result.display.append(all_numerals)
        result.display[f]=all_numerals
        if camera:
            camera.environment=globals.get_env_manager().get_environment(room_now.env_name)
            camera.global_position=cube.global_position+Vector3(.38,.36,1)
            camera.look_at(cube.global_position+Vector3(0,-.045,0))
            RenderingServer.force_draw()
            viewport.get_texture().get_image().save_png(args[1].path_join("live_cube_%02d.png"%f))
        if f==frames-1 and not cube._jumping: break
        OS.delay_msec(18)
        await process_frame
    assert(result.live.size()==frames and result.events.has("transfer") and result.events.has("land"))
    FileAccess.open(args[0],FileAccess.WRITE).store_string(JSON.stringify(result))
    root.get_node("levels").saving_allowed=false
    if viewport: viewport.queue_free()
    main.queue_free()
    for n in 3: await process_frame
    root.get_node("io").remove_dir_recursive("user://save/"+profile)
    quit()
