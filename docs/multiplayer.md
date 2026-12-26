# Multiplayer: what we know

**This list is not exhaustive.** It records what two connection attempts and a look through the code turned up on 2026-12-26, using Re-United (built from Mac 1.2.1). Anything not mentioned is unchecked. The original Mac app and the iOS app were never run.

## In short

- Multiplayer cannot connect at present. SEGA's first server answers, but the next server the game looks for has no DNS record.
- The game shows "Unable to Connect: Unable to connect to multiplayer. Please check your internet settings and try again."
- The original Mac 1.2.1 app would probably fail the same way. That is an inference, not a test.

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

## Playing without SEGA's servers

- **Against the computer:** lobbies have a `FillWithCPU` setting and the computer players' code is in the game, but a match still needs a server.
- **Same device (hotseat):** no evidence found.
- **Local network:** no evidence found in the menus or text. The code contains Unity's old networking library, which includes LAN classes, but nothing we saw uses it.
- **Replacement server:** would have to be written, and looks feasible. The message fields suggest the server mostly relays player commands while each game simulates the match itself; not confirmed in the code yet. The plan is in [handoff.md](../handoff.md#next-task-a-local-server-for-multiplayer).

## What Re-United had wrong, now fixed

Until 2026-12-26 this port could not have connected to anything: we had wrongly assumed the game did not use its own sockets, and they were stubbed to fail. `src/net.cpp` now provides:

- BSD sockets on Winsock, with macOS constants, structures and error numbers.
- A bridge to the Windows engine's own TLS library. Certificate checks stay on.

`tests/net.cpp` checks the sockets against a local echo server on IPv4 and IPv6 and is part of `tests/run.sh`. The TLS bridge was only exercised by the gatekeeper connection. Long-lived WebSocket connections are untested. System proxy settings are not supported.

## Privacy

- The data-use choice is saved as ALLOW on the test PC. The game says it can be changed in Settings.
- Login was never reached, so no player profile is expected to have been created on SEGA's servers.

## Not tried

- Connecting as iOS 1.3.0, which might be given a different server.
- Capturing the gatekeeper's reply.
- Whether the missing DNS record is permanent. No SEGA announcement was looked for.
