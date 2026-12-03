# xsystem35-sdl2 Retrom Fork Guide

This repository is the Retrom WebAssembly fork of `kichikuou/xsystem35-sdl2` (GPL-2.0-or-later) for AliceSoft System 3.5-3.9 games.

## Branching & Provenance

- `master` mirrors `https://github.com/kichikuou/xsystem35-sdl2` (do not commit Retrom patches onto `master`).
- `retrom/g4cabebfdfe97` is the Retrom maintenance branch for upstream commit `4cabebfdfe97a0aaeffc16acb2c3db112465f5a6`.
- Feature and fix work runs on short-lived `feat/*` or `fix/*` branches off `retrom/g4cabebfdfe97`.

## Architecture Boundaries

- Emscripten builds run `xsystem35` on a dedicated pthread (`-pthread -sPROXY_TO_PTHREAD=1 -sWASMFS=1`) with SDL2 software rendering and WASMFS.
- `/game` uses a custom case-insensitive read-only WASMFS backend (`src/retrom_wasmfs.cpp`) with a bounded 256 KiB block LRU backed by Retrom's `SharedArrayBuffer` `SYNC_WORKER` Content I/O bridge (`IndexedProjectContent`). Large `.ald`/`.alk`/`.ain`/WAV archives are never copied into `MEMFS`.
- `/save` uses a custom writable tracking WASMFS backend capturing save writes, renames, and deletions for Retrom `GAME_SAVE`.
- Generic text encoding support (`-encoding auto|sjis|gbk`) provides Shift-JIS and GBK rendering/bytecode handling with statistical auto-detection on scenario/message resources (zero per-game whitelists).
- CDDA playback supports generic `_inmm.ini` / `playlist.txt` tracks via Web Audio decoding with a bounded decoded `AudioBuffer` LRU, alongside SDL2_mixer MIDI (`TimGM6mb.sf2`) and PCM/Ogg effects.
- Native browser `window.alert`, `window.confirm`, `window.prompt`, `SDL_ShowSimpleMessageBox`, and `SDL_ShowMessageBox` are strictly forbidden; dialogs route to custom in-page `<dialog>` modals in `platform/retrom/dialogs.mjs`.

## Candidate Build Interface

- Entrypoint: `.github/rpg-runtime/build-candidate.sh <absolute-empty-output-dir>`
- Invokes `tools/build_retrom_candidate.py` using pinned Emscripten 6.0.9, verifies zero native browser dialog calls in built JS, runs JS unit tests (`platform/retrom`), packages GPL-2.0 corresponding source (`xsystem35-source.tar.gz`, deterministic mtime=0/uid=0/gid=0, excluding `.ttf`/`.sf2` binaries) and licenses, and writes `retrom-core-candidate.json`.
