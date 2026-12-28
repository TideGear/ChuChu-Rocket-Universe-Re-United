# Build matrix and next milestones

Use one owner's copy. A Mac owner should never need to obtain an IPA to target Android. The iOS path should also stand alone. Each cell below describes what this project can produce today, independently of whether an original app still works.

| Target | Mac 1.2.1 input | iOS 1.3.0 input | Next client milestone |
|---|---|---|---|
| Windows x64 | Playable on the tested layout | Server rules only | Support another verified binary profile and a portable gameplay implementation |
| macOS | Inspection only | Inspection only | Integrate local networking and saves with a compatible Mac runtime and test on hardware |
| Linux | Inspection only | Inspection only | Implement ELF, platform services, controller support and graphics conversion |
| Android ARM64 | Full `CCR2` boards, 3D renderer, touch picker & verified movement sim | Full `CCR2` boards, 3D renderer, touch picker & verified movement sim | Add Android GLES/ANativeWindow shell, audio, menus, LAN & signed APK |
| iOS | Inspection only | Inspection only | Build and sign a compatible application on a Mac and test on hardware |

The Python server accepts the tested rules from either source independently of the client. Use `py -3.12 tools/build.py TARGET "path to copy" --check` with `windows`, `macos`, `linux`, `android` or `ios`. An unavailable client returns status 2 even if some components work. Only the Windows target currently builds a playable game.

## Support other copies

Inspect the actual files with `tools/source.py`. The app name, archive name and outer archive hash do not determine compatibility. The server compares the map packs, bonuses and rules, ignoring cloud regions. The Windows build checks the code and metadata digests, Unity data version, rules and required files. The supplied Mac binary was already modified. Other copies carrying the same version number can differ. Never apply fixed addresses to an unknown image. Record the reported versions and hashes, verify a separate profile against that owner's local copy and run the runtime, shader, input and multiplayer tests before enabling it. Keep media and extracted content out of issues, commits and releases.

## Native Android development

Install Python 3.12 with this project's requirements and an Android NDK. Set `ANDROID_NDK_HOME` if needed. Use either command independently from an environment with UnityPy installed.

```bat
python tools/build.py android "D:\Games\My Copy.app" --boards
python tools/build.py android "D:\Games\My Copy.ipa" --boards
```

A Mac DMG also works with 7-Zip. The command reads local Unity bundles (`level_definitions`, `metagamedata`, and `definition_assets` from that single copy alone) and produces `work/android/<platform>/boards.zip` and `libccrboard.so`. The archive is private game data. The `"CCR2"` format and native C++ library (`src/board.cpp`) expose tiles, fences, bridges, Odin-serialized entities, spawner instructions, projectile paths, level conditions, arrow inventory, boss settings, and camera settings, plus a 3D depth-buffered board renderer (`ccr_render_board`), touch tile picker (`ccr_pick_tile`), and deterministic movement simulator (`ccr_sim_*`). Its target is ARM64 Android API 26. The host validation in `tests/test_boards.py` compiles the same source into a Windows DLL, checks all 710 Mac/iOS boards, renders and touch-picks boards independently per edition, and verifies step-by-step movement parity against headless Windows `GameAssembly.dll`. No device or installation is involved.

The Mac binary contains x64 instructions. The current Windows relinker retains them, so changing the output file format cannot make them run on an ARM64 phone. The iOS UnityFramework contains ARM64 instructions but is tied to the Apple runtime and a different Unity and IL2CPP version. The shared portable C++ runtime in `src/board.cpp` accepts `"CCR2"` data from either edition independently. Next wrap `libccrboard.so` in an Android NativeActivity/GLES shell with touch controls, audio, menus, storage and LAN sessions, then package and test a signed APK. There is no APK yet. Do not silently substitute another edition's files for missing levels.
