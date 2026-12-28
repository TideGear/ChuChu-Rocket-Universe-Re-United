# ChuChu Rocket! Universe Re-United

A Windows x64 port that builds locally from your own Mac 1.2.1 game. This project ships the porting tools and launcher. You supply the game.

**The tested Mac edition has 271 extra cut-level bundles absent from the tested iOS edition.** Choose **Cut levels** in the launcher or open **CutLevels.cmd** after setup. Originals and experimental repairs are separate from normal play. Some unfinished levels may fail to load or crash. [See the level guide and duplicate list](docs/cut-levels.md).

**Compatibility depends on the files inside your copy.** The sample Mac executable had already been modified before this project received it. Other 1.2.1 binaries may fail the compatibility check. To check your own .app, .dmg or .ipa locally, run `py -3.12 tools/source.py "path to your copy"`. Only Windows x64 from matching Mac files is playable. Both tested editions supply multiplayer rules and experimental Android tile data. No playable Android APK is available.

## Start on Windows

Install Git for Windows, 7-Zip, Python 3.12 with the Windows py launcher and Tk, and the x64 .NET 6 runtime for Il2CppDumper. Use a writable folder with about 6 GB free. The first build downloads about 850 MB of tools plus Python dependencies.

- **Release ZIP** — Extract the ZIP, place one .dmg or Mac .app beside ReUnited.exe and run it. With no copy present it opens a DMG picker.
- **Source checkout** — Run `py -3.12 tools/build.py windows "D:\Games\My Copy.app"` or pass the path to your Mac DMG. Run `Play.cmd` to play. The game itself is in `work/game`.
- **RecompLauncher and Quiver** — Select your Mac DMG or .app directory in setup. The package includes the setup manifest. Press Play to start the game.
- **Decomp Buddy** — Use the Windows ZIP and first-run setup above. This project builds on the player's computer.

## Controls and play

Hover the mouse over a tile and press **W A S D** or an **arrow key** to place an arrow relative to the camera. **Q / E** rotate the view. Hold **Shift** with the direction keys for camera movement. The scroll wheel and **- / =** zoom where the board permits. The in-game Controls page still shows the Mac bindings.

All 37 of the game's achievements work offline. A banner appears when you unlock one, and **Settings > Achievements** lists them all. They are stored in `achievements.json` beside your save, and progress already in your save is credited the next time you start the game.

Choose **Multiplayer** in the game. Up to four players, each with their own installation, plus CPU opponents for empty seats. On the same network, friends type your four-letter code. For friends elsewhere, switch the lobby to **ONLINE**, press Share and send them the copied invite. They press **PASTE**.

## Building a release

After setup, run `work\venv\Scripts\python.exe tools/package.py`. Distribute only the allowlisted tools ZIP under `build/`. Keep original media, generated game code, extracted data, saves and the entire playable installation private. A tools-only release does not establish permission to distribute third-party material.

See [multiplayer](docs/multiplayer.md) and the [platform roadmap](docs/roadmap.md).
