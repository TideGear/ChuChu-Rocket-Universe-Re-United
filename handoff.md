# ChuChu Rocket! Universe Re-United: handoff

Last updated 2026-12-26. **ChuChu Rocket! Universe Re-United** is a static recompilation of the Mac version of ChuChu Rocket! Universe. Goal: a build that runs perfectly on the owner's PC (Windows 10, Ryzen 9 7950X, RTX 3060, 3840x2160).

## Status

**The game boots, renders, plays sound, saves, and the first Story Mode level has been completed with three stars.** It is not yet "perfect": see [Not tested](#not-tested) and [Next steps](#next-steps).

Run it: `work/game/ChuChu Rocket Universe.exe`. The release runtime is installed there. No clean, packaged folder exists yet.

First launch: testing left the saved display setting at **1280x720 fullscreen**. For native resolution, use Settings > Graphics Options > Native (untested), or start once with `-screen-width 3840 -screen-height 2160 -screen-fullscreen 1`.

## How it works

1. `tools/recomp.py` turns the Mac 1.2.1 x86-64 `GameAssembly.dylib` into a Windows `GameAssembly.dll`. The instructions are kept; format, imports, unwinding and calling-convention boundaries are rebuilt.
2. `src/` is `CcrRuntime.dll`: the macOS services that code expects (libc, pthread, C++ ABI, CoreFoundation), the `il2cpp_*` exports, engine-call thunks, Windows versions of the game's own plugins (`plugins.cpp`), and sockets plus the bridge to the engine's TLS library (`net.cpp`).
3. The engine is Unity's official Windows IL2CPP player, same version as the game: 2018.4.7f1 (`b9a993fd1334`).
4. `tools/convert_assets.py` converts the data. Shaders go Metal source -> HLSL (`msl2hlsl.py`) -> DXBC (`dxc.py`) -> Unity's D3D11 container (`shaderconv.py`, `blob.py`).

The supplied iOS build (1.3.0, ARM64) is newer but unused; the Mac build was chosen because it is already x86-64. Known differences, a non-exhaustive list, are in [docs/mac-vs-ios.md](docs/mac-vs-ios.md).

## Commands (Git Bash, project root)

| Command | What it does |
|---|---|
| `./setup.sh` | Everything from the Mac .dmg in `Original Game Files/` to a playable `work/game`. Skips finished downloads and extraction. |
| `./build.sh` | Rebuild the code only (seconds). Copy `build/*.dll` to `work/game/` afterwards. |
| `tests/run.sh` | All windowless checks (about 14 s). |
| `./run.sh 20` | Run windowed for 20 s. `SHOTS="10:a.png"` takes screenshots into `work/t`. |
| `./start.sh`, `./do.sh "c 640 360" @2 +name`, `./stop.sh` | Drive a running instance with scripted input. Needs `build/test/CcrRuntime.dll` copied to `work/game/`; **put `build/CcrRuntime.dll` back afterwards.** Input commands are listed in `src/testinput.cpp`. |
| `tools/disas.py`, `tools/mdis.py`, `tools/symlog.py`, `tools/updis.sh` | Disassemble game code by address or method name, symbolize a crash log, disassemble UnityPlayer. |

Logs are `work/game/player.log` (Unity) and `runtime.log` (this port).

## Verified

- `tests/run.sh`, 4 of 4 pass: runtime harness (exceptions, files, time zone, 2.4M objects on 8 threads with 40 forced collections, 0 corrupt); all 2,000 unique Metal programs compile; 86,392 constant offsets match the engine's tables; all 10,480 converted programs keep their keywords.
- `setup.sh` ran successfully over the existing `work/` folder. **It has not been run from an empty one.** Both Unity installers match Unity's published MD5s; the llvm-mingw and Il2CppDumper downloads have no checksum check.
- Seen in game, windowed 1280x720 with scripted input: logos, intro, main menu, constellation map, tutorial, placing an arrow, finishing level 1, stars and unlock, Settings / Graphics / Controls / Language pages. Progress survived a restart. No exceptions in the log.
- Sound output confirmed with a level meter (`tools/audio.ps1`), not by ear.
- About 60 fps in a run launched with `-screen-fullscreen 1`, with one 469 ms hitch. Its resolution was not confirmed, and the saved setting afterwards was 1280x720, so do not count it as a 4K result.

## Not tested

- **Real mouse and keyboard.** All input so far was scripted and replaces the engine's input calls. Space did not start a level; the Controls page does not list a key for it.
- **Controllers.** XInput pads are presented to the game as "Xbox Wireless Controller"; the code has never been run with a pad, real or scripted.
- 3840x2160, the resolution options, window resizing, Alt+Tab, clean exit through Quit. The last test run ended by itself around when that command was interrupted, with no crash event or crash log; why is unknown.
- Any level after the first, other worlds, long sessions, other languages in play.
- Multiplayer past the first server. **It cannot connect at present:** SEGA's gatekeeper answers, but `ccr.hardlightgames.com`, the next server, has no DNS record. Login, matchmaking and matches are untested. All findings: [docs/multiplayer.md](docs/multiplayer.md).

## Known differences and open questions

- Game Center and iCloud always report "not signed in", so the Achievements button is greyed out and saves are local: `%USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe`. The current save contains test progress (level 1 done). There was no save before this work.
- The log warns that `Hidden/PostProcessing/FinalPass` and `Uber` have a pass with "no vertex shader". The Mac data contains the same empty passes, so this is probably harmless, but it is unproven.
- The 12 post-processing compute shaders are not converted and the engine is told compute is unsupported. No active effect found in the game's profiles needs them (ambient occlusion uses the non-compute mode; the only colour-grading profile is inactive).
- The Controls page shows a Mac keyboard and mouse. The Mac key bindings are used on purpose: the game's own `WindowsInputBinding` lacks some of them.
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

### Next task: a local server for multiplayer

**Goal:** network play between PCs without SEGA's servers. One person runs a small server program; the others connect to that PC and enter the lobby code. **Status: planned, nothing written.** Background: [docs/multiplayer.md](docs/multiplayer.md).

**Why it looks feasible.** The message fields suggest the server mostly relays: each game sends its player's commands tagged with a frame number (`BattleClientUpdate`), the server returns the combined set (`BattleServerUpdate`), and each game simulates the match itself. This was read from class and field names only. Confirm it in `Game.GameModeBattleMultiplayer` and `Game.GameModeBattle` before building on it.

**Build it in stages, and stop to reassess if stage 1 shows the idea is wrong:**

1. **One copy, against computer players.** Get a single game through login and a lobby into a match using `FillWithCPU`, and finish it.
2. **Two copies on one PC.** Same lobby, same match, compare the scores each copy reports. Check first whether two copies can run at once: they share one save folder.
3. **Two PCs on a local network.**

**What the server has to do:**

- *Gatekeeper:* answer with JSON `code` and `server`.
- *Game server* (`GameServerAPI`): `clientAuth/login`, then create, join, match and cancel, returning `BattleUrl`, `BattleAuth` and `LobbyCode`.
- *Lobby* (`BattleServerAPI.Lobby*`, over WebSocket): details, join, leave, kick, host change, teams, settings, start.
- *Match* (`BattleServerAPI.Battle*`): load, ready, start with its clock, per-frame updates, synchronise, bonuses, scores, finish, result.

**Find out first:**

- The byte format of the messages (the `encode` / `decode` methods) and the message ids (`MessageClassFactory`).
- The login result's `GameDefinitions`: level sets, battle settings, and bonus odds and durations. Not yet checked whether the real values are in the game files. If not, they must be estimated, and marked as estimates.
- Whether `DevJoin` (name and id only) is still accepted by the game's own flow, which would avoid needing Game Center.
- Whether the game accepts plain `http` / `ws` addresses. If not, the local server needs a certificate the game will accept. Do not turn off certificate checks for real servers.
- What the server decided by itself: frame timing, bonus choice, late or missing players, end of round.

**Pointing the game at it:** redirect in our runtime (`src/net.cpp`), as an option that is off by default. The recompiled game code does not need changing.

**Risks:**

- All copies must calculate exactly the same match. Use the same Re-United build everywhere; mixing with the original Mac or iOS app is not a goal.
- Server timing rules are not in the client and will take trial and error.
- One PC and one copy of the game per player. This does not add same-screen play.
- Playing over the internet might work later with the same server. Not part of this task.

### Other work

1. Play with real mouse and keyboard, then with an XInput pad.
2. Run at 3840x2160 and confirm the actual render size, frame rate and the Graphics Options page. Make native resolution the default.
3. Check Quit, Alt+Tab and window close, and explain the run that ended by itself.
4. Play further: several levels in each world, watching both logs for exceptions and missing imports.
5. Package a clean folder (no logs, no test runtime) and run `setup.sh` from an empty `work/`.
