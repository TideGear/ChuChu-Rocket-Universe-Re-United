"""On-device shim for texture2ddecoder using native libccr_texconv.so."""
import ctypes

_LIB = None


def _lib():
    global _LIB
    if _LIB is None:
        _LIB = ctypes.CDLL("libccr_texconv.so")
        _LIB.ccr_decode_pvrtc4.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_char_p]
        _LIB.ccr_decode_pvrtc4.restype = ctypes.c_int
    return _LIB


def decode_pvrtc(data: bytes, width: int, height: int, is_2bpp: bool = False) -> bytes:
    if is_2bpp:
        raise NotImplementedError("PVRTC 2bpp is not supported by on-device builder")
    rgba = ctypes.create_string_buffer(width * height * 4)
    rc = _lib().ccr_decode_pvrtc4(bytes(data), int(width), int(height), rgba)
    if rc != 0:
        raise RuntimeError(f"ccr_decode_pvrtc4 failed: {rc}")
    # UnityPy's Texture2DConverter expects BGRA byte order from texture2ddecoder.decode_pvrtc.
    out = bytearray(rgba.raw)
    b_ch = out[2::4]
    r_ch = out[0::4]
    out[0::4] = b_ch
    out[2::4] = r_ch
    return bytes(out)
