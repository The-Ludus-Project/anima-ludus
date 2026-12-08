# ANIMA on Ludus

The opening room and Levels 2–5 are authored as Ludus Worlds with source geometry, collision, lighting and first-person spawns. The macOS ANIMA walkthrough covers the opening room and Level 2, with door animation, fades, sound and the flashlight. Use the native World player to explore the later layouts.

## Open the Worlds

Open `ludus.project.json` in the native Editor and select any of the five Worlds in Project Explorer. The cooked catalog and objects are checked in, so a clean checkout can display them immediately. CI checks their dependencies before building the game.

### Preview the north-door swing

Open `authoring/opening.world.json` in the native Ludus Editor. Select
**North exit door leaf**, open **Sequencer**, and open
`authoring/north-door-swing.luseq.json`. Scrub from the closed pose to the 25°
open pose at one second. The handle is parented to the leaf, whose mesh origin
is the hinge. **Stop Preview** restores the closed World pose.

In an Editor build with **Interact Sequence** support, choose **Play saved
World** for the opening room and press **E** near the north door to play the
clip. The **Interact Sequence** component on the leaf owns the clip and reach.
The door holds its open pose for the session. Collision stays in the closed
position until [moving door collision](https://github.com/The-Ludus-Project/Ludus/issues/3060) is available.
Sound, fade and the World handoff are tracked with the
[Ludus doorway work](https://github.com/The-Ludus-Project/Ludus/issues/2834).

## Prepare and play

Use a prepared Ludus tooling checkout, its macOS Development SDK, and the matching native Editor. From this project directory, set `LUDUS_TOOLS` and `LUDUS_SDK_PREFIX` to their absolute paths. The following uses the managed toolchain from the Ludus checkout.

```sh
PYTHONPATH="$LUDUS_TOOLS/scripts/python" "$LUDUS_TOOLS/out/host-tools/venv/bin/python" -B -m ludus_tools.cli \
  project repair "$PWD" --tools "$LUDUS_TOOLS" --profile macos-clang-development --sdk "$LUDUS_SDK_PREFIX"
"$LUDUS_TOOLS/out/host-tools/venv/bin/cmake" --build --preset ludus-local-macos-clang-development
./out/build/macos-clang-development/anima-cook-opening "$PWD"
editor="$LUDUS_TOOLS/out/build/macos-clang-development/apps/editor/ludus_editor.app/Contents/MacOS/ludus_editor"
"$editor" --prepare-world "$PWD" authoring/opening.world.json raster "$PWD/out/opening.luplay"
"$editor" --prepare-world "$PWD" authoring/level-02.world.json raster "$PWD/out/level-02.luplay"
```

Double-click **Play ANIMA.command** in Finder, or run `./Play\ ANIMA.command` in a terminal. Use **WASD** to move, **Space** to jump, **Enter** to capture the mouse, and **Escape** to release it. Walk up to the grey door on the north wall and press **E** when the window title shows **Enter Level 2**. The door swings 25° over one second and creaks as it starts. The fade begins after 0.35 seconds and reaches black over 0.9 seconds. Level 2 opens behind the black frame, holds for 0.3 seconds, then fades in over 0.8 seconds. Movement resumes when the fade clears. The door behind the arrival spawn plays the same sequence on the way back. The ambience session runs through both rooms and closes when you exit the window.

Walk straight ahead from the opening spawn and look down for the flashlight on the floor. Press **E** when the title shows **Pick up flashlight**, then press **F** to turn it on or off. The beam follows the camera. The pickup stays collected and its switch state carries through both rooms until you close the walkthrough. The port places it in the opening room. The source game places it in Level 2.

After preparing both World snapshots, open `ludus.project.json` in the native Editor and choose **Launch** to open the ANIMA walkthrough in its own window. Use **Play saved World** to test an individual World. Rerun the cooker and prepare the snapshots after changing the World or its source assets.

The game reuses the snapshot decoder and scene adapter from the matching Ludus SDK revision. The build extracts those helpers into the local build directory from the Ludus Git checkout. The walkthrough draws the fade with Ludus OverlayRenderer over the built-in Raster graph. The engine backlog tracks [game-owned screen fades in Raster Play](https://github.com/The-Ludus-Project/Ludus/issues/2829), [SDK doorway transitions](https://github.com/The-Ludus-Project/Ludus/issues/2826), [ambience in World Play](https://github.com/The-Ludus-Project/Ludus/issues/2817), and [Ogg Vorbis authoring import](https://github.com/The-Ludus-Project/Ludus/issues/2818).

Run `./Play\ ANIMA.command --verify-route` to replay the round trip and check door motion, black frames, audio playback and both arrival spawns.

Run `./Play\ ANIMA.command --verify-flashlight` to check pickup range, held input, on/off lighting in the Raster frame, and retained state through the round trip.

The checkout records project-relative scene paths. Ludus builds with Fluid Surface support can verify those sources directly during Editor Play. Earlier builds need the local cook shown above to prepare playable snapshots. When refreshing the catalog and objects for source control, run `./out/build/macos-clang-development/anima-cook-opening "$PWD" --portable` to record project-relative source paths again.

Open **Content** and search for **Backrooms** to find the cooked material swatches. Filter by **Audio** to find sources and open Sound or Music cues for auditioning.

## Explore the levels

Use an Editor build with authored light flicker and prepared World routes. The local preview was verified with Ludus `aebd98d64`. The SDK pin for the opening walkthrough is independent of the Editor preview.

After cooking the assets, prepare the five Worlds with the same `editor` path as above. Start the route in the native player beside the Editor executable.

```sh
mkdir -p out/level-snapshots
for world in opening level-02 level-03 level-04 level-05; do
  "$editor" --prepare-world "$PWD" "authoring/$world.world.json" raster \
    "$PWD/out/level-snapshots/$world.luplay" || exit 1
done
cp authoring/level-route.json out/level-snapshots/
player="${editor%/*}/ludus_first_person_player"
"$player" --world-route "$PWD/out/level-snapshots/level-route.json"
```

Press **E** in reach of a door to travel in either direction between the opening, service corridor, Abyss hall and Backrooms. These previews use the shared first-person player and immediate World swaps. Start at the top or bottom of the shaft separately while the Backrooms floor transition is pending.

```sh
"$player" "$PWD/out/level-snapshots/level-05.luplay" from-level-04
"$player" "$PWD/out/level-snapshots/level-05.luplay" top-spawn
```

| World | Layout and arrival points |
| --- | --- |
| `opening` | Opening room with the walkthrough spawn and the Level 2 return. |
| `level-02` | Source service corridor with doorway cuts, pillars and a crate. Arrivals from the opening and the Abyss. |
| `level-03` | Abyss hall with jump platforms, two landing spawns and automatic fall recovery. |
| `level-04` | One Backrooms tile with ceiling lights and the return to the Abyss. |
| `level-05` | Shaft and climbing course with lower and upper entries, a closed grate, water and the top button. |

Levels 3 and 5 use a first-person move speed of 3.4 m/s to account for the stock controller's shorter jump. Lamp intensities use 24 cd per source energy unit as a starting calibration. Flicker uses the native intermittent-dip controls. The later-level audio cues, cat traversal, Backrooms wrapping and chase, blackout and fall into Level 5, shaft button and grate sequence, and ending still need gameplay integration. The full shaft climb has yet to be verified with the stock controller.

## Port scope

Use Ludus features that other projects can use. For each ported mechanic, show how a designer can set it up and tune it through World properties, a reusable component, or the Scripts workspace. Verify the authored behavior in Editor Play and a clean exported build. Native code can provide the reusable operations behind that workflow.

When a port needs a missing editor control, binding, or runtime operation, link an existing Ludus backlog item or file one with an acceptance check. A project-specific launcher workaround can keep ANIMA playable while that workflow is pending.

### Authoring backlog

- Door motion, positional creak, screen fade, and World handoff, including the cue, emitter location, timing, and destination spawn. [Door authoring #2834](https://github.com/The-Ludus-Project/Ludus/issues/2834)
- Flashlight pickup and toggle, including editable attachment, beam intensity, range, and cone angles. [Flashlight authoring #2835](https://github.com/The-Ludus-Project/Ludus/issues/2835)
- Ambience cue, gain, fade-in, and session playback across World transitions. [Authored ambience #2817](https://github.com/The-Ludus-Project/Ludus/issues/2817) · [Continuous ambience #2836](https://github.com/The-Ludus-Project/Ludus/issues/2836)

The flashlight uses two warm Ludus spotlights for the beam and hotspot. The current Raster player draws direct light from both. Moving spotlight shadows and authored pickups in shared Play are tracked in [Ludus #2831](https://github.com/The-Ludus-Project/Ludus/issues/2831) and [Ludus #2830](https://github.com/The-Ludus-Project/Ludus/issues/2830).

Cat gameplay and PS1 presentation belong to subsequent slices. Follow [character interchange](https://github.com/The-Ludus-Project/Ludus/issues/1390), [skinned rendering](https://github.com/The-Ludus-Project/Ludus/issues/1181), [ledge jumping](https://github.com/The-Ludus-Project/Ludus/issues/2787), and [pixel presentation](https://github.com/The-Ludus-Project/Ludus/issues/2788) in the engine backlog.

## Source assets

`assets/source/opening/props` contains the cage, chair, drawer, filing cabinet and table GLBs from `ANIMA_project_2026-12-01`. The table uses the original prop's diffuse texture as its base colour, with zero metallic and full roughness. `assets/source/opening/room` pairs the newly authored room mesh with the supplied floor, wall and ceiling images. Keep these assets within the private project.

`assets/source/opening/props/flashlight.obj` is a low-poly pickup based on the source flashlight's cylinder and lens. Its material and mesh are cooked through Ludus Scene Cook.

`content/audio/ambience-industrial.flac` is the supplied `ambience_industrial.ogg` decoded to stereo 16-bit PCM at 48 kHz and stored as FLAC. It retains all 19,801,728 source frames and the whole-file loop. The AudioContent definition sets the original −8 dB level. The session fades to it from −60 dB over 1.5 seconds after the first playable frame.

`content/audio/door-open.wav` is the supplied `door_open.ogg` decoded to mono 16-bit PCM at 48 kHz. Ludus AudioContent loads it as a positional one-shot beside the door, with 4 and 30 metre distance limits.

### Remaining audio library

The other 34 source clips live under `content/audio` and are registered in `content/catalog.json`. The WAV files retain their original bytes. The Vorbis files are stored as 24-bit FLAC at their decoded sample rate and channel count. The converter reduced the peak of **Cat purr** and **Water dive** before encoding to avoid clipping. The purr cue restores that level through its gain setting. Water dive plays at the reduced level.

`content/cues` defines 20 reusable Sound and Music cues. The six streaming beds retain their whole-file loops in source frames. The cat paw cue groups four variations, and the positional octopus footstep cue groups twelve. Cue gain follows the available source gain up to unity. The source's +2 dB boosts on the underwater bed, cage impact, earth rumble and octopus footsteps use unity. Gameplay will control when these cues start and stop, including fades and variable pitch. The walkthrough currently plays the opening ambience and door cue.

### Backrooms materials and cat model

`assets/source/backrooms/backrooms-materials.obj` registers four reusable materials through Scene Cook. The carpet, wallpaper and ceiling use the original PNGs. The UVs on the swatches retain the original 2 m carpet and wallpaper repeats and approximately 1.2 m ceiling repeats. The light panel uses a warm emissive material. These swatches are separate from the Level 4 layout.

`assets/source/characters/cat.glb` contains the original textured mesh, joint weights and five animation clips. The [cat animation pack](content/animation/cat/) has 33-joint rig metadata, inverse binds in the mesh's original palette order, and all five native Ludus LACL clips at their authored 30 Hz sample rate. Walk and run loop. Scratch, jump and the unused source clip clamp at their endpoint. The clips retain the authored joint motion. The game's root-motion constraints, character bindings and [skinned rendering](https://github.com/The-Ludus-Project/Ludus/issues/1181) still need integration.

To regenerate the pack, use the project's configured Development preset with Python 3 available. Point the cooker at a new output directory. After verifying the result, copy its five clips and `rig.json` into `content/animation/cat`.

```sh
cmake --build --preset ludus-local-macos-clang-development --target anima-cook-cat
build=out/build/macos-clang-development
output=$(mktemp -d "$PWD/out/cat-animation.XXXXXX")
"$build/anima-cook-cat" --cook "$output"
cp "$build/cat-source/rig.json" "$output/rig.json"
"$build/anima-cook-cat" --verify "$output"
```

The `cat_rig_metadata` test checks the rig against the source GLB. The `cat_animation_packages` test compares each checked-in LACL against the reference poses at every key and midpoint, using the original skin palette and points around each joint. The error budget is 0.5 mm on those points. The installer includes the pack under `content/animation/cat`.

### Later-level mesh resources

The OBJ files in `assets/source/late-levels` are generated from the authored Godot scenes. The project cooker registers each file with a stable scene resource ID. Godot evaluates the CSG cuts and the authored wall and step dimensions. The export bakes UVs for the room and Backrooms textures into the meshes and retains the source group names in the OBJ. Scene Cook combines groups by material. The moving Level 5 props each have a separate scene resource.

| Source file | Contents and origin |
| --- | --- |
| `level-02-corridor.obj` | Service corridor with the source CSG shell, pillars, crate and doorway cuts. Uses the Level 2 origin. |
| `level-03-hall.obj` | Abyss hall with both doorway cuts, landing blocks and jumping platforms. Uses the Level 3 origin. |
| `level-04-backrooms-tile.obj` | One repeating Backrooms tile with walls, slabs, door niche and 16 ceiling panels. Uses the tile origin. |
| `level-05-shaft.obj` | Shaft, pit, ring and climbing course. Uses the Level 5 origin. |
| `level-05-grate.obj`, `level-05-button.obj`, `level-05-water-surface.obj` | Separate assets for the moving grate, button and water surface. Source placements relative to the shaft are `(0, 0, 0)`, `(4.23, 30.8, 0)` and `(0, -1.6, 0)`, respectively, in metres. |
| `scene-door.obj` | Shared door leaf, knob and dark backing at the door origin. The hinge pivots at `(-0.6, 0, 0)` metres. |
| `shadow-octopus-body.obj` | Static head, mantle and eye geometry at the enemy origin. |

The materials retain authored colours and image textures. Eyes use a static material approximation. The gameplay-generated tentacles, haze, PS1 shading and post-processing still need Ludus authoring.

### Level 5 pool

Open `level-05` and select **Water surface**. Its **Fluid Surface** component uses a 0.5 m resting depth, a 0.03 m starting ripple and 0.06 s⁻¹ damping. Adjust these in Properties, save, and use **Play saved World** with the built-in Raster player. The stock player needs a Ludus build with Fluid Surface support. It takes the pool mesh and material from the checked-in project assets.

To regenerate these assets, use a copy of the supplied Godot 4.7.2 project with its assets imported. From the Ludus ANIMA checkout, export to a scratch directory, inspect the result, then update `assets/source/late-levels` and rerun the project cooker with `--portable` to refresh the versioned assets.

```sh
godot --headless --path "$ANIMA_GODOT_COPY" \
  --script "$PWD/tools/godot/export_resource_meshes.gd" -- "$PWD/out/godot-resource-export"
```
