# iOS Portable Shell

Build and sign on a Mac with Xcode using **either** a Mac 1.2.1 copy or an iOS 1.3.0 copy (exported locally into `boards.zip` containing `manifest.json` and `.board` files):

1. Export boards on any machine:
   - `python3 tools/build.py android "path/to/My Copy.app" --boards` or
   - `python3 tools/build.py android "path/to/My Copy.ipa" --boards`
2. On macOS in Xcode, create an iOS App target (Swift, UIKit, Deployment Target iOS 13+).
3. Add `src/board.cpp`, `src/touch.cpp`, `src/portable_lan.cpp`, `ios/AppDelegate.swift`, and `ios/MainViewController.swift` to the target.
4. Set **Objective-C Bridging Header** to `ios/CcrBridgingHeader.h` and **C++ Language Dialect** to `C++20`.
5. Unzip `boards.zip` into a folder named `boards` and add it as a folder reference (blue icon) in **Copy Bundle Resources**.
6. Configure your Apple Developer signing team in Xcode and build for simulator or device.

Never commit or distribute extracted `boards/` files or signed IPAs.
