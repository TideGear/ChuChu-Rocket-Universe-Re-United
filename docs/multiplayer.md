# Multiplayer

Everything is set up inside the game. Start it normally and choose **Multiplayer**. Up to four people can play, each on their own PC with their own installation. CPU players can fill the empty seats. There is no split-screen mode.

## On the same network

1. One player chooses **Create a Game** and leaves the switch on **LAN**.
2. The others type the four letters and press **Join**. There is no address to enter.

**Quick Match** joins another Quick Match game on your network, or starts one with CPU players. It does not look for strangers online.

## Over the internet

1. The host chooses **Create a Game** and sets the switch to **ONLINE**. The game asks the router to open a port.
2. When it says "You are online", the host presses the **Share** button beside the code. This copies an invite. Send it in any chat.
3. The others copy that message, choose **Multiplayer** and press **PASTE**.

The four letters alone are not enough online. The invite also holds the host's internet address and a random key, so send it only to people you want in the game. It stops working when the host switches back to LAN or everyone leaves the lobby.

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

By default, other players see your OS username (or `Player`). To choose a custom multiplayer name (up to 24 characters; `,` and `|` are stripped), either:

- Create a text file named `player_name.txt` in your save directory (`%USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe\` on Windows, or app `files/` on Android) containing the name, or
- Set the `CCR_PLAYER_NAME` environment variable before launching.

## Privacy and safety

- No account and no central server. The host's PC runs the lobby.
- Port 27890 is open only while you have a lobby and accepts only private network addresses. Port 27891 is open only while the switch is on ONLINE. The router entry is removed when you leave and expires by itself within an hour if the game stops unexpectedly, unless the router supports only permanent entries.
- Online guests must prove they hold the key before the host reads anything else from them.
- Game traffic is not encrypted. It contains arrows, scores and the names above.
- If the router cannot report the internet address, the game asks a public address service (stun.cloudflare.com). This happens only after you choose ONLINE.

## How it works

`src/multiplayer.cpp` is the lobby server and runs on one thread inside the game. The game's own network code talks to it on a loopback port. Joining a friend's lobby connects your copy to theirs and passes the traffic through. `src/multiplayer_ui.cpp` adds the switch, Share and Paste from copies of the game's own buttons. The host's copy combines everyone's commands into frame updates and schedules bonuses with the owner's rules. Each copy runs the simulation.

`tests/test_multiplayer.py` runs this network layer without the game, on loopback, against a simulated router. The Python server (`tools/lan_server.py`) remains for the cut-level previews. Setting `CCR_LAN` to an address makes the game use such a server and hides the additions.

## Verified

On one PC with two copies of the game: LAN join by a typed code, an online invite through the simulated router, a wrong code, matches with CPU players to the final results, return to the lobby, leaving and creating again, and the host quitting. The new buttons work with mouse, keyboard and a simulated controller (both left stick and D-pad). The screens were checked in English, Japanese and Russian.

**Not tested:** two physical PCs, a real router, the real internet, four human players.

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
