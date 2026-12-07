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
    var bounds=load("res://lvl/fs0.tscn").instantiate()
    var all=[]
    for tag in names:
        var g=room.get_node(tag)
        var d={"name":tag,"size":xyz(g.grid_dim),"symbols":[],"rules":[],"desc":{}}
        var rest=bounds.get_node(tag).transform
        var origin=rest.affine_inverse()*(g.global_position-room.org)
        d.origin=[origin.x,origin.y,origin.z]
        d.buttons=[]
        for key in ["lbut","rbut"]:
            var node=g.get_node_or_null(key)
            if node:
                var v=rest.affine_inverse()*(node.global_position-room.org)
                d.buttons.append([v.x,v.y,v.z])
        d.coords=[]
        d.step=g._cell_sz.x
        d.tics=g.draw_tics
        d.show_rules=g.show_rules
        d.center=g.align_center
        d.dynamic=g.dyn_cell_sz
        d.widths={}
        d.shown=[]
        d.panels=[]
        d.panel_columns=int(g.rules_panel_sz.x)
        for i in g._symbols.size():
            var sym=g._symbols[i]
            d.symbols.append([xyz(g._poses[i]),sym.uid])
            var v=rest.affine_inverse()*(sym.global_position-room.org)
            d.coords.append([v.x,v.y,v.z])
            d.widths[str(sym.uid)]=sym.get_dim().x
        for r in g._rules:
            d.shown.append(r.showing)
            var boxes=[]
            if r.showing and r._selection!=null:
                for name_ in ["chk","res","arw"]:
                    var part=r._selection.get_parent().get_node(name_)
                    var o=rest.affine_inverse()*(part.global_position-room.org)
                    boxes.append([o.x,o.y,o.z,part._cell_sz.x,part._cell_sz.y])
            d.panels.append([boxes,r.double_sided])
            d.rules.append([xyz(r.chk_size),r.chk,xyz(r.res_size),r.res,xyz(r.anchor),r.group])
        for uid in symbols.sym_map_inv:
            d.desc[str(uid)]=symbols.sym_map_inv[uid]
        for uid in symbols.txt_by_uid:d.desc[str(uid)]=symbols.txt_by_uid[uid]
        var piece_ids={}
        for placement in d.symbols:
            piece_ids[placement[1]]=true
        for rule in g._rules:
            for pattern in [rule.chk,rule.res]:
                for uid in pattern:
                    if uid>=0:piece_ids[uid]=true
        d.footprints={}
        for uid in piece_ids:
            var extent=Vector3.ONE
            if not g._1d:
                var piece=symbols.get_by_id(uid)
                piece.ori=symbols.get_ori_2d(uid) if g._2d else symbols.get_ori_3d(uid)
                extent=g.get_dim_for_loop(piece.get_dim())
                piece.free()
            d.footprints[str(uid)]=[int(extent.x),int(extent.y)]
        all.append(d)
        print(tag," symbols:",d.symbols.size()," rules:",d.rules.size())
    bounds.free()
    FileAccess.open(OS.get_environment("OL_STRUCTURE_PUZZLES"),FileAccess.WRITE).store_string(JSON.stringify({"scene":room.tag,"boards":all}))
    quit()
