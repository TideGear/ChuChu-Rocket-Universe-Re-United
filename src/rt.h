// CcrRuntime - macOS runtime services for the statically recompiled GameAssembly, implemented on Win32.
// Functions marked SV are called by recompiled code and use the System V x86-64 calling convention.
#pragma once
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#define SV __attribute__((sysv_abi))
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int64_t i64;
struct Sym { const char* name; void* addr; };
struct ImgHeader { u32 magic, machHeader, nbinds, binds, strs, init, ninit, exports, nexports, data, dataSize; };
struct ImgBind { u32 slot, name; i64 addend; };
struct ImgExport { u32 name, rva; };
extern u8* g_img; extern ImgHeader* g_hdr;
extern const Sym g_libc[], g_cxx[], g_plugins[], g_net[];
int rt_fail(int darwinErrno);             // set errno for the recompiled code, return -1
enum { NET_BASE = 0x10000, NET_MAX = 1024 };   // descriptor numbers of sockets (net.cpp)
int net_close(int fd); i64 net_read(int fd, void* b, size_t n); i64 net_write(int fd, const void* b, size_t n); int net_fcntl(int fd, int cmd, i64 arg); int net_ioctl(int fd, u64 rq, void* p); int net_pipe(int* p);
const void* net_tls(const void* engine);  // engine's TLS function table -> the same table callable by recompiled code
void net_local_metadata(char* data, size_t size);
void rt_log(const char* fmt, ...);
void* rt_find(const char* name);          // runtime symbol (leading underscore) or null
void* img_export(const char* name);       // recompiled image export (leading underscore) or null
std::wstring rt_wpath(const char* p);     // POSIX-ish path from recompiled code -> Windows path
void rt_prestack();                       // commit the whole stack: recompiled code has no stack probes
void rt_thread_exit();                    // run pthread key destructors
const std::string& rt_tzif();             // TZif data for the local time zone
const std::string& rt_tzname();
std::string rt_utf8(const wchar_t* w); std::wstring rt_wide(const char* s);
