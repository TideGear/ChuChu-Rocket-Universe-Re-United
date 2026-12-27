"""Windows launcher for solo, host and guest play."""
import asyncio
import ipaddress
import os
import socket
import subprocess
import sys

from lan_server import DATA, PORT, ROOT, Server


def local_ip(text):
    ip = ipaddress.IPv4Address(text)
    if not (ip.is_private or ip.is_loopback) or ip.is_unspecified or ip.is_reserved:
        raise ValueError("Choose a private LAN IPv4 address.")
    return str(ip)


def launch(host, root=ROOT, args=()):
    game = root / "work/game/ChuChu Rocket Universe.exe"
    return subprocess.Popen([game, *args], cwd=game.parent, env=dict(os.environ, CCR_LAN=host))


async def host_game(ip, root=ROOT, args=(), level=None):
    server = Server((root / DATA.relative_to(ROOT)).read_bytes(), level=level)
    async with await asyncio.start_server(server.handle, ip, PORT):
        print(f"Hosting on {ip} (TCP {PORT}). Keep this window open until finished.")
        print("Choose Multiplayer > Create a Game and share the four letters.")
        game = launch(ip, root, args)
        while game.poll() is None:
            await asyncio.sleep(0.5)
        return game.returncode


def main(args):
    if not args:
        print("Re-United | Local multiplayer")
        print("1. Solo with CPUs    2. Host on LAN    3. Join on LAN")
        args = [input("Choose 1, 2 or 3: ").strip()]
    mode = args[0].lower()
    if mode in ("1", "solo"):
        asyncio.run(host_game("127.0.0.1"))
    elif mode in ("2", "host"):
        print("Use a trusted private network. Traffic is unencrypted.")
        if len(args) > 1:
            ip = args[1]
        else:
            addresses = socket.gethostbyname_ex(socket.gethostname())[2]
            print("Addresses on this computer:", ", ".join(addresses))
            ip = input("Your LAN IPv4 address: ").strip() if len(addresses) != 1 else addresses[0]
        asyncio.run(host_game(local_ip(ip)))
    elif mode in ("3", "join"):
        ip = args[1] if len(args) > 1 else input("Host's LAN IPv4 address: ").strip()
        launch(local_ip(ip))
    else:
        raise ValueError("Usage: Multiplayer.cmd solo | host [IPv4] | join [IPv4]")


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except KeyboardInterrupt:
        pass
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
