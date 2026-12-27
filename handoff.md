# ChuChu Rocket! Universe Re-United: handoff

Last updated 2026-12-26. **ChuChu Rocket! Universe Re-United** is a static recompilation of the Mac version of ChuChu Rocket! Universe. Goal: a build that runs perfectly on the owner's PC (Windows 10, Ryzen 9 7950X, RTX 3060, 3840x2160).

## Status

**The game boots, renders, plays sound, saves, and the first Story Mode level has been completed with three stars.** It is not yet "perfect": see [Not tested](#not-tested) and [Next steps](#next-steps).

Run `Multiplayer.cmd` or `CutLevels.cmd`. The release runtime is installed in `work/game`. Build a tools-only ZIP with `tools/package.py`.

First launch: testing left the saved display setting at **1280x720 fullscreen**. For native resolution, use Settings > Graphics Options > Native (untested), or start once with `-screen-width 3840 -screen-height 2160 -screen-fullscreen 1`.

## Checkpoint for the next session

**Stop here after the Windows and data-import milestone.** Two local game clients completed matches. The installed release DLLs matched `build/` when checked. Mouse hover placement and camera changes are in that build. No game, extracted assets, screenshots, converted binaries, private media or save files belong in Git or in the launcher ZIP.

The owner wants native Android from **either** a Mac copy alone or an iOS copy alone. Leave the phone unchanged. The earlier read-only device check showed an ARM64-only Galaxy S25 Ultra running Android 17. No compatibility layer, app install, game copy or device changes were made. No mobile testing is authorized by that earlier check. The data-use choice was authorized for local game tests only.

### Multiplayer and controls

- Read [the player guide](docs/multiplayer.md). `Multiplayer.cmd` wraps `tools/multiplayer.py`. The host holds the asyncio server for the lifetime of the player. Use solo for loopback. Two-PC testing should use the host's private IPv4 address and TCP 27890. Traffic is cleartext and the four letters identify the lobby. Avoid public exposure. Direct launches without `CCR_LAN` still use the legacy route whose second DNS lookup failed.
- `src/libc.cpp` calls `net_local_metadata` on the private mapping. `src/net.cpp` targets the local gatekeeper and redirects region probes. `tools/lan_protocol.py` handles messages. `tools/lan_server.py` implements login, matchmaking, four-seat lobbies, CPU fill, settings, teams, host changes, frame updates, bonuses and results. It reads rules locally. The battle command uses gameplay ID `0xD09CD371`. Using the place-arrow enum alone caused clients to silently ignore human placements.
- Live scripted runs on one PC included solo vs CPUs, a 120-second two-client match with two CPUs and ten bonuses, then after the command fix a two-human first-to-two run with input on both sides and a second map, teams and Quick Match. Some tests used `--seconds` to shorten rounds. Local evidence under `work/t/` includes `first-full.log`, `lan.log`, `lan-arrows.png` and `lan-results.png`. Watch for occasional TMP font exceptions, missing roulette audio and post-processing warnings. Test two physical PCs next, including arrow agreement, results and leaving mid-round.
- `tools/recomp.py` redirects the gameplay update call into `src/plugins.cpp`. Hover a tile and press WASD or an arrow key. Q/E rotate. Shift with directions moves the camera where supported. Scroll or -/= zoom. The game still checks projection, arrow availability and camera orientation. All eight placement keys were exercised through the test input feed, plus Q rotation and a puzzle check. See `work/t/hover.log`, `extra.log` and `open-sesame-keys.png`. Physical input, E independently and controller behavior still need hands-on checks. The in-game help screen is unchanged.
- `CCR_SAVE_DIR` redirects the persistent path for the launcher and cut levels. The test runtime additionally supports `CCR_TEST_SAVE` and `CCR_INPUT` for scripted profiles. Keep each test instance in its own save directory. Do not copy the test runtime into a release.

### Cut levels and previews

- Read [cut-level notes and duplicate pairs](docs/cut-levels.md). `tools/check_maps.py` compares against an extracted iOS .app. The six zones have 18 visible graphs, 167 story links, 163 unique Story definitions and 21 regular multiplayer maps. None select the extra 271 Mac bundles. The mode split from their information references is 225 puzzle, 28 challenge, 14 battle, three boss battle and one unknown. Fourteen match the measured gameplay fields of selectable boards and four match other shared files.
- Run `CutLevels.cmd --audit` to refresh `work/level-audit.json`, then `CutLevels.cmd`. The Tk selector listed 412 rows. Search for Clockwise Box showed its two variants and one repair. Battle filtering showed 15 entries including one repair. The preview build and saves live under `work/cut/`. A fresh launch restages the selected board, restoring the previously changed file. Both internal Clockwise Box entries are selectable via distinct container lookups. Story previews replace the first planet thumbnail in the copy using `tools/board_preview.py`. It draws a diagram of tile geometry. Battle pack artwork remains original.
- Tested Open Sesame with placement and Q, a Bouncy Bouncy! two-client match, and Level 96 (Repaired) to the playing board after replacing its missing information pointer and cross-zone scene. See `work/t/open-sesame-preview.png`, `open-sesame-keys.png`, `bouncy.png` and `repaired.png`. The Drop crashed at `GameEntityUnit.TriggerEvent` on both clients. Keep the warning and original. Reproduce in the isolated build before attempting a separate repair. Most repairs only remove missing scenery or correct bad references and remain unplayed.
- `work/venv/Scripts/python.exe tests/test_cut.py` passed on all 272 diagrams and 140 serialized repair variants. This does not test completion, loading, scenery quality or every in-game thumbnail. Use the isolated copy for further coverage.

### Setup, release and native Android

- See [README](README.md) and [the matrix](docs/roadmap.md). `tools/source.py` inspects local .app directories, DMGs and IPAs without running them. Unknown game code must have a separately verified port profile. A renamed app with the same internal files worked. The supplied Mac build was already modified, so do not claim universal support for stock 1.2.1 copies. Compatible server rules are a separate test. Setup records the resolved Contents directory in `work/source.txt`. Keep it absolute when calling Il2CppDumper or it may open an unexpected file chooser.
- `work/venv/Scripts/python.exe tools/package.py` builds a fresh Windows bootstrap and checks the ZIP against its explicit allowlist. The local package is `build/ReUnited-windows-x64.zip`, 42 entries, with only the launcher as an executable. Keep extracted files, tool caches and anything generated from a game private. Packaging boundaries alone do not establish legal clearance.
- RecompLauncher and Quiver share `recomplauncher.json`. Decomp Buddy has `.decompbuddy.json` and first-run instructions. Verified the schema against the downloaded copy at `work/t/rl-schema.json`. Simulated the launcher environment in `work/t/Launcher test` with `RECOMPLAUNCHER_DATA`, local downloads and separate saves. Setup with a DMG and a repeat with a renamed .app converted 538 files without failures. Final ZIP smoke test started the loopback host and a responding Windows game, confirmed separate Primary0 and backup saves, then closed the test instance. The native launcher supports `--prepare`, `--windowed`, `--mode solo|host|join`, `--ip` and `--cut`. No launcher listing, release upload or real launcher UI test has been performed.
- Use `work/venv/Scripts/python.exe tools/build.py android "path to copy" --boards`. NDK 28.2.13676358 compiled `src/board.cpp` for ARM64. `tools/android.py` read the Mac app independently (489 bundles, 490 graphs, 113179 tiles) and the IPA independently (218 graphs, 48276 tiles). Each output is under ignored `work/android/<platform>/`. `tests/test_boards.py` compiled the same reader for Windows and checked all 161455 tiles plus invalid data. The Android ELF header was checked. ARM execution is untested.
- **No APK exists.** A reader and tile graphs are the first component. Next import fences, bridges, spawns, entities and conditions, then implement a native one-board render and touch test using only one edition at a time. Compare deterministic movements to the local Windows reference. The Mac relinker preserves x64 instructions. The iOS UnityFramework combines ARM64 IL2CPP and Apple player dependencies. Neither is directly usable as an Android gameplay library. The remaining platforms are roadmap entries.

## How it works

1. `tools/recomp.py` turns the Mac 1.2.1 x86-64 `GameAssembly.dylib` into a Windows `GameAssembly.dll`. The instructions are kept; format, imports, unwinding and calling-convention boundaries are rebuilt.
2. `src/` is `CcrRuntime.dll`: the macOS services that code expects (libc, pthread, C++ ABI, CoreFoundation), the `il2cpp_*` exports, engine-call thunks, Windows versions of the game's own plugins (`plugins.cpp`), and sockets plus the bridge to the engine's TLS library (`net.cpp`).
3. The engine is Unity's official Windows IL2CPP player, same version as the game: 2018.4.7f1 (`b9a993fd1334`).
4. `tools/convert_assets.py` converts the data. Shaders go Metal source -> HLSL (`msl2hlsl.py`) -> DXBC (`dxc.py`) -> Unity's D3D11 container (`shaderconv.py`, `blob.py`).

The supplied iOS build (1.3.0, ARM64) supplies rules and tile graphs. The Windows relinker needs x86-64, which the Mac build already uses. Known differences, a non-exhaustive list, are in [docs/mac-vs-ios.md](docs/mac-vs-ios.md).

## Commands (Git Bash, project root)

| Command | What it does |
|---|---|
| `./setup.sh` | Everything from the Mac .dmg in `Original Game Files/` to a playable `work/game`. Skips finished downloads and extraction. |
| `./build.sh` | Rebuild the code only (seconds). Copy `build/*.dll` to `work/game/` afterwards. |
| `tests/run.sh` | Six core checks. Run the additional level and board checks below separately. |
| `./run.sh 20` | Run windowed for 20 s. `SHOTS="10:a.png"` takes screenshots into `work/t`. |
| `./start.sh`, `./do.sh "c 640 360" @2 +name`, `./stop.sh` | Drive a running instance with scripted input. Needs `build/test/CcrRuntime.dll` copied to `work/game/`; **put `build/CcrRuntime.dll` back afterwards.** Input commands are listed in `src/testinput.cpp`. |
| `tools/disas.py`, `tools/mdis.py`, `tools/symlog.py`, `tools/updis.sh` | Disassemble game code by address or method name, symbolize a crash log, disassemble UnityPlayer. |

Logs are `work/game/player.log` (Unity) and `runtime.log` (this port).

## Verified

- All six groups in `tests/run.sh` passed, covering runtime, sockets, multiplayer and three shader checks.
- Isolated launcher setup rebuilt from cached downloads. Setup checks SHA-256 for all four downloaded tools.
- Seen in game, windowed 1280x720 with scripted input: logos, intro, main menu, constellation map, tutorial, placing an arrow, finishing level 1, stars and unlock, Settings / Graphics / Controls / Language pages. Progress survived a restart. No exceptions in the log.
- Sound output confirmed with a level meter (`tools/audio.ps1`), not by ear.
- About 60 fps in a run launched with `-screen-fullscreen 1`, with one 469 ms hitch. Its resolution was not confirmed, and the saved setting afterwards was 1280x720, so do not count it as a 4K result.

## Not tested

- **Real mouse and keyboard.** All input so far was scripted and replaces the engine's input calls. Space did not start a level; the Controls page does not list a key for it.
- **Controllers.** XInput pads are presented to the game as "Xbox Wireless Controller"; the code has never been run with a pad, real or scripted.
- 3840x2160, the resolution options, window resizing, Alt+Tab, clean exit through Quit. The last test run ended by itself around when that command was interrupted, with no crash event or crash log; why is unknown.
- Any level after the first, other worlds, long sessions, other languages in play.
- Separate physical machines. Two local clients completed multiplayer matches using the [local server](docs/multiplayer.md).

## Known differences and open questions

- Game Center and iCloud always report "not signed in", so the Achievements button is greyed out and saves are local: `%USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe`. The current save contains test progress (level 1 done). There was no save before this work.
- The log warns that `Hidden/PostProcessing/FinalPass` and `Uber` have a pass with "no vertex shader". The Mac data contains the same empty passes, so this is probably harmless, but it is unproven.
- The 12 post-processing compute shaders are not converted and the engine is told compute is unsupported. No active effect found in the game's profiles needs them (ambient occlusion uses the non-compute mode; the only colour-grading profile is inactive).
- The Controls page shows the Mac bindings. See [the README](README.md) for the additional hover keys and Q/E.
- Earlier in development an access violation was seen inside `_Unwind_Resume` when an exception escaped into engine frames. The trigger was fixed; that path was not investigated.

## Pitfalls already paid for

- A `bool` returned by recompiled code is only valid in the low 8 bits. Testing the whole register caused the first boot crash.
- Unwind info must be version 2; version 1 silently skips catch handlers.
- The recompiled code has no stack probes, so each thread's stack is committed up front (`rt_prestack`).
- Vertex outputs and pixel inputs link by register in D3D11 and by name in Metal, so `shaderconv.py` gives both stages of a pass the same `Link` struct.
- RVA = Mac address + 0x1000. Hard-coded addresses are for Mac 1.2.1 only.
- Keep the bundle folder name `osx`; it is a string in the game code.

## DRM

The Mac build's Apple Arcade subscription check (`DoRegisterAppWithFairPlay` in `FPBundleWrapper`) was already patched out in the supplied `GameAssembly.dylib`: its managed caller at 0x42db40 begins with `ret`. This project removed no protection. That function is carried over as it was, and the Apple plugin is not present on Windows.

## Repository

Only our own code is committed. `Original Game Files/`, `work/`, `build/` and `gen/` are ignored because they hold SEGA's or Unity's files, or output made from them. The built game is for personal use and must not be redistributed. Commits and PRs carry no AI attribution (owner's rule).

## Next steps

### Local multiplayer and ports

Use [the LAN guide](docs/multiplayer.md), [cut-level audit](docs/cut-levels.md) and [platform roadmap](docs/roadmap.md). Next checks include real LAN latency on two PCs, the remaining prototypes, and native gameplay on ARM64.

### Other work

1. Play with real mouse and keyboard, then with an XInput pad.
2. Run at 3840x2160 and confirm the actual render size, frame rate and the Graphics Options page. Make native resolution the default.
3. Check Quit, Alt+Tab and window close, and explain the run that ended by itself.
4. Play further: several levels in each world, watching both logs for exceptions and missing imports.
5. Test launcher setup in the actual third-party apps on fresh Windows installations.
