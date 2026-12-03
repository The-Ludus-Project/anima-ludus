#!/usr/bin/env python3
"""Run the ANIMA walkthrough and its Ludus ambience session together."""

import argparse
import errno
import json
import os
from pathlib import Path
import pty
import selectors
import subprocess
import sys
import time


WORLD_READY = b"World ready."
AMBIENCE_READY = b"Opening ambience playing through Ludus Audio."
VERIFY_STARTUP_SECONDS = 30


def stop(process):
    if process is None or process.poll() is not None:
        return
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def start_player(command):
    # The player writes readiness to its console. A terminal keeps that output
    # line buffered even when the room is idle and emits no other messages.
    terminal, writer = pty.openpty()
    try:
        process = subprocess.Popen(command, stdout=writer, stderr=writer, start_new_session=True)
    except OSError:
        os.close(terminal)
        raise
    finally:
        os.close(writer)
    return process, terminal


def read_output(descriptor):
    try:
        return os.read(descriptor, 4096)
    except OSError as error:
        if error.errno != errno.EIO:
            raise
        return b""


def run(root, player, verify):
    snapshot = root / "out/opening.luplay"
    audio = root / "out/build/macos-clang-development/ANIMA"
    for path in (player, snapshot, audio):
        if not path.is_file():
            raise OSError(f"Missing {path}. Prepare the walkthrough using README.md.")

    spawn = json.loads((root / "ludus.start.json").read_text(encoding="utf-8"))["spawn"]
    ambience_process = None
    has_ambience = False
    has_reported_audio_exit = False
    verification_deadline = time.monotonic() + VERIFY_STARTUP_SECONDS
    player_process, terminal = start_player([str(player), str(snapshot), spawn])
    try:
        with selectors.DefaultSelector() as output:
            output.register(terminal, selectors.EVENT_READ, "world")
            pending = {"world": b"", "ambience": b""}
            while player_process.poll() is None or output.get_map():
                for event, _ in output.select(timeout=0.2):
                    channel = event.data
                    chunk = read_output(event.fd)
                    if not chunk:
                        output.unregister(event.fileobj)
                        continue
                    sys.stdout.buffer.write(chunk)
                    sys.stdout.buffer.flush()
                    lines = (pending[channel] + chunk).split(b"\n")
                    pending[channel] = lines.pop()
                    if channel == "world" and ambience_process is None and any(WORLD_READY in line for line in lines):
                        ambience_process = subprocess.Popen(
                            [str(audio), "--ambience", str(root / "content")],
                            stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT,
                            start_new_session=True,
                        )
                        output.register(ambience_process.stdout, selectors.EVENT_READ, "ambience")
                    if channel == "ambience":
                        has_ambience |= any(AMBIENCE_READY in line for line in lines)
                if verify and has_ambience and player_process.poll() is None:
                    return 0
                if verify and time.monotonic() >= verification_deadline:
                    print("The World and ambience did not start within the verification window.", file=sys.stderr)
                    return 1
                if player_process.poll() is not None:
                    stop(ambience_process)
                elif not has_reported_audio_exit and ambience_process is not None and ambience_process.poll() is not None:
                    if verify:
                        return 1
                    print("Opening ambience stopped. The room is still playable.", file=sys.stderr)
                    has_reported_audio_exit = True
            if verify and not has_ambience:
                print("The walkthrough ended before the ambience began playing.", file=sys.stderr)
                return 1
            return player_process.returncode
    finally:
        stop(ambience_process)
        stop(player_process)
        os.close(terminal)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True, help="Path to ludus_first_person_player")
    parser.add_argument("--verify", action="store_true", help="Verify native World and audio startup, then close")
    arguments = parser.parse_args()
    try:
        return run(Path(__file__).resolve().parents[1], arguments.player.resolve(), arguments.verify)
    except KeyboardInterrupt:
        return 130
    except (OSError, ValueError, KeyError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
