"""D3DCompiler_47 through ctypes."""
import ctypes as C, struct, os
_d = None
def _dll():
    global _d
    if _d is None:
        p = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'work/editor/Editor/Data/Tools/D3Dcompiler_47.dll')
        _d = C.WinDLL(p if os.path.isfile(p) else os.path.join(os.environ['SystemRoot'], 'System32/D3DCompiler_47.dll'))  # Unity's copy, or else the one in Windows
        _d.D3DCompile.argtypes = [C.c_char_p, C.c_size_t, C.c_char_p, C.c_void_p, C.c_void_p, C.c_char_p, C.c_char_p, C.c_uint, C.c_uint, C.POINTER(C.c_void_p), C.POINTER(C.c_void_p)]
        _d.D3DStripShader.argtypes = [C.c_char_p, C.c_size_t, C.c_uint, C.POINTER(C.c_void_p)]; _d.D3DDisassemble.argtypes = [C.c_char_p, C.c_size_t, C.c_uint, C.c_char_p, C.POINTER(C.c_void_p)]
    return _d
def _take(b):
    if not b: return b''
    vt = C.cast(b, C.POINTER(C.POINTER(C.c_void_p)))[0]; r = C.string_at(C.WINFUNCTYPE(C.c_void_p, C.c_void_p)(vt[3])(b), C.WINFUNCTYPE(C.c_size_t, C.c_void_p)(vt[4])(b)); C.WINFUNCTYPE(C.c_ulong, C.c_void_p)(vt[2])(b); return r
def compile(src, profile, strip=True):
    """-> (dxbc or None, messages)"""
    d = _dll(); o, e = C.c_void_p(), C.c_void_p(); s = src.encode()
    hr = d.D3DCompile(s, len(s), b'shader', None, None, b'main', profile.encode(), 1 << 15, 0, C.byref(o), C.byref(e)); msg = _take(e).decode(errors='replace'); code = _take(o)
    if hr < 0: return None, msg
    if strip:
        x = C.c_void_p()
        if d.D3DStripShader(code, len(code), 1 | 2 | 4 | 8, C.byref(x)) < 0: return None, 'strip failed'
        code = _take(x)
    return code, msg
def disasm(code):
    b = C.c_void_p(); _dll().D3DDisassemble(code, len(code), 0, None, C.byref(b)); return _take(b).decode(errors='replace')
