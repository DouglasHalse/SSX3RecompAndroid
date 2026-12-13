/* HD texture replacement and the texture dump it is built from.
 *
 * The game's textures are identified by a hash of their decoded pixels
 * (A8R8G8B8, width, height): independent of where the title put them, of
 * the format they are stored in and of a palette's address, so the same
 * texture has the same key in every run.
 *
 * RECOMP_TEX_DUMP=<dir>: every texture decoded for the first time is
 * written to <dir>/<key>_<w>x<h>_f<format>.tga (once per key) -- the set
 * tools/hdtex_match.py matches replacement images against. A surface the
 * game redraws every frame (the rider's shadow) is written for its first 8
 * frames only, not per frame.
 *
 * RECOMP_HDTEX=<dir> (default "hd-textures": Bl4ckH4nd's SSX 3 PS2 pack,
 * https://gbatemp.net/threads/my-ps2-packs.621422/; 0 = off): ssx3_map.txt
 * in that folder maps keys to its DDS files, one per
 * line, "<key> <file.dds> [a2]" (a2: the file's alpha is on the PS2's
 * 0..128 scale, doubled when sampled). A mapped texture is drawn from the DDS (BC7,
 * all its mip levels) instead of the game's own pixels; the texture
 * coordinates are normalised by the game's size (vkr_backend.c), so any
 * replacement size works. Only BC7 DDS files (DX10 header, DXGI 98/99).
 */
#include "../log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define mkdir_one(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#define mkdir_one(p) mkdir(p, 0755)
#endif
#include "vkr.h"
#include "vkr_hdtex.h"

static int s_init;
static int s_off;                       /* replacements switched off */
static volatile int s_want = -1;        /* hdtex_request: 1 on, 0 off, -1 none */
static char s_dump_dir[512];
static char s_hd_dir[512];

/* Texture packs, highest priority first: the enabled asset mods' textures/
 * (last in mods/load-order.txt first), then the HD pack (s_hd_pack, -1 =
 * none). RECOMP_HDTEX=0 / F4 / the settings menu switch only the HD pack's
 * entries off (s_off); the map itself never changes after init, so the
 * preload thread can walk it. */
#define MAX_PACKS 65
static char s_packs[MAX_PACKS][600];
static int s_npacks, s_hd_pack = -1;

/* state: HD_NONE until someone claims the entry, HD_LOADING while its file
 * is read, then HD_READY (data/len/w/h/mips hold the BC7 levels) or
 * HD_FAILED. The preload thread claims entries in order; the executor
 * claims one the preload has not reached yet and reads it itself. */
enum { HD_NONE, HD_LOADING, HD_READY, HD_FAILED };
typedef struct {
    uint64_t key; char *file; uint32_t flags; int pack; size_t seq;
    volatile long state;
    uint8_t *data; size_t len; uint32_t w, h, mips;
} MapEntry;
static MapEntry *s_map;
static size_t s_nmap;

static uint64_t *s_dumped;       /* open addressing; 0 = empty */
static size_t s_dumped_cap, s_ndumped;

static unsigned s_hd_loaded, s_hd_fail;

static double now_ms_hd(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#endif
}

/* By key, then by pack priority and line, so the first of a key is the one kept. */
static int cmp_entry(const void *a, const void *b)
{
    const MapEntry *x = (const MapEntry *)a, *y = (const MapEntry *)b;
    if (x->key != y->key)
        return x->key < y->key ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}

static size_t s_cap;

/* Adds one pack's ssx3_map.txt. Returns the number of lines it mapped. */
static size_t load_map(const char *dir, int pack)
{
    char path[700], line[600];
    FILE *f;
    size_t before = s_nmap;
    snprintf(path, sizeof path, "%s/ssx3_map.txt", dir);
    if (!(f = fopen(path, "r")))
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *name;
        uint64_t key;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == ';' || *p == '\n' || !*p)
            continue;
        key = strtoull(p, &name, 16);
        while (*name == ' ' || *name == '\t')
            name++;
        name[strcspn(name, "\r\n")] = 0;
        {
            char *sp = strchr(name, ' ');
            uint32_t fl = 0;
            if (sp) {
                *sp++ = 0;
                if (strstr(sp, "a2"))
                    fl |= VKR_TEX_ALPHA2;
            }
            if (!key || !*name)
                continue;
            if (s_nmap == s_cap) {
                s_cap = s_cap ? s_cap * 2 : 1024;
                s_map = (MapEntry *)realloc(s_map, s_cap * sizeof *s_map);
            }
            s_map[s_nmap].flags = fl;
        }
        s_map[s_nmap].key = key;
        s_map[s_nmap].file = strdup(name);
        s_map[s_nmap].state = HD_NONE;
        s_map[s_nmap].data = NULL;
        s_map[s_nmap].len = 0;
        s_map[s_nmap].pack = pack;
        s_map[s_nmap].seq = s_nmap;
        s_nmap++;
    }
    fclose(f);
    log_msg(LOG_INFO, "HDTEX", "%zu replacement textures mapped (%s)", s_nmap - before, path);
    return s_nmap - before;
}

/* One entry per key: the highest-priority pack's. */
static void finish_map(void)
{
    size_t i, n = 0;
    qsort(s_map, s_nmap, sizeof *s_map, cmp_entry);
    for (i = 0; i < s_nmap; i++) {
        if (n && s_map[n - 1].key == s_map[i].key) {
            free(s_map[i].file);
            continue;
        }
        s_map[n++] = s_map[i];
    }
    s_nmap = n;
}

static void add_pack(const char *dir)
{
    if (s_npacks < MAX_PACKS && load_map(dir, s_npacks))
        snprintf(s_packs[s_npacks++], sizeof s_packs[0], "%s", dir);
}

/* The pack's default place: "hd-textures" in the working directory, else
 * next to the exe, else one folder up -- the launcher starts the game in
 * the exe's folder, and a local build's exe sits in build\ while the pack
 * is in the project folder (the HD textures silently stayed off there). */
static int has_map(const char *dir)
{
    char path[1100];
    FILE *f;
    snprintf(path, sizeof path, "%s/ssx3_map.txt", dir);
    if (!(f = fopen(path, "rb")))
        return 0;
    fclose(f);
    return 1;
}

static void default_dir(char *out, size_t n)
{
    char exe[1024];
    size_t len = 0;
    snprintf(out, n, "hd-textures");
    if (has_map(out))
        return;
#ifdef _WIN32
    len = GetModuleFileNameA(NULL, exe, sizeof exe);
#elif defined(__linux__)
    {
        ssize_t r = readlink("/proc/self/exe", exe, sizeof exe - 1);
        len = r > 0 ? (size_t)r : 0;
    }
#elif defined(__APPLE__)
    {
        extern int _NSGetExecutablePath(char *buf, uint32_t *size);
        uint32_t sz = sizeof exe;
        len = _NSGetExecutablePath(exe, &sz) == 0 ? strlen(exe) : 0;
    }
#endif
    if (!len || len >= sizeof exe)
        return;
    exe[len] = 0;
    while (len && exe[len - 1] != '/' && exe[len - 1] != '\\')
        len--;
    if (!len)
        return;
    exe[len - 1] = 0;                  /* the exe's folder */
    snprintf(out, n, "%s/hd-textures", exe);
    if (has_map(out))
        return;
#if defined(__APPLE__)
    /* SSX3.app: Contents/MacOS/ssx3_recomp, the pack in Contents/Resources. */
    snprintf(out, n, "%s/../Resources/hd-textures", exe);
    if (has_map(out))
        return;
#endif
    while (len > 1 && exe[len - 2] != '/' && exe[len - 2] != '\\')
        len--;
    if (len > 1) {
        exe[len - 2] = 0;              /* one up */
        snprintf(out, n, "%s/hd-textures", exe);
        if (has_map(out))
            return;
    }
    snprintf(out, n, "hd-textures");
}

static void preload_start(void);
static void preload_skip(void);
#define HD_SET_DONE() preload_skip()

static void init(void)
{
    const char *e;
    if (s_init)
        return;
    s_init = 1;
    if ((e = getenv("RECOMP_TEX_DUMP")) && *e && *e != '0') {
        snprintf(s_dump_dir, sizeof s_dump_dir, "%s", e);
        mkdir_one(s_dump_dir);
        fprintf(stderr, "[HDTEX] dumping textures to %s\n", s_dump_dir);
    }
    {
        extern int xbox_mods_count(void);
        extern const char *xbox_mods_dir(void);
        extern const char *xbox_mods_name(int i);
        char dir[600];
        int i;
        for (i = xbox_mods_count() - 1; i >= 0; i--) {
            snprintf(dir, sizeof dir, "%s/%s/textures", xbox_mods_dir(), xbox_mods_name(i));
            add_pack(dir);
        }
    }
    e = getenv("RECOMP_HDTEX");
    if (e && *e == '0' && !e[1])
        s_off = 1;                     /* hdtex_request(1) turns it on */
    if (e && *e && !(*e == '0' && !e[1]))
        snprintf(s_hd_dir, sizeof s_hd_dir, "%s", e);
    else
        default_dir(s_hd_dir, sizeof s_hd_dir);
    if (s_npacks < MAX_PACKS && load_map(s_hd_dir, s_npacks)) {
        s_hd_pack = s_npacks;
        snprintf(s_packs[s_npacks++], sizeof s_packs[0], "%s", s_hd_dir);
    }
    if (!s_npacks)
        fprintf(stderr, "[HDTEX] no texture packs: the game's own textures\n");
    finish_map();
    if (!s_off)
        preload_start();
    else
        HD_SET_DONE();
}

/* On/off while the game runs (a key, live.c): asked from any thread, done
 * here on the render thread, which is the only one using the map. */
void hdtex_request(int on)
{
    s_want = on ? 1 : 0;
}

int hdtex_enabled(void)
{
    int w = s_want;
    return w >= 0 ? w : !s_off && s_hd_pack >= 0;
}

int hdtex_active(void)
{
    int w;
    init();
    if ((w = s_want) >= 0) {
        s_want = -1;
        s_off = !w;                    /* entries load at first use if the preload did not run */
    }
    return s_dump_dir[0] || (s_nmap && (!s_off || s_npacks > (s_hd_pack >= 0)));
}

uint64_t hdtex_key(const uint32_t *px, uint32_t w, uint32_t h)
{
    uint64_t k = 1469598103934665603ull;
    size_t i, n = (size_t)w * h;
    for (i = 0; i < n; i++)
        k = (k ^ px[i]) * 1099511628211ull;
    k ^= ((uint64_t)w << 40) ^ ((uint64_t)h << 20);
    return k ? k : 1;
}

static int dumped_add(uint64_t key)      /* 1 if new */
{
    size_t i;
    if (s_ndumped * 2 + 2 > s_dumped_cap) {
        size_t cap = s_dumped_cap ? s_dumped_cap * 2 : 4096, j;
        uint64_t *n = (uint64_t *)calloc(cap, sizeof *n);
        for (j = 0; j < s_dumped_cap; j++)
            if (s_dumped[j]) {
                i = (size_t)(s_dumped[j] * 0x9E3779B97F4A7C15ull >> 20) & (cap - 1);
                while (n[i]) i = (i + 1) & (cap - 1);
                n[i] = s_dumped[j];
            }
        free(s_dumped);
        s_dumped = n; s_dumped_cap = cap;
    }
    i = (size_t)(key * 0x9E3779B97F4A7C15ull >> 20) & (s_dumped_cap - 1);
    while (s_dumped[i]) {
        if (s_dumped[i] == key)
            return 0;
        i = (i + 1) & (s_dumped_cap - 1);
    }
    s_dumped[i] = key;
    s_ndumped++;
    return 1;
}

static int dumped_has(uint64_t key)
{
    size_t i;
    if (!s_dumped_cap)
        return 0;
    for (i = (size_t)(key * 0x9E3779B97F4A7C15ull >> 20) & (s_dumped_cap - 1); s_dumped[i];
         i = (i + 1) & (s_dumped_cap - 1))
        if (s_dumped[i] == key)
            return 1;
    return 0;
}

/* 1 if addr is a surface redrawn every frame: its 9th new set of pixels, each
 * less than a second after the last. Up to 8 palettes of one texture are all
 * kept (one seen before does not count). A texture first drawn at such an
 * address within that second is missed. */
#define SEEN_SLOTS 4096
static int redrawn(uint32_t addr, double t_ms)
{
    static struct { uint32_t addr; int used, n; double t; } seen[SEEN_SLOTS];
    size_t h = (size_t)((addr * 0x9E3779B1u) >> 20), i = h, old = h, k;
    for (k = 0; k < 8; k++) {              /* probe; all 8 taken: reuse the oldest */
        i = (h + k) & (SEEN_SLOTS - 1);
        if (!seen[i].used || seen[i].addr == addr)
            break;
        if (seen[i].t < seen[old].t)
            old = i;
    }
    if (k == 8)
        i = old;
    if (!seen[i].used || seen[i].addr != addr) {
        seen[i].used = 1; seen[i].addr = addr; seen[i].n = 1; seen[i].t = t_ms;
        return 0;
    }
    seen[i].n = t_ms - seen[i].t < 1000.0 ? seen[i].n + 1 : 1;
    seen[i].t = t_ms;
    return seen[i].n > 8;
}

void hdtex_dump(uint64_t key, uint32_t addr, double t_ms,
                const uint32_t *px, uint32_t w, uint32_t h, uint32_t format)
{
    char path[1200];
    uint8_t hdr[18];
    FILE *f;
    uint32_t y;
    init();
    if (!s_dump_dir[0] || dumped_has(key) || redrawn(addr, t_ms) || !dumped_add(key))
        return;
    snprintf(path, sizeof path, "%s/%016llx_%ux%u_f%02X.tga", s_dump_dir,
             (unsigned long long)key, w, h, format);
    if (!(f = fopen(path, "wb")))
        return;
    memset(hdr, 0, sizeof hdr);
    hdr[2] = 2;                                   /* uncompressed true colour */
    hdr[12] = (uint8_t)w; hdr[13] = (uint8_t)(w >> 8);
    hdr[14] = (uint8_t)h; hdr[15] = (uint8_t)(h >> 8);
    hdr[16] = 32; hdr[17] = 0x28;                 /* 8 alpha bits, top-down */
    fwrite(hdr, 1, sizeof hdr, f);
    for (y = 0; y < h; y++)                       /* A8R8G8B8 = BGRA bytes */
        fwrite(px + (size_t)y * w, 4, w, f);
    fclose(f);
}

static MapEntry *find(uint64_t key)
{
    size_t lo = 0, hi = s_nmap;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (s_map[mid].key < key) lo = mid + 1;
        else hi = mid;
    }
    return lo < s_nmap && s_map[lo].key == key ? &s_map[lo] : NULL;
}

#ifdef _WIN32
#define HD_CAS(p, from, to) (InterlockedCompareExchange((volatile LONG *)(p), (to), (from)) == (from))
#define HD_SET(p, v)        InterlockedExchange((volatile LONG *)(p), (v))
#define HD_GET(p)           InterlockedCompareExchange((volatile LONG *)(p), 0, 0)
#else
#define HD_CAS(p, from, to) __sync_bool_compare_and_swap((p), (from), (to))
#define HD_SET(p, v)        __atomic_store_n((p), (v), __ATOMIC_SEQ_CST)
#define HD_GET(p)           __atomic_load_n((p), __ATOMIC_SEQ_CST)
#endif

/* Read e's DDS (a BC7 DX10 file) into e->data. 1 on success. */
static int read_entry(MapEntry *e)
{
    char path[1100];
    FILE *f;
    uint8_t hdr[148];
    long size;
    uint32_t dxgi;
    snprintf(path, sizeof path, "%s/%s", s_packs[e->pack], e->file);
    if (!(f = fopen(path, "rb"))) {
        fprintf(stderr, "[HDTEX] cannot open %s\n", path);
        return 0;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 148 || fread(hdr, 1, 148, f) != 148 || memcmp(hdr, "DDS ", 4)
        || memcmp(hdr + 84, "DX10", 4)) {
        fclose(f);
        log_msg(LOG_WARN, "HDTEX", "%s: not a DX10 DDS", e->file);
        return 0;
    }
    memcpy(&e->h, hdr + 12, 4); memcpy(&e->w, hdr + 16, 4);
    memcpy(&e->mips, hdr + 28, 4); memcpy(&dxgi, hdr + 128, 4);
    if (!e->mips)
        e->mips = 1;
    if (dxgi != 98 && dxgi != 99) {
        fclose(f);
        log_msg(LOG_WARN, "HDTEX", "%s: DXGI format %u, only BC7 (98/99) is supported", e->file, dxgi);
        return 0;
    }
    e->len = (size_t)(size - 148);
    e->data = (uint8_t *)malloc(e->len);
    if (!e->data || fread(e->data, 1, e->len, f) != e->len) {
        fclose(f);
        free(e->data);
        e->data = NULL;
        return 0;
    }
    fclose(f);
    return 1;
}

/* Load e unless another thread has claimed it; its state afterwards. */
static long claim_and_load(MapEntry *e)
{
    if (HD_CAS(&e->state, HD_NONE, HD_LOADING)) {
        int ok = read_entry(e);
        if (!ok)
            s_hd_fail++;
        HD_SET(&e->state, ok ? HD_READY : HD_FAILED);
    }
    return HD_GET(&e->state);
}

/* 1 created (*out), 0 not mapped (or a bad file), -1 mapped but not now
 * (the preload thread is reading it, or the frame's staging buffer is full). */
int hdtex_get(VkrContext *vk, uint64_t key, uint64_t cache_key, VkrTex **out)
{
    MapEntry *e;
    long st;
    init();
    if (!s_nmap || !(e = find(key)) || !vkr_has_bc7(vk) || (s_off && e->pack == s_hd_pack))
        return 0;
    st = claim_and_load(e);
    if (st == HD_LOADING)
        return -1;
    if (st != HD_READY)
        return 0;
    *out = vkr_tex_create_bc7(vk, cache_key, e->w, e->h, e->mips, e->data, e->len, e->flags);
    if (!*out)
        return -1;                     /* the frame's staging buffer is full */
    if (++s_hd_loaded <= 8 || (s_hd_loaded & 63) == 0)
        log_msg(LOG_DEBUG, "HDTEX", "%u loaded (%s, %ux%u, %u mips)", s_hd_loaded, e->file, e->w, e->h, e->mips);
    return 1;
}

/* The preload (RECOMP_HDTEX_PRELOAD=0: off, files are read at first use):
 * the whole pack read into memory once, in the background from the first
 * texture on, so the GPU executor never waits for the disk -- a file read
 * at first use stalled the frame it was needed in (a 219 ms frame at a
 * race's start, more as the course came into view). */
static volatile long s_preload_done;

#ifdef _WIN32
static DWORD WINAPI preload_thread(LPVOID unused)
#else
static void *preload_thread(void *unused)
#endif
{
    size_t i, bytes = 0, n = 0;
    double t0 = now_ms_hd();
    (void)unused;
    for (i = 0; i < s_nmap; i++)
        if (claim_and_load(&s_map[i]) == HD_READY) {
            bytes += s_map[i].len;
            n++;
        }
    log_msg(LOG_INFO, "HDTEX", "preloaded %zu textures (%zu MB) in %.0f ms",
            n, bytes >> 20, now_ms_hd() - t0);
    HD_SET(&s_preload_done, 1);
    return 0;
}

static void preload_start(void)
{
    const char *e = getenv("RECOMP_HDTEX_PRELOAD");
    if (!s_nmap || (e && e[0] == '0')) {
        HD_SET(&s_preload_done, 1);
        return;
    }
#ifdef _WIN32
    {
        HANDLE th = CreateThread(NULL, 0, preload_thread, NULL, 0, NULL);
        if (!th) { HD_SET(&s_preload_done, 1); return; }
        SetThreadPriority(th, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(th);
    }
#else
    {
        pthread_t th;
        if (pthread_create(&th, NULL, preload_thread, NULL)) { HD_SET(&s_preload_done, 1); return; }
        pthread_detach(th);
    }
#endif
}

static void preload_skip(void)
{
    HD_SET(&s_preload_done, 1);
}

int hdtex_preload_wait(unsigned timeout_ms)
{
    double t0 = now_ms_hd();
    init();
    while (!HD_GET(&s_preload_done)) {
        if (now_ms_hd() - t0 > timeout_ms)
            return 0;
#ifdef _WIN32
        Sleep(1);
#else
        usleep(1000);
#endif
    }
    return 1;
}
