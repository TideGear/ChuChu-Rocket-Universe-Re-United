"""On-device shim for astc-encoder-py using native ARM64 NEON libccr_texconv.so."""
import ctypes
from enum import IntEnum

_LIB = None


def _lib():
    global _LIB
    if _LIB is None:
        _LIB = ctypes.CDLL("libccr_texconv.so")
        _LIB.ccr_encode_astc6x6.argtypes = [
            ctypes.c_char_p,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_char_p,
            ctypes.c_int,
        ]
        _LIB.ccr_encode_astc6x6.restype = ctypes.c_int
    return _LIB


class ASTCProfile(IntEnum):
    LDR_SRGB = 0
    LDR = 1
    HDR_RGB_LDR_A = 2
    HDR = 3


class ASTCQualityPreset(IntEnum):
    FASTEST = 0
    FAST = 10
    MEDIUM = 60
    THOROUGH = 98
    VERYTHOROUGH = 99
    EXHAUSTIVE = 100


class ASTCType(IntEnum):
    U8 = 0
    F16 = 1
    F32 = 2


class ASTCSwizzle:
    def __init__(self, spec: str = "RGBA"):
        self.spec = spec

    @classmethod
    def from_str(cls, spec: str):
        return cls(spec)


class ASTCConfig:
    def __init__(self, profile, bx: int, by: int, bz: int, quality=ASTCQualityPreset.MEDIUM):
        self.profile = profile
        self.bx = bx
        self.by = by
        self.bz = bz
        self.quality = quality


class ASTCImage:
    def __init__(self, dtype, width: int, height: int, depth: int, data: bytes):
        self.dtype = dtype
        self.width = width
        self.height = height
        self.depth = depth
        self.data = data


class ASTCContext:
    def __init__(self, cfg: ASTCConfig, thread_count: int = 1):
        self.cfg = cfg
        self.is_srgb = 1 if cfg.profile == ASTCProfile.LDR_SRGB else 0

    def compress(self, img: ASTCImage, swizzle=None) -> bytes:
        w, h = int(img.width), int(img.height)
        cap = ((w + 5) // 6) * ((h + 5) // 6) * 16
        out = ctypes.create_string_buffer(cap)
        rc = _lib().ccr_encode_astc6x6(bytes(img.data), w, h, self.is_srgb, out, cap)
        if rc != cap:
            raise RuntimeError(f"ccr_encode_astc6x6({w}x{h}) failed: rc={rc}, expected={cap}")
        return out.raw
