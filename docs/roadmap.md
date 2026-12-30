# Build matrix and next milestones

Use one owner's copy. Option 1 (native binary relinking / native patching per architecture, closest to the original game with full visuals, audio, and UI) is the path for every platform.

| Target | Option 1 path (native game engine) | Source copy | Current status |
|---|---|---|---|
| Windows x64 | Static relink of Mac 1.2.1 `GameAssembly.dylib` -> `GameAssembly.dll` inside Unity `2018.4.7f1` Windows player (`work/game/`) | Mac 1.2.1 `.app` / `.dmg` | Playable at native 3840x2160, original Mac controls, UFO roulette fixed, achievements, in-game LAN/online multiplayer, cut levels |
| Android ARM64 | Static relink of iOS 1.3.0 `UnityFramework` -> `libil2cpp.so` + `libccr_android_rt.so` inside Unity `2020.3.12f1` Android player (desktop `work/android_relink/ReUnited-Android-Real.apk` **or** on-device `ReUnited-Android-Builder.apk`) | iOS 1.3.0 `.ipa` / `.app` | Signed 16 KB-aligned APK built (v2+v3); 225/225 `il2cpp_*`, 2,164/2,164 `glslc`-validated GLES3 shader stages, 99 PVRTC->ASTC textures, offline `achievements.json`, and embedded multiplayer verified. Host-verified; hardware-verified on Android 11 ARM64 at 60 fps, including cross-platform Windows ↔ Android LAN, dedicated server, and internet P2P |
| macOS | Native `.app` patcher (`tools/patch_macos.py`) + `x86_64` companion dylib (`src/macos/reunited_mac.cpp`, `src/macos/build_macos.sh`) | Mac 1.2.1 `.app` / `.dmg` | Staged and host-verified (`work/macos/`); preserves native Metal & Mac controls (Intel + Apple Silicon via Rosetta 2). Adds LAN / ONLINE, SERVER, SET NAME and local achievements in the game (not yet run on a Mac). Pre-built `libReUnitedMac.dylib` available from CI / Releases (or compile locally on a Mac); requires ad-hoc `codesign` on macOS |
| iOS | Native `.ipa`/`.app` patcher (`tools/patch_ios.py`) + ARM64 companion framework (`src/ios/reunited_ios.cpp`, `src/ios/build_ios.sh`) | iOS 1.3.0 `.ipa` / `.app` | Staged and host-verified (`work/ios/`); preserves native Metal & iOS touch controls. Adds LAN / ONLINE, SERVER, SET NAME and local achievements in the game (not yet run on an iPhone or iPad). Pre-built `ReUnitediOS.framework` available from CI / Releases to pack an unsigned `.ipa` on Windows (or compile on a Mac/Xcode); sideload-sign with your own Apple ID |
| Linux x64 | Runs the Windows x64 Re-United build (`work/game/ChuChu.exe`) via Proton or Wine + DXVK (`tools/play_linux.sh`) | Mac 1.2.1 `.app` / `.dmg` | Helper script ready; Unity `2018.4.7f1` has no native Linux IL2CPP player (Linux IL2CPP was introduced in Unity `2019.3`) |

The Python server accepts the tested rules from either source independently of the client. Use `py -3.12 tools/build.py TARGET "path to copy" --check` with `windows`, `macos`, `linux`, `android`, or `ios`. All 5 targets pass `--check` with their matching source copy.

## CLI quick reference

```bat
python tools/build.py windows "D:\Games\Chu Chu Rocket Universe.app"
python tools/build.py macos   "D:\Games\Chu Chu Rocket Universe.app"
python tools/build.py linux   "D:\Games\Chu Chu Rocket Universe.app" --check
python tools/build.py android "D:\Games\ChuChu_1.3.0.ipa" --relink
python tools/build.py ios     "D:\Games\ChuChu_1.3.0.ipa"
```

- **macOS (on a Mac):** after staging with `tools/patch_macos.py`, compile `libReUnitedMac.dylib` and ad-hoc sign with `bash src/macos/build_macos.sh "work/macos/Chu Chu Rocket Universe Re-United.app"`. Supports `CCR_LAN=<host>` at runtime.
- **iOS (on a Mac with Xcode):** after staging with `tools/patch_ios.py`, compile `ReUnitediOS.framework` and repack the unsigned IPA with `bash src/ios/build_ios.sh "work/ios/Payload/ChuChu.app"`, then re-sign with your own Apple Developer certificate and provisioning profile.
- **Linux x64:** copy the built Windows `work/game/` folder to Linux and run `bash tools/play_linux.sh [--windowed] [--lan <host>] [--proton <path>]`.

## Support other copies

Inspect the actual files with `tools/source.py`. The app name, archive name, and outer archive hash do not determine compatibility. The server compares the map packs, bonuses, and rules, ignoring cloud regions. The Windows build checks Mac code/metadata digests, Unity `2018.4.7f1` data version, rules, and required files. The native Android/iOS paths check the tested iOS 1.3.0 `UnityFramework` SHA-256 and Unity `2020.3.12f1` marker. Never apply fixed addresses to an unknown image. Keep media and extracted content out of issues, commits, and releases.

## Native Android relink (`tools/build_android_relink.py`)

From the tested iOS 1.3.0 `.ipa` or `.app`:
- Downloads/verifies Unity `2020.3.12f1` Android Support player (`tools/unity_android.py`, pure-Python NSIS64 extractor).
- Statically relinks ARM64 Mach-O `UnityFramework` into `libil2cpp.so` (`tools/recomp_ios_android.py`, 64 KB `PT_LOAD`, zero `TEXTREL`, 232 `il2cpp_*` exports, 71,989 DWARF `.eh_frame` FDEs, 87 branch patches).
- Compiles Darwin->Bionic + iOS-plugin companion runtime `libccr_android_rt.so` (`src/android_rt/`).
- Translates all 308 non-builtin iOS Metal shaders to Android GLES3 (`tools/blob2020.py`, `tools/msl2glsl.py`; 2,164/2,164 unique GLSL stages pass NDK `glslc.exe`), replaces `unity default resources` with Android's matching 6 GLES3 shaders (314 total), and converts all 99 PVRTC textures to bottom-up `RGBA32` (`tools/convert_ios_android.py`).
- Packages, 16 KB-aligns (`zipalign -P 16 4`), and signs (`apksigner` v2+v3) `work/android_relink/ReUnited-Android-Real.apk`. No device installation is performed by the build scripts.

- Shows the Apple Arcade intro with Android's own video player (`IntroVideo.java`), choosing a size the device can decode, and takes the first language and the legal text's region from the device.

- Keeps saves, achievements and the name and server files in a `CCRUR` folder at the top of the device's storage (`SaveFolder.java`). The first start asks for Android's file access and copies existing saves there without removing the originals. Without access, everything stays in the app's private storage. Access can also be given later in Android's settings.
- Opens Multiplayer without SEGA's "Use of Data" page, hides the Game Center button and blanks the iCloud note in Load Game, because those services are gone. iPhone and iPad get the same three changes. Mac and Windows only had the "Use of Data" page.

## In-game additions on iPhone, iPad and Mac

`src/apple/rt_apple.cpp` runs the same menus and achievements code as Android (`src/android_rt/rt_mp_ui.cpp`, `rt_ach_ui.cpp`, `rt_profile.cpp`) inside the native game. A local profile replaces Game Center, which a self-signed copy cannot use. `tools/apple_hooks.py` writes the few branches this needs into the staged game before it is signed: 15 in iOS 1.3.0 and 1 in Mac 1.2.1. With any other version of the game, or a companion library built before 2026-12-30, the game runs as before without these additions.

## GitHub Actions CI (pre-built companion binaries)

`.github/workflows/ci.yml` compiles all zero-game-file Re-United companion runtimes and tools across hosted GitHub runners (no game files, assets, `.dmg`, or `.ipa` are ever committed or uploaded):

- **`apple` (`macos-latest`):** compiles `libReUnitedMac.dylib` (`x86_64`, with embedded `src/multiplayer.cpp` and `CCR_INVITE`), `ReUnitediOS.framework` (`arm64` `iphoneos`, with embedded `src/multiplayer.cpp` and `CCR_INVITE`), and standalone `ccr-universe-server`. Uploads `reunited-macos-dylib`, `reunited-ios-framework`, and `reunited-server-macos`.
- **`android` (`ubuntu-latest`):** compiles 16 KB-aligned `libccr_android_rt.so` (with embedded `src/multiplayer.cpp`, offline `achievements.json`, and JNI `nativeInitReUnited`), checking `LOAD` alignment, zero `TEXTREL`, and JNI export. Uploads `reunited-android-arm64-rt`.
- **`windows` (`windows-latest`):** builds standalone `ccr-universe-server.exe`, packages tools-only `ReUnited-windows-x64.zip` (`tools/package.py`), runs `py_compile`, and runs `tests/test_ci_host.py`. Uploads `reunited-windows-tools` and `reunited-server-windows`.
- **`linux-checks` (`ubuntu-latest`):** builds standalone `ccr-universe-server`, runs `bash -n` on shell scripts, `py_compile`, and `tests/test_ci_host.py`. Uploads `reunited-server-linux`.

See [docs/hosting.md](hosting.md) for cross-platform LAN hosting, standalone `ccr-universe-server` (Windows/Linux/macOS, solves CGNAT and host disconnects), UPnP + NAT-PMP, canonical Mac `1.2.1` <-> iOS `1.3.0` rules tags, and `BattleScores` desync logging.

Using downloaded CI artifacts locally (no Mac or compiler required for packaging):

```bat
python tools/build.py macos "D:\Games\Chu Chu Rocket Universe.app" --dylib "path\to\libReUnitedMac.dylib"
python tools/build.py ios   "D:\Games\ChuChu_1.3.0.ipa" --framework "path\to\ReUnitediOS.framework" --pack-ipa
```

You can also place downloaded binaries at `work/ci/libReUnitedMac.dylib` or `work/ci/ReUnitediOS.framework/` to be picked up automatically. On macOS, run `codesign --force --deep --sign - "<staged.app>"`. On iOS, sideload-sign the generated unsigned `work/ios/ReUnited-iOS-Native.ipa` with your own Apple ID (Xcode, Sideloadly, AltStore, or SideStore).
