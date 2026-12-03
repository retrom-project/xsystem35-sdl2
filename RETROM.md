# Retrom browser maintenance

`master` mirrors upstream (`https://github.com/kichikuou/xsystem35-sdl2`).
Browser changes are maintained on `retrom/g4cabebfdfe97`, based on upstream
commit `4cabebfdfe97a0aaeffc16acb2c3db112465f5a6`. Work branches use `feat/`,
`fix/`, or `build/` and merge into `retrom/g4cabebfdfe97`, never into `master`.
`retrom-fork.json` defines the ABI (`xsystem35-host-v1`) and immutable release
names. Native upstream workflows are retained as reference and disabled in the
Retrom fork; the `Retrom browser` workflow tests and releases the supported
browser integration.

## Architecture

- Emscripten builds run `xsystem35` on a dedicated pthread using SDL2 software
  rendering and WASMFS.
- `/game` mounts a case-insensitive read-only WASMFS backend with a bounded
  256 KiB block LRU backed by Retrom's `SharedArrayBuffer` `SYNC_WORKER`
  Content I/O bridge. Large `.ald`/`.alk`/`.ain`/WAV assets are never copied
  into `MEMFS`.
- `/save` mounts a writable tracking WASMFS backend for Retrom `GAME_SAVE`.
- Generic `-encoding auto|sjis|gbk` handles Shift-JIS and GBK bytecode/text
  with statistical auto-detection (no game-specific branching).
- Generic `_inmm.ini` / `playlist.txt` CDDA playback runs through Web Audio
  with bounded decoded `AudioBuffer` caching alongside MIDI (`TimGM6mb.sf2`).
- Browser native `window.alert`/`confirm`/`prompt` and SDL message box dialogs
  are forbidden; dialogs route to custom in-page `<dialog>` modals.

## Build and test

Use Emscripten SDK `6.0.9`, Node `24.15.0`, Python 3.11+, CMake, and Ninja.
`platform/retrom/package-lock.json` pins `esbuild` (`0.27.0`).

```sh
python3 -m unittest discover -s tools -p 'test_retrom_*.py'
npm ci --prefix platform/retrom
npm test --prefix platform/retrom
.github/rpg-runtime/build-candidate.sh /absolute/empty/output
```

The default fallback font is pinned OFL-1.1 Noto Sans SC (`NotoSansSC.ttf`) and
the MIDI soundfont is pinned GPL-2.0 `TimGM6mb.sf2`, both SHA-256 verified
during build.

## Release and corresponding source

After a reviewed PR passes `Retrom browser`, squash-merge into
`retrom/g4cabebfdfe97` and create an annotated `retrom-core-g4cabebfdfe97-rN`
tag on that branch. Never move an existing tag or replace its assets.

```sh
python3 tools/build_retrom_release.py /absolute/empty/output retrom-core-g4cabebfdfe97-r1 --check
python3 tools/build_retrom_release.py /absolute/output --verify
```

`xsystem35-source.tar.gz` provides the complete deterministic GPL-2.0-or-later
corresponding source archive (excluding `.ttf`/`.otf`/`.sf2` binaries and
`.git`). Extract it and run
`.github/rpg-runtime/build-candidate.sh /absolute/empty/out` to rebuild and
relink `xsystem35.js`, `xsystem35.wasm`, and `xsystem35-bridge.mjs`.
