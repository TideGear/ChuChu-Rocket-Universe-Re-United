# Hosting Cross-Platform Multiplayer

Every edition of *ChuChu Rocket! Universe Re-United* (Windows, Linux, macOS, Android, and iOS) speaks the same HTTP + WebSocket lockstep protocol and shares a single canonical rules hash over the 21 multiplayer maps, bonuses, and gameplay rules (`fields[0..2]` of `game_definitions.bytes`, ignoring unused edition-specific cloud regions).

All five platforms share the same C++20 server core (`src/multiplayer.cpp`, Winsock2 + POSIX) with self-contained SHA-1/SHA-256/HMAC-SHA256, UPnP + NAT-PMP port mapping, connection/IP/room limits, and `BattleScores` cross-platform desync logging.

## 1. Host from inside the game (same Wi-Fi LAN)

Open **Multiplayer** and create a lobby. The embedded server runs in-process on Windows, Linux (Wine/Proton), macOS, Android, and iOS with no separate server program required:

- Discovery runs over **UDP 27890**; friends on the same Wi-Fi/LAN simply enter your 4-letter room code in the Join screen.
- On **Windows / Linux**, you can also switch the lobby to **ONLINE** (TCP **27891**, automatic UPnP/NAT-PMP port opening) and send the invite code via **Share** / **Paste**.

## 2. Host 24/7 with `ccr-universe-server` (LAN or Internet / CGNAT)

`ccr-universe-server` is a standalone headless binary for Windows, Linux, and macOS (built automatically by GitHub Actions CI). Like *ChuChu Rocket! Re-Nyastered*'s `ccr-server`, it solves both host-disconnects and players behind carrier-grade NAT (CGNAT).

Supply your own `game_definitions.bytes` locally (`StreamingAssets/Game Definitions/game_definitions.bytes` on Mac/Windows, or `Data/Raw/Game Definitions/game_definitions.bytes` on iOS; Mac `1.2.1` and iOS `1.3.0` both produce the exact same canonical rules tag):

```bash
./ccr-universe-server --defs /path/to/game_definitions.bytes --port 27890
```

| Option | Purpose | Default |
|---|---|---|
| `--defs <path>` | Path to `game_definitions.bytes` | checks `./` and `work/game/...` |
| `--port <N>` | TCP port for HTTP + WebSocket | `27890` |
| `--public-url <url>` | Public `host[:port]` advertised to clients | inferred from HTTP `Host:` header |
| `--max-rooms <N>` | Max concurrent lobbies | `32` |
| `--max-clients <N>` | Max concurrent connections | `128` |
| `--per-ip <N>` | Max concurrent connections per IPv4 | `8` |
| `--seconds <N>` | Override round duration in seconds | from game definitions |
| `--run-seconds <N>` | Stop automatically after N seconds | runs until Ctrl+C |
| `--open-port` | Try UPnP / NAT-PMP TCP port mapping | off |
| `--local-only` | Bind `127.0.0.1` only (testing) | off |
| `--no-lan-broadcast` | Disable UDP 27890 LAN discovery replies | enabled |
| `--quiet` | Suppress routine log lines | off |

### Connecting clients to a dedicated server

- **Windows & Android (in-game, recommended):** open **Multiplayer**, tap **SERVER**, enter `host` or `host:port` (default port `27890`), and tap **Save**. The address persists across restarts in `multiplayer_server.txt` beside your save. Tap **Clear Server** anytime to switch immediately back to built-in LAN / Online P2P.
- **Windows (env override):** set `CCR_LAN=<server-ip>` before launching (or `CCR_LAN=host:port` if using a custom port).
- **Linux:** `bash tools/play_linux.sh --lan <server-ip>`
- **macOS:** `CCR_LAN=<server-ip> open "Chu Chu Rocket Universe Re-United.app"` (runtime `mmap` interpose overrides the gatekeeper URL in memory; or pass `--lan-host http://<host>:<port>` to `tools/patch_macos.py`). Also supports `CCR_INVITE=<invite-code>` when using embedded mode to pre-register an online invite from a Windows/Linux host.
- **Android (build-time option):** pass `--lan-host http://<host>:<port>` when building with `tools/build_android_relink.py` (default `http://127.0.0.1:27890` uses the embedded in-process server and allows live switching via the in-game **SERVER** button).
- **iOS:** pass `--lan-host http://<host>:<port>` when staging with `tools/patch_ios.py` (default `http://127.0.0.1:27890` uses the embedded in-process server). Also supports `CCR_INVITE=<invite-code>` when using embedded mode.

- **Credit:** the offensive-word list is based on the [List of Dirty, Naughty, Obscene, and Otherwise Bad Words](https://github.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words), used under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

### Running on Linux (`systemd`)

```ini
[Unit]
Description=ChuChu Rocket! Universe Re-United Server
After=network-online.target
Wants=network-online.target

[Service]
ExecStart=/opt/ccr-universe/ccr-universe-server --defs /opt/ccr-universe/game_definitions.bytes --port 27890
Restart=on-failure
DynamicUser=yes
ProtectSystem=strict
ProtectHome=yes
NoNewPrivileges=yes

[Install]
WantedBy=multi-user.target
```

Forward **TCP 27890** (and allow it in the server's firewall). Note: traffic is plain HTTP/WebSocket, not TLS-encrypted.

### Cross-platform desync detection

Because the game runs deterministic lockstep across x86-64 (`1.2.1`) and ARM64 (`1.3.0`), the server compares every human client's reported `BattleScores` at the end of each round and logs `DESYNC` with both team score maps if any client disagrees with the host.
