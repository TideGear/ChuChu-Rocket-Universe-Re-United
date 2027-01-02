# ChuChu Rocket! Universe Re-United: handoff

Last updated 2027-01-02. **ChuChu Rocket! Universe Re-United** is a static recompilation of the Mac version of ChuChu Rocket! Universe. Goal: a build that runs perfectly on the owner's PC (Windows 10, Ryzen 9 7950X, RTX 3060, 3840x2160).

## Status

**Mac 1.3.0 support is in progress and unreleased.** Read [the checkpoint](#checkpoint-for-the-next-session-2027-01-02) first. The rest of this section describes the released Mac 1.2.1 build.

**The game boots at native 3840x2160 borderless fullscreen (~60 fps), renders across multiple worlds, plays sound, saves, completes multiplayer matches set up inside the game (LAN and online), records achievements, and supports scripted keyboard/mouse and XInput controller play.** Physical hands-on play and multiplayer between two real PCs remain to be tested by the owner: see [Not tested](#not-tested) and [Next steps](#next-steps).

Run `Play.cmd` or `CutLevels.cmd`. The release runtime is installed in `work/game`. Build a tools-only ZIP with `tools/package.py`.

First launch: `tools/convert_assets.py` now sets `defaultIsNativeResolution=True`, `defaultScreenWidth=3840`, `defaultScreenHeight=2160`, and `fullscreenMode=1` (`FullScreenWindow`) in `PlayerSettings`. `run.sh`, `start.sh` and `stop.sh` snapshot and restore `HKCU\Software\SEGA\ChuChu Rocket! Universe` so windowed 1280x720 test runs no longer overwrite the saved display resolution. Settings > Graphics Options > Native toggles cleanly between 1920x1080 and native 3840x2160.

## Checkpoint for the next session (2027-01-02)

**Stopped in the middle of the Mac 1.3.0 work, at the owner's request.** This commit saves that work. It is not ready to release: `VERSION` is still 2026.12.30.3, and the published release does not contain any of it. Older checkpoint notes follow this section. Where they disagree with it, this section is right.

### The goal

Mac 1.3.0 works on Windows, Mac 1.2.1's 271 extra levels can be played in every 1.3.0 version (Windows, Android, iOS), and it is tested and released. Mac 1.2.1 must keep working by itself. Linux and Mac builds still need 1.2.1.

### Owner's decisions

- **Apple Arcade check:** the port ignores it, whichever game files are given. The player's original file stays unmodified. See [DRM](#drm). Do not reopen this.
- **Unsafe disk images:** always ask before cleaning. "No" leaves the file unchanged. "Yes" must prove that every game file is identical.
- **Recommended copy:** 1.3.0 where possible, with 1.2.1 added only for the cut levels.
- **Cut Levels page:** it must look like part of the game. Repaired levels are marked, a short note says they have only the changes needed to run, and SEGA's untouched files are included for people who want to make their own repairs.
- **Cut Levels button:** on the title screen, not in Settings. Its icon is the game's puzzle piece (`icon_puzzle_mode`) with `bg_rock_1` faintly behind it. Four buttons in one row looked too crowded.
- **Achievement banners** appear at the bottom right.

### What works (Windows, Mac 1.3.0)

- `setup.sh` and `ReUnited.exe` accept either version and take the newest if there are several. `work/edition.txt` holds the version; `build.sh` turns it into `-DCCR_GAME_130=1`. 1.3.0 was built from a packaged ZIP in about a minute, before the cut-level page was added.
- Seen in the running game: title, menus, a Story level won, an achievement, a save that survived a restart, a CPU battle at 60 fps, and the UFO roulette after its fix.
- The Cut Levels page opens from the title screen, lists 272 entries in four tabs (226 puzzles, 29 challenges, 14 battles, 3 bosses) and returns to the title. One puzzle was started from it and left with Quit, which goes to the Story star map.
- `tools/cut_import.py` adds the 1.2.1 levels to a converted 1.3.0 game and repairs 169 of them. Its test passed.
- First full load test of the 258 levels that are not battles: 244 ran and 14 failed. In a second run 3 of the 14 ran. The importer was then fixed again for the other 11. **A third run was stopped before it gave any result**, so these 11 are unconfirmed: `atkinson20_lockpick_challenge`, `ja_experiment_0017`, `0018`, `0023`, `0025`, `0069`, `0079`, `lavelleboss1_plane_12x9`, `level41_challenge_plane_12x9_chuchu_frogger`, `twy00_plane12x12_mechanics`, `level57_challenge_plane_12x9_wip_2`.

### Known to be broken or missing in this commit

1. **Packaging list.** `cut_levels_ui.h` (src) and `cut_import` (tools) are missing from `BUILD_FILES` in `tools/launcher.py`. A 1.3.0 build from a ZIP made from this commit will fail. `tests/test_ci_host.py` fails on exactly this, here and very likely in CI, where the Windows and Linux jobs are red at the step that runs it. Also add `cut_levels_ui.h` to the dependency list in `build.sh`, and `cut_import.py` to `tools/stage_android_builder.py`.
2. **Setup does not import cut levels.** Nothing in the launcher, `setup.sh`, `tools/build.py` or the Android builder calls `tools/cut_import.py`. It has only been run by hand. `CutLevels.cmd` does not support 1.3.0 yet, although the importer's `Read me.txt` mentions it.
3. **Title screen layout not seen.** The newest code puts Cut Levels on its own row beneath Multiplayer and leaves SEGA's three buttons where they were. It compiled, but no picture of it exists: the test game was not running when the picture was to be taken, and the reason is unknown. Start there, with `runtime.log` and `player.log`.
4. **Android and iOS cut-level code has never been run.** The Android runtime compiled in CI on commit 357b3bf. The Mac, iOS and on-device builder jobs had not finished when this was written, so check them. The new hook for storing results is also untested there.

### Not tested

- Winning a cut level. `ccr_store_result` should drop the result so that progress does not change.
- The 14 battles and 3 bosses from the page. Battles go through `mp_play_level`: the page tells the player to open Multiplayer and create a game against CPUs.
- The `custom/` folder for a player's own versions of levels.
- Which levels already fail in 1.2.1. Some do, and the release condition is that each level that loads in 1.2.1 also loads in 1.3.0.
- 1.3.0 with a controller, the Space key, online play, moving saves between 1.2.1 and 1.3.0 (they share a save folder and a registry key), and LAN between 1.3.0 and 1.2.1 or the tablet.
- Anything from this work on the tablet, or the on-device builder.
- **The test suites on this commit.** `tests/run.sh`, `test_multiplayer.py` and `test_lan.py` passed earlier, before the last multiplayer and menu changes. `test_native_patchers`, `test_achievements`, `test_ci_host`, `test_update`, `test_long_paths`, `test_build_tools`, `test_image_safety`, `test_cut`, `test_android_relink` and `test_dedicated_server` were not rerun after this work. 1.2.1 was rebuilt with an identical `GameAssembly.dll`, also before the last changes. `tests/run.sh` still expects 1.2.1's counts.

### How the cut levels work in 1.3.0

- **Importer:** `cut_import.py <1.2.1 AssetBundles/osx> <converted 1.3.0 AssetBundles/(osx|ios|android)> [folder]`. The folder receives `original/` (SEGA's files), `custom/` (the player's versions, used instead), `What was changed.txt` and `Read me.txt`. Repairs cover missing rules (42 levels), Moon scenery (104), incomplete pieces (13) and boss links (3), plus other scenery. Bosses use 1.3.0's own boss records.
- **List:** a catalogue entry `cut_levels` has assets named `cut|<level>` whose path is `<mode digit><r or ->|<title>`. `r` means repaired.
- **Page:** `src/cut_levels_ui.h`, included by `achievements_ui.cpp` for 1.3.0 only. It uses Settings' spare tvOS screen (state 9). The game rewrites the copied button's label, so it is set again every 30 frames.
- **Starting a level:** `AppFlow.LoadGame(name, 0)` works while the app is in the menus (`m_currentState` at +0x38 is 4).
- **Results:** the jump from `OnGameResult` to `StoreGameResult` goes to `ccr_store_result`, which drops results whose level has no map node. Windows site 0x462f46; iOS and Android site 0xE38970.
- Level entities are in Odin Serializer's binary format.

### Local test tools (`work/v130`, not in Git)

- `b13.sh` builds the 1.3.0 test tree `p13/`. `live.sh start`, `live.sh do "commands" seconds picture` and `live.sh stop` keep one copy open; `stop` puts the window settings in the registry back.
- `sweep.py <folder> <windows> [list]` loads levels by script (use 1 window) and `killsweep.ps1` ends it. `C:/Dev/ccr_sweep/redo.txt` lists the 14 levels to repeat.
- `sym.py` names 1.3.0 functions, `disa.py <file> <address> <length> x64|arm64` disassembles, `odin.py` reads level data.
- `C:/Dev/ccr_sweep` was made for these tests and can be deleted at the end. Remove the `ChuChu Rocket Universe_Data` junctions with `rmdir` first, never their targets.
- `dump_arm64` is the Mac's ARM code. iOS addresses come from `work/dump_ios/dump.cs`.

### Order of work

1. Fix the four points under "Known to be broken or missing", starting with the packaging list, and get CI green.
2. Rerun the 14 levels, load them all in 1.2.1 for comparison, then test winning, battles, bosses and `custom/`.
3. Finish the Windows 1.3.0 checks above and add 1.3.0's counts to `tests/run.sh`.
4. Android: compile, back up the tablet's saves and check the backup, install, load every level, LAN with Windows, then one build with the on-device builder.
5. iOS: include the levels and run every check possible without Apple hardware.
6. Update the README, docs and launcher texts. Run every suite, 15 minutes of play on each platform, and a full review of the changes.
7. Cut the release once all of that passes, and not before: version and tag from that day's date, green CI on that commit, the usual 8 assets, then download and compare them and run setup from the published ZIP.

Limits: run one copy of the game at a time, two at most; never touch the owner's real saves; test on copies of `Original Game Files`; on the tablet, never uninstall the game, clear its data or touch other apps; no game or Unity files, personal details or AI attribution in Git or the release; do not weaken a test to make it pass; say in the release notes that iOS was not run on a device, and anything else untested.

## Older checkpoint (2026-12-27 to 2026-12-30)

**Stopped after the achievement medals (2026-12-27).** Finished since the previous commit (`f2acf5a`, in-game multiplayer): a medal for each of the 37 achievements on the page and in the banner, a banner that hangs from the top edge (multiplayer messages use the same one), and a fix for the last row of the achievements page being cut off. All suites passed on the installed build. The work is on the branch `in-game-multiplayer`, not yet merged into `master`. Nothing is half-done in the code, but the owner has since found two bugs in play (below). The installed release DLLs in `work/game` and `work/cut/work/game` match `build/`. No game, extracted assets, screenshots, converted binaries, private media or save files belong in Git or in the launcher ZIP.

**Start here next (Option 1 — native binary relinking per architecture — Stage 1, 2A, 2B, and 3 host work complete, 2026-12-29):**
- **Windows x64 (from Mac 1.2.1):** Playable (`work/game/`, native Mac controls, UFO roulette fixed, 37 achievements, in-game LAN/online multiplayer with D-pad navigation, Host-left notice, and custom player names via `CCR_PLAYER_NAME` / `player_name.txt`, cut levels).
- **Android ARM64 (from iOS 1.3.0) — Stage 2A/2B + Offline Achievements COMPLETE & HOST-VERIFIED:**
  - `tools/unity_android.py` (pure-Python NSIS64 extractor for Unity `2020.3.12f1` Android player), `tools/recomp_ios_android.py` (`UnityFramework` -> `libil2cpp.so`, 39,848,081 B, 5 `PT_LOAD` aligned 64 KB, 0 `TEXTREL`, 232 `il2cpp_*` exports, 71,989 FDEs with 0 DWARF errors & exact Mode-3 `advance_loc`, 85 branch patches), `src/android_rt/` -> `libccr_android_rt.so` (4 `PT_LOAD` aligned 16 KB, Darwin->Bionic/Mach/plugins/net).
  - `tools/blob2020.py` (byte-identical round-trip on 183 entries), `tools/msl2glsl.py` (all 314 iOS shaders / 12,667 unique pairs / 2,164 unique GLSL stages pass NDK `glslc.exe` **2,164/2,164, 0 failures**, 0 `__` warnings on `Sprites/Default`), `tools/convert_ios_android.py` (270 files converted, 35 copied, 0 failed, 308 converted + 6 Android builtin = 314 GLES3 shaders, 0 Metal, 99 PVRTC->RGBA32 bottom-up textures with `m_StreamingMipmaps=False`), `tools/build_android_relink.py` + `android_relink/` -> signed 16 KB-aligned `work/android_relink/ReUnited-Android-Real.apk` (633,926,035 B, `zipalign -c -P 16 4`, `apksigner` v2+v3 verified, 4 `ZIP_STORED` `.so` libraries + `ZIP_STORED` assets).
  - Verified with `tests/test_msl2glsl.py` and `tests/test_android_relink.py` (Checks 1–13 all passed, including PVRTC->RGBA32 pixel/orientation parity on 3 textures). Phone remains completely untouched (`adb` never called).
- **macOS (from Mac 1.2.1) & iOS (from iOS 1.3.0) & Linux x64 — Stage 3 COMPLETE & HOST-VERIFIED:**
  - `tools/macho_patch.py`: pure-Python 64-bit LE Mach-O `LC_CODE_SIGNATURE` removal + `LC_LOAD_DYLIB` injection, IL2CPP v24/v27 `global-metadata.dat` gatekeeper literal patching, and `Info.plist` ATS helper.
  - `src/macos/{reunited_mac.cpp, build_macos.sh}` + `tools/patch_macos.py`: stages `work/macos/Chu Chu Rocket Universe Re-United.app` with `DYLD_INTERPOSE` `getaddrinfo`/`mmap` (`CCR_LAN`) runtime override; compile & ad-hoc sign on a Mac.
  - `src/ios/{reunited_ios.cpp, Info.plist, build_ios.sh}` + `tools/patch_ios.py`: stages `work/ios/Payload/ChuChu.app` with ARM64 `ReUnitediOS.framework` injection; compile & re-sign with Xcode on a Mac.
  - `tools/play_linux.sh`: Linux x64 Wine/Proton + DXVK launcher for `work/game/ChuChu.exe` (Unity `2018.4.7f1` has no native Linux IL2CPP player; added in Unity `2019.3`).
  - Updated `tools/source.py` and `tools/build.py` so `--check` passes for all 5 targets (`windows`, `macos`, `linux`, `android`, `ios`). Verified by `tests/test_native_patchers.py` (originals byte-identical before/after, Mach-O headers valid, metadata/ATS/idempotency OK, all 5 `--check` targets exit 0).
- **GitHub Actions CI (`.github/workflows/ci.yml`) — NODE 24 READY & HOST-VERIFIED:**
  - Uses Node 24 actions (`actions/checkout@v7`, `actions/setup-python@v7`, `actions/upload-artifact@v7`).
  - Compiles zero-game-file companion binaries across `macos-latest` (`x86_64` `libReUnitedMac.dylib`, `arm64` `ReUnitediOS.framework`, `ccr-universe-server`), `ubuntu-latest` (16 KB-aligned `libccr_android_rt.so`, Linux `ccr-universe-server`, `bash -n`, `py_compile`, `tests/test_ci_host.py`), and `windows-latest` (tools-only `ReUnited-windows-x64.zip`, `ccr-universe-server.exe`, `py_compile`, `tests/test_ci_host.py`).
  - `src/launcher.cpp` (`#include <cstdio>`) and `tools/package.py` (`clang++`/`g++` fallback) made CI-portable; `tools/patch_macos.py` (`--dylib`), `tools/patch_ios.py` (`--framework`, `--pack-ipa`), and `tools/build.py` accept pre-compiled CI binaries (auto-detecting `work/ci/`), validate Mach-O arch/type, and can pack an unsigned iOS `.ipa` on Windows for sideloading without a Mac.
  - Verified by zero-game-file `tests/test_ci_host.py`, `tests/test_native_patchers.py`, `tools/package.py`, and `py_compile`.
- **Cross-platform multiplayer core & dedicated server (`src/multiplayer.cpp`, `src/server_main.cpp`, `docs/hosting.md`) — COMPLETE & HOST-VERIFIED:**
  - Ported `src/multiplayer.cpp` to Winsock2 + POSIX with self-contained FIPS 180-4 SHA-1/SHA-256 & RFC 2104 HMAC-SHA256, platform CSPRNG, UPnP + RFC 6886 NAT-PMP TCP fallback, canonical Mac `1.2.1` <-> iOS `1.3.0` rules tag (`fields[0..2]` only), `BattleScores` `DESYNC` logging, `CloseCode.LobbyKilled` (4000) "Host left" notice, custom player names (`LoginRequest`/`Authorization: Bearer` + `X-CCR-Name` + `CCR_PLAYER_NAME` / `player_name.txt`), fixed-port in-process mode (`mp_start_with_defs`), and dedicated server mode (`mp_run_dedicated`).
  - Wired embedded in-process server into Android (`libccr_android_rt.so` + `UnityPlayerActivity.java` `nativeInitReUnited(defsPath, saveDir)` + offline 37-entry `achievements.json` + `global-metadata.dat` `http://127.0.0.1:27890`), macOS (`reunited_mac.cpp` + `CCR_INVITE`), and iOS (`reunited_ios.cpp` + `CCR_INVITE`). Added `ccr-universe-server` to `CMakeLists.txt` and `.github/workflows/ci.yml` (`reunited-server-{windows,linux,macos}`).
  - Removed the earlier Phase 1–3 portable C++ runtime (`android/`, `ios/`, `src/board.*`, `src/touch.cpp`, `src/portable_lan.*`, `src/android_jni.cpp`, `tools/android.py`, `tools/play_portable.py`, `tests/test_{boards,touch,portable_lan}.py`) so the repo stays focused on Option 1 native relinking/patching (earlier portable work remains preserved in git history).
- **Next:** authorized on-device testing of `ReUnited-Android-Real.apk` (Android phone untouched so far), sideloading `work/ios/ReUnited-iOS-Native.ipa` and ad-hoc signing `work/macos/Chu Chu Rocket Universe Re-United.app`, Linux Wine/Proton smoke test, and two-device / cross-edition live lockstep match testing.

Earlier portable runtime checkpoint (Phase 3, preserved alongside Option 1, 2026-12-28):
- Added `ccr_sim_render_ex(..., interp)` and `ccr_sim_extra_status` (`SimExtraStatus`, 28 bytes) in `src/board.h` / `src/board.cpp`: space gradient + deterministic starfield, smooth unit interpolation, upgraded ChuChu/KapuKapu/Rocket/diamond silhouettes, 1–3 star ratings, and extended entities (Trampolines `12`, BattleSpawners `8` in mode 2, Obstructions `16`, Switches `18..23`, ItemKey `24`, ItemBonus `25/26`, toggleable spikes `14` & barriers `15`) alongside Phase 2's Teleports `9`, MouseHoles `10`, Springboards `11`, Spawners `7`, events, and PCM audio synth.
- Added cross-platform C++20 LAN client (`src/portable_lan.h`, `src/portable_lan.cpp`, Winsock2/POSIX, RFC 6455 masked WebSockets, `kPlaceArrow = 0xD09CD371`), verified with a 2-client match against `tools/lan_server.py` in `tests/test_portable_lan.py`.
- Added root `CMakeLists.txt` (shared `ccrboard` target for desktop/Android/iOS) and Swift/UIKit iOS shell (`ios/CcrBridgingHeader.h`, `AppDelegate.swift`, `MainViewController.swift`, `README.md`; Xcode build/signing on a Mac still needed).
- Upgraded Android (`android/AndroidManifest.xml` adds `INTERNET`, `src/android_jni.cpp` / `NativeBridge.java` / `MainActivity.java` add smooth `interp`, 1–3 star `progress.json`, bonus HUD) and desktop prototype (`tools/play_portable.py`). Rebuilt and verified both standalone signed 16 KB-aligned ARM64 APKs: `work/android/macOS/ReUnited-macOS.apk` (6,963,740 bytes, 492 boards) and `work/android/iOS/ReUnited-iOS.apk` (4,784,668 bytes, 218 boards). `llvm-nm` confirmed `ccr_sim_render_ex`, `ccr_sim_extra_status`, and `ccr_lan_*` exports; v2+v3 signatures and `zipalign -P 16 4` passed. Phone remains completely untouched.
- Verified with `tests/test_boards.py` (218 iOS / 492 macOS boards + 4/4 movement parity scenarios each vs Windows `GameAssembly.dll`), `tests/test_touch.py` (`kinds=[7, 8, 9, 10, 11, 12, 16, 18, 24, 25]`, `ccr_sim_render_ex`, `stars == 3`, audio synth, APK checks), and `tests/test_portable_lan.py` (`code=DBYT`, `map=multiplayer_atkinson02_ring_36x4`, arrows echoed).
- Next: real 3D meshes/extracted textures & game audio clips, full Battle bonuses/conditions in the portable engine, LAN lobby UI screens inside the Android/iOS/desktop portable shells, Xcode build/signing on a Mac for iOS, and authorized on-device Android testing.

**After that:** host online from this PC and join from a second PC on another connection. That is the largest untested piece. Expect a Windows Firewall prompt on the host. If something fails, read `work/game/runtime.log` on both PCs: lines starting `multiplayer:` and `lobby:` show the online state, the route taken and refusals. Small known gaps are listed under [Multiplayer gaps](#multiplayer-gaps).

The owner wants native Android from **either** a Mac copy alone or an iOS copy alone. Leave the phone unchanged. The earlier read-only device check showed an ARM64-only Galaxy S25 Ultra running Android 17. No compatibility layer, app install, game copy or device changes were made. No mobile testing is authorized by that earlier check. The data-use choice was authorized for local game tests only.

### Multiplayer and controls

- **Multiplayer is inside the game**: read [the player guide](docs/multiplayer.md). `src/multiplayer.cpp` is the lobby server (LAN TCP and UDP 27890, online TCP 27891, UPnP, invites). `src/multiplayer_ui.cpp` adds the LAN/ONLINE switch, Share and Paste to the lobby page (hooks `ccr_lobby_show` and `ccr_lobby_share`). `src/game_ui.h` holds the UI helpers shared with achievements. Both DLLs must be installed together because `GameAssembly.dll` imports the hooks. `Multiplayer.cmd` is gone.
- Refusals use the original server's error numbers and the game's own translated texts. The new labels and messages (LAN, ONLINE, PASTE, "You are online" and so on) are English only.
- Test runtime only: `CCR_NET_LOOPBACK=1` keeps all traffic on loopback (no firewall prompt), `CCR_SSDP` is the port of a simulated router, `CCR_NO_LAN=1` forces the online route, `CCR_SECONDS` shortens rounds. `tests/test_multiplayer.py` takes about 45 seconds and uses ports 27890 and 27891, so close the game first.
- Pitfalls: a cloned button must keep its `Touchable` (it receives the pointer) and `AudioTrigger`; the other scripts are removed. `GameObject.GetComponents` was stripped from the game, so `GetComponentsInternal` is used. A match reloads the lobby page, so the additions are built again each time and must not announce the online state twice.
- `CCR_LAN=<address>` still selects the separate Python server, which the cut-level previews use.
- `src/libc.cpp` calls `net_local_metadata` on the private mapping. `src/net.cpp` targets the local gatekeeper and redirects region probes. `tools/lan_protocol.py` handles messages. `tools/lan_server.py` implements login, matchmaking, four-seat lobbies, CPU fill, settings, teams, host changes, frame updates, bonuses and results. It reads rules locally. The battle command uses gameplay ID `0xD09CD371`. Using the place-arrow enum alone caused clients to silently ignore human placements.
- Live scripted runs on one PC included solo vs CPUs, a 120-second two-client match with two CPUs and ten bonuses, then after the command fix a two-human first-to-two run with input on both sides and a second map, teams and Quick Match. Some tests used `--seconds` to shorten rounds. Local evidence under `work/t/` includes `first-full.log`, `lan.log`, `lan-arrows.png` and `lan-results.png`. Watch for occasional TMP font exceptions, missing roulette audio and post-processing warnings. Test two physical PCs next, including arrow agreement, results and leaving mid-round.
- `tools/recomp.py` validates trailing noreturn `call` targets against `function_starts` and `__stubs` (513 real trampolines, down from 520). That fixed 7 mid-instruction corruptions, including `GameEntityRuntimeAnimationInstance.EntityStopAnimation`, which had caused an access violation whenever a unit exited a `BridgeTypes == 1` tightrope bridge (affecting `The Drop` and 58 other Story and cut levels).
- **PC uses the original Mac controls natively** (the custom `ccr_gameplay_update` hover-arrow/Q/E/Shift override was removed on 2026-12-28): left-drag on a tile to place an arrow (click to remove), left-drag off the board / right-drag / WASD or arrow keys to rotate the camera, scroll wheel or `-`/`=` to zoom. `src/plugins.cpp` keeps XInput pads presented as Apple extended gamepads (including `Start`/`Back` pause via `JoyAny0`/`Joystick1Button0` and bare `"Axis %d"` parsing); `src/testinput.cpp` supports right stick and triggers (`pad <hex> [lx ly rx ry lt rt]`). Scripted XInput pad play verified Xbox HUD prompts (`A Select`, `B Back`, `RB Play`, `LB Reset`, `Menu`), menu/constellation navigation, right-stick camera rotation, `RB` play/dash, and `Start` pause with zero exceptions. Physical hands-on keyboard/mouse and controller feel still need owner checks. The in-game Controls page now matches the actual bindings.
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
- Both standalone signed 16 KB-aligned ARM64 APKs are built and host-verified (`ReUnited-macOS.apk` at 6,963,740 bytes and `ReUnited-iOS.apk` at 4,784,668 bytes, `INTERNET` permission, uncompressed `lib/arm64-v8a/libccrboard.so`, v2+v3 signed). The shared portable C++ core (`src/board.cpp`, `src/touch.cpp`, `src/portable_lan.cpp`) builds via `CMakeLists.txt` and powers the Android shell, the `tools/play_portable.py` desktop prototype, and the unbuilt `ios/` Swift/UIKit shell. All tests pass in `tests/test_boards.py`, `tests/test_touch.py`, and `tests/test_portable_lan.py` across both Mac-alone and iOS-alone `boards.zip` archives. Remaining portable work: extracted 3D meshes/textures/audio clips, full Battle bonuses/conditions, LAN lobby UI inside the portable shells, Xcode build/signing on a Mac for iOS, and authorized on-device Android testing. The Mac relinker preserves x64 instructions and the iOS UnityFramework depends on the Apple player, so neither is directly usable as an Android gameplay library.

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
- Verified scripted XInput gamepad navigation/play (including `Start` pause, `RB` play, right-stick camera) and that `E` turns the camera and `-`/`=` zoom. Stopping was not checked, and the owner found that it does not stop.
- Sound output confirmed with a level meter (`tools/audio.ps1`), not by ear.

## Not tested

- **Physical mouse, keyboard and XInput controller.** All input so far was scripted through `CCR_INPUT`; hands-on feel and real XInput hardware still need owner testing.
- Separate physical machines over LAN or the internet, a real router (arrow agreement, results, leaving mid-round). Two copies on one PC completed matches by LAN code and by online invite through a simulated router, see [multiplayer](docs/multiplayer.md).
- Full Story Mode playthrough across all 18 constellations, long sessions, and non-English languages in play.
- Real third-party launcher UIs (RecompLauncher, Quiver, Decomp Buddy) on fresh Windows installations.
- Physical ARM64 Android execution (signed APKs built and host-verified; phone untouched) and iOS Xcode build/signing on a Mac.

## Reported by the owner (2026-12-27)

Items 1 and 2 are fixed and live-verified (2026-12-28). Items 3 and 4 remain to be done.

### 1. The UFO roulette stays on screen and does not work (FIXED 2026-12-28)

**Report:** in a local game with three CPUs, the UFO roulette appeared, stayed stuck on the screen and did not work.

- **Root cause:** all eight `BattleBonusType` values in `game_definitions.bytes` are negative 32-bit hashes decoded via zigzag (`"z"`) into sign-extended `u64` (`0xFFFFFFFFxxxxxxxx`). `Lobby::activate` in `src/multiplayer.cpp` sent them as 10-byte 64-bit varints; the game's `NetworkBuffer$$readVarInt32` (`0x33f8c0`) shifts with 32-bit `shl edx, cl` (wrapping `cl & 31`), corrupting every negative bonus type to `-1`. `GameModeBattle$$TriggerBonusCommand` (`0x3bba40`) failed `TryGetValue(-1)` and returned without leaving `RoulettePending` (state 14).
- **Fix:** changed `Bonus::kind` and `Lobby::recent` in `src/multiplayer.cpp` to `u32` (cast `(u32)x.a[0].n` in `load_rules()`), so `U(b.kind)` encodes a 32-bit unsigned varint (1–5 bytes). Added `rt_log` lines for refused and accepted bonus activations.
- **Verified:** `tests/test_multiplayer.py` now checks that sent bonus kinds are unsigned 32-bit values in the definitions set and that duplicate activations while blocked do not emit a second bonus. All 7 checks in `tests/run.sh` passed. A full live match on `multiplayer_atkinson02_ring_36x4` with 3 CPUs (`CCR_NET_LOOPBACK=1`) fired 8 bonuses across teams 1–3 (`MOUSE MANIA!`, `SLOW DOWN!`, score swap, etc.); screenshots confirmed each wheel spun, applied its effect and disappeared cleanly, and the match reached Final Results (`lobby: round over, match finished`). Missing audio warnings (`rouletteEnter`, `rouletteSpin`, `spawn*`) are unrelated and remain harmless.

### 2. Q and E rotate the board forever (SUPERSEDED — custom override removed 2026-12-28)

**Report:** Q and E rotate the playfield forever and do not stop.

- **Original fix (2026-12-28):** fixed `ccr_gameplay_update` in `src/plugins.cpp` to send one zero-vector frame on release (and stop directly if `OnUpdate` returned early while paused/in roulette/unfocused). Verified on Cake Cube (`twy10_cube_8x8x8_easy01`) and `multiplayer_atkinson02_ring_36x4`.
- **Superseded (2026-12-28):** per owner decision, desktop/PC builds (Windows, Mac, Linux, etc.) should use the original Mac controls natively and mobile builds (Android, etc.) should use the iOS controls. Removed the `ccr_gameplay_update` hook from `tools/recomp.py` and its implementation from `src/plugins.cpp`, restoring the game's original `GameplayControllerManager.OnUpdate` (`WASD`/arrow keys rotate yaw and pitch, left-drag on tiles places arrows, left-drag off board/right-drag rotates, scroll/`-`/`=` zoom; `Q`/`E` no longer rotate).

### 3. How the controls are set up in the Mac build (DONE 2026-12-28)

Documented in [docs/controls.md](docs/controls.md) with desktop (Mac/Windows/Linux) vs. mobile (iOS/Android) bindings, `GameplayControllerManager` controller slots (`GameplayTileSwipeController`, `GameplayTileRadialMenuController`, `GameplayCursorController`), `SourceMouse` vs. `SourceTouchScreen` routing, `CameraGameplayController` Euler/trackball modes, and extracted iOS 1.3.0 / Mac 1.2.1 tuning constants.

### 4. Android touch controls must work as they did on iOS (CORE ENGINE DONE 2026-12-28)

- Implemented portable C++20 iOS-style multi-touch and desktop camera/input controller in `src/touch.cpp` (declared in `src/board.h`), compiled identically into host `board.dll`/`.so` and ARM64 Android `libccrboard.so` (both Mac-alone and iOS-alone).
- Handles 1-finger tile swipe (with camera-relative `ccr_dir_for_screen_vector` and live preview arrow), 1-finger tap-to-remove, 1-finger off-tile drag with `m_falloffTime = 1.0 s` momentum damping, 2-finger drag + pinch-zoom (cancelling any active tile swipe), 3-finger/cancelled abort, DPI-scaled mm thresholds, `ccr_input_back`, and `ccr_input_desktop` (clean stop + zoom clamp).
- Verified with `tests/test_touch.py` (including end-to-end swipe-to-win on both Mac-alone and iOS-alone `boards.zip` + live rendered screenshots) and `tools/play_portable.py`. Still needs native Android GLES/ANativeWindow shell, audio, menus, storage, LAN, and signed APK, plus final on-device feel check when authorized.

## Multiplayer gaps

- LAN, ONLINE, PASTE and the new messages are English only. The rest of the page follows the chosen language.
- Players whose provider shares one address between homes cannot host directly (use `ccr-universe-server` on a host with an open port instead).
- Traffic is not encrypted.
- `TMP_Text.set_fontMaterial` logs an exception when a match starts. It appears in logs from before this work too, and has no visible effect.

(Fixed: D-pad navigation now drives `Axis 1`/`Axis 2` in `src/plugins.cpp`, unexpected host drops send `CloseCode.LobbyKilled` (4000) and show a "Host left" banner, and custom player names are supported via `CCR_PLAYER_NAME` or `player_name.txt`.)

## Known differences and open questions

- iCloud always reports "not signed in", so saves are local: `%USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe`. The current save contains test progress (level 1 done). There was no save before this work.
- The log warns that `Hidden/PostProcessing/FinalPass` and `Uber` have a pass with "no vertex shader". The Mac data contains the same empty passes, so this is probably harmless, but it is unproven.
- The 12 post-processing compute shaders are not converted and the engine is told compute is unsupported. No active effect found in the game's profiles needs them (ambient occlusion uses the non-compute mode; the only colour-grading profile is inactive).
- The Controls page matches the Mac bindings used by Re-United.
- Earlier in development an access violation was seen inside `_Unwind_Resume` when an exception escaped into engine frames. The trigger was fixed; that path was not investigated.

## Pitfalls already paid for

- A `bool` returned by recompiled code is only valid in the low 8 bits. Testing the whole register caused the first boot crash.
- Unwind info must be version 2; version 1 silently skips catch handlers.
- The recompiled code has no stack probes, so each thread's stack is committed up front (`rt_prestack`).
- Vertex outputs and pixel inputs link by register in D3D11 and by name in Metal, so `shaderconv.py` gives both stages of a pass the same `Link` struct.
- RVA = Mac address + 0x1000. Addresses differ between 1.2.1 and 1.3.0: `src/game_addr.h` and `tools/recomp.py` choose them by version.
- Keep the bundle folder name `osx`; it is a string in the game code.

## DRM

The Mac build's Apple Arcade subscription check (`DoRegisterAppWithFairPlay` in `FPBundleWrapper`) was already patched out in the supplied `GameAssembly.dylib`: its managed caller at 0x42db40 begins with `ret`. That function is carried over as it was, and the Apple plugin is not present on Windows.

The supplied Mac 1.3.0 copy also has one byte changed to turn the check off. **The port ignores the Apple Arcade check whichever game files are given, including an unmodified copy.** The game left Apple Arcade in September 2022, so the check can no longer succeed, and this port is for archival. The player's original file is never changed for this.

## Repository

Only our own code is committed. `Original Game Files/`, `work/`, `build/` and `gen/` are ignored because they hold SEGA's or Unity's files, or output made from them. The built game is for personal use and must not be redistributed. Commits and PRs carry no AI attribution (owner's rule).

## Next steps

First: the [order of work](#order-of-work) in the checkpoint. The lists below are older and come after it.

### Multiplayer and ports

1. Play between two physical PCs, first on one network, then over the internet with a real router. See [the multiplayer guide](docs/multiplayer.md).
2. Decide whether to close any of the [multiplayer gaps](#multiplayer-gaps). The D-pad and the missing message when the host quits are the small ones.
3. Run setup from the current ZIP in a clean folder.
4. Continue with additional [cut-level](docs/cut-levels.md) prototypes and the Android shell around `libccrboard.so` ([roadmap](docs/roadmap.md)).

### Other work

1. Play hands-on with physical mouse/keyboard and a physical XInput controller.
2. Play further through Story Mode across all worlds, watching `player.log` and `runtime.log` for any edge-case exceptions or missing imports.
3. Test launcher setup in the actual third-party apps on fresh Windows installations.
