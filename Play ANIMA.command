#!/bin/bash
set -eu

cd -- "$(dirname -- "$0")"
player=./out/build/macos-clang-development/anima-walkthrough
if [[ ! -x "$player" ]]; then
    printf '%s\n' 'Build and prepare the ANIMA walkthrough using README.md.' >&2
    exit 1
fi
exec "$player" "$PWD" "$@"
