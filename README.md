# ANIMA on Ludus

The first port is a macOS raster walkthrough of the opening room and its side room. The World uses Ludus collision, a saved spawn and the built-in first-person player. Five static props and three surface textures come from the supplied ANIMA project. The room mesh and lighting were authored for Ludus from the opening layout. The side doorway is open and the north exit is solid for this walkthrough.

## Prepare and play

Use a prepared Ludus tooling checkout, its macOS Development SDK, and the matching native Editor. From this project directory, set `LUDUS_TOOLS` and `LUDUS_SDK_PREFIX` to their absolute paths. The following uses the managed toolchain from the Ludus checkout.

```sh
PYTHONPATH="$LUDUS_TOOLS/scripts/python" "$LUDUS_TOOLS/out/host-tools/venv/bin/python" -B -m ludus_tools.cli \
  project repair "$PWD" --tools "$LUDUS_TOOLS" --profile macos-clang-development --sdk "$LUDUS_SDK_PREFIX"
"$LUDUS_TOOLS/out/host-tools/venv/bin/cmake" --build --preset ludus-local-macos-clang-development \
  --target anima-cook-opening
./out/build/macos-clang-development/anima-cook-opening "$PWD"
```

Open `ludus.project.json` in the native Editor and press **Play**. The saved start is `authoring/opening.world.json`. Use **WASD** to move and **Space** to jump. In a separate window, **Enter** captures the pointer and **Escape** releases it.

The cooker rebuilds the local catalog and object cache after a fresh checkout or when source assets change. Source geometry and World placements are versioned. The cooked cache and local SDK paths are generated locally.

## Port scope

The first-person controls and standard raster materials are walkthrough stand-ins. The cat, sound playback, intro sequence, later levels and PS1 presentation belong to subsequent slices. Follow [character interchange](https://github.com/The-Ludus-Project/Ludus/issues/1390), [skinned rendering](https://github.com/The-Ludus-Project/Ludus/issues/1181), [ledge jumping](https://github.com/The-Ludus-Project/Ludus/issues/2787), and [pixel presentation](https://github.com/The-Ludus-Project/Ludus/issues/2788) in the engine backlog.

## Source assets

`assets/source/opening/props` contains the cage, chair, drawer, filing cabinet and shaded table GLBs from `ANIMA_project_2026-12-01`. `assets/source/opening/room` pairs the newly authored room mesh with the supplied floor, wall and ceiling images. Keep these assets within the private project.
