"""Minimal stub so UnityPy imports cleanly on Android without unused fmod_toolkit."""


def raw_to_wav(*_a, **_kw):
    raise NotImplementedError("fmod_toolkit not bundled on Android builder")
