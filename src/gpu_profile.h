#ifndef GPU_PROFILE_H
#define GPU_PROFILE_H

/* Which renderer this device should run, decided from the Vulkan device
 * rather than assumed.
 *
 * The Vulkan renderer's interpreter shaders do not work on every driver:
 * Adreno 5xx's compiler is superlinear in unrolled code, and the 8-stage
 * combiner interpreter never finishes (measured on an Adreno 540, driver
 * 512.415.0 - see docs/android/COMPATIBILITY.md). That generation therefore
 * runs Vulkan with the generated shaders (frag_spv.c / vsh_spv.c): a module
 * per combiner state and per vertex program instead of the interpreter. A
 * device whose driver needs the software rasteriser is recorded in gpu.cfg
 * after a failed pipeline compile.
 */

typedef struct {
    const char *family;  /* "adreno-5xx", "adreno-6xx", "mali", "software-vulkan" */
    const char *reason;  /* why this decision, for the log and for bug reports */
    int         use_sw;  /* 1 = keep the software rasteriser */
    int         tier;    /* 0 old, 1 normal, 2 fast: headroom for defaults */
    int         frag_spv; /* generated combiner shaders (src/vk/frag_spv.c) */
    int         vsh_spv;  /* generated vertex shaders (src/vk/vsh_spv.c) */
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
