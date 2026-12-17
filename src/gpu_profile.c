#include "gpu_profile.h"

#include "build_info.h"      /* SSX3_BUILD_COMMIT: which build wrote gpu.cfg */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char  s_conf_dir[512];
static char  s_persisted_why[160];

void gpu_profile_set_conf_dir(const char *dir)
{
    snprintf(s_conf_dir, sizeof s_conf_dir, "%s", dir ? dir : "");
}

static int conf_path(char *out, size_t cap, const char *name)
{
    if (!s_conf_dir[0])
        return 0;
    snprintf(out, cap, "%s/%s", s_conf_dir, name);
    return 1;
}

/* The model number in a marketing name: "Adreno (TM) 540", "Adreno 660". */
static int model_number(const char *name)
{
    const char *p = name;

    while (*p) {
        if (isdigit((unsigned char)*p)) {
            int v = 0, n = 0;

            while (isdigit((unsigned char)*p) && n < 4) {
                v = v * 10 + (*p - '0');
                p++;
                n++;
            }
            if (n == 3)
                return v;
            continue;
        }
        p++;
    }
    return 0;
}

static int name_has(const char *name, const char *needle)
{
    return name && strstr(name, needle) != NULL;
}

/* gpu.cfg belongs to the renderer, not to the settings screen: it is what a
 * previous run learned, and deleting it is the way to retry Vulkan. A record
 * is only trusted by the build that wrote it -- a new renderer, shader or
 * extension path can clear what it describes, and a stale file would
 * otherwise keep a phone on the software rasteriser for every release after
 * the one that hit the guard. */

/* The stamp this binary reports: the same string the session line prints. */
static const char *build_stamp(void)
{
#ifdef SSX3_BUILD_COMMIT
    return SSX3_BUILD_COMMIT;
#else
    return "unknown";
#endif
}

/* The custom driver selected in recomp.cfg (RECOMP_VK_DRIVER="turnip");
 * unset or "system" is the phone's own driver. */
static const char *current_driver(void)
{
    const char *d = getenv("RECOMP_VK_DRIVER");

    return (d && *d && strcmp(d, "system")) ? d : "";
}

static int persisted_software(void)
{
    char path[600], line[256], stamp[80] = "", drv[40] = "";
    FILE *f;
    int sw = 0;

    if (!conf_path(path, sizeof path, "gpu.cfg"))
        return 0;
    f = fopen(path, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *eq, *v, *end;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\n' || *p == 0)
            continue;
        if ((eq = strchr(p, '=')) == NULL)
            continue;
        *eq = 0;
        v = eq + 1;
        while (*v == ' ' || *v == '\t')
            v++;
        end = v + strlen(v);
        while (end > v && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' '))
            *--end = 0;
        if (!strcmp(p, "reason"))
            snprintf(s_persisted_why, sizeof s_persisted_why, "%s", v);
        else if (!strcmp(p, "version"))
            snprintf(stamp, sizeof stamp, "%s", v);
        else if (!strcmp(p, "driver"))
            snprintf(drv, sizeof drv, "%s", v);
        else if (!strcmp(p, "renderer") && !strcmp(v, "sw"))
            sw = 1;
    }
    fclose(f);
    /* A record belongs to the driver that made it: the Turnip package and the
     * phone's own driver are different code; one stalling says nothing about
     * the other. Files without a driver line are the system driver's. */
    if (sw && strcmp(drv, current_driver()))
        return 0;
    if (sw && strcmp(stamp, build_stamp())) {
        fprintf(stderr, "[GPU] gpu.cfg was written by %s, this build is %s: "
                        "trying the GPU again\n",
                stamp[0] ? stamp : "a build that did not name itself", build_stamp());
        remove(path);
        return 0;
    }
    return sw;
}

void gpu_profile_persist_software(const char *why)
{
    char path[600], clean[130];
    FILE *f;
    size_t i;

    if (!conf_path(path, sizeof path, "gpu.cfg"))
        return;
    snprintf(clean, sizeof clean, "%s", why ? why : "unknown");
    for (i = 0; clean[i]; i++)
        if (clean[i] == '\n' || clean[i] == '\r')
            clean[i] = ' ';
    f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "# Written by the renderer. This GPU's driver could not build a\n"
               "# pipeline. Delete this file to try Vulkan on this device again;\n"
               "renderer=sw\n"
               "version=%s\n"
               "driver=%s\n"
               "reason=%s\n", build_stamp(), current_driver(), clean);
    fclose(f);
}

int gpu_profile_default_height(int tier, int panel_height)
{
    int cap;

    if (panel_height <= 0)
        return 0;
    cap = tier <= 0 ? 480 : tier == 1 ? 720 : 0;
    if (cap && panel_height > cap)
        panel_height = cap;
    return panel_height;
}

GpuProfile gpu_profile_classify(const char *device_name, unsigned vendor_id,
                                unsigned api_major, unsigned api_minor,
                                unsigned drv_major, unsigned drv_minor)
{
    GpuProfile g;
    const char *ov;
    int model, gen;

    (void)vendor_id;
    (void)api_major;
    (void)api_minor;
    (void)drv_major;
    (void)drv_minor;

    g.family = "unknown";
    g.reason = "no rule matches this device, so it is tried as a normal GPU";
    g.use_sw = 0;
    g.tier = 1;
    /* Every GPU family draws with the generated combiner and vertex shaders
     * (frag_spv.c, vsh_spv.c): on an Xclipse 940 they cut the 1080p race's
     * GPU time from 9.7-10.3 to 6.7-7.5 ms, and Adreno 5xx / PowerVR
     * compilers cannot build the interpreter's pipeline at all. The env vars
     * RECOMP_VKR_FRAG_SPV=0 and RECOMP_VSH_SPV=0 put the interpreter back. */
    g.frag_spv = 1;
    g.vsh_spv = 1;

    model = name_has(device_name, "Adreno") ? model_number(device_name) : 0;
    gen = model / 100;

    if (model && gen >= 1 && gen <= 5) {
        /* The whole 5xx generation shares the old compiler that cannot build
         * the combiner interpreter; the generated shaders (frag_spv.c and
         * vsh_spv.c) are straight-line code it compiles in milliseconds. */
        g.family = "adreno-5xx";
        g.tier = 0;
        g.use_sw = 0;
        g.reason = "generated combiner and vertex shaders; its compiler cannot build the interpreter";
    } else if (model && gen == 6) {
        g.family = "adreno-6xx";
        g.tier = 1;
        g.reason = "generated combiner and vertex shaders; the interpreter also compiles here";
    } else if (model && gen == 7) {
        g.family = "adreno-7xx";
        g.tier = 2;
        g.reason = "current Adreno generation, full feature set";
    } else if (model && gen >= 8) {
        g.family = "adreno-8xx";
        g.tier = 2;
        g.reason = "current Adreno generation, full feature set";
    } else if (name_has(device_name, "Mali") || name_has(device_name, "Immortalis")) {
        g.family = "mali";
        g.tier = 1;
        g.reason = "Mali compiles the shader set; check the render pass path in the log";
    } else if (name_has(device_name, "Xclipse")) {
        g.family = "xclipse";
        g.tier = 2;
        g.reason = "RDNA-based Xclipse, full feature set";
    } else if (name_has(device_name, "PowerVR")) {
        /* A GE8320 (Galaxy Tab A7 Lite, driver 1.386.1368) never returned from
         * the interpreter's pipeline while the generated modules compile in
         * 50-300 ms there, as on Adreno 5xx. */
        g.family = "powervr";
        g.tier = 0;
        g.reason = "generated combiner and vertex shaders; its compiler cannot build the interpreter";
    } else if (name_has(device_name, "SwiftShader") || name_has(device_name, "llvmpipe")
               || name_has(device_name, "lavapipe")) {
        g.family = "software-vulkan";
        g.tier = 0;
        g.use_sw = 1;
        g.reason = "a software Vulkan device is slower than the port's own rasteriser";
    }

    if (persisted_software()) {
        g.use_sw = 1;
        g.reason = s_persisted_why[0] ? s_persisted_why
                                      : "gpu.cfg records that this driver failed before";
    }

    /* RECOMP_GPU is the operator's override and beats both the table and the
     * record, so a driver that got recorded wrongly can be retried. */
    ov = getenv("RECOMP_GPU");
    if (ov && *ov) {
        if (!strcmp(ov, "sw") || !strcmp(ov, "0")) {
            g.use_sw = 1;
            g.reason = "RECOMP_GPU asks for the software rasteriser";
        } else if (!strcmp(ov, "vk") || !strcmp(ov, "gpu") || !strcmp(ov, "1")) {
            g.use_sw = 0;
            g.reason = "RECOMP_GPU asks for Vulkan";
        }
    }
    return g;
}
