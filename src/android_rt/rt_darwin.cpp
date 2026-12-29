#include "rt_android.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <locale.h>
#include <math.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <termios.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <unordered_map>

extern char** environ;

// -----------------------------------------------------------------------------
// Darwin errno translation
// -----------------------------------------------------------------------------
static thread_local int t_darwin_errno = 0;
static thread_local int t_last_darwin_errno = 0;
static thread_local int t_last_linux_errno = 0;

static int linux_to_darwin_errno(int e) {
  switch (e) {
    case 0: return 0;
    case EAGAIN: return 35;        // Darwin EAGAIN == EWOULDBLOCK == 35
    case EINPROGRESS: return 36;
    case EALREADY: return 37;
    case ENOTSOCK: return 38;
    case EDESTADDRREQ: return 39;
    case EMSGSIZE: return 40;
    case EPROTOTYPE: return 41;
    case ENOPROTOOPT: return 42;
    case EPROTONOSUPPORT: return 43;
    case EOPNOTSUPP: return 45;
    case EAFNOSUPPORT: return 47;
    case EADDRINUSE: return 48;
    case EADDRNOTAVAIL: return 49;
    case ENETDOWN: return 50;
    case ENETUNREACH: return 51;
    case ENETRESET: return 52;
    case ECONNABORTED: return 53;
    case ECONNRESET: return 54;
    case ENOBUFS: return 55;
    case EISCONN: return 56;
    case ENOTCONN: return 57;
    case ETIMEDOUT: return 60;
    case ECONNREFUSED: return 61;
    case ELOOP: return 62;
    case ENAMETOOLONG: return 63;
    case EHOSTDOWN: return 64;
    case EHOSTUNREACH: return 65;
    case ENOTEMPTY: return 66;
    case ENOSYS: return 78;
    case ECANCELED: return 89;
    default: return e;
  }
}

static void record_linux_errno(int le) {
  t_last_linux_errno = le;
  t_darwin_errno = linux_to_darwin_errno(le);
  t_last_darwin_errno = t_darwin_errno;
}

static int sync_err(int r) {
  if (r < 0) record_linux_errno(errno);
  return r;
}

static int* d_error() {
  int le = errno;
  if (le != t_last_linux_errno) {
    // A Bionic / OS call updated Linux errno since our last sync.
    record_linux_errno(le);
  } else if (t_darwin_errno != t_last_darwin_errno) {
    // Darwin code wrote to *___error() (e.g. errno = 0 before readdir/strtol).
    errno = (t_darwin_errno == 0) ? 0 : t_darwin_errno;
    t_last_linux_errno = errno;
    t_last_darwin_errno = t_darwin_errno;
  }
  return &t_darwin_errno;
}

// -----------------------------------------------------------------------------
// Darwin ARM64 file / stat / dirent / mmap / rlimit / sysctl wrappers
// -----------------------------------------------------------------------------
struct DarwinTimespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};
struct DarwinStat {
  int32_t st_dev;
  uint16_t st_mode;
  uint16_t st_nlink;
  uint64_t st_ino;
  uint32_t st_uid;
  uint32_t st_gid;
  int32_t st_rdev;
  int32_t _pad0;
  DarwinTimespec st_atimespec;
  DarwinTimespec st_mtimespec;
  DarwinTimespec st_ctimespec;
  DarwinTimespec st_birthtimespec;
  int64_t st_size;
  int64_t st_blocks;
  int32_t st_blksize;
  uint32_t st_flags;
  uint32_t st_gen;
  int32_t st_lspare;
  int64_t st_qspare[2];
};
static_assert(sizeof(DarwinStat) == 144, "Darwin ARM64 struct stat must be 144 bytes");

static void copy_stat(const struct stat& s, DarwinStat* d) {
  memset(d, 0, sizeof(*d));
  d->st_dev = static_cast<int32_t>(s.st_dev);
  d->st_mode = static_cast<uint16_t>(s.st_mode);
  d->st_nlink = static_cast<uint16_t>(s.st_nlink);
  d->st_ino = static_cast<uint64_t>(s.st_ino);
  d->st_uid = static_cast<uint32_t>(s.st_uid);
  d->st_gid = static_cast<uint32_t>(s.st_gid);
  d->st_rdev = static_cast<int32_t>(s.st_rdev);
  d->st_atimespec = {s.st_atim.tv_sec, s.st_atim.tv_nsec};
  d->st_mtimespec = {s.st_mtim.tv_sec, s.st_mtim.tv_nsec};
  d->st_ctimespec = {s.st_ctim.tv_sec, s.st_ctim.tv_nsec};
  d->st_birthtimespec = d->st_ctimespec;
  d->st_size = static_cast<int64_t>(s.st_size);
  d->st_blocks = static_cast<int64_t>(s.st_blocks);
  d->st_blksize = static_cast<int32_t>(s.st_blksize);
}

static int d_stat(const char* p, DarwinStat* d) {
  struct stat s;
  int r = stat(p, &s);
  if (r == 0 && d) copy_stat(s, d);
  return sync_err(r);
}
static int d_fstat(int fd, DarwinStat* d) {
  struct stat s;
  int r = fstat(fd, &s);
  if (r == 0 && d) copy_stat(s, d);
  return sync_err(r);
}
static int d_lstat(const char* p, DarwinStat* d) {
  struct stat s;
  int r = lstat(p, &s);
  if (r == 0 && d) copy_stat(s, d);
  return sync_err(r);
}

struct DarwinDirent {
  uint64_t d_ino;
  uint64_t d_seekoff;
  uint16_t d_reclen;
  uint16_t d_namlen;
  uint8_t d_type;
  char d_name[1024];
};
struct DarwinDir {
  DIR* dir;
  DarwinDirent ent;
};
static void* d_opendir(const char* path) {
  DIR* dir = opendir(path);
  if (!dir) {
    record_linux_errno(errno);
    return nullptr;
  }
  auto* dd = static_cast<DarwinDir*>(calloc(1, sizeof(DarwinDir)));
  dd->dir = dir;
  return dd;
}
static DarwinDirent* d_readdir(void* p) {
  if (!p) return nullptr;
  auto* dd = static_cast<DarwinDir*>(p);
  errno = 0;
  struct dirent* e = readdir(dd->dir);
  if (!e) {
    if (errno != 0) {
      record_linux_errno(errno);
    } else {
      // Clean EOF: keep errno = 0 so callers checking `errno != 0` don't see stale errors.
      t_last_linux_errno = 0;
      t_darwin_errno = 0;
      t_last_darwin_errno = 0;
    }
    return nullptr;
  }
  dd->ent.d_ino = static_cast<uint64_t>(e->d_ino);
  dd->ent.d_seekoff = static_cast<uint64_t>(e->d_off);
  size_t nl = strlen(e->d_name);
  if (nl >= sizeof(dd->ent.d_name)) nl = sizeof(dd->ent.d_name) - 1;
  dd->ent.d_namlen = static_cast<uint16_t>(nl);
  dd->ent.d_reclen = static_cast<uint16_t>(21 + nl + 1);
  dd->ent.d_type = e->d_type;
  memcpy(dd->ent.d_name, e->d_name, nl);
  dd->ent.d_name[nl] = '\0';
  return &dd->ent;
}
static int d_closedir(void* p) {
  if (!p) return -1;
  auto* dd = static_cast<DarwinDir*>(p);
  int r = closedir(dd->dir);
  free(dd);
  return sync_err(r);
}

static int darwin_to_linux_oflags(int f) {
  int out = f & 3;  // O_RDONLY/O_WRONLY/O_RDWR match
  if (f & 0x00000004) out |= O_NONBLOCK;
  if (f & 0x00000008) out |= O_APPEND;
  if (f & 0x00000200) out |= O_CREAT;
  if (f & 0x00000400) out |= O_TRUNC;
  if (f & 0x00000800) out |= O_EXCL;
  if (f & 0x01000000) out |= O_CLOEXEC;
  return out;
}
static int linux_to_darwin_oflags(int f) {
  int out = f & 3;
  if (f & O_NONBLOCK) out |= 0x00000004;
  if (f & O_APPEND) out |= 0x00000008;
  if (f & O_CREAT) out |= 0x00000200;
  if (f & O_TRUNC) out |= 0x00000400;
  if (f & O_EXCL) out |= 0x00000800;
  if (f & O_CLOEXEC) out |= 0x01000000;
  return out;
}
// -----------------------------------------------------------------------------
// Darwin ARM64 -> Bionic AAPCS64 variadic & va_list adapters.
// Apple Clang passes all variadic arguments on the stack in 8-byte slots and
// defines va_list as a flat char*. AAPCS64 va_list uses {__stack, __gr_top,
// __vr_top, __gr_offs, __vr_offs}; with __gr_offs = __vr_offs = 0 every va_arg
// reads directly from __stack.
// -----------------------------------------------------------------------------
static va_list make_bionic_va(void* darwin_sp) {
  struct Aapcs64Va {
    void* stack;
    void* gr_top;
    void* vr_top;
    int gr_offs;
    int vr_offs;
  };
  static_assert(sizeof(Aapcs64Va) == sizeof(va_list), "AAPCS64 va_list size mismatch");
  Aapcs64Va a{darwin_sp, nullptr, nullptr, 0, 0};
  va_list out;
  memcpy(&out, &a, sizeof(out));
  return out;
}

extern "C" {
int ccr_d_vsnprintf(char* s, size_t n, const char* fmt, void* darwin_sp) {
  return vsnprintf(s, n, fmt, make_bionic_va(darwin_sp));
}
int ccr_d_vsnprintf_chk(char* s, size_t n, int, size_t, const char* fmt, void* darwin_sp) {
  return vsnprintf(s, n, fmt, make_bionic_va(darwin_sp));
}
int ccr_d_vsprintf(char* s, const char* fmt, void* darwin_sp) {
  return vsprintf(s, fmt, make_bionic_va(darwin_sp));
}
int ccr_d_vsscanf(const char* s, const char* fmt, void* darwin_sp) {
  return vsscanf(s, fmt, make_bionic_va(darwin_sp));
}
int ccr_d_vfprintf(FILE* f, const char* fmt, void* darwin_sp) {
  return vfprintf(f, fmt, make_bionic_va(darwin_sp));
}
int ccr_d_vprintf(const char* fmt, void* darwin_sp) {
  return vprintf(fmt, make_bionic_va(darwin_sp));
}
int ccr_d_open(const char* path, int flags, void* darwin_sp) {
  int mode = (flags & 0x200) ? static_cast<int>(*static_cast<const uint64_t*>(darwin_sp)) : 0;
  return sync_err(open(path, darwin_to_linux_oflags(flags), mode));
}
int ccr_d_fcntl(int fd, int cmd, void* darwin_sp) {
  if (cmd == 3) {  // F_GETFL
    int r = fcntl(fd, F_GETFL);
    return r < 0 ? sync_err(r) : linux_to_darwin_oflags(r);
  }
  long arg = *static_cast<const long*>(darwin_sp);
  if (cmd == 4) {  // F_SETFL
    return sync_err(fcntl(fd, F_SETFL, darwin_to_linux_oflags(static_cast<int>(arg))));
  }
  return sync_err(fcntl(fd, cmd, arg));
}
int ccr_d_ioctl(int fd, unsigned long req, void* darwin_sp) {
  void* arg = *static_cast<void* const*>(darwin_sp);
  if (req == 0x8004667EUL) req = FIONBIO;
  if (req == 0x4004667FUL) req = FIONREAD;
  return sync_err(ioctl(fd, static_cast<int>(req), arg));
}
}  // extern "C"

__attribute__((naked)) static void d_snprintf() {
  asm volatile("mov x3, sp\n b ccr_d_vsnprintf\n");
}
__attribute__((naked)) static void d_snprintf_chk() {
  asm volatile("mov x5, sp\n b ccr_d_vsnprintf_chk\n");
}
__attribute__((naked)) static void d_sprintf() {
  asm volatile("mov x2, sp\n b ccr_d_vsprintf\n");
}
__attribute__((naked)) static void d_sscanf() {
  asm volatile("mov x2, sp\n b ccr_d_vsscanf\n");
}
__attribute__((naked)) static void d_fprintf() {
  asm volatile("mov x2, sp\n b ccr_d_vfprintf\n");
}
__attribute__((naked)) static void d_printf() {
  asm volatile("mov x1, sp\n b ccr_d_vprintf\n");
}
__attribute__((naked)) static void d_open() {
  asm volatile("mov x2, sp\n b ccr_d_open\n");
}
__attribute__((naked)) static void d_fcntl() {
  asm volatile("mov x2, sp\n b ccr_d_fcntl\n");
}
__attribute__((naked)) static void d_ioctl() {
  asm volatile("mov x2, sp\n b ccr_d_ioctl\n");
}
static void* d_mmap(void* addr, size_t len, int prot, int flags, int fd, off_t off) {
  int lf = 0;
  if (flags & 0x0001) lf |= MAP_SHARED;
  if (flags & 0x0002) lf |= MAP_PRIVATE;
  if (flags & 0x0010) lf |= MAP_FIXED;
  if (flags & 0x1000) lf |= MAP_ANONYMOUS;
  void* r = mmap(addr, len, prot, lf, fd, off);
  if (r == MAP_FAILED) record_linux_errno(errno);
  return r;
}
static int d_getrlimit(int res, struct rlimit* rl) {
  if (res == 8) res = RLIMIT_NOFILE;
  return sync_err(getrlimit(res, rl));
}
struct DarwinTimeval {
  int64_t tv_sec;
  int32_t tv_usec;
  int32_t _pad;
};
struct DarwinRusage {
  DarwinTimeval ru_utime;
  DarwinTimeval ru_stime;
  int64_t ru_maxrss;
  int64_t ru_ixrss;
  int64_t ru_idrss;
  int64_t ru_isrss;
  int64_t ru_minflt;
  int64_t ru_majflt;
  int64_t ru_nswap;
  int64_t ru_inblock;
  int64_t ru_oublock;
  int64_t ru_msgsnd;
  int64_t ru_msgrcv;
  int64_t ru_nsignals;
  int64_t ru_nvcsw;
  int64_t ru_nivcsw;
};
static_assert(sizeof(DarwinRusage) == 144, "Darwin ARM64 struct rusage must be 144 bytes");
static int d_getrusage(int who, DarwinRusage* out) {
  struct rusage ru{};
  int r = getrusage(who, &ru);
  if (r == 0 && out) {
    memset(out, 0, sizeof(*out));
    out->ru_utime = {ru.ru_utime.tv_sec, static_cast<int32_t>(ru.ru_utime.tv_usec), 0};
    out->ru_stime = {ru.ru_stime.tv_sec, static_cast<int32_t>(ru.ru_stime.tv_usec), 0};
    out->ru_maxrss = ru.ru_maxrss;
    out->ru_ixrss = ru.ru_ixrss;
    out->ru_idrss = ru.ru_idrss;
    out->ru_isrss = ru.ru_isrss;
    out->ru_minflt = ru.ru_minflt;
    out->ru_majflt = ru.ru_majflt;
    out->ru_nswap = ru.ru_nswap;
    out->ru_inblock = ru.ru_inblock;
    out->ru_oublock = ru.ru_oublock;
    out->ru_msgsnd = ru.ru_msgsnd;
    out->ru_msgrcv = ru.ru_msgrcv;
    out->ru_nsignals = ru.ru_nsignals;
    out->ru_nvcsw = ru.ru_nvcsw;
    out->ru_nivcsw = ru.ru_nivcsw;
  }
  return sync_err(r);
}
static int d_sysctl(int* name, unsigned int namelen, void* oldp, size_t* oldlenp, void*, size_t) {
  if (namelen >= 2 && name[0] == 6) {  // CTL_HW
    if (name[1] == 3 || name[1] == 25) {  // HW_NCPU / HW_AVAILCPU
      if (oldp && oldlenp && *oldlenp >= 4) {
        *static_cast<int*>(oldp) = static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN));
        *oldlenp = 4;
      }
      return 0;
    }
    if (name[1] == 24) {  // HW_MEMSIZE
      if (oldp && oldlenp && *oldlenp >= 8) {
        uint64_t pages = static_cast<uint64_t>(sysconf(_SC_PHYS_PAGES));
        uint64_t psz = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
        *static_cast<uint64_t*>(oldp) = pages * psz;
        *oldlenp = 8;
      }
      return 0;
    }
  }
  return -1;
}

// -----------------------------------------------------------------------------
// Darwin BSD sockets translation (sa_len + AF_INET6 + SOL_SOCKET + SO_* + MSG_*)
// -----------------------------------------------------------------------------
static int d_to_l_af(int af) { return af == 30 ? AF_INET6 : af; }
static int l_to_d_af(int af) { return af == AF_INET6 ? 30 : af; }

static socklen_t darwin_to_linux_sa(const void* src, socklen_t len, struct sockaddr_storage* dst) {
  memset(dst, 0, sizeof(*dst));
  if (!src || len < 2) return 0;
  const auto* b = static_cast<const uint8_t*>(src);
  sa_family_t fam = static_cast<sa_family_t>(d_to_l_af(b[1]));
  memcpy(dst, b, std::min<size_t>(len, sizeof(*dst)));
  dst->ss_family = fam;
  return len;
}
static void linux_to_darwin_sa(const struct sockaddr_storage* src, socklen_t len, void* dst, socklen_t* dstlen) {
  if (!dst || !dstlen || *dstlen < 2) return;
  auto* b = static_cast<uint8_t*>(dst);
  socklen_t copy_n = std::min(len, *dstlen);
  memcpy(b, src, copy_n);
  b[0] = static_cast<uint8_t>(std::min<socklen_t>(len, 255));
  b[1] = static_cast<uint8_t>(l_to_d_af(src->ss_family));
  *dstlen = len;
}
static int d_to_l_msgflags(int f) {
  int out = 0;
  if (f & 0x01) out |= MSG_OOB;
  if (f & 0x02) out |= MSG_PEEK;
  if (f & 0x04) out |= MSG_DONTROUTE;
  if (f & 0x80) out |= MSG_DONTWAIT;
  return out | MSG_NOSIGNAL;
}
static int d_socket(int dom, int type, int proto) {
  return sync_err(socket(d_to_l_af(dom), type, proto));
}
static int d_connect(int fd, const void* addr, socklen_t len) {
  struct sockaddr_storage ss;
  socklen_t l = darwin_to_linux_sa(addr, len, &ss);
  return sync_err(rt_net_connect(fd, &ss, l));
}
static int d_accept(int fd, void* addr, socklen_t* len) {
  struct sockaddr_storage ss;
  socklen_t l = sizeof(ss);
  int r = accept(fd, addr ? reinterpret_cast<struct sockaddr*>(&ss) : nullptr, addr ? &l : nullptr);
  if (r >= 0 && addr && len) linux_to_darwin_sa(&ss, l, addr, len);
  return sync_err(r);
}
static int d_to_l_sockopt(int level, int opt) {
  if (level == 0xffff) {  // SOL_SOCKET
    switch (opt) {
      case 0x0004: return SO_REUSEADDR;
      case 0x0008: return SO_KEEPALIVE;
      case 0x0020: return SO_BROADCAST;
      case 0x0080: return SO_LINGER;
      case 0x1001: return SO_SNDBUF;
      case 0x1002: return SO_RCVBUF;
      case 0x1005: return SO_SNDTIMEO;
      case 0x1006: return SO_RCVTIMEO;
      case 0x1007: return SO_ERROR;
      default: return opt;
    }
  }
  return opt;
}
static int d_setsockopt(int fd, int level, int opt, const void* val, socklen_t len) {
  if (level == 0xffff && opt == 0x1022) return 0;  // SO_NOSIGPIPE -> MSG_NOSIGNAL on send
  int ll = level == 0xffff ? SOL_SOCKET : level;
  return sync_err(setsockopt(fd, ll, d_to_l_sockopt(level, opt), val, len));
}
static int d_getsockopt(int fd, int level, int opt, void* val, socklen_t* len) {
  int ll = level == 0xffff ? SOL_SOCKET : level;
  int r = getsockopt(fd, ll, d_to_l_sockopt(level, opt), val, len);
  if (r == 0 && level == 0xffff && opt == 0x1007 && val && len && *len >= 4) {
    int* err = static_cast<int*>(val);
    *err = linux_to_darwin_errno(*err);
  }
  return sync_err(r);
}
static ssize_t d_send(int fd, const void* buf, size_t len, int flags) {
  return static_cast<ssize_t>(sync_err(static_cast<int>(send(fd, buf, len, d_to_l_msgflags(flags)))));
}
static ssize_t d_recvfrom(int fd, void* buf, size_t len, int flags, void* addr, socklen_t* alen) {
  struct sockaddr_storage ss;
  socklen_t l = sizeof(ss);
  ssize_t r = recvfrom(fd, buf, len, d_to_l_msgflags(flags) & ~MSG_NOSIGNAL,
                       addr ? reinterpret_cast<struct sockaddr*>(&ss) : nullptr, addr ? &l : nullptr);
  if (r >= 0 && addr && alen) linux_to_darwin_sa(&ss, l, addr, alen);
  if (r < 0) record_linux_errno(errno);
  return r;
}
static ssize_t d_sendmsg(int fd, const struct msghdr* msg, int flags) {
  ssize_t r = sendmsg(fd, msg, d_to_l_msgflags(flags));
  if (r < 0) record_linux_errno(errno);
  return r;
}
static ssize_t d_recvmsg(int fd, struct msghdr* msg, int flags) {
  ssize_t r = recvmsg(fd, msg, d_to_l_msgflags(flags) & ~MSG_NOSIGNAL);
  if (r < 0) record_linux_errno(errno);
  return r;
}

// -----------------------------------------------------------------------------
// Darwin pthread_mutex / cond / rwlock lazy wrappers inside Darwin's opaque buffers
// -----------------------------------------------------------------------------
struct DarwinMutex { int64_t sig; char opaque[56]; };
struct DarwinCond { int64_t sig; pthread_cond_t* impl; char pad[32]; };
struct DarwinRwlock { int64_t sig; char opaque[192]; };
struct DarwinMutexAttr { int64_t sig; int type; int pad; };
struct DarwinAttr { int64_t sig; pthread_attr_t* impl; char pad[48]; };

static_assert(sizeof(pthread_mutex_t) <= 56, "Bionic pthread_mutex_t too big");
static_assert(sizeof(pthread_rwlock_t) <= 192, "Bionic pthread_rwlock_t too big");

static constexpr int64_t kReadySig = 0x4343525245414459LL;  // "CCRREADY"
static std::mutex g_lazy_mtx;

static pthread_mutex_t* get_mtx(DarwinMutex* m) {
  if (__atomic_load_n(&m->sig, __ATOMIC_ACQUIRE) != kReadySig) {
    std::lock_guard<std::mutex> lk(g_lazy_mtx);
    if (m->sig != kReadySig) {
      int64_t orig = m->sig;
      auto* impl = reinterpret_cast<pthread_mutex_t*>(m->opaque);
      pthread_mutexattr_t attr;
      pthread_mutexattr_init(&attr);
      if (orig == 0x32AAABA2LL) pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
      else if (orig == 0x32AAABA1LL) pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK);
      pthread_mutex_init(impl, &attr);
      pthread_mutexattr_destroy(&attr);
      __atomic_store_n(&m->sig, kReadySig, __ATOMIC_RELEASE);
    }
  }
  return reinterpret_cast<pthread_mutex_t*>(m->opaque);
}
static pthread_cond_t* get_cond(DarwinCond* c) {
  if (__atomic_load_n(&c->sig, __ATOMIC_ACQUIRE) != kReadySig) {
    std::lock_guard<std::mutex> lk(g_lazy_mtx);
    if (c->sig != kReadySig) {
      auto* impl = static_cast<pthread_cond_t*>(malloc(sizeof(pthread_cond_t)));
      pthread_cond_init(impl, nullptr);
      c->impl = impl;
      __atomic_store_n(&c->sig, kReadySig, __ATOMIC_RELEASE);
    }
  }
  return c->impl;
}
static pthread_rwlock_t* get_rw(DarwinRwlock* r) {
  if (__atomic_load_n(&r->sig, __ATOMIC_ACQUIRE) != kReadySig) {
    std::lock_guard<std::mutex> lk(g_lazy_mtx);
    if (r->sig != kReadySig) {
      pthread_rwlock_init(reinterpret_cast<pthread_rwlock_t*>(r->opaque), nullptr);
      __atomic_store_n(&r->sig, kReadySig, __ATOMIC_RELEASE);
    }
  }
  return reinterpret_cast<pthread_rwlock_t*>(r->opaque);
}

static int d_mtxattr_init(DarwinMutexAttr* a) { a->sig = kReadySig; a->type = PTHREAD_MUTEX_NORMAL; return 0; }
static int d_mtxattr_destroy(DarwinMutexAttr*) { return 0; }
static int d_mtxattr_settype(DarwinMutexAttr* a, int t) {
  if (t == 2) a->type = PTHREAD_MUTEX_RECURSIVE;
  else if (t == 1) a->type = PTHREAD_MUTEX_ERRORCHECK;
  else a->type = PTHREAD_MUTEX_NORMAL;
  return 0;
}
static int d_mtx_init(DarwinMutex* m, const DarwinMutexAttr* a) {
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  if (a && a->sig == kReadySig) pthread_mutexattr_settype(&attr, a->type);
  int r = pthread_mutex_init(reinterpret_cast<pthread_mutex_t*>(m->opaque), &attr);
  pthread_mutexattr_destroy(&attr);
  __atomic_store_n(&m->sig, kReadySig, __ATOMIC_RELEASE);
  return linux_to_darwin_errno(r);
}
static int d_mtx_destroy(DarwinMutex* m) { return linux_to_darwin_errno(pthread_mutex_destroy(get_mtx(m))); }
static int d_mtx_lock(DarwinMutex* m) { return linux_to_darwin_errno(pthread_mutex_lock(get_mtx(m))); }
static int d_mtx_trylock(DarwinMutex* m) { return linux_to_darwin_errno(pthread_mutex_trylock(get_mtx(m))); }
static int d_mtx_unlock(DarwinMutex* m) { return linux_to_darwin_errno(pthread_mutex_unlock(get_mtx(m))); }

static int d_cond_init(DarwinCond* c, const void*) {
  auto* impl = static_cast<pthread_cond_t*>(malloc(sizeof(pthread_cond_t)));
  if (!impl) return ENOMEM;
  int r = pthread_cond_init(impl, nullptr);
  c->impl = impl;
  __atomic_store_n(&c->sig, kReadySig, __ATOMIC_RELEASE);
  return linux_to_darwin_errno(r);
}
static int d_cond_destroy(DarwinCond* c) {
  if (!c) return 0;
  pthread_cond_t* impl = get_cond(c);
  int r = pthread_cond_destroy(impl);
  free(impl);
  c->impl = nullptr;
  c->sig = 0;
  return linux_to_darwin_errno(r);
}
static int d_cond_signal(DarwinCond* c) { return linux_to_darwin_errno(pthread_cond_signal(get_cond(c))); }
static int d_cond_broadcast(DarwinCond* c) { return linux_to_darwin_errno(pthread_cond_broadcast(get_cond(c))); }
static int d_cond_wait(DarwinCond* c, DarwinMutex* m) {
  return linux_to_darwin_errno(pthread_cond_wait(get_cond(c), get_mtx(m)));
}
static int d_cond_timedwait(DarwinCond* c, DarwinMutex* m, const struct timespec* abstime) {
  return linux_to_darwin_errno(pthread_cond_timedwait(get_cond(c), get_mtx(m), abstime));
}
static int d_cond_timedwait_rel(DarwinCond* c, DarwinMutex* m, const struct timespec* rel) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  if (rel) {
    ts.tv_sec += rel->tv_sec;
    ts.tv_nsec += rel->tv_nsec;
    if (ts.tv_nsec >= 1000000000L) {
      ts.tv_sec += 1;
      ts.tv_nsec -= 1000000000L;
    }
  }
  return linux_to_darwin_errno(pthread_cond_timedwait(get_cond(c), get_mtx(m), &ts));
}
static int d_rw_init(DarwinRwlock* r, const void*) {
  int rc = pthread_rwlock_init(reinterpret_cast<pthread_rwlock_t*>(r->opaque), nullptr);
  __atomic_store_n(&r->sig, kReadySig, __ATOMIC_RELEASE);
  return linux_to_darwin_errno(rc);
}
static int d_rw_destroy(DarwinRwlock* r) { return linux_to_darwin_errno(pthread_rwlock_destroy(get_rw(r))); }
static int d_rw_rdlock(DarwinRwlock* r) { return linux_to_darwin_errno(pthread_rwlock_rdlock(get_rw(r))); }
static int d_rw_wrlock(DarwinRwlock* r) { return linux_to_darwin_errno(pthread_rwlock_wrlock(get_rw(r))); }
static int d_rw_unlock(DarwinRwlock* r) { return linux_to_darwin_errno(pthread_rwlock_unlock(get_rw(r))); }

static int d_attr_init(DarwinAttr* a) {
  a->impl = static_cast<pthread_attr_t*>(malloc(sizeof(pthread_attr_t)));
  a->sig = kReadySig;
  return a->impl ? pthread_attr_init(a->impl) : ENOMEM;
}
static int d_attr_destroy(DarwinAttr* a) {
  if (!a || !a->impl) return 0;
  int r = pthread_attr_destroy(a->impl);
  free(a->impl);
  a->impl = nullptr;
  return r;
}
static int d_attr_setstacksize(DarwinAttr* a, size_t sz) {
  return (a && a->impl) ? pthread_attr_setstacksize(a->impl, sz) : EINVAL;
}
static int d_pthread_create(pthread_t* t, const DarwinAttr* a, void* (*fn)(void*), void* arg) {
  return pthread_create(t, (a && a->impl) ? a->impl : nullptr, fn, arg);
}
static int d_pthread_setname_np(const char* name) {
  return pthread_setname_np(pthread_self(), name ? name : "");
}
static void* d_pthread_get_stackaddr_np(pthread_t t) {
  pthread_attr_t attr;
  void* addr = nullptr;
  size_t sz = 0;
  if (pthread_getattr_np(t, &attr) == 0) {
    pthread_attr_getstack(&attr, &addr, &sz);
    pthread_attr_destroy(&attr);
    return static_cast<char*>(addr) + sz;  // Darwin returns TOP (high address) of stack
  }
  return nullptr;
}

// -----------------------------------------------------------------------------
// Signals (Darwin -> Linux numbers)
// -----------------------------------------------------------------------------
static int d_to_l_sig(int s) {
  switch (s) {
    case 10: return SIGBUS;
    case 17: return SIGSTOP;
    case 18: return SIGTSTP;
    case 19: return SIGCONT;
    case 20: return SIGCHLD;
    case 30: return SIGUSR1;
    case 31: return SIGUSR2;
    default: return s;
  }
}
struct DarwinSigaction {
  void* handler;
  uint32_t mask;
  int flags;
};
static int d_sigaction(int sig, const DarwinSigaction* act, DarwinSigaction* old) {
  struct sigaction la{}, lo{};
  if (act) {
    la.sa_handler = reinterpret_cast<void (*)(int)>(act->handler);
    la.sa_flags = act->flags;
    sigemptyset(&la.sa_mask);
  }
  int r = sigaction(d_to_l_sig(sig), act ? &la : nullptr, old ? &lo : nullptr);
  if (r == 0 && old) {
    old->handler = reinterpret_cast<void*>(lo.sa_handler);
    old->mask = 0;
    old->flags = lo.sa_flags;
  }
  return sync_err(r);
}
static void* d_signal(int sig, void* fn) {
  return reinterpret_cast<void*>(signal(d_to_l_sig(sig), reinterpret_cast<void (*)(int)>(fn)));
}

// -----------------------------------------------------------------------------
// Boehm GC Mach thread stop-the-world shim (mach_thread_self / thread_suspend / resume)
// -----------------------------------------------------------------------------
struct DarwinArm64State {
  uint64_t x[29];
  uint64_t fp;
  uint64_t lr;
  uint64_t sp;
  uint64_t pc;
  uint32_t cpsr;
  uint32_t pad;
};
struct TrackedThread {
  pthread_t pt;
  sem_t ack_sem;
  sem_t resume_sem;
  std::atomic<int> suspended{0};
  DarwinArm64State state{};
};
static std::mutex g_thr_mtx;
static std::unordered_map<uint32_t, TrackedThread*> g_threads;
static std::atomic<uint32_t> g_next_port{100};
static thread_local uint32_t t_mach_port = 0;
static std::once_flag g_gc_sig_once;
static uint32_t g_mach_task_self = 1;

static void gc_suspend_handler(int, siginfo_t*, void* uctx_void) {
  uint32_t port = t_mach_port;
  TrackedThread* tt = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_thr_mtx);
    auto it = g_threads.find(port);
    if (it != g_threads.end()) tt = it->second;
  }
  if (!tt) return;
  auto* uc = static_cast<ucontext_t*>(uctx_void);
  memcpy(tt->state.x, uc->uc_mcontext.regs, sizeof(tt->state.x));
  tt->state.fp = uc->uc_mcontext.regs[29];
  tt->state.lr = uc->uc_mcontext.regs[30];
  tt->state.sp = uc->uc_mcontext.sp;
  tt->state.pc = uc->uc_mcontext.pc;
  tt->state.cpsr = static_cast<uint32_t>(uc->uc_mcontext.pstate);
  sem_post(&tt->ack_sem);
  while (sem_wait(&tt->resume_sem) != 0) {}
}

static void ensure_gc_signal() {
  std::call_once(g_gc_sig_once, [] {
    struct sigaction sa{};
    sa.sa_sigaction = gc_suspend_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR2, &sa, nullptr);
  });
}

static uint32_t d_mach_thread_self() {
  ensure_gc_signal();
  if (t_mach_port == 0) {
    uint32_t port = g_next_port.fetch_add(1);
    auto* tt = new TrackedThread();
    tt->pt = pthread_self();
    sem_init(&tt->ack_sem, 0, 0);
    sem_init(&tt->resume_sem, 0, 0);
    {
      std::lock_guard<std::mutex> lk(g_thr_mtx);
      g_threads[port] = tt;
    }
    t_mach_port = port;
  }
  return t_mach_port;
}
static int d_mach_port_deallocate(uint32_t, uint32_t) { return 0; }
static int d_thread_suspend(uint32_t port) {
  if (port == t_mach_port) return 0;
  TrackedThread* tt = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_thr_mtx);
    auto it = g_threads.find(port);
    if (it != g_threads.end()) tt = it->second;
  }
  if (!tt) return 0;
  if (tt->suspended.fetch_add(1) == 0) {
    if (pthread_kill(tt->pt, SIGUSR2) == 0) {
      while (sem_wait(&tt->ack_sem) != 0) {}
    }
  }
  return 0;
}
static int d_thread_resume(uint32_t port) {
  if (port == t_mach_port) return 0;
  TrackedThread* tt = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_thr_mtx);
    auto it = g_threads.find(port);
    if (it != g_threads.end()) tt = it->second;
  }
  if (!tt) return 0;
  if (tt->suspended.fetch_sub(1) == 1) {
    sem_post(&tt->resume_sem);
  }
  return 0;
}

// -----------------------------------------------------------------------------
// Mach time, dyld synthetic image header, NSGet*, Apple math / chk shims
// -----------------------------------------------------------------------------
struct MachTimebaseInfo { uint32_t numer; uint32_t denom; };
static uint64_t d_mach_abs_time() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}
static int d_mach_timebase(MachTimebaseInfo* info) {
  if (info) { info->numer = 1; info->denom = 1; }
  return 0;
}

struct FakeMachHeader64 {
  uint32_t magic;
  uint32_t cputype;
  uint32_t cpusubtype;
  uint32_t filetype;
  uint32_t ncmds;
  uint32_t sizeofcmds;
  uint32_t flags;
  uint32_t reserved;
};
struct FakeSection64 {
  char sectname[16];
  char segname[16];
  uint64_t addr;
  uint64_t size;
  uint32_t offset;
  uint32_t align;
  uint32_t reloff;
  uint32_t nreloc;
  uint32_t flags;
  uint32_t reserved[3];
};
static FakeMachHeader64 g_fake_hdr = {0xFEEDFACFu, 0x0100000Cu, 0, 6, 0, 0, 0, 0};
static FakeSection64 g_il2cpp_sect{};
static uint32_t d_dyld_image_count() { return 1; }
static const void* d_dyld_get_image_header(uint32_t idx) { return idx == 0 ? &g_fake_hdr : nullptr; }
static const char* d_dyld_get_image_name(uint32_t idx) { return idx == 0 ? "libil2cpp.so" : nullptr; }
static intptr_t d_dyld_get_slide(uint32_t) { return 0; }
static const FakeSection64* d_getsectbyname(const void*, const char* seg, const char* sect) {
  if (g_hdr && seg && sect && strcmp(seg, "__TEXT") == 0 && strcmp(sect, "il2cpp") == 0) {
    memset(&g_il2cpp_sect, 0, sizeof(g_il2cpp_sect));
    strncpy(g_il2cpp_sect.sectname, "il2cpp", 16);
    strncpy(g_il2cpp_sect.segname, "__TEXT", 16);
    g_il2cpp_sect.addr = reinterpret_cast<uint64_t>(g_img_base + g_hdr->il2cpp_va);
    g_il2cpp_sect.size = g_hdr->il2cpp_size;
    return &g_il2cpp_sect;
  }
  return nullptr;
}
static int d_nsget_exe_path(char* buf, uint32_t* sz) {
  static const char* kPath = "/data/local/tmp/libil2cpp.so";
  uint32_t need = static_cast<uint32_t>(strlen(kPath) + 1);
  if (!sz) return -1;
  if (!buf || *sz < need) { *sz = need; return -1; }
  memcpy(buf, kPath, need);
  *sz = need;
  return 0;
}
static char*** d_nsget_environ() { return &environ; }

struct SinCosD { double s, c; };
struct SinCosF { float s, c; };
static SinCosD d_sincos(double x) { return {sin(x), cos(x)}; }
static SinCosF d_sincosf(float x) { return {sinf(x), cosf(x)}; }
static float d_exp10f(float x) { return powf(10.0f, x); }
static void d_memset_pat16(void* b, const void* pat16, size_t len) {
  auto* dst = static_cast<uint8_t*>(b);
  const auto* p = static_cast<const uint8_t*>(pat16);
  size_t i = 0;
  for (; i + 16 <= len; i += 16) memcpy(dst + i, p, 16);
  if (i < len) memcpy(dst + i, p, len - i);
}
static void* d_memmove_chk(void* dst, const void* src, size_t len, size_t) {
  return memmove(dst, src, len);
}
static void* d_memset_chk(void* dst, int c, size_t len, size_t) {
  return memset(dst, c, len);
}
static void d_chk_fail() { rt_log("FATAL: stack canary corrupted"); abort(); }
static int d_maskrune(int c, unsigned long f) {
  if (c < 0 || c > 127) return 0;
  if ((f & 0x0100) && isalpha(c)) return 1;
  if ((f & 0x0200) && iscntrl(c)) return 1;
  if ((f & 0x0400) && isdigit(c)) return 1;
  if ((f & 0x0800) && isgraph(c)) return 1;
  if ((f & 0x1000) && islower(c)) return 1;
  if ((f & 0x2000) && ispunct(c)) return 1;
  if ((f & 0x4000) && isspace(c)) return 1;
  if ((f & 0x8000) && isupper(c)) return 1;
  if ((f & 0x10000) && isxdigit(c)) return 1;
  return 0;
}
static int d_tolower(int c) { return tolower(c); }
static int d_backtrace(void**, int) { return 0; }
static int d_getpagesize() { return static_cast<int>(sysconf(_SC_PAGESIZE)); }
static void d_chkstk_darwin() {}
static uintptr_t g_stack_guard = 0x595E9FBD94FDA766ULL;
static uint8_t g_rune_locale[4096];

// POSIX wrapper forwarding with errno sync (also handles setlocale/newlocale cleanly)
static void d_bzero(void* p, size_t n) { memset(p, 0, n); }
static int d_bind(int fd, const void* addr, socklen_t len) {
  struct sockaddr_storage ss;
  socklen_t l = darwin_to_linux_sa(addr, len, &ss);
  return sync_err(bind(fd, reinterpret_cast<struct sockaddr*>(&ss), l));
}
static int d_listen(int fd, int backlog) { return sync_err(listen(fd, backlog)); }
static int d_getsockname(int fd, void* addr, socklen_t* len) {
  struct sockaddr_storage ss;
  socklen_t l = sizeof(ss);
  int r = getsockname(fd, reinterpret_cast<struct sockaddr*>(&ss), &l);
  if (r == 0 && addr && len) linux_to_darwin_sa(&ss, l, addr, len);
  return sync_err(r);
}
static int d_getpeername(int fd, void* addr, socklen_t* len) {
  struct sockaddr_storage ss;
  socklen_t l = sizeof(ss);
  int r = getpeername(fd, reinterpret_cast<struct sockaddr*>(&ss), &l);
  if (r == 0 && addr && len) linux_to_darwin_sa(&ss, l, addr, len);
  return sync_err(r);
}
static ssize_t d_sendto(int fd, const void* buf, size_t len, int flags, const void* addr, socklen_t alen) {
  struct sockaddr_storage ss;
  socklen_t l = addr ? darwin_to_linux_sa(addr, alen, &ss) : 0;
  ssize_t r = sendto(fd, buf, len, d_to_l_msgflags(flags),
                     addr ? reinterpret_cast<struct sockaddr*>(&ss) : nullptr, l);
  if (r < 0) record_linux_errno(errno);
  return r;
}
static ssize_t d_recv(int fd, void* buf, size_t len, int flags) {
  ssize_t r = recv(fd, buf, len, d_to_l_msgflags(flags) & ~MSG_NOSIGNAL);
  if (r < 0) record_linux_errno(errno);
  return r;
}
static uint32_t d_pthread_mach_thread_np(pthread_t pt) {
  ensure_gc_signal();
  std::lock_guard<std::mutex> lk(g_thr_mtx);
  for (const auto& kv : g_threads) {
    if (pthread_equal(kv.second->pt, pt)) return kv.first;
  }
  uint32_t port = g_next_port.fetch_add(1);
  auto* tt = new TrackedThread();
  tt->pt = pt;
  sem_init(&tt->ack_sem, 0, 0);
  sem_init(&tt->resume_sem, 0, 0);
  g_threads[port] = tt;
  return port;
}
static int d_thread_get_state(uint32_t port, int flavor, void* state_out, uint32_t* count) {
  if (flavor != 6 || !state_out || !count || *count < 68) return 4;  // KERN_INVALID_ARGUMENT
  TrackedThread* tt = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_thr_mtx);
    auto it = g_threads.find(port);
    if (it != g_threads.end()) tt = it->second;
  }
  if (!tt) return 4;
  memcpy(state_out, &tt->state, sizeof(DarwinArm64State));
  *count = 68;  // ARM_THREAD_STATE64_COUNT (272 bytes / 4)
  return 0;
}
static int d_close(int fd) { return sync_err(close(fd)); }
static ssize_t d_read(int fd, void* b, size_t n) {
  ssize_t r = read(fd, b, n);
  if (r < 0) record_linux_errno(errno);
  return r;
}
static ssize_t d_write(int fd, const void* b, size_t n) {
  ssize_t r = write(fd, b, n);
  if (r < 0) record_linux_errno(errno);
  return r;
}
static int d_setjmp(sigjmp_buf env) { return setjmp(env); }
static int d_pthread_setcancelstate(int, int*) { return 0; }  // Bionic has no thread cancellation

// Wrap getaddrinfo to allow rt_net.cpp interception for gatekeeper.hardlightgames.com
static int d_getaddrinfo(const char* node, const char* service, const struct addrinfo* hints,
                         struct addrinfo** res) {
  return rt_net_getaddrinfo(node, service, hints, reinterpret_cast<void**>(res));
}

#define E(n, f) {n, reinterpret_cast<void*>(f)}
#define M1(f) static_cast<double (*)(double)>(f)
#define M2(f) static_cast<double (*)(double, double)>(f)

const CcrSym g_darwin_syms[] = {
    E("___error", d_error),
    E("___stack_chk_fail", d_chk_fail),
    E("___stack_chk_guard", &g_stack_guard),
    E("___chkstk_darwin", d_chkstk_darwin),
    E("___stdoutp", &stdout),
    E("__DefaultRuneLocale", g_rune_locale),
    E("___maskrune", d_maskrune),
    E("___tolower", d_tolower),
    E("___memmove_chk", d_memmove_chk),
    E("___memset_chk", d_memset_chk),
    E("___snprintf_chk", d_snprintf_chk),
    E("___vsnprintf_chk", ccr_d_vsnprintf_chk),
    E("___sincos_stret", d_sincos),
    E("___sincosf_stret", d_sincosf),
    E("___exp10f", d_exp10f),
    E("_memset_pattern16", d_memset_pat16),
    E("__NSGetEnviron", d_nsget_environ),
    E("__NSGetExecutablePath", d_nsget_exe_path),
    E("__dyld_image_count", d_dyld_image_count),
    E("__dyld_get_image_header", d_dyld_get_image_header),
    E("__dyld_get_image_name", d_dyld_get_image_name),
    E("__dyld_get_image_vmaddr_slide", d_dyld_get_slide),
    E("_getsectbynamefromheader_64", d_getsectbyname),
    E("_mach_absolute_time", d_mach_abs_time),
    E("_mach_timebase_info", d_mach_timebase),
    E("_mach_thread_self", d_mach_thread_self),
    E("_mach_port_deallocate", d_mach_port_deallocate),
    E("_mach_task_self_", &g_mach_task_self),
    E("_thread_suspend", d_thread_suspend),
    E("_thread_resume", d_thread_resume),
    E("_thread_get_state", d_thread_get_state),
    E("_backtrace", d_backtrace),
    E("_getpagesize", d_getpagesize),
    E("_getrlimit", d_getrlimit),
    E("_getrusage", d_getrusage),
    E("_sysctl", d_sysctl),
    E("_open", d_open),
    E("_fcntl", d_fcntl),
    E("_ioctl", d_ioctl),
    E("_stat", d_stat),
    E("_fstat", d_fstat),
    E("_lstat", d_lstat),
    E("_opendir", d_opendir),
    E("_readdir", d_readdir),
    E("_closedir", d_closedir),
    E("_mmap", d_mmap),
    E("_munmap", munmap),
    E("_mprotect", mprotect),
    E("_socket", d_socket),
    E("_bind", d_bind),
    E("_listen", d_listen),
    E("_getsockname", d_getsockname),
    E("_getpeername", d_getpeername),
    E("_connect", d_connect),
    E("_accept", d_accept),
    E("_setsockopt", d_setsockopt),
    E("_getsockopt", d_getsockopt),
    E("_send", d_send),
    E("_sendto", d_sendto),
    E("_recv", d_recv),
    E("_recvfrom", d_recvfrom),
    E("_sendmsg", d_sendmsg),
    E("_recvmsg", d_recvmsg),
    E("_shutdown", shutdown),
    E("_getaddrinfo", d_getaddrinfo),
    E("_freeaddrinfo", freeaddrinfo),
    E("_getnameinfo", getnameinfo),
    E("_getifaddrs", getifaddrs),
    E("_freeifaddrs", freeifaddrs),
    E("_if_nametoindex", if_nametoindex),
    E("_inet_ntop", inet_ntop),
    E("_inet_pton", inet_pton),
    E("_gethostname", gethostname),
    E("_pthread_mutexattr_init", d_mtxattr_init),
    E("_pthread_mutexattr_destroy", d_mtxattr_destroy),
    E("_pthread_mutexattr_settype", d_mtxattr_settype),
    E("_pthread_mutex_init", d_mtx_init),
    E("_pthread_mutex_destroy", d_mtx_destroy),
    E("_pthread_mutex_lock", d_mtx_lock),
    E("_pthread_mutex_trylock", d_mtx_trylock),
    E("_pthread_mutex_unlock", d_mtx_unlock),
    E("_pthread_cond_init", d_cond_init),
    E("_pthread_cond_destroy", d_cond_destroy),
    E("_pthread_cond_signal", d_cond_signal),
    E("_pthread_cond_broadcast", d_cond_broadcast),
    E("_pthread_cond_wait", d_cond_wait),
    E("_pthread_cond_timedwait", d_cond_timedwait),
    E("_pthread_cond_timedwait_relative_np", d_cond_timedwait_rel),
    E("_pthread_rwlock_init", d_rw_init),
    E("_pthread_rwlock_destroy", d_rw_destroy),
    E("_pthread_rwlock_rdlock", d_rw_rdlock),
    E("_pthread_rwlock_wrlock", d_rw_wrlock),
    E("_pthread_rwlock_unlock", d_rw_unlock),
    E("_pthread_attr_init", d_attr_init),
    E("_pthread_attr_destroy", d_attr_destroy),
    E("_pthread_attr_setstacksize", d_attr_setstacksize),
    E("_pthread_create", d_pthread_create),
    E("_pthread_join", pthread_join),
    E("_pthread_detach", pthread_detach),
    E("_pthread_equal", pthread_equal),
    E("_pthread_mach_thread_np", d_pthread_mach_thread_np),
    E("_pthread_self", pthread_self),
    E("_pthread_key_create", pthread_key_create),
    E("_pthread_key_delete", pthread_key_delete),
    E("_pthread_getspecific", pthread_getspecific),
    E("_pthread_setspecific", pthread_setspecific),
    E("_pthread_atfork", pthread_atfork),
    E("_pthread_setcancelstate", d_pthread_setcancelstate),
    E("_pthread_setname_np", d_pthread_setname_np),
    E("_pthread_get_stackaddr_np", d_pthread_get_stackaddr_np),
    E("_sigaction", d_sigaction),
    E("_signal", d_signal),
    E("__setjmp", d_setjmp),
    E("_abort", abort),
    E("_access", access),
    E("_acos", M1(acos)),
    E("_acosf", acosf),
    E("_atan", M1(atan)),
    E("_atan2", M2(atan2)),
    E("_atan2f", atan2f),
    E("_atanf", atanf),
    E("_atexit", atexit),
    E("_atoi", atoi),
    E("_atol", atol),
    E("_bsearch", bsearch),
    E("_bzero", d_bzero),
    E("_calloc", calloc),
    E("_chmod", chmod),
    E("_clock", clock),
    E("_close", d_close),
    E("_cos", M1(cos)),
    E("_cosf", cosf),
    E("_difftime", difftime),
    E("_div", static_cast<div_t (*)(int, int)>(div)),
    E("_dlclose", dlclose),
    E("_dlopen", dlopen),
    E("_dlsym", dlsym),
    E("_dup", dup),
    E("_dup2", dup2),
    E("_exit", exit),
    E("_exp", M1(exp)),
    E("_exp2f", exp2f),
    E("_expf", expf),
    E("_fclose", fclose),
    E("_fflush", fflush),
    E("_fmod", M2(fmod)),
    E("_fmodf", fmodf),
    E("_fopen", fopen),
    E("_free", free),
    E("_freelocale", freelocale),
    E("_fseek", fseek),
    E("_fsync", fsync),
    E("_ftruncate", ftruncate),
    E("_getcwd", getcwd),
    E("_getenv", getenv),
    E("_gettimeofday", gettimeofday),
    E("_gmtime", gmtime),
    E("_hypot", M2(hypot)),
    E("_isatty", isatty),
    E("_localtime", localtime),
    E("_log", M1(log)),
    E("_log10", M1(log10)),
    E("_log10f", log10f),
    E("_logb", M1(logb)),
    E("_logf", logf),
    E("_lseek", lseek),
    E("_malloc", malloc),
    E("_memchr", static_cast<void* (*)(void*, int, size_t)>(memchr)),
    E("_memcmp", memcmp),
    E("_memcpy", memcpy),
    E("_memmove", memmove),
    E("_memset", memset),
    E("_mkdir", mkdir),
    E("_mktime", mktime),
    E("_modf", static_cast<double (*)(double, double*)>(modf)),
    E("_nanosleep", nanosleep),
    E("_newlocale", newlocale),
    E("_pipe", pipe),
    E("_poll", poll),
    E("_posix_memalign", posix_memalign),
    E("_pow", M2(pow)),
    E("_powf", powf),
    E("_qsort", qsort),
    E("_raise", raise),
    E("_read", d_read),
    E("_realloc", realloc),
    E("_realpath", realpath),
    E("_rename", rename),
    E("_rmdir", rmdir),
    E("_scalbn", static_cast<double (*)(double, int)>(scalbn)),
    E("_sched_yield", sched_yield),
    E("_select", select),
    E("_setenv", setenv),
    E("_setlocale", setlocale),
    E("_sin", M1(sin)),
    E("_sinf", sinf),
    E("_fprintf", d_fprintf),
    E("_printf", d_printf),
    E("_snprintf", d_snprintf),
    E("_sprintf", d_sprintf),
    E("_sscanf", d_sscanf),
    E("_strchr", static_cast<char* (*)(char*, int)>(strchr)),
    E("_strcmp", strcmp),
    E("_strcpy", strcpy),
    E("_strdup", strdup),
    E("_strftime", strftime),
    E("_strlcpy", strlcpy),
    E("_strlen", strlen),
    E("_strncmp", strncmp),
    E("_strncpy", strncpy),
    E("_strrchr", static_cast<char* (*)(char*, int)>(strrchr)),
    E("_strstr", static_cast<char* (*)(char*, const char*)>(strstr)),
    E("_strtod", strtod),
    E("_strtol", strtol),
    E("_strtoll", strtoll),
    E("_strtoul", strtoul),
    E("_strtoull", strtoull),
    E("_sysconf", sysconf),
    E("_tan", M1(tan)),
    E("_tanf", tanf),
    E("_tcgetattr", tcgetattr),
    E("_tcsetattr", tcsetattr),
    E("_time", time),
    E("_uname", uname),
    E("_unlink", unlink),
    E("_unsetenv", unsetenv),
    E("_vfprintf", ccr_d_vfprintf),
    E("_vsnprintf", ccr_d_vsnprintf),
    E("_write", d_write),
    {nullptr, nullptr},
};
