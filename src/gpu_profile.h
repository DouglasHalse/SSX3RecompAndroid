#ifndef GPU_PROFILE_H
#define GPU_PROFILE_H

/* Which renderer this device should run, decided from the Vulkan device
 * rather than assumed.
 *
 * The Vulkan renderer expects a driver that compiles the register-combiner
 * fragment shader quickly. Adreno 5xx does not: compile time is superlinear in
 * the shader's unrolled code, and the full 8-stage combiner never finishes
 * (measured on an Adreno 540, driver 512.415.0 - see
 * docs/android/COMPATIBILITY.md). Without a rule, that device sits on
 * "Loading..." forever, which reads as a port that does not work. Keeping the
 * software rasteriser there turns a hang into a playable game.
 */

typedef struct {
    const char *family;  /* "adreno-5xx", "adreno-6xx", "mali", "software-vulkan" */
    const char *reason;  /* why this decision, for the log and for bug reports */
    int         use_sw;  /* 1 = keep the software rasteriser */
    int         tier;    /* 0 old, 1 normal, 2 fast: headroom for defaults */
} GpuProfile;

/* api_* and drv_* are the VkPhysicalDeviceProperties versions. */
GpuProfile gpu_profile_classify(const char *device_name, unsigned vendor_id,
                                unsigned api_major, unsigned api_minor,
                                unsigned drv_major, unsigned drv_minor);

/* The directory holding recomp.cfg (the app's files root). NULL disables the
 * persisted fallback. */
void gpu_profile_set_conf_dir(const char *dir);

/* Records that this driver could not build a pipeline, so the next start does
 * not hang the same way. */
void gpu_profile_persist_software(const char *why);

/* The first-run render height for an automatic ("Panel") resolution choice:
 * the panel's short side, capped by GPU tier (0: 480 lines, 1: 720, 2 and
 * above: the panel height). 0 when panel_height is not positive. */
int gpu_profile_default_height(int tier, int panel_height);

#endif
