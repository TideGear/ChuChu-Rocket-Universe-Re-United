// Does RtlVirtualUnwind on this OS skip epilogue scanning for version-2 UNWIND_INFO without UWOP_EPILOG?
#include <windows.h>
#include <stdio.h>
typedef unsigned char u8; typedef unsigned short u16;
#define SV __attribute__((sysv_abi))
static SV int addsv(int a, double d, int b) { return a * 100 + b + (int)d; }
int main() {
  u8* m = (u8*)VirtualAlloc(0, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  // fake code at m+0x1000: add rsp,8; pop rbx; pop rbp; ret   (looks like an epilogue)
  u8 code[] = {0x48,0x83,0xC4,0x08,0x5B,0x5D,0xC3}; memcpy(m + 0x1000, code, sizeof code);
  for (int ver = 1; ver <= 2; ver++) {
    u8* ui = m + 0x2000 + ver * 0x100; int n = 0; u16 c[8];
    // rbx at rbp-8, FrameOffset=1
    c[n++] = (4 | 3 << 4) << 8; c[n++] = 1;  // SAVE_NONVOL rbx @ (16-8)/8
    c[n++] = 3 << 8; c[n++] = (2 | 1 << 4) << 8; c[n++] = (0 | 5 << 4) << 8; // SET_FPREG, ALLOC_SMALL 16, PUSH rbp
    ui[0] = ver | (UNW_FLAG_EHANDLER | UNW_FLAG_UHANDLER) << 3; ui[1] = 0; ui[2] = n; ui[3] = 5 | 1 << 4; memcpy(ui + 4, c, n * 2);
    *(DWORD*)(ui + 4 + ((n + 1) & ~1) * 2) = 0x1000;
    RUNTIME_FUNCTION rf{0xF00, 0x1100, (DWORD)(ui - m)};
    static ULONG64 st[64]; CONTEXT cx{}; ULONG64* bp = st + 32;
    bp[0] = 0x1111; bp[1] = 0x2222; bp[-1] = 0x3333; cx.Rbp = (ULONG64)bp; cx.Rsp = (ULONG64)(bp - 2); cx.Rip = (ULONG64)m + 0x1000;
    void* hd = 0; ULONG64 ef = 0;
    auto h = RtlVirtualUnwind(UNW_FLAG_EHANDLER, (ULONG64)m, cx.Rip, &rf, &cx, &hd, &ef, 0);
    printf("v%d handler=%s rip=%llx rbx=%llx rbp=%llx rsp_ok=%d ef-rbp=%lld\n", ver, h ? "yes" : "NO", cx.Rip, cx.Rbx, cx.Rbp, cx.Rsp == (ULONG64)(bp + 2), (long long)(ef - (ULONG64)bp));
  }
  printf("sysv %d\n", addsv(3, 2.0, 5));
}
