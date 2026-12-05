extends SceneTree
func _initialize():
    call_deferred("export_puzzles")

func xyz(v):
    return [int(v.x),int(v.y),int(v.z)]

func export_puzzles():
    var main=load("res://scn/Main.tscn").instantiate()
    root.add_child(main)
    current_scene=main
    await process_frame
    var global=root.get_node("global")
    var manager=global.get_lvl_manager()
    var symbols=root.get_node("symbol")
    symbols.initialize_symbols()
    var overlay=global.get_game_select_overlay()
    overlay.get_node("vbox/hbox/name").text="ol_asset_export"
    overlay._on_ok_pressed()
    await create_timer(5.0,true).timeout
    manager.load_level("fs0")
    var room=global.get_current_level()
    global.get_player().global_position=room.org+Vector3(0,2,0)
    global.get_player().stop_movement()
    paused=false
    var names=["g","g3","g4","g5","g6","g7","g8","g9"]
    for grid in room.find_children("*","Node3D",true,false):
        if grid.has_method("regen") and not grid._load_started:grid.load_init()
    await create_timer(3.0,true).timeout
    for i in 3600:
        await process_frame
        if room.get_node("g9")._rules.size()>0 and room.get_node("g3")._rules.size()>0 and room.get_node("g9")._fade_done and room.get_node("g3")._fade_done: break
    var all=[]
    for tag in names:
        var g=room.get_node(tag)
        var d={"name":tag,"size":xyz(g.grid_dim),"symbols":[],"rules":[],"desc":{}}
        for i in g._symbols.size():
            var sym=g._symbols[i]
            d.symbols.append([xyz(g._poses[i]),sym.uid])
        for r in g._rules:
            d.rules.append([xyz(r.chk_size),r.chk,xyz(r.res_size),r.res,xyz(r.anchor),r.group])
        for uid in symbols.sym_map_inv:
            d.desc[str(uid)]=symbols.sym_map_inv[uid]
        for uid in symbols.txt_by_uid:d.desc[str(uid)]=symbols.txt_by_uid[uid]
        all.append(d)
        print(tag," symbols:",d.symbols.size()," rules:",d.rules.size())
    FileAccess.open(OS.get_environment("OL_STRUCTURE_PUZZLES"),FileAccess.WRITE).store_string(JSON.stringify(all))
    quit()
