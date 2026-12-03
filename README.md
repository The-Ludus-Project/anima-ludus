# ANIMA on Ludus

The macOS walkthrough links the opening room and Level 2's service corridor. It uses Ludus input, camera, traversal, and raster rendering. Five static props, three surface textures and the industrial ambience come from the supplied ANIMA project. The two layouts and their lights are authored as Ludus Worlds.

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

Open `ludus.project.json` in the native Editor to edit either World. Editor **Play** tests the selected starting World. Use the ANIMA launcher for doors and audio. Prepare the affected snapshot again after editing.

The game reuses the snapshot decoder and scene adapter from the matching Ludus SDK revision. The build extracts those helpers into the local build directory from the Ludus Git checkout. The walkthrough draws the fade with Ludus OverlayRenderer over the built-in Raster graph. The engine backlog tracks [game-owned screen fades in Raster Play](https://github.com/The-Ludus-Project/Ludus/issues/2829), [SDK doorway transitions](https://github.com/The-Ludus-Project/Ludus/issues/2826), [ambience in World Play](https://github.com/The-Ludus-Project/Ludus/issues/2817), and [Ogg Vorbis authoring import](https://github.com/The-Ludus-Project/Ludus/issues/2818).

Run `./Play\ ANIMA.command --verify-route` to replay the round trip and check door motion, black frames, audio playback and both arrival spawns.

The cooker rebuilds the local catalog and object cache after a fresh checkout or when source assets change. Source geometry and World placements are versioned. The cooked cache and local SDK paths are generated locally.

## Port scope

The flashlight pickup, the cat, later levels and PS1 presentation belong to subsequent slices. Follow [character interchange](https://github.com/The-Ludus-Project/Ludus/issues/1390), [skinned rendering](https://github.com/The-Ludus-Project/Ludus/issues/1181), [ledge jumping](https://github.com/The-Ludus-Project/Ludus/issues/2787), and [pixel presentation](https://github.com/The-Ludus-Project/Ludus/issues/2788) in the engine backlog.

## Source assets

`assets/source/opening/props` contains the cage, chair, drawer, filing cabinet and shaded table GLBs from `ANIMA_project_2026-12-01`. `assets/source/opening/room` pairs the newly authored room mesh with the supplied floor, wall and ceiling images. Keep these assets within the private project.

`content/audio/ambience-industrial.flac` is the supplied `ambience_industrial.ogg` decoded to stereo 16-bit PCM at 48 kHz and stored as FLAC. It retains all 19,801,728 source frames and the whole-file loop. The AudioContent definition sets the original −8 dB level. The session fades to it from −60 dB over 1.5 seconds after the first playable frame.

`content/audio/door-open.wav` is the supplied `door_open.ogg` decoded to mono 16-bit PCM at 48 kHz. Ludus AudioContent loads it as a positional one-shot beside the door, with 4 and 30 metre distance limits.
