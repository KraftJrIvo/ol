# Building in OL Studio

Choose **studio** in the session menu, give the session a name and select **Host session**. The first view is a blank 16 m pad. The session also contains the playable Hub and its connected areas. For a smaller project, host a single area instead. **F2** or **Edit world** on the pause screen opens Studio in an existing session.

## Build in first person

Press **F2** during play to edit at your player's eye level. Keep walking, sprinting, jumping and crouching with the usual controls. You can walk through a portal without closing the tools. The crosshair can place and select pieces on the far side of a portal.

| First-person action | Control |
| --- | --- |
| Choose a quick tool | Use the wheel or keys 1–9. The bar shows Select, Block, Floor, Wall, Door wall, Stairs, Lamp, Doorway and Sphere. |
| Use the current tool | Left-click. For a footprint, hold left mouse and aim across the floor, then release. |
| Pick or move an object | Right-click to select. Use the Select tool and left-drag to move. |
| Copy a piece | Middle-click, then aim and place the copy. |
| Rotate, lift, delete | R turns a piece. Page Up and Page Down change height. Delete removes a selected piece or restores an original. |
| Inspect, fine-tune or choose any part | Tab opens the full editor. Choose a part, then press Tab again to build with it in first person. |
| Return to play | F2 |

The full editor starts open when hosting **studio** or using **Edit world** in the pause menu. Your player stays in the world while you move the free camera. The simulation continues. **F2** returns to your player. **Play** and **First person** enter the area you are viewing at its spawn if you switched areas. **Play here** looks for standing room on a floor within eight metres below the camera.

## Make a passage

1. Open **Build** and choose **Door wall**. Click a floor or drag across it to set the wall length. Use **R** to turn the wall. A gold line on a portal indicates its forward direction.
2. Open **Systems** and choose **Doorway**. Click through the empty part of the wall. The portal fits itself to the opening. Hold **Alt** to skip fitting.
3. Click the current area's name at the top. Choose **+ New area**, type a name, and choose **Blank** or a starting layout. Select **Create**. You can also use an existing area.
4. Look at a clear floor. Turn the exit with **R** and click to place it. Both ends share one object in **Scene**. Select **Entrance** or **Exit** to adjust the corresponding coordinates and rotation.
5. Choose **Play here** and walk through. You can draw through a portal, use a switch on the far side, and carry a supported movable object through it.

A doorway on a solid wall sits slightly in front of it to leave room for the player. Use a **Door wall** for a flush entrance. **Hatch floor** makes an opening for a horizontal portal. Build it above a void or between floor pieces. A slab under the opening will stop a fall. Both ends have a **Plane** selector for wall, floor and ceiling placement. For a spherical link choose **Sphere** and place both ends. **Animate arrival** controls the iris.

## Make a repeating world

On a fresh pad choose **Systems**, **Loop** and **Center at origin**. The default volume matches the 16 m pad and repeats on X and Z. The opposite edges now join. Try running diagonally across a corner. Adjust the footprint under **Scene**, or change **Repeat** to wrap one axis. The height must cover the full player and the views you want to wrap.

A loop joins opposite boundaries of the same area. It never creates extra copies of the geometry. Build continuous floors across the chosen span and leave the seams clear of walls. A portal can connect the looping area to a different world. The renderer and interaction rays trace up to three successive crossings.

## Free camera and inspector

| Task | Controls |
| --- | --- |
| Look and fly | Hold the right mouse button to turn. WASD moves, Q and E descend and ascend. Shift flies faster. Scroll in the viewport to move forward or back. |
| Place repeated pieces | Pick a part in the left panel and click in the world. Drag on a floor to stretch a block, floor, wall, room, house, ramp, steps, water or collider. |
| Set a measurement | Click a numeric value, type a value and press Enter. The minus and plus buttons use the snap step for lengths. Shift changes amounts faster or uses a finer rotation. |
| Snap and align | The distance at the top cycles from 1/16 m to 2 m. Use the square bracket keys to decrease or increase it. **Grid** toggles the guide at world height zero. |
| Select and move | Choose **Select / move**, click a piece and drag. Arrow keys move along X and Z. Page Up and Page Down change height. R rotates, Shift+R rotates 15 degrees. |
| Find hidden objects | Use **Scene** for the area's changes, including invisible lights, switches, colliders, spawns and links. F frames a selected piece. Scroll over the library to browse. |
| Duplicate or delete | Ctrl+D picks up a copy for placement. Delete removes a built object. For an edited original, **Restore** removes the override. |
| Undo and redo | Ctrl+Z and Ctrl+Y step through your own most recent edits. Escape dismisses the current tool, panel or selection. |
| Test | Play here starts near the camera. Press R in play to respawn. F2 returns to editing. |

**Build** includes rooms, stairs, ramps, bridges and architectural parts. **Systems** includes light sources, mirrors, water, skies, openings, triggers and spawn points. **Sprites** provides the School artwork with fixed, vertical and full billboard facing. **Structure X** provides 43 reusable models and material panels.

For a lit gate, place a switch and a gate with the same positive **Signal** number. Place a lamp or a portal on that number too. Press E on the switch in play. A model from the Structure X library with a positive signal also functions as a switch. Signals 1 through 31 are shared across areas. A lamp or portal set to **Always** operates independently. Keep a door opening clear of other colliders.

## Working together

Use matching Steam builds. The host starts a named session. Press C in play to copy the lobby number, share it with collaborators, and have them use **Join from clipboard**. Guests can enter Studio with F2 while **Co-edit on** is active. The host can change this to **Host only**. Ordinary play and switches continue while editing is locked.

The host orders accepted changes. When two people edit the same revision, the first accepted change wins. A stale edit is rejected. Re-select the item before continuing. Undo skips changes made by other players. Guests wait for confirmation before sending another operation. Joining players receive the ordered history before saved positions and strokes are applied. The editor uses the host's session save.

Changes are saved automatically to `ol_state.txt` in the working folder. Leave the session through the pause menu to flush it immediately. Keep a backup when moving saves between versions. Older builds cannot preserve Studio data.

## Scope

- There are 15 starting layouts. The Hub, six Structure-X rooms, five School areas, Playground, Cave and the 9×9 Hills patch use embedded assets. A new layout starts with its local passages and without external travel links. A **studio** session also has access to the original playable rooms through the area menu.
- Template devices and Cave emitters start in fixed poses. The original Structure-X rooms own the full PortCube, inventory and puzzle gameplay. Studio supports signal connections. There is no general puzzle, animation or script authoring interface.
- Original solid boxes with a matching single collider can be moved, resized or hidden. Imported complex batches support surface overrides. Use the Hills template to edit terrain boxes. The live procedural Hills stream recycles terrain handles as the player moves, so its original terrain is read-only. New construction can still be placed there.
- Area creation is permanent within a session. A session has 32 dimension slots including the starting layout and reserved IDs. A Studio start uses 16. There is one loop volume, one spawn override, one sky override and one water surface per area. Per-session limits are 16,384 object records and 65,536 journal operations. Undo keeps 256 local entries for the current visit.
