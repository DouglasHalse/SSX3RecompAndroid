/* Minimal POSIX file API for the MSVC host benchmark build. Only the files
 * bench/run.py compiles on MSVC see this; the game and test builds do not. */
#ifndef SSX3_BENCH_MSVC_UNISTD_H
#define SSX3_BENCH_MSVC_UNISTD_H

#include <io.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <direct.h>
#include <process.h>
#include <stdarg.h>

#ifndef _SSIZE_T_DEFINED
typedef long long ssize_t;
#define _SSIZE_T_DEFINED
#endif
#ifndef _OFF_T_DEFINED
typedef long long off_t;
#define _OFF_T_DEFINED
#endif

#ifndef O_RDONLY
#define O_RDONLY _O_RDONLY
#endif
#ifndef O_WRONLY
#define O_WRONLY _O_WRONLY
#endif
#ifndef O_RDWR
#define O_RDWR _O_RDWR
#endif
#ifndef O_CREAT
#define O_CREAT _O_CREAT
#endif
#ifndef O_TRUNC
#define O_TRUNC _O_TRUNC
#endif
#ifndef O_APPEND
#define O_APPEND _O_APPEND
#endif
#ifndef O_BINARY
#define O_BINARY _O_BINARY
#endif

static __inline int bench_msvc_open(const char *path, int flags, ...)
{
    int mode = 0;
    if (flags & _O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return _open(path, flags | _O_BINARY, mode);
}

static __inline ssize_t bench_msvc_pread(int fd, void *buf, size_t n, off_t off)
{
    if (_lseeki64(fd, (long long)off, SEEK_SET) < 0)
        return -1;
    return _read(fd, buf, (unsigned int)n);
}

#define open(...) bench_msvc_open(__VA_ARGS__)
#define close _close
#define read _read
#define write _write
#define lseek _lseeki64
#define pread bench_msvc_pread
#define fsync _commit
#define mkdir(p, m) _mkdir(p)
#define rmdir _rmdir
#define unlink _unlink
#define getpid _getpid

#endif
