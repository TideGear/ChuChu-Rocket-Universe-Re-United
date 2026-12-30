"""Minimal stub so UnityPy imports cleanly on Android without unused etcpak."""


def compress_etc1_rgb(*_a, **_kw):
    raise NotImplementedError("etcpak not bundled on Android builder")


def compress_etc2_rgb(*_a, **_kw):
    raise NotImplementedError("etcpak not bundled on Android builder")


def compress_etc2_rgba(*_a, **_kw):
    raise NotImplementedError("etcpak not bundled on Android builder")


def compress_bc1(*_a, **_kw):
    raise NotImplementedError("etcpak not bundled on Android builder")


def compress_bc3(*_a, **_kw):
    raise NotImplementedError("etcpak not bundled on Android builder")
