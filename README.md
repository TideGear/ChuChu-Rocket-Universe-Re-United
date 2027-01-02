# ChuChu Rocket! Universe Re-United

A Windows x64 port that builds locally from your own Mac copy of the game. This project ships the porting tools and launcher. You supply the game.

**This is a fully human-driven, AI-powered port of ChuChu Rocket! Universe.** I direct the project and set the standard for accepting changes. AI assists with reverse engineering, implementation, testing and documentation.

## Which copy of the game do you need?

**Use version 1.3.0 if you have it.** It is the final version of the game and the best way to play. Version 1.2.1 is worth adding for one thing: 271 unfinished levels that SEGA removed before 1.3.0.

| You want to play on | Main copy | For the cut levels, also add |
|---|---|---|
| Windows | **Mac 1.3.0** (Mac 1.2.1 also works by itself) | Mac 1.2.1 |
| Android, iPhone, iPad | **iOS 1.3.0** | Mac 1.2.1 |
| Linux, Mac | **Mac 1.2.1** (1.3.0 is not supported there yet) | Nothing, it has them |

**Still in development:** Mac 1.3.0 support is not in a release yet, and setup cannot add the cut levels to 1.3.0 yet. Until then, the cut levels need a build made from Mac 1.2.1.

The 1.2.1 copy is always optional when you have 1.3.0. If setup finds both, it builds 1.3.0. Cut levels are kept apart from your normal game and saves, and some may not load or may crash. [See the level guide and duplicate list](docs/cut-levels.md).

**Compatibility depends on the files inside your copy.** The sample Mac executable had already been modified before this project received it. Other copies may fail the compatibility check. To check your own `.app`, `.dmg` or `.ipa` locally, run `py -3.12 tools/build.py <target> "path to your copy" --check` (`windows`, `macos`, `linux`, `android`, `ios`). Windows x64 (from Mac 1.3.0 or 1.2.1) and native Android ARM64 relink (from iOS 1.3.0, verified on ARM64 Android 11 hardware at 60 fps including cross-platform Windows ↔ Android LAN, dedicated server, and internet P2P) are playable; macOS and iOS native patchers stage patched bundles ready to compile/sign on a Mac or pack with CI binaries; Linux x64 launches the Windows x64 build via Wine/Proton + DXVK (`tools/play_linux.sh`). See [the platform roadmap](docs/roadmap.md).

## Start on Windows

You only need your own copy of the game, an internet connection for the first build, and a writable folder with about 4 GB free. `ReUnited.exe` uses Python 3.12, Git for Windows and 7-Zip if they are installed, and otherwise downloads portable copies (about 95 MB) into `work/tools`. Nothing is installed on your PC. The first build also downloads about 270 MB of build tools for version 1.3.0, or 830 MB for 1.2.1, plus Python dependencies, and deletes the installers once they are unpacked.

To build from a source checkout instead, install Python 3.12 with the Windows py launcher first.

- **On-device Android Builder (`ReUnited-Android-Builder.apk`)** — Download from Releases, install on your ARM64 Android 8+ device, pick your iOS 1.3.0 `.ipa`, and let it build and install the full native 60 fps APK directly on-device (no PC required; downloads the Unity `2020.3.12f1` Android player once from Unity's servers and caches it).
- **Native Android relink (desktop, from iOS 1.3.0)** — Run `py -3.12 tools/build.py android "path\to\iOS.ipa" --relink` to produce a signed 16 KB-aligned Unity `2020.3.12f1` ARM64 APK (`work/android_relink/ReUnited-Android-Real.apk`, hardware-verified on Android 11 ARM64; never auto-installed).
- **Native macOS / iOS staging (with optional CI binaries)** — Run `py -3.12 tools/build.py macos "path\to\Mac.app"` or `tools/build.py ios "path\to\iOS.ipa"`. `.github/workflows/ci.yml` builds unsigned `libReUnitedMac.dylib` and `ReUnitediOS.framework` (plus Android/Windows/Linux companion builds) without any game files; pass `--dylib <path>` on macOS, or `--framework <path> --pack-ipa` on iOS to pack an unsigned `.ipa` directly on Windows for sideloading with your own Apple ID (Xcode, Sideloadly, AltStore, or SideStore). Alternatively, compile on a Mac with `src/macos/build_macos.sh` / `src/ios/build_ios.sh`.
- **Linux x64** — Copy the built Windows `work/game/` directory to Linux and launch with `bash tools/play_linux.sh` (Unity `2018.4.7f1` has no native Linux IL2CPP player; uses Wine/Proton + DXVK).
- **Release ZIP** — Extract the ZIP, place your Mac .dmg or .app beside ReUnited.exe and run it. If you have both versions, place both there. With no copy present it asks for one. To update, close the game and extract the new ZIP over the same folder. The next start builds the game again, which takes a minute or two and leaves your saves alone.
- **Source checkout** — Run `py -3.12 tools/build.py windows "D:\Games\My Copy.app"` or pass the path to your Mac DMG. Run `Play.cmd` to play. The game itself is in `work/game`.
- **RecompLauncher and Quiver** — Select your Mac DMG or .app directory in setup. The package includes the setup manifest. Press Play to start the game.
- **Decomp Buddy** — Use the Windows ZIP and first-run setup above. This project builds on the player's computer.

## Controls and play

Re-United uses the original Mac controls, matching the in-game Controls page: left-drag on a tile to place an arrow (click to remove it), left-drag off the board / right-drag / **W A S D** or **arrow keys** to rotate the camera, and scroll wheel or **- / =** to zoom where the board permits. XInput controllers map to the Mac gamepad layout (right stick rotates the view).

All 37 of the game's achievements work offline. A banner appears when you unlock one, and **Settings > Achievements** lists them all. This is the same on Windows, Android, iPhone/iPad and Mac (the iPhone/iPad and Mac versions have not been run on Apple hardware yet). They are stored in `achievements.json` beside your save (on Android in the `CCRUR` folder on the device's storage, if you allow it at the first start), or on a Mac in `~/Library/Application Support/ChuChu Rocket Universe Re-United`, and progress already in your save is credited the next time you start the game.

Choose **Multiplayer** in the game. Up to four players, each with their own installation, plus CPU opponents for empty seats. On the same network, friends type your four-letter code. For friends elsewhere, switch the lobby to **ONLINE**, press **Share**, and send them the copied invite; they can tap **PASTE** or tap the invite box to type it manually (dashes optional). To connect to a dedicated `ccr-universe-server`, tap **SERVER** (saved automatically; tap **Clear Server** anytime to switch live back to built-in LAN / Online P2P). Tap **SET NAME** beside Customize to pick your display name in-game (with built-in profanity filtering).

## Building a release

After setup, run `work\venv\Scripts\python.exe tools/package.py`. Distribute only the allowlisted tools ZIP under `build/`. Keep original media, generated game code, extracted data, saves and the entire playable installation private. A tools-only release does not establish permission to distribute third-party material.

See [multiplayer](docs/multiplayer.md), [dedicated hosting](docs/hosting.md), and the [platform roadmap](docs/roadmap.md). Cross-platform LAN and dedicated `ccr-universe-server` play share the same Winsock2/POSIX server core (`src/multiplayer.cpp`) and canonical Mac `1.2.1` <-> iOS `1.3.0` rules tag across Windows, Linux, macOS, Android, and iOS.
