# ChuChu Rocket! Universe Re-United: handoff

Last updated 2026-12-27. **ChuChu Rocket! Universe Re-United** is a static recompilation of the Mac version of ChuChu Rocket! Universe. Goal: a build that runs perfectly on the owner's PC (Windows 10, Ryzen 9 7950X, RTX 3060, 3840x2160).

## Status

**The game boots at native 3840x2160 borderless fullscreen (~60 fps), renders across multiple worlds, plays sound, saves, completes multiplayer matches set up inside the game (LAN and online), records achievements, and supports scripted keyboard/mouse and XInput controller play.** Physical hands-on play and multiplayer between two real PCs remain to be tested by the owner: see [Not tested](#not-tested) and [Next steps](#next-steps).

Run `Play.cmd` or `CutLevels.cmd`. The release runtime is installed in `work/game`. Build a tools-only ZIP with `tools/package.py`.

First launch: `tools/convert_assets.py` now sets `defaultIsNativeResolution=True`, `defaultScreenWidth=3840`, `defaultScreenHeight=2160`, and `fullscreenMode=1` (`FullScreenWindow`) in `PlayerSettings`. `run.sh`, `start.sh` and `stop.sh` snapshot and restore `HKCU\Software\SEGA\ChuChu Rocket! Universe` so windowed 1280x720 test runs no longer overwrite the saved display resolution. Settings > Graphics Options > Native toggles cleanly between 1920x1080 and native 3840x2160.

## Checkpoint for the next session

**Stopped after the achievement medals (2026-12-27).** Finished since the previous commit (`f2acf5a`, in-game multiplayer): a medal for each of the 37 achievements on the page and in the banner, a banner that hangs from the top edge (multiplayer messages use the same one), and a fix for the last row of the achievements page being cut off. All suites passed on the installed build. The work is on the branch `in-game-multiplayer`, not yet merged into `master`. Nothing is half-done in the code. The installed release DLLs in `work/game` and `work/cut/work/game` match `build/`. No game, extracted assets, screenshots, converted binaries, private media or save files belong in Git or in the launcher ZIP.

**Start here next:** host online from this PC and join from a second PC on another connection. That is the largest untested piece. Expect a Windows Firewall prompt on the host. If something fails, read `work/game/runtime.log` on both PCs: lines starting `multiplayer:` and `lobby:` show the online state, the route taken and refusals. Small known gaps are listed under [Multiplayer gaps](#multiplayer-gaps).

The owner wants native Android from **either** a Mac copy alone or an iOS copy alone. Leave the phone unchanged. The earlier read-only device check showed an ARM64-only Galaxy S25 Ultra running Android 17. No compatibility layer, app install, game copy or device changes were made. No mobile testing is authorized by that earlier check. The data-use choice was authorized for local game tests only.

### Multiplayer and controls

- **Multiplayer is inside the game**: read [the player guide](docs/multiplayer.md). `src/multiplayer.cpp` is the lobby server (LAN TCP and UDP 27890, online TCP 27891, UPnP, invites). `src/multiplayer_ui.cpp` adds the LAN/ONLINE switch, Share and Paste to the lobby page (hooks `ccr_lobby_show` and `ccr_lobby_share`). `src/game_ui.h` holds the UI helpers shared with achievements. Both DLLs must be installed together because `GameAssembly.dll` imports the hooks. `Multiplayer.cmd` is gone.
- Refusals use the original server's error numbers and the game's own translated texts. The new labels and messages (LAN, ONLINE, PASTE, "You are online" and so on) are English only.
- Test runtime only: `CCR_NET_LOOPBACK=1` keeps all traffic on loopback (no firewall prompt), `CCR_SSDP` is the port of a simulated router, `CCR_NO_LAN=1` forces the online route, `CCR_SECONDS` shortens rounds. `tests/test_multiplayer.py` takes about 45 seconds and uses ports 27890 and 27891, so close the game first.
- Pitfalls: a cloned button must keep its `Touchable` (it receives the pointer) and `AudioTrigger`; the other scripts are removed. `GameObject.GetComponents` was stripped from the game, so `GetComponentsInternal` is used. A match reloads the lobby page, so the additions are built again each time and must not announce the online state twice.
- `CCR_LAN=<address>` still selects the separate Python server, which the cut-level previews use.
- `src/libc.cpp` calls `net_local_metadata` on the private mapping. `src/net.cpp` targets the local gatekeeper and redirects region probes. `tools/lan_protocol.py` handles messages. `tools/lan_server.py` implements login, matchmaking, four-seat lobbies, CPU fill, settings, teams, host changes, frame updates, bonuses and results. It reads rules locally. The battle command uses gameplay ID `0xD09CD371`. Using the place-arrow enum alone caused clients to silently ignore human placements.
- Live scripted runs on one PC included solo vs CPUs, a 120-second two-client match with two CPUs and ten bonuses, then after the command fix a two-human first-to-two run with input on both sides and a second map, teams and Quick Match. Some tests used `--seconds` to shorten rounds. Local evidence under `work/t/` includes `first-full.log`, `lan.log`, `lan-arrows.png` and `lan-results.png`. Watch for occasional TMP font exceptions, missing roulette audio and post-processing warnings. Test two physical PCs next, including arrow agreement, results and leaving mid-round.
- `tools/recomp.py` redirects the gameplay update call into `src/plugins.cpp` and now validates trailing noreturn `call` targets against `function_starts` and `__stubs` (513 real trampolines, down from 520). That fixed 7 mid-instruction corruptions, including `GameEntityRuntimeAnimationInstance.EntityStopAnimation`, which had caused an access violation whenever a unit exited a `BridgeTypes == 1` tightrope bridge (affecting `The Drop` and 58 other Story and cut levels).
- Hover a tile and press WASD or an arrow key. Q/E rotate (E verified independently on the 3D Cube planet). Shift with directions moves the camera where supported. Scroll or -/= zoom (`-` and `=` verified on the Cube planet). The game still checks projection, arrow availability and camera orientation. `src/plugins.cpp` also fixed XInput `Start`/`Back` pause (`JoyAny0` / `Joystick1Button0`) and bare `"Axis %d"` parsing; `src/testinput.cpp` was extended for right stick and triggers (`pad <hex> [lx ly rx ry lt rt]`). Scripted XInput pad play verified Xbox HUD prompts (`A Select`, `B Back`, `RB Play`, `LB Reset`, `Menu`), menu/constellation navigation, right-stick camera rotation, `RB` play/dash, and `Start` pause with zero exceptions. Physical hands-on keyboard/mouse and controller feel still need owner checks. The in-game help screen is unchanged.
- `CCR_SAVE_DIR` redirects the persistent path for the launcher and cut levels. The test runtime additionally supports `CCR_TEST_SAVE` and `CCR_INPUT` for scripted profiles. Keep each test instance in its own save directory. Do not copy the test runtime into a release.

### Menu selection and achievements

- **Selection brackets:** the game tracked mouse hover and keyboard selection separately, so menus could show two sets of brackets. Ten hook sites in `tools/recomp.py` (`HOOKS`, one of them the older gameplay hook) route to the `ccr_*` handlers in `src/plugins.cpp`, which keep the two exclusive. Pages choosing their first button go through `EventSystem.SetSelectedGameObject` (`0x7615fe`), which was missed at first and is now hooked too. Checked by screenshot on the main menu, Settings, and the multiplayer join and lobby pages.
- **Achievements:** `src/achievements.cpp` holds the 37-entry catalog, and `achievements.json` storage. `src/plugins.cpp` reports a local Game Center sign-in. iCloud still reports signed out, so saves are unaffected. RetroAchievements does not list this game (searched 2026-12-27).
- The first level's id is `grp.arcadeFTUX.ACHIEVEMENT_TITLE_TUTORIAL_COMPLETE`. The `arcadeFTUX.` prefix comes from its map node. It needs three stars and unlocks after **Continue**, not on the results screen. Unknown ids are now logged. `tests/test_achievements.py` compares the catalog with the ids in the maps.
- `src/achievements_ui.cpp` builds the page and the unlock banner as real Unity UI from the running game's sprites, fonts and translated strings. Nothing is extracted or packaged. The page takes over the Settings dialog's tvOS Support screen (state 9), which the Mac and Windows versions never open. `ccr_settings_back` sends Back to the first Settings screen instead of Legal.
- **Medals:** the original pictures were on Apple's servers and are not in either game copy. The owner found small copies at trophieshunter.com. `src/medal.h` draws the disc and ribbon to match (silver for completing, gold for perfecting, gold with smoke for Lift Off!), and the symbols are the game's own star map drawings (`kSymbols` in `src/achievements.cpp`). No picture from the site is included.
- Those drawings are marked as linear for the map's shader and the sprite atlas has no smaller versions, so `symbol_sprite` copies the texture of `constellation_x.mat` on the graphics card into an sRGB one.
- **What the original did:** the game's managed achievement code still runs. It ended in Apple's plugin `HLMacCore`: `HLReportAchievement` made a `GKAchievement`, called `setShowsCompletionBanner:` and reported it, and `HLShowAchievementPage` opened Apple's window. So the banner and page here are new, not restored. The banner is the game's title tab turned over so that it hangs from the top edge.
- The test runtime command `ach <id>` reports an achievement as done, for checking the banner. `work/t/live.py` (local only, not in Git) starts test copies with their own saves, sends commands, takes screenshots and puts the release runtime back.
- Pitfalls: `RectMask2D` ignores the panel's tilt, so the list uses a stencil `Mask`. `RTLTextMeshPro` throws if it wakes with null text. A new `Canvas` is in world space and `set_renderMode` was stripped from the game, so `src/api.cpp` keeps the engine's own function.
- Checked live at 1280x720 in an isolated save: unlock, banner, file, no repeat after a restart, reopening, scrolling by wheel, drag, keys and simulated stick, and Back by mouse, Escape and simulated B. Several unlocks at once show one banner with the total. The page was also checked in Arabic, Japanese, Russian and German. A controller's first press only wakes it, as on the game's Legal page. Only Lift Off! has been earned in play. A physical controller and 4K fullscreen are untested.

### Cut levels and previews

- Read [cut-level notes and duplicate pairs](docs/cut-levels.md). `tools/check_maps.py` compares against an extracted iOS .app. The six zones have 18 visible graphs, 167 story links, 163 unique Story definitions and 21 regular multiplayer maps. None select the extra 271 Mac bundles. The mode split from their information references is 225 puzzle, 28 challenge, 14 battle, three boss battle and one unknown. Fourteen match the measured gameplay fields of selectable boards and four match other shared files.
- Run `CutLevels.cmd --audit` to refresh `work/level-audit.json`, then `CutLevels.cmd`. The Tk selector listed 412 rows. Search for Clockwise Box showed its two variants and one repair. Battle filtering showed 15 entries including one repair. The preview build and saves live under `work/cut/`. A fresh launch restages the selected board, restoring the previously changed file. Both internal Clockwise Box entries are selectable via distinct container lookups. Story previews replace the first planet thumbnail in the copy using `tools/board_preview.py`. It draws a diagram of tile geometry. Battle pack artwork remains original.
- Tested Open Sesame with placement and Q, a Bouncy Bouncy! two-client match, Level 96 (Repaired) to the playing board after replacing its missing information pointer and cross-zone scene, and **The Drop** (`multiplayer07_plane_12x12_the_drop`) all the way through a full Battle match to Final Results after fixing the `tools/recomp.py` trampoline bug in `GameEntityRuntimeAnimationInstance.EntityStopAnimation`. Removed the obsolete crash warning for The Drop in `tools/cut_levels.py`. Play-testing two additional experimental repairs (`atkinson19_lockpicking` and `atkinson20_lockpick_challenge`) hit a `NullReferenceException` on the loading screen, so unverified repairs remain marked `Experimental`.
- `work/venv/Scripts/python.exe tests/test_cut.py` passed on all 272 diagrams and 140 serialized repair variants. This does not test completion, loading, scenery quality or every in-game thumbnail. Use the isolated copy for further coverage.

### Setup, release and native Android

- See [README](README.md) and [the matrix](docs/roadmap.md). `tools/source.py` inspects local .app directories, DMGs and IPAs without running them. Unknown game code must have a separately verified port profile. A renamed app with the same internal files worked. The supplied Mac build was already modified, so do not claim universal support for stock 1.2.1 copies. Compatible server rules are a separate test. Setup records the resolved Contents directory in `work/source.txt`. Keep it absolute when calling Il2CppDumper or it may open an unexpected file chooser.
- `work/venv/Scripts/python.exe tools/package.py` builds a fresh Windows bootstrap and checks the ZIP against its explicit allowlist. The local package is `build/ReUnited-windows-x64.zip`, 50 entries, with only the launcher as an executable. Keep extracted files, tool caches and anything generated from a game private. Packaging boundaries alone do not establish legal clearance.
- RecompLauncher and Quiver share `recomplauncher.json`. Decomp Buddy has `.decompbuddy.json` and first-run instructions. Verified the schema against the downloaded copy at `work/t/rl-schema.json`. Simulated the launcher environment in `work/t/Launcher test` with `RECOMPLAUNCHER_DATA`, local downloads and separate saves. Setup with a DMG and a repeat with a renamed .app converted 538 files without failures. An earlier ZIP smoke test started a responding Windows game with separate saves. The current ZIP passed its own checks but has not been used for a fresh setup since multiplayer moved into the game. The native launcher supports `--prepare`, `--windowed` and `--cut`. No launcher listing, release upload or real launcher UI test has been performed.
- Use `work/venv/Scripts/python.exe tools/build.py android "path to copy" --boards`. NDK 28.2.13676358 compiled `src/board.cpp` for ARM64 (`libccrboard.so`, 16 KB page-size ELF verified). `tools/android.py` now exports full `"CCR2"` boards (tiles, fences, bridges, Sirenix Odin binary entities, spawner instructions, projectile paths, level conditions, arrow inventory, boss settings, and camera position) independently from the Mac app alone (489 bundles, 492 boards, 113,587 tiles, 8,468 fences, 315 bridges, 10,333 entities, 1,872 conditions) or the iOS IPA alone (218 bundles, 218 boards, 48,276 tiles, 3,570 fences, 141 bridges, 5,016 entities, 932 conditions) under ignored `work/android/<platform>/`.
- `src/board.cpp` also implements a portable 3D depth-buffered board renderer (`ccr_render_board`), touch tile picker (`ccr_pick_tile`, `ccr_project_tile`), and deterministic movement/collision simulator (`ccr_sim_*`) matching `GameFieldNode` turn, fence, ramp, bridge, and arrow rules. `tests/test_boards.py` verified all 710 boards + invalid/truncated/NaN rejection, rendered Mac-alone and iOS-alone boards (`work/t/android-macos-render.png`, `android-ios-render.png`) with 35/35 walkable tile touch picks, and verified step-by-step movement parity against headless Windows `GameAssembly.dll` (`GameLogic.GameWorld`) across 4 scenarios (wall/fence loop, 3-star arrow solution + rocket win, ramps, and KapuKapu + fences) on both editions independently. ARM64 execution on a phone remains untested and untouched.
- **No APK exists.** Next integrate Android GLES/ANativeWindow rendering, touch controls, audio, menus, storage, LAN sessions, and APK packaging when ready. The Mac relinker preserves x64 instructions. The iOS UnityFramework combines ARM64 IL2CPP and Apple player dependencies. Neither is directly usable as an Android gameplay library. The remaining platforms are roadmap entries.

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
| `tests/run.sh` | Seven core checks, including both multiplayer tests. Run the additional level, board and achievement checks below separately. `test_boards.py` shares `work/t/run` with it, so do not run those two at once. |
| `./run.sh 20` | Run windowed for 20 s. `SHOTS="10:a.png"` takes screenshots into `work/t`. |
| `./start.sh`, `./do.sh "c 640 360" @2 +name`, `./stop.sh` | Drive a running instance with scripted input. Needs `build/test/CcrRuntime.dll` copied to `work/game/`; **put `build/CcrRuntime.dll` back afterwards.** Input commands are listed in `src/testinput.cpp`. |
| `tools/disas.py`, `tools/mdis.py`, `tools/symlog.py`, `tools/updis.sh` | Disassemble game code by address or method name, symbolize a crash log, disassemble UnityPlayer. |

Logs are `work/game/player.log` (Unity) and `runtime.log` (this port).

## Verified

- All seven groups in `tests/run.sh` passed, covering runtime, sockets, multiplayer and three shader checks.
- `Play.cmd` and `tools/launcher.py --windowed` each started and closed the release build with a separate save folder.
- `tests/test_achievements.py` matched all 37 achievement ids to the game's maps, and found all 18 medal symbols in the game's data.
- `tests/test_cut.py` (272 previews, 140 repair serializations) and `tests/test_boards.py` (710 `CCR2` boards across Mac-alone and iOS-alone, 3D render, 35/35 touch picking, and headless `GameAssembly.dll` movement parity) passed.
- Isolated launcher setup rebuilt from cached downloads. Setup checks SHA-256 for all four downloaded tools. `tools/package.py` verified the allowlisted `build/ReUnited-windows-x64.zip`.
- Verified zero-flag default launch at **3840x2160 borderless fullscreen** (`fullscreenMode=1`, `Use Native=1`, ~60 fps), Settings > Graphics Options > Native toggle (1080p <-> 4K), Alt+Tab focus switch, windowed resize (`1280x720` -> `1590x868`), clean `WM_CLOSE` and in-game **Quit** button (exit code `0`). The earlier run that ended without a crash log was caused by `run.sh` launching without `nohup`/detachment and killing its child process when interrupted.
- Verified multiple later-world Story levels in isolated preview (`twy10_cube_8x8x8_easy01` Cake Cube, `c07_level81_sphere_8x8x8_sandpit` Beach Sphere, `c10_atkinson35_springboards` VR Pinball) plus `The Drop` Battle match to Final Results, with zero crashes and zero missing imports.
- Verified scripted XInput gamepad navigation/play (including `Start` pause, `RB` play, right-stick camera) and independent `E` camera rotation and `-`/`=` zoom.
- Sound output confirmed with a level meter (`tools/audio.ps1`), not by ear.

## Not tested

- **Physical mouse, keyboard and XInput controller.** All input so far was scripted through `CCR_INPUT`; hands-on feel and real XInput hardware still need owner testing.
- Separate physical machines over LAN or the internet, a real router (arrow agreement, results, leaving mid-round). Two copies on one PC completed matches by LAN code and by online invite through a simulated router, see [multiplayer](docs/multiplayer.md).
- Full Story Mode playthrough across all 18 constellations, long sessions, and non-English languages in play.
- Real third-party launcher UIs (RecompLauncher, Quiver, Decomp Buddy) on fresh Windows installations.
- Physical ARM64 Android execution (no APK yet; phone untouched).

## Multiplayer gaps

- The D-pad did not move the selection on the join page with the simulated controller. The left stick did. Whether other pages behave the same was not checked.
- If the host quits, guests return to the join page without a message.
- LAN, ONLINE, PASTE and the new messages are English only. The rest of the page follows the chosen language.
- Players see "Guest N". There is no way to enter a name.
- Players whose provider shares one address between homes cannot host. A relay server would be needed, and none is planned.
- Traffic is not encrypted.
- `TMP_Text.set_fontMaterial` logs an exception when a match starts. It appears in logs from before this work too, and has no visible effect.

## Known differences and open questions

- iCloud always reports "not signed in", so saves are local: `%USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe`. The current save contains test progress (level 1 done). There was no save before this work.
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

### Multiplayer and ports

1. Play between two physical PCs, first on one network, then over the internet with a real router. See [the multiplayer guide](docs/multiplayer.md).
2. Decide whether to close any of the [multiplayer gaps](#multiplayer-gaps). The D-pad and the missing message when the host quits are the small ones.
3. Run setup from the current ZIP in a clean folder.
4. Continue with additional [cut-level](docs/cut-levels.md) prototypes and the Android shell around `libccrboard.so` ([roadmap](docs/roadmap.md)).

### Other work

1. Play hands-on with physical mouse/keyboard and a physical XInput controller.
2. Play further through Story Mode across all worlds, watching `player.log` and `runtime.log` for any edge-case exceptions or missing imports.
3. Test launcher setup in the actual third-party apps on fresh Windows installations.
