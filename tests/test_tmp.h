/* tests/test_tmp.h: a scratch directory that works on Windows and POSIX. */
#ifndef TEST_TMP_H
#define TEST_TMP_H

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
# include <direct.h>
# include <io.h>
# include <process.h>
# define test_unlink _unlink
# define test_rmdir _rmdir
#else
# include <unistd.h>
# define test_unlink unlink
# define test_rmdir rmdir
#endif

static int test_tmpdir(char *out, size_t n, const char *tag)
{
#ifdef _WIN32
    snprintf(out, n, "%s/%s_%lu", getenv("TEMP") ? getenv("TEMP") : ".", tag,
             (unsigned long)_getpid());
    if (_mkdir(out) != 0 && errno != EEXIST)
        return 0;
#else
    snprintf(out, n, "%s/%s.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", tag);
    if (!mkdtemp(out))
        return 0;
#endif
    return 1;
}

/* truncate(path, size): shorten a file, portably. */
static int test_truncate(const char *path, long size)
{
#ifdef _WIN32
    FILE *f = fopen(path, "r+b");
    int rc;
    if (!f)
        return -1;
    rc = _chsize_s(_fileno(f), (long long)size);
    fclose(f);
    return rc == 0 ? 0 : -1;
#else
    return truncate(path, (off_t)size);
#endif
}

/* setenv/unsetenv, portably (MSVC: _putenv_s). */
static int test_setenv(const char *k, const char *v)
{
#ifdef _WIN32
    return _putenv_s(k, v);
#else
    return setenv(k, v, 1);
#endif
}

static int test_unsetenv(const char *k)
{
#ifdef _WIN32
    return _putenv_s(k, "");
#else
    return unsetenv(k);
#endif
}

#endif /* TEST_TMP_H */
