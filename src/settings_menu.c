/*
 * In-game settings menu (2026-12-06): the launcher's settings that can change
 * while playing, plus the live toggles (F4-F8), on an overlay.
 *
 *   F1, or Back + Start on a controller, opens and closes it.
 *   Up / Down picks a line, Left / Right (or Enter / A) changes it,
 *   Esc / B closes. Opening it during a race pauses the game first.
 *
 * While it is open the game sees every pad at rest (xbox_InputSetBlocked);
 * the menu reads the keyboard keys and the controllers itself. Render
 * settings go to the render thread (ssx3_LiveRender, vkr_backend.c), applied
 * at the next frame; the rest take effect at once. Lines marked "next start"
 * only change what "Save as launcher defaults" writes to launcher.ini (the
 * launcher passes them on at the next Play). Every change is logged as
 * INFO [SETTINGS] "menu: ...". Polled from mark.c's input thread (50 ms).
 */
#include "log.h"
#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
#else
#include "platform/win32_compat.h"
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <unistd.h>
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
/*
 * The menu edits launcher.ini through three Win32 calls. The launcher is a
 * Windows program, but the menu is not: on POSIX the same file is read and
 * written here, one section-aware key at a time, so "Save as launcher
 * defaults" behaves the same wherever the menu runs.
 */
static DWORD GetModuleFileNameA(void *mod, char *out, DWORD n)
{
    ssize_t r;
    (void)mod;
    if (n < 2)
        return 0;
    r = readlink("/proc/self/exe", out, (size_t)n - 1);
    if (r <= 0)
        return 0;
    out[r] = '\0';
    return (DWORD)r;
}

#define INI_MAX_LINES 256

static int ini_load(const char *path, char lines[INI_MAX_LINES][MAX_PATH])
{
    FILE *fp = fopen(path, "r");
    int n = 0;
    if (!fp)
        return 0;
    while (n < INI_MAX_LINES && fgets(lines[n], MAX_PATH, fp)) {
        size_t l = strlen(lines[n]);
        while (l && (lines[n][l - 1] == '\n' || lines[n][l - 1] == '\r'))
            lines[n][--l] = '\0';
        n++;
    }
    fclose(fp);
    return n;
}

static int ini_is_section(const char *line, const char *sec)
{
    size_t k = strlen(sec);
    return line[0] == '[' && !strncmp(line + 1, sec, k) && line[k + 1] == ']';
}

static int ini_is_key(const char *line, const char *key)
{
    size_t k = strlen(key);
    return !strncmp(line, key, k) && line[k] == '=';
}

static UINT GetPrivateProfileIntA(const char *sec, const char *key, int def, const char *path)
{
    char lines[INI_MAX_LINES][MAX_PATH];
    int n = ini_load(path, lines), i, in = 0;
    for (i = 0; i < n; i++) {
        if (lines[i][0] == '[') {
            in = ini_is_section(lines[i], sec);
            continue;
        }
        if (in && ini_is_key(lines[i], key))
            return (UINT)atoi(strchr(lines[i], '=') + 1);
    }
    return (UINT)def;
}

/* Write one key: replace it inside its section, else add it to the section's
 * last line, else start the section at the end of the file. */
static UINT WritePrivateProfileStringA(const char *sec, const char *key, const char *val,
                                       const char *path)
{
    char lines[INI_MAX_LINES][MAX_PATH];
    int n = ini_load(path, lines), i, at = -1, sec_at = -1, sec_end = n;
    FILE *fp;

    for (i = 0; i < n; i++) {
        if (lines[i][0] != '[')
            continue;
        if (sec_at >= 0) {
            sec_end = i;
            break;
        }
        if (ini_is_section(lines[i], sec))
            sec_at = i;
    }
    if (sec_at >= 0)
        for (i = sec_at + 1; i < sec_end; i++)
            if (ini_is_key(lines[i], key)) {
                at = i;
                break;
            }
    if (at < 0 && sec_at >= 0)
        at = sec_end;                     /* insert after the section's last line */
    if (!(fp = fopen(path, "w")))
        return 0;
    for (i = 0; i <= n; i++) {
        if (i == at)
            fprintf(fp, "%s=%s\n", key, val);
        if (i == n)
            break;
        if (i == n - 1 && at < 0) {      /* no section yet: start one */
            fprintf(fp, "%s\n", lines[i]);
            fprintf(fp, "[%s]\n%s=%s\n", sec, key, val);
            break;
        }
        fprintf(fp, "%s\n", lines[i]);
    }
    if (!n)
        fprintf(fp, "[%s]\n%s=%s\n", sec, key, val);
    fclose(fp);
    return 1;
}
#endif /* !_WIN32 */

extern int xbox_FramebufferKeyPresses(int vk);
extern int xbox_FramebufferKeyDown(int vk);
extern void xbox_FramebufferMenu(const char *text);
extern void xbox_FramebufferOsd(const char *text);
extern void xbox_FramebufferSetFpsOverlay(int on);
extern int xbox_FramebufferFpsOverlayOn(void);
extern void xbox_FramebufferSetFullscreen(int on);
extern int xbox_FramebufferIsFullscreen(void);
extern void xbox_InputSetBlocked(int on);
extern int xbox_PadInject(const char *line);
extern uint32_t xbox_TickCountMs(void);

extern void ssx3_LiveRender(int what, int value);    /* src/vk/vkr_backend.c */
extern int ssx3_LiveHdTextures(int on);
extern int ssx3_LiveHdTexturesOn(void);
extern void ssx3_LiveShadows(int on);
extern int ssx3_LiveShadowsOn(void);
extern void ssx3_LiveHudEdges(int on);
extern int ssx3_LiveHudEdgesOn(void);
extern void ssx3_LiveDrawDistSet(float mul);         /* ssx3_overrides.c */
extern void ssx3_DrawDist(float *setting, float *in_use);
extern int ssx3_BoostCheatToggle(void);
extern int ssx3_BoostCheatKept(void);
extern int ssx3_InGameMenuUp(void);
extern int ssx3_InGameNow(void);                     /* game_state.c */
extern void ssx3_LiveCamera(int on);                 /* camera_mode.c */
extern int ssx3_LiveCameraOn(void);
extern int ssx3_AutopilotToggle(void);               /* autopilot.c */
extern int ssx3_AutopilotOn(void);

#define K_F1     0x70
#define K_UP     0x26
#define K_DOWN   0x28
#define K_LEFT   0x25
#define K_RIGHT  0x27
#define K_RETURN 0x0D
#define K_ESCAPE 0x1B

enum {
    I_RES, I_MSAA, I_ANISO, I_DRAW, I_SHADOWS, I_SHADOWQ, I_HDTEX, I_MBLUR, I_CRT, I_CAM,
    I_HUD, I_FPS, I_FULL, I_AUDIO, I_LOG, I_BOOST, I_AUTO, I_SAVE, I_CLOSE, I_COUNT
};

static const char *const k_onoff[] = {"Off", "On"};
static const char *const k_res[] = {"Auto", "480p", "720p", "1080p", "1440p", "2160p"};
static const int k_res_h[] = {0, 480, 720, 1080, 1440, 2160};
static const char *const k_msaa[] = {"Off", "2x", "4x", "8x"};
static const int k_msaa_n[] = {1, 2, 4, 8};
static const char *const k_aniso[] = {"Trilinear", "4x", "8x", "16x"};
static const int k_aniso_n[] = {0, 4, 8, 16};
static const char *const k_draw[] = {"Normal 1x", "Far 1.5x", "Maximum 2x"};
static const float k_draw_mul[] = {1.0f, 1.5f, 2.0f};
static const char *const k_shadowq[] = {"Original", "High", "Ultra"};
static const char *const k_audio[] = {"Stereo", "5.1 surround"};
static const char *const k_log[] = {"Errors", "Warnings", "Normal", "Detailed", "Everything"};

static const struct item {
    const char *label, *ini;            /* ini: launcher.ini key, NULL = not saved */
    const char *const *values;
    int count, next_start;
} k_items[I_COUNT] = {
    [I_RES]     = {"Resolution", "resolution", k_res, 6, 0},
    [I_MSAA]    = {"Anti-aliasing", "msaa", k_msaa, 4, 0},
    [I_ANISO]   = {"Texture filtering", "aniso", k_aniso, 4, 0},
    [I_DRAW]    = {"Draw distance", "draw_distance", k_draw, 3, 0},
    [I_SHADOWS] = {"Rider shadows", NULL, k_onoff, 2, 0},
    [I_SHADOWQ] = {"Shadow quality", "shadows", k_shadowq, 3, 1},
    [I_HDTEX]   = {"HD textures", "hd_textures", k_onoff, 2, 0},
    [I_MBLUR]   = {"Motion blur", "motion_blur", k_onoff, 2, 0},
    [I_CRT]     = {"CRT filter", "crt", k_onoff, 2, 0},
    [I_CAM]     = {"Modern camera", "modern_camera", k_onoff, 2, 0},
    [I_HUD]     = {"HUD at screen edges", "hud_edges", k_onoff, 2, 0},
    [I_FPS]     = {"FPS counter", "fps_counter", k_onoff, 2, 0},
    [I_FULL]    = {"Fullscreen", "fullscreen", k_onoff, 2, 0},
    [I_AUDIO]   = {"Audio output", "audio_output", k_audio, 2, 1},
    [I_LOG]     = {"Log detail", "log_level", k_log, 5, 0},
    [I_BOOST]   = {"Boost cheat", NULL, k_onoff, 2, 0},
    [I_AUTO]    = {"Autopilot", NULL, k_onoff, 2, 0},
    [I_SAVE]    = {"Save as launcher defaults", NULL, NULL, 0, 0},
    [I_CLOSE]   = {"Close", NULL, NULL, 0, 0},
};

static int s_val[I_COUNT];
static int s_inited, s_open, s_sel, s_release_wait;
static uint32_t s_pause_at;             /* tick to pause a live race at, 0 = none */
static char s_status[64];

static int monitor_height(void)
{
#ifdef _WIN32
    int cy = GetSystemMetrics(SM_CYSCREEN);
    return cy >= 480 ? cy : 1080;
#else
    return 1080;
#endif
}

static void ini_path(char *out, size_t n)
{
    char exe[MAX_PATH], *s;
    DWORD len = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (!len || len >= sizeof exe) {
        snprintf(out, n, "launcher.ini");
        return;
    }
    s = strrchr(exe, '\\');
    if (s)
        s[1] = 0;
    snprintf(out, n, "%slauncher.ini", s ? exe : "");
}

static int env_int(const char *k, int d)
{
    const char *e = getenv(k);
    return e && *e ? atoi(e) : d;
}

static int env_on(const char *k, int d)
{
    const char *e = getenv(k);
    return e && *e ? e[0] != '0' : d;
}

static int pick(const int *list, int n, int v)
{
    int i, best = 0;
    for (i = 0; i < n; i++)
        if (list[i] <= v)
            best = i;
    return best;
}

/* The values in use now: what the launcher passed, or the live state. */
static void read_current(void)
{
    char ini[MAX_PATH];
    int h = env_int("RECOMP_RES", 0), i;
    float dd, dd_now;
    ini_path(ini, sizeof ini);
    s_val[I_RES] = 0;
    for (i = 1; i < 6; i++)
        if (h == k_res_h[i])
            s_val[I_RES] = i;
    /* the monitor's height is also what Auto picked */
    if (h == monitor_height() && GetPrivateProfileIntA("launcher", "resolution", 0, ini) == 0)
        s_val[I_RES] = 0;
    s_val[I_MSAA] = pick(k_msaa_n, 4, env_int("RECOMP_MSAA", 4));
    s_val[I_ANISO] = pick(k_aniso_n, 4, env_int("RECOMP_ANISO", 16));
    ssx3_DrawDist(&dd, &dd_now);
    s_val[I_DRAW] = dd < 1.25f ? 0 : dd < 1.75f ? 1 : 2;
    s_val[I_SHADOWS] = ssx3_LiveShadowsOn();
    {
        const char *e = getenv("RECOMP_SHADOW_RES");
        float sc = e && *e ? (float)atof(e) : 4.0f;
        s_val[I_SHADOWQ] = sc < 2.0f ? 0 : sc < 6.0f ? 1 : 2;
    }
    s_val[I_HDTEX] = ssx3_LiveHdTexturesOn();
    s_val[I_MBLUR] = env_on("RECOMP_MBLUR", 0);
    s_val[I_CRT] = env_on("RECOMP_CRT", 0);
    s_val[I_CAM] = ssx3_LiveCameraOn();
    s_val[I_HUD] = ssx3_LiveHudEdgesOn();
    s_val[I_FPS] = xbox_FramebufferFpsOverlayOn();
    s_val[I_FULL] = xbox_FramebufferIsFullscreen();
    s_val[I_AUDIO] = env_int("RECOMP_AUDIO_CHANNELS", 2) >= 6;
    i = log_level();                    /* LOG_TRACE 0 .. LOG_ERROR 4 */
    s_val[I_LOG] = i > LOG_ERROR ? 0 : LOG_ERROR - i;
    s_val[I_BOOST] = ssx3_BoostCheatKept();
    s_val[I_AUTO] = ssx3_AutopilotOn();
}

/* The live toggles may have changed from their keys (F3/F4/F6-F8, F11)
 * since the menu was last open. */
static void refresh_live(void)
{
    s_val[I_SHADOWS] = ssx3_LiveShadowsOn();
    s_val[I_HDTEX] = ssx3_LiveHdTexturesOn();
    s_val[I_FPS] = xbox_FramebufferFpsOverlayOn();
    s_val[I_FULL] = xbox_FramebufferIsFullscreen();
    s_val[I_BOOST] = ssx3_BoostCheatKept();
    s_val[I_AUTO] = ssx3_AutopilotOn();
    {
        float dd, dd_now;
        ssx3_DrawDist(&dd, &dd_now);
        s_val[I_DRAW] = dd < 1.25f ? 0 : dd < 1.75f ? 1 : 2;
    }
}

static void save_defaults(void)
{
    char ini[MAX_PATH], b[16];
    int i;
    ini_path(ini, sizeof ini);
    for (i = 0; i < I_COUNT; i++) {
        if (!k_items[i].ini)
            continue;
        snprintf(b, sizeof b, "%d", s_val[i]);
        WritePrivateProfileStringA("launcher", k_items[i].ini, b, ini);
    }
    snprintf(s_status, sizeof s_status, "Saved to launcher.ini");
    log_msg(LOG_INFO, "SETTINGS", "menu: saved as the launcher's defaults (%s)", ini);
}

static void apply(int i)
{
    int v = s_val[i];
    switch (i) {
    case I_RES:    ssx3_LiveRender(0, v ? k_res_h[v] : monitor_height()); break;
    case I_MSAA:   ssx3_LiveRender(1, k_msaa_n[v]); break;
    case I_ANISO:  ssx3_LiveRender(2, k_aniso_n[v]); break;
    case I_DRAW:   ssx3_LiveDrawDistSet(k_draw_mul[v]); break;
    case I_SHADOWS: ssx3_LiveShadows(v); break;
    case I_HDTEX:  s_val[i] = ssx3_LiveHdTextures(v); break;
    case I_MBLUR:  ssx3_LiveRender(3, v ? 50 : 0); break;
    case I_CRT:    ssx3_LiveRender(4, v); break;
    case I_CAM:    ssx3_LiveCamera(v); break;
    case I_HUD:    ssx3_LiveHudEdges(v); break;
    case I_FPS:    xbox_FramebufferSetFpsOverlay(v); break;
    case I_FULL:   xbox_FramebufferSetFullscreen(v); break;
    case I_LOG:    log_set_level(LOG_ERROR - v); break;
    case I_BOOST:  if (ssx3_BoostCheatKept() != v) s_val[i] = ssx3_BoostCheatToggle(); break;
    case I_AUTO:   if (ssx3_AutopilotOn() != v) s_val[i] = ssx3_AutopilotToggle(); break;
    default:       return;
    }
    log_msg(LOG_INFO, "SETTINGS", "menu: %s %s%s", k_items[i].label, k_items[i].values[s_val[i]],
            k_items[i].next_start ? " (from the next start)" : "");
}

static void show(void)
{
    char text[2048];
    size_t n = 0;
    int i;
    n += (size_t)snprintf(text + n, sizeof text - n, "SETTINGS\n");
    for (i = 0; i < I_COUNT && n < sizeof text - 80; i++) {
        const struct item *it = &k_items[i];
        const char *mark = i == s_sel ? ">" : "";
        if (i == I_SAVE)
            n += (size_t)snprintf(text + n, sizeof text - n, " \n");
        if (it->values)
            n += (size_t)snprintf(text + n, sizeof text - n, "%s %-20s < %s >%s\n", mark, it->label,
                                  it->values[s_val[i]], it->next_start ? " (next start)" : "");
        else
            n += (size_t)snprintf(text + n, sizeof text - n, "%s %s\n", mark, it->label);
    }
    snprintf(text + n, sizeof text - n, " \n%s",
             s_status[0] ? s_status : "Up/Down choose  Left/Right change  F1 or B close");
    xbox_FramebufferMenu(text);
}

static void change(int dir)
{
    const struct item *it = &k_items[s_sel];
    s_status[0] = 0;
    if (!it->values) {
        if (dir == 0 && s_sel == I_SAVE)
            save_defaults();
        else if (dir == 0 && s_sel == I_CLOSE)
            s_open = -1;                /* closed by the caller */
        return;
    }
    s_val[s_sel] = (s_val[s_sel] + (dir < 0 ? it->count - 1 : 1)) % it->count;
    apply(s_sel);
}

static void set_open(int on)
{
    int k;
    if (on) {
        if (!s_inited) {
            read_current();
            s_inited = 1;
        } else {
            refresh_live();
        }
        s_open = 1;
        s_status[0] = 0;
        xbox_InputSetBlocked(1);
        /* presses made while it was closed are not for the menu */
        for (k = 0; k < 2; k++) {
            xbox_FramebufferKeyPresses(K_UP); xbox_FramebufferKeyPresses(K_DOWN);
            xbox_FramebufferKeyPresses(K_LEFT); xbox_FramebufferKeyPresses(K_RIGHT);
            xbox_FramebufferKeyPresses(K_RETURN); xbox_FramebufferKeyPresses(K_ESCAPE);
        }
        /* A race keeps running under it: pause it once the game has seen
         * the pad at rest (a press while held would not register). */
        s_pause_at = ssx3_InGameNow() && !ssx3_InGameMenuUp() ? xbox_TickCountMs() + 300 : 0;
        log_msg(LOG_INFO, "SETTINGS", "menu: opened");
        show();
    } else {
        s_open = 0;
        s_pause_at = 0;
        xbox_FramebufferMenu(NULL);
        s_release_wait = 1;             /* the game gets the pad back once released */
        log_msg(LOG_INFO, "SETTINGS", "menu: closed");
    }
}

#ifdef _WIN32
typedef DWORD (WINAPI *XInputGetState_t)(DWORD, XINPUT_STATE *);

/* Every connected controller's buttons together, the stick as the d-pad.
 * Not with RECOMP_NO_HOST_PAD (scripted runs). */
static unsigned pad_buttons(void)
{
    static XInputGetState_t get;
    static int tried, no_host = -1;
    unsigned b = 0;
    DWORD i;
    if (no_host < 0)
        no_host = env_on("RECOMP_NO_HOST_PAD", 0);
    if (no_host)
        return 0;
    if (!tried) {
        HMODULE m = LoadLibraryA("xinput1_4.dll");
        if (!m)
            m = LoadLibraryA("xinput9_1_0.dll");
        if (m)
            get = (XInputGetState_t)(void *)GetProcAddress(m, "XInputGetState");
        tried = 1;
    }
    if (!get)
        return 0;
    for (i = 0; i < 4; i++) {
        XINPUT_STATE xs;
        if (get(i, &xs) != ERROR_SUCCESS)
            continue;
        b |= xs.Gamepad.wButtons;
        if (xs.Gamepad.sThumbLY > 20000) b |= XINPUT_GAMEPAD_DPAD_UP;
        if (xs.Gamepad.sThumbLY < -20000) b |= XINPUT_GAMEPAD_DPAD_DOWN;
        if (xs.Gamepad.sThumbLX < -20000) b |= XINPUT_GAMEPAD_DPAD_LEFT;
        if (xs.Gamepad.sThumbLX > 20000) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    }
    return b;
}
#else
#define XINPUT_GAMEPAD_DPAD_UP    0x0001
#define XINPUT_GAMEPAD_DPAD_DOWN  0x0002
#define XINPUT_GAMEPAD_DPAD_LEFT  0x0004
#define XINPUT_GAMEPAD_DPAD_RIGHT 0x0008
#define XINPUT_GAMEPAD_START      0x0010
#define XINPUT_GAMEPAD_BACK       0x0020
#define XINPUT_GAMEPAD_A          0x1000
#define XINPUT_GAMEPAD_B          0x2000
static unsigned pad_buttons(void) { return 0; }
#endif

#define PAD_COMBO (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)

/* From mark.c's input thread, every 50 ms. */
void ssx3_SettingsMenuPoll(void)
{
#if defined(__ANDROID__)
    /* Nothing to draw this menu on: the SDL presenter there has no text
     * overlay (xbox_FramebufferMenu is a no-op), so an opened menu would
     * block the pad with nothing on screen. The phone has the launcher's
     * settings screen and the game's own OPTIONS row (settings_page.c). */
    return;
#else
    static unsigned prev;
    static uint32_t held_since, last_rep;
    unsigned b = pad_buttons(), press = b & ~prev;
    int toggle = xbox_FramebufferKeyPresses(K_F1) > 0;
    uint32_t now = xbox_TickCountMs();

    if ((b & PAD_COMBO) == PAD_COMBO && (prev & PAD_COMBO) != PAD_COMBO)
        toggle = 1;
    prev = b;

    if (s_release_wait && !s_open) {
        /* keep the pad from the game until the closing press is let go */
        if (!b && !xbox_FramebufferKeyDown(K_ESCAPE) && !xbox_FramebufferKeyDown(K_RETURN)
            && !xbox_FramebufferKeyDown(K_F1)) {
            s_release_wait = 0;
            xbox_InputSetBlocked(0);
        }
    }
    if (toggle) {
        set_open(!s_open);
        return;
    }
    if (!s_open)
        return;

    if (s_pause_at && (int32_t)(now - s_pause_at) >= 0) {
        s_pause_at = 0;
        if (ssx3_InGameNow() && !ssx3_InGameMenuUp()) {
            xbox_PadInject("start:100");
            log_msg(LOG_INFO, "SETTINGS", "menu: race paused");
        }
    }

    {
        int up = xbox_FramebufferKeyPresses(K_UP), down = xbox_FramebufferKeyPresses(K_DOWN);
        int left = xbox_FramebufferKeyPresses(K_LEFT), right = xbox_FramebufferKeyPresses(K_RIGHT);
        int enter = xbox_FramebufferKeyPresses(K_RETURN), esc = xbox_FramebufferKeyPresses(K_ESCAPE);
        unsigned dirs = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT
                        | XINPUT_GAMEPAD_DPAD_RIGHT;
        unsigned rep = 0;
        /* a held direction repeats after 400 ms, every 120 ms */
        if (press & dirs)
            held_since = last_rep = now;
        else if ((b & dirs) && now - held_since >= 400 && now - last_rep >= 120) {
            rep = b & dirs;
            last_rep = now;
        }
        press |= rep;
        up += !!(press & XINPUT_GAMEPAD_DPAD_UP);
        down += !!(press & XINPUT_GAMEPAD_DPAD_DOWN);
        left += !!(press & XINPUT_GAMEPAD_DPAD_LEFT);
        right += !!(press & XINPUT_GAMEPAD_DPAD_RIGHT);
        enter += !!(press & XINPUT_GAMEPAD_A);
        esc += !!(press & XINPUT_GAMEPAD_B);
        if (!(up | down | left | right | enter | esc))
            return;
        if (esc) {
            set_open(0);
            return;
        }
        s_sel = (s_sel + I_COUNT * 4 + down - up) % I_COUNT;
        while (left-- > 0)
            change(-1);
        while (right-- > 0)
            change(1);
        while (enter-- > 0)
            change(k_items[s_sel].values ? 1 : 0);
        if (s_open < 0) {
            s_open = 1;
            set_open(0);
            return;
        }
        show();
    }
#endif
}
