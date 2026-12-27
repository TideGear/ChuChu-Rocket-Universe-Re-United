# Local multiplayer

Run **Multiplayer.cmd** after setup on each Windows PC. A direct launch of the game executable still uses the original network configuration. The local server uses unencrypted HTTP and WebSockets on TCP 27890. Keep it on a trusted private network. Do not forward the port to the internet.

1. **Solo** starts a loopback server. Select Multiplayer, Create a Game, fill empty seats with CPUs and start.
2. **Host** binds the server to the host PC's private IPv4 address. Choose the address of the adapter shared with your guests. Use Create a Game and share the four-letter lobby code and the host address. Keep the console and host game open.
3. **Join** takes the host's private IPv4 address. In Multiplayer join the lobby with its code. Up to four seats are available, one game instance per human player. Quick Match can also match clients on this server.

If a guest cannot connect, check that everyone uses the same address and game build. Check whether the host firewall allows inbound TCP 27890 on the private network and whether Wi-Fi isolates devices. If the port is busy, close the previous host before starting another. The lobby code is for finding the room. Anyone who can reach the server can attempt to join.

## Command line

```bat
Multiplayer.cmd solo
Multiplayer.cmd host 192.168.1.20
Multiplayer.cmd join 192.168.1.20
```

Replace the example address with the host's address. To run the server separately, use Python 3.12 and your own compatible game definitions.

```bat
py -3.12 tools/lan_server.py --bind 192.168.1.20 --source "D:\Games\My Copy.ipa"
```

All players then use Join at launch. One creates the lobby in the game. The server also accepts a Mac DMG, either app directory, or the definitions file. With no arguments it uses the local Windows build on loopback. Use `--seconds 30` for a short development round.

## Verified locally

Two clients on one Windows PC used separate saves, exchanged arrow placements, ran matches with and without CPU players, switched maps, played teams and reached results. A full two-minute run included ten bonuses. Quick Match reached results too. Physical LAN latency, four human players, disconnect recovery and cross-platform clients remain untested. This is network play with separate clients. There is no split-screen mode.

The launcher sets `CCR_LAN` for its child. The runtime changes the gatekeeper URL in the in-memory metadata copy and directs regional probes to loopback. The server supplies local sessions and lobbies, combines commands into frame updates and schedules bonuses using the owner's rules. Clients run the simulation. The original TLS bridge and certificate checks remain available for normal launches. This feature does not guarantee that every unrelated service in the game stays offline.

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
