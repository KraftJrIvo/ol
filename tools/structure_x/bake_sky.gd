extends SceneTree
# Bake the test chamber's ProceduralSkyMaterial with the original renderer.
func _initialize():
    call_deferred("bake")

func bake():
    var environment: Environment = load("res://lvl/env/default.tres")
    root.world_3d.environment = environment
    var camera := Camera3D.new()
    root.add_child(camera)
    camera.make_current()
    for i in 4:
        await RenderingServer.frame_post_draw
    var image := RenderingServer.sky_bake_panorama(environment.sky.get_rid(), 1.0, false, Vector2i(512, 256))
    if image == null or image.is_empty():
        quit(1)
        return
    image.convert(Image.FORMAT_RGB8)
    image.linear_to_srgb()
    quit(image.save_png(OS.get_environment("OL_STRUCTURE_SKY")))
