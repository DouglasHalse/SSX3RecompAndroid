/*
 * Android entry point.
 *
 * SDL2's Java activity calls SDL_main on a native thread it owns; SDL video
 * must be initialised and used from that thread. The game's own presenter
 * (toolkit src/video/fb_present_sdl.c) would create the window from a thread
 * SDL does not own, so on Android the two are split here:
 *
 *   SDL thread   -> SDL_Init(VIDEO), window, event pump, frame blit
 *                   (xbox_FramebufferWindowRunHere, the toolkit's loop)
 *   game thread  -> ssx3_main(), i.e. WinMain and the whole guest
 *
 * The process is put into <external files>/ssx3 before anything else, with
 * game/ (default.xbe + data/) below it and HOME pointing at home/, so saves
 * (game/UDATA) and the toolkit's system images stay inside the app's dirs.
 */
#include <SDL.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <android/log.h>
#include "thread_tune.h"
#include "../gpu_profile.h"

extern int ssx3_main(int argc, char **argv);        /* src/main.c, -Dmain=ssx3_main */
extern void xbox_FramebufferWindowRunHere(void);    /* toolkit: fb_present_sdl.c */
extern void ssx3_SettingsLoad(void);                /* src/settings.c */
extern void ssx3_SettingsPageInstall(void);        /* src/settings_page.c */
extern void ssx3_log_pump_line(const char *line);   /* src/log.c: grade, filter, write */

static int    s_argc;
static char **s_argv;

/* The port talks on stdout/stderr ([BOOT], [VKR], [CRASH], [PATH] ...). On
 * Android neither goes anywhere, so both are pointed at a pipe that a thread
 * copies into logcat: `adb logcat -s SSX3`. */
static int s_log_fd[2];

static void *log_reader(void *unused)
{
    static char line[1024];
    char buf[512];
    size_t n = 0;
    ssize_t r;

    (void)unused;
    while ((r = read(s_log_fd[0], buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < r; i++) {
            if (buf[i] == '\n' || n >= sizeof line - 1) {
                line[n] = 0;
                ssx3_log_pump_line(line);
                n = 0;
            } else if (buf[i] != '\r') {
                line[n++] = buf[i];
            }
        }
    }
    return NULL;
}

/* SDL takes fd 1/2 for its own logcat pipe during SDL_Init, which is why every
 * line the port and the toolkit printed after the first second or two vanished:
 * logcat only showed them as SDL/APP, truncated, and stderr.log stopped where
 * SDL started. Point them back at the port's pipe whenever they have moved. */
static void *log_keep(void *unused)
{
    struct stat ours, now;
    (void)unused;
    if (fstat(s_log_fd[0], &ours) != 0)
        return NULL;
    for (;;) {
        if (stat("/proc/self/fd/2", &now) != 0 || now.st_ino != ours.st_ino) {
            dup2(s_log_fd[1], STDOUT_FILENO);
            dup2(s_log_fd[1], STDERR_FILENO);
        }
        usleep(500 * 1000);
    }
    return NULL;
}

static void log_to_logcat(void)
{
    pthread_t t;

    if (pipe(s_log_fd) != 0)
        return;
    dup2(s_log_fd[1], STDOUT_FILENO);
    dup2(s_log_fd[1], STDERR_FILENO);
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);
    if (pthread_create(&t, NULL, log_reader, NULL) == 0)
        pthread_detach(t);
    if (pthread_create(&t, NULL, log_keep, NULL) == 0)
        pthread_detach(t);
}

static void mkdir_p(const char *path)
{
    char tmp[1024];
    size_t n = strlen(path);

    if (n == 0 || n >= sizeof tmp)
        return;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i < n; i++) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            mkdir(tmp, 0777);
            tmp[i] = '/';
        }
    }
    mkdir(tmp, 0777);
}

static void setenv_def(const char *k, const char *v)
{
    if (!getenv(k))
        setenv(k, v, 1);
}

/* Optional knobs without a rebuild: <root>/recomp.cfg, one KEY=VALUE per line,
 * '#' starts a comment. Real environment variables win, and the values are
 * applied before the port reads them (they are read from ssx3_main onwards). */
static void load_env_file_named(const char *root, const char *name)
{
    char path[1200], line[512];
    FILE *f;
    int n = 0;

    snprintf(path, sizeof path, "%s/%s", root, name);
    f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *eq, *val, *end;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\n' || *p == 0)
            continue;
        if ((eq = strchr(p, '=')) == NULL)
            continue;
        *eq = 0;
        val = eq + 1;
        end = val + strlen(val);
        while (end > val && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' '
                             || end[-1] == '\t'))
            *--end = 0;
        end = eq;
        while (end > p && (end[-1] == ' ' || end[-1] == '\t'))
            *--end = 0;
        if (!*p)
            continue;
        /* Files are applied in order and the later one wins: recomp.cfg is what
         * the launcher wrote and exported, env.cfg is the operator override and
         * gpu.cfg is what a failed run recorded. Without overwrite the exports
         * silently beat every file, and a knob set in a file does nothing. */
        setenv(p, val, 1);
        n++;
    }
    fclose(f);
    if (n)
        fprintf(stderr, "[ANDROID] %d setting(s) from %s\n", n, path);
}

/* recomp.cfg is rewritten by the settings screen, so experiments live in
 * env.cfg beside it, which nothing else writes. Android 11 refuses adb a write
 * into the app's own directory, so a copy in Download is read as well. */
static void load_env_file(const char *root)
{
    load_env_file_named(root, "recomp.cfg");
    load_env_file_named(root, "env.cfg");
    load_env_file_named(root, "gpu.cfg");
    load_env_file_named("/sdcard/Download", "ssx3-env.cfg");
}

/* stdout/stderr go through a pipe that a thread copies into logcat, so a
 * process that exits immediately can lose the very lines that explain why it
 * exited. Give the reader a moment to drain. */
static void log_drain(void)
{
    fflush(NULL);
    usleep(200 * 1000);
}

static void *game_thread(void *arg)
{
    (void)arg;
    ssx3_TuneThread("game", 1);
    int rc = ssx3_main(s_argc, s_argv);
    fprintf(stderr, "[ANDROID] game returned %d\n", rc);
    log_drain();
    /* The presenter loop owns the SDL thread; stop it once the guest is done. */
    _exit(rc);
    return NULL;
}

int main(int argc, char **argv)
{
    const char *ext = SDL_AndroidGetExternalStoragePath();
    const char *in  = SDL_AndroidGetInternalStoragePath();
    char root[1024], home[1024];
    pthread_t th;

    s_argc = argc;
    s_argv = argv;

    if (ext && *ext)
        snprintf(root, sizeof root, "%s/ssx3", ext);
    else if (in && *in)
        snprintf(root, sizeof root, "%s/ssx3", in);
    else
        snprintf(root, sizeof root, ".");
    mkdir_p(root);

    /* Android/data/<pkg> cannot be written by adb or a file manager on a
     * retail phone (scoped storage), so the rip may also be dropped where
     * anything can write it: /sdcard/Download/ssx3. Reading it needs the
     * "All files access" grant (MANAGE_EXTERNAL_STORAGE), so the fallback is
     * only taken when the XBE really opens; otherwise the app folder is used. */
    {
        char probe[1200];
        snprintf(probe, sizeof probe, "%s/game/default.xbe", root);
        if (access(probe, F_OK) != 0) {
            FILE *f = fopen("/sdcard/Download/ssx3/game/default.xbe", "rb");
            if (f) {
                fclose(f);
                snprintf(root, sizeof root, "/sdcard/Download/ssx3");
                fprintf(stderr, "[ANDROID] game files found in %s\n", root);
            }
        }
    }

    snprintf(home, sizeof home, "%s/home", root);
    mkdir_p(home);

    if (chdir(root) != 0)
        fprintf(stderr, "[ANDROID] chdir %s failed\n", root);

    /* $HOME / $XDG_DATA_HOME keep the toolkit's system partition images and
     * the guest's save dir inside the app sandbox on Android. */
    setenv("HOME", home, 1);
    {
        char xdg[1100];
        snprintf(xdg, sizeof xdg, "%s/.local/share", home);
        mkdir_p(xdg);
        setenv("XDG_DATA_HOME", xdg, 1);
    }
    setenv("TMPDIR", root, 1);

    gpu_profile_set_conf_dir(root);
    load_env_file(root);
    /* The port writes its own log file: stderr is a pipe nobody drains on
     * Android, and a run that fills it stops where it stands. The crash report
     * and the trace files are written beside it. */
    {
        char elog[1200];

        snprintf(elog, sizeof elog, "%s/stderr.log", root);
        setenv_def("RECOMP_STDERR_LOG", elog);
    }
    {
        const char *sl = getenv("RECOMP_STDERR_LOG");
        if (sl && *sl) {
            /* Truncate here and nowhere else: log.c opens the file once, in
             * append mode, and is the only writer. A second handle in this file
             * would write over it from a different offset. */
            FILE *f = fopen(sl, "w");
            if (f)
                fclose(f);
        }
    }
    /* The pump starts after the file exists and is empty: log.c opens it in
     * append mode on the first line, and a truncate behind that handle writes
     * into the hole instead of the file. */
    log_to_logcat();
    ssx3_SettingsLoad();

    /* Display: the window is the phone's screen; render internally at a
     * height the GPU holds 60 FPS at, then scale. RECOMP_RES can override. */
    setenv_def("RECOMP_RES", "720");
    setenv_def("RECOMP_WIDESCREEN", "auto");
    setenv_def("RECOMP_SKIP_INTRO", "1");
    setenv_def("RECOMP_FAST_BOOT", "4");
    setenv_def("RECOMP_KEYBOARD", "1");     /* pad still works (SDL controller) */
    setenv_def("RECOMP_FB_WINDOW", "1");
    setenv_def("RECOMP_HUD_EDGES", "1");
    setenv_def("RECOMP_HDTEX", "hd-textures");
    /* Four device buffers emptied 3,459 times in 190 s at the title screen on
     * an S24; 85 ms of queue never did. The depth is a time because the HAL,
     * not the port, decides how big a buffer is. The servo holds the queue
     * where the marks put it instead of letting it creep into the low mark:
     * it corrects about 200 ppm between the emulated clock and the device's. */
    setenv_def("RECOMP_AUDIO_QUEUE_MS", "85");
    setenv_def("RECOMP_AUDIO_RESAMPLE", "1");
#ifdef SSX3_AUDIO_DIAG
    {
        /* Diagnostic pre-release: every launch keeps the first 40 s of the
         * mixer and of what the device queue is handed, and counts the
         * device's dry spells. One ordinary race is the whole report. */
        char mix[1200], out[1200];
        snprintf(mix, sizeof mix, "%s/audio_mix.wav", root);
        snprintf(out, sizeof out, "%s/audio_out.wav", root);
        setenv_def("RECOMP_AUDIO_WAV", mix);
        setenv_def("RECOMP_AUDIO_WAV_SECS", "40");
        setenv_def("RECOMP_AUDIO_WAV_OUT", out);
        setenv_def("RECOMP_AUDIO_HOST", "1");
        fprintf(stderr, "[ANDROID] audio diagnostics: %s, %s (40 s each), starvation log on\n",
                mix, out);
    }
#endif

    fprintf(stderr, "[ANDROID] root=%s\n", root);
    {
        /* RECOMP_TEST_CRASH=<seconds>: fault on purpose, to check that the
         * crash report reaches a file and that the tombstone is written. */
        const char *tc = getenv("RECOMP_TEST_CRASH");
        fprintf(stderr, "[ANDROID] test crash: %s\n", tc ? tc : "(unset)");
        if (tc && atoi(tc) > 0) {
            extern void ssx3_TestCrash(int seconds);
            ssx3_TestCrash(atoi(tc));
        }
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "[ANDROID] SDL video init failed: %s\n", SDL_GetError());
        log_drain();
        return 1;
    }

    if (pthread_create(&th, NULL, game_thread, NULL) != 0) {
        fprintf(stderr, "[ANDROID] cannot start the game thread\n");
        log_drain();
        return 1;
    }
    pthread_detach(th);

    /* The options screen draws into the presenter's loop, so it is installed
     * on this thread, before the loop starts. */
    ssx3_SettingsPageInstall();

    /* Blocks for the life of the app: SDL events, frame blit, FPS title. */
    xbox_FramebufferWindowRunHere();
    fprintf(stderr, "[ANDROID] presenter returned, exiting\n");
    return 0;
}
