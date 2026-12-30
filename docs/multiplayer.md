# Multiplayer

Everything is set up inside the game. Start it normally and choose **Multiplayer**. Up to four people can play, each on their own device with their own installation. CPU players can fill the empty seats. There is no split-screen mode.

## On the same network (LAN)

1. One player chooses **Create a Game** and leaves the switch on **LAN**.
2. The others type the four letters and press **Join**. There is no address to enter.

Without a dedicated server, **Quick Match** only looks for another Quick Match game on your local network (or starts one with CPU players). It does not matchmake with strangers online.

## Over the internet (direct P2P)

1. The host chooses **Create a Game** and sets the switch to **ONLINE**. The game asks the router to open TCP port 27891 via UPnP / NAT-PMP.
2. When it says "You are online", the host presses the **Share** button beside the code. This copies an invite (and shows it across two lines on screen). Send it in any chat.
3. Guests switch to **ONLINE** and tap **PASTE**, or tap the invite box to type the code manually (dashes are optional).

The four letters alone are not enough online. The invite also holds the host's internet address and a random key, so send it only to people you want in the game. It stops working when the host switches back to LAN or everyone leaves the lobby.

## Dedicated server (in-game `SERVER` button)

To play through a self-hosted `ccr-universe-server` (for 24/7 lobbies, players behind CGNAT, or online Quick Match):

1. Tap **SERVER** on the Multiplayer screen (available on both Windows and Android).
2. Enter the server IP or hostname (default port `27890`) and tap **Save**. The address is persisted automatically in `multiplayer_server.txt` beside your save.
3. Everyone connected to the same server can create/join using 4-letter room codes or use **Quick Match**.
4. Tap **SERVER** → **Clear Server** at any time to switch immediately back to built-in LAN / Online P2P — no restart required.

## If friends cannot join

| Problem | What to do |
|---|---|
| Windows asks about network access the first time you host | Allow it. The host needs this, guests do not. |
| "One more step" | The router does not open ports by itself (UPnP is off or missing). Forward TCP port 27891 to the host PC in the router's settings, then press Share. |
| "Friends can't reach you" | The internet provider shares one address between several homes. Let another player host. |
| "That game code was incorrect" on the same network | Check that both PCs are on the same network, that guest Wi-Fi is not separating them and that Windows treats the network as private. |
| "Cannot join this game currently" | The match has already started, the host left, or the two game copies have different rules. |

If the host quits the game unexpectedly, guests receive a "Host left" notice and return to the join screen.

## Custom player name

Tap **SET NAME** (or **NAME: ...**) under the Customize card on the Multiplayer screen (Windows and Android) to set your display name (up to 24 characters). It is saved in `player_name.txt` beside your save and filtered with an open-source profanity filter (LDNOOBW) on both the client and server. Generated 4-letter room codes are filtered as well.

As an alternative for headless/scripted setups, you can still:

- Create a text file named `player_name.txt` in your save directory (`%USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe\` on Windows, or the `CCRUR` folder on Android if you allowed it, otherwise the app's private `files/`) containing the name, or
- Set the `CCR_PLAYER_NAME` environment variable before launching.

- **Credit:** the offensive-word list is based on the [List of Dirty, Naughty, Obscene, and Otherwise Bad Words](https://github.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words), used under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

## Privacy and safety

- No account and no central server. The host's PC runs the lobby.
- Port 27890 is open only while you have a lobby and accepts only private network addresses. Port 27891 is open only while the switch is on ONLINE. The router entry is removed when you leave and expires by itself within an hour if the game stops unexpectedly, unless the router supports only permanent entries.
- Online guests must prove they hold the key before the host reads anything else from them.
- Game traffic is not encrypted. It contains arrows, scores and the names above.
- If the router cannot report the internet address, the game asks a public address service (stun.cloudflare.com). This happens only after you choose ONLINE.

## How it works

`src/multiplayer.cpp` is the lobby server and runs on one thread inside the game. The game's own network code talks to it on a loopback port. Joining a friend's lobby connects your copy to theirs and passes the traffic through. `src/multiplayer_ui.cpp` adds the switch, Share and Paste from copies of the game's own buttons on Windows; `src/android_rt/rt_mp_ui.cpp` does so on Android, iPhone, iPad and Mac. The host's copy combines everyone's commands into frame updates and schedules bonuses with the owner's rules. Each copy runs the simulation.

`tests/test_multiplayer.py` runs this network layer without the game, on loopback, against a simulated router. The Python server (`tools/lan_server.py`) remains for the cut-level previews. Setting `CCR_LAN` to an address makes the game use such a server and hides the additions.

## Verified

- **Two-device cross-platform (Windows x64 Mac 1.2.1 build ↔ ARM64 Android 11 Fire tablet iOS 1.3.0 build):**
  - Wi‑Fi LAN discovery and join (no dedicated server).
  - Dedicated `ccr-universe-server` over real Wi‑Fi (numeric IP and DNS hostname), full 20s match with bit-identical state/scores and 0 desyncs, plus 2-device Quick Match on a 3D sphere map.
  - Real cross-network internet P2P (home broadband UPnP router with port-718 fallback ↔ cellular hotspot tablet using the 32-char Online Invite, zero port forwarding, identical mid-game scores and placements).
  - Instant live switching between Local (LAN/P2P), Dedicated Server, unreachable-server recovery, and **Clear Server** without restarting or leaving Multiplayer.
- **Single-device & host tests:** Simulated-router UPnP/NAT-PMP, manual dashless 28-char invites, invalid invite rejection, custom player name filtering, 37 offline achievements, keyboard/mouse/gamepad navigation, and EN/JA/RU layouts.

**Not tested:** real Apple hardware (macOS / iOS builds compile cleanly in CI and pass host patcher checks; their in-game menus and achievements have never been run), four simultaneous human players.

## Original service investigation

The following notes describe direct launches before the local server existed. They record observations from the tested Windows port in December 2026.

## What happens when you press Multiplayer

Seen in both attempts, the second after a restart. The "Use of Data" screen was accepted (ALLOW) in the first.

| Step | Result |
|---|---|
| Look up and connect to `gatekeeper.hardlightgames.com` over HTTPS | Works. The certificate passes the check against the Windows certificate store. |
| Look up `ccr.hardlightgames.com` | **Fails.** Windows error 11001, host not found. |
| Ping six Amazon region hosts | All names resolve. The engine logged six ping failures in the second run (the first run was not counted). Cause not investigated. |
| Log in, find a match, play | Never reached. |

DNS check the same day, asking 1.1.1.1 and 8.8.8.8 directly: neither returned an address (A or AAAA) or an alias (CNAME) for `ccr.hardlightgames.com`. `gatekeeper.hardlightgames.com` resolves normally on both.

Where the second name comes from: it does not appear in the game files, and the code reads a `server` value from the gatekeeper's reply. So the reply almost certainly supplies it. The reply itself was not captured.

The six hosts are `ec2.<region>.amazonaws.com` for `us-east-1`, `us-west-2`, `eu-central-1`, `me-south-1`, `ap-southeast-1` and `sa-east-1`.

## How the online part is built

Read from the code and its names, not seen working:

1. **Gatekeeper.** The request carries `clientVersion`, `buildCode`, `project` (`ccr`) and `environment`. The reply is JSON with `code` and `server`.
2. **Login.** An HTTP request to `clientAuth/login` on that server, with an identity and a checksum of the game definitions. The result has an access token and, optionally, new game definitions.
3. **Matchmaking.** Requests to match, create, join and cancel. Match, create and join send ping times by region.
4. **Lobby codes.** Create and join use a `LobbyCode`, which points to private games between friends.
5. **Battle.** Match, create and join results carry a `BattleUrl` and `BattleAuth`. The game has its own WebSocket client (`HLWS.WebSocket`), presumably used for this connection.

Message names are in the `GameServerAPI` classes of the Il2CppDumper output (`work/dump/dump.cs`).

The identity message has room for a Game Center signature. Re-United reports Game Center as "not signed in", so a real server might refuse the login. Untested.
