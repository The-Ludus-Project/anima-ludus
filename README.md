# ANIMA on Ludus

The port is a macOS raster walkthrough of the opening room and its side room. It uses Ludus collision, a saved spawn, the built-in first-person player and a looping stereo ambience stream. Five static props, three surface textures and the industrial ambience come from the supplied ANIMA project. The room mesh and lighting were authored in Ludus from the opening layout. The side doorway is open and the north exit is solid for this walkthrough.

## Prepare and play

Use a prepared Ludus tooling checkout, its macOS Development SDK, and the matching native Editor. From this project directory, set `LUDUS_TOOLS` and `LUDUS_SDK_PREFIX` to their absolute paths. The following uses the managed toolchain from the Ludus checkout.

```sh
PYTHONPATH="$LUDUS_TOOLS/scripts/python" "$LUDUS_TOOLS/out/host-tools/venv/bin/python" -B -m ludus_tools.cli \
  project repair "$PWD" --tools "$LUDUS_TOOLS" --profile macos-clang-development --sdk "$LUDUS_SDK_PREFIX"
"$LUDUS_TOOLS/out/host-tools/venv/bin/cmake" --build --preset ludus-local-macos-clang-development
./out/build/macos-clang-development/anima-cook-opening "$PWD"
editor="$LUDUS_TOOLS/out/build/macos-clang-development/apps/editor/ludus_editor.app/Contents/MacOS/ludus_editor"
"$editor" --prepare-world "$PWD" authoring/opening.world.json raster "$PWD/out/opening.luplay"
```

Double-click **Play ANIMA.command** in Finder. From a terminal, run `./Play\ ANIMA.command`. If the project is outside Ludus's `out/projects/` directory, export `LUDUS_TOOLS` before launching from the terminal. Use **WASD** to move, **Space** to jump, **Enter** to capture the mouse, and **Escape** to release it. Closing the player window stops the ambience.

Open `ludus.project.json` in the native Editor to edit the World or run the visual walkthrough from **Play**. The ambience currently runs through the ANIMA launcher. After editing the World, prepare the snapshot again to play the updated version with sound.

The engine backlog tracks [ambience in World Play](https://github.com/The-Ludus-Project/Ludus/issues/2817) and [Ogg Vorbis authoring import](https://github.com/The-Ludus-Project/Ludus/issues/2818).

The cooker rebuilds the local catalog and object cache after a fresh checkout or when source assets change. Source geometry and World placements are versioned. The cooked cache and local SDK paths are generated locally.

## Port scope

The first-person controls and standard raster materials are walkthrough stand-ins. The cat, intro sequence, later levels and PS1 presentation belong to subsequent slices. Follow [character interchange](https://github.com/The-Ludus-Project/Ludus/issues/1390), [skinned rendering](https://github.com/The-Ludus-Project/Ludus/issues/1181), [ledge jumping](https://github.com/The-Ludus-Project/Ludus/issues/2787), and [pixel presentation](https://github.com/The-Ludus-Project/Ludus/issues/2788) in the engine backlog.

## Source assets

`assets/source/opening/props` contains the cage, chair, drawer, filing cabinet and shaded table GLBs from `ANIMA_project_2026-12-01`. `assets/source/opening/room` pairs the newly authored room mesh with the supplied floor, wall and ceiling images. Keep these assets within the private project.

`content/audio/ambience-industrial.flac` is the supplied `ambience_industrial.ogg` decoded to stereo 16-bit PCM at 48 kHz and stored as FLAC. It retains all 19,801,728 source frames and the whole-file loop. The AudioContent definition sets the original −8 dB level. The session fades to it from −60 dB over 1.5 seconds after the first playable frame.
