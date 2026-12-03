#!/bin/bash
set -eu

cd -- "$(dirname -- "$0")"
ludus_tools="${LUDUS_TOOLS:-$(cd ../../.. && pwd -P)}"
player="$ludus_tools/out/build/macos-clang-development/apps/editor/ludus_editor.app/Contents/MacOS/ludus_first_person_player"
if [[ ! -x "$player" ]]; then
    printf '%s\n' 'Set LUDUS_TOOLS to the Ludus checkout containing the native Editor and player. See README.md.' >&2
    exit 1
fi
exec /usr/bin/env python3 -B tools/play_opening.py --player "$player" "$@"
