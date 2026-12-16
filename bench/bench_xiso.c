/* Disc-image import (src/android/xiso.c) on a generated XDVDFS image.
 * xiso_probe is what the launcher's IMPORTER runs when a file is picked;
 * xiso_extract is the first-run copy of the whole tree to app storage. */
#include "bench.h"
#include "../src/android/xiso.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *work_path(const char *work_dir, const char *name)
{
    size_t n = strlen(work_dir) + strlen(name) + 2;
    char *p = (char *)malloc(n);
    if (p)
        snprintf(p, n, "%s/%s", work_dir, name);
    return p;
}

/* A probe is a couple of lseeks + directory-table reads + the XBE header and
 * certificate reads (no file data); on a warm page cache it is far below one
 * millisecond, so the workload repeats it and reports the per-probe cost. */
#define PROBE_REPEATS 200

int bench_xiso_probe(const char *work_dir)
{
    char *path = work_path(work_dir, BENCH_XISO_IMAGE);
    xiso_info info;
    char msg[512] = "";
    double t0, ms;
    int fd, rc, i = 0;

    if (!path)
        return bench_error("xiso_probe", "out of memory");
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        rc = bench_error("xiso_probe", "cannot open %s (run bench/run.py first)", path);
        free(path);
        return rc;
    }
    t0 = bench_now_ms();
    for (i = 0; i < PROBE_REPEATS; i++) {
        msg[0] = 0;
        rc = xiso_probe(fd, &info, msg, sizeof msg);
        if (rc != 0)
            break;
    }
    ms = bench_now_ms() - t0;
    close(fd);
    free(path);
    if (rc != 0)
        return bench_error("xiso_probe", "probe failed: %s", msg);
    if (!info.matches_this_port || info.title_id != XISO_TITLE_ID)
        return bench_error("xiso_probe", "not the PAL image: title=0x%08X xbe=%u",
                           info.title_id, info.xbe_size);
    bench_report("xiso_probe", ms,
                 "probes=%d us_per_probe=%.1f title=0x%08X xbe=%u image_bytes=%llu",
                 PROBE_REPEATS, ms * 1000.0 / (double)PROBE_REPEATS,
                 info.title_id, info.xbe_size, (unsigned long long)info.image_size);
    return 0;
}

typedef struct {
    unsigned long long files;
    unsigned long long total;
} Progress;

static void on_progress(void *user, const char *path, unsigned long long done,
                        unsigned long long total)
{
    Progress *p = (Progress *)user;
    (void)done;
    if (path && path[0]) {
        p->files++;
    } else if (total) {
        p->total = total;
    }
}

static int check_marker(const char *work_dir)
{
    char *path = work_path(work_dir, BENCH_XISO_OUT "/" BENCH_XISO_MARKER);
    unsigned char buf[4096];
    unsigned char want[4096];
    FILE *f;
    size_t n, i;

    if (!path)
        return 0;
    if (!(f = fopen(path, "rb"))) {
        free(path);
        return 0;
    }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    free(path);
    if (n != sizeof buf)
        return 0;
    memset(want, 0x5A, sizeof want);
    for (i = 0; i < sizeof buf; i++) {
        if (buf[i] != want[i])
            return 0;
    }
    return 1;
}

int bench_xiso_extract(const char *work_dir)
{
    char *img = work_path(work_dir, BENCH_XISO_IMAGE);
    char *out = work_path(work_dir, BENCH_XISO_OUT);
    Progress pr;
    char msg[512] = "";
    double t0, ms;
    int fd, rc;

    if (!img || !out) {
        free(img);
        free(out);
        return bench_error("xiso_extract", "out of memory");
    }
    fd = open(img, O_RDONLY);
    if (fd < 0) {
        rc = bench_error("xiso_extract", "cannot open %s (run bench/run.py first)", img);
        free(img);
        free(out);
        return rc;
    }
    memset(&pr, 0, sizeof pr);
    t0 = bench_now_ms();
    rc = xiso_extract(fd, out, on_progress, &pr, msg, sizeof msg);
    ms = bench_now_ms() - t0;
    close(fd);
    free(img);
    free(out);
    if (rc != 0)
        return bench_error("xiso_extract", "extract failed: %s", msg);
    if (!pr.files || !pr.total)
        return bench_error("xiso_extract", "no progress reported");
    if (!check_marker(work_dir))
        return bench_error("xiso_extract", "extracted marker is missing or wrong");
    bench_report("xiso_extract", ms, "files=%llu total_bytes=%llu",
                 pr.files, pr.total);
    return 0;
}
