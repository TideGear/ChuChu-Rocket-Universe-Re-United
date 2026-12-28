"""Starts the game with the separate Python server, for the cut-level previews. Normal multiplayer is inside the game."""
import asyncio
import ipaddress
import os
import subprocess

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
