/* The Android Vulkan driver choice: the phone's own libvulkan.so, or a
 * bundled Mesa Turnip package through libadrenotools. The launcher writes the
 * inputs into recomp.cfg (Settings.write), which sdl_main.c turns into
 * environment variables before ssx3_main runs:
 *
 *   RECOMP_VK_DRIVER=system|turnip
 *   RECOMP_VK_HOOK_DIR=<nativeLibraryDir>     libmain_hook.so, libhook_impl.so
 *   RECOMP_VK_DRIVER_DIR=<internal files>/gpu_drivers/turnip/
 *   RECOMP_VK_DRIVER_LIB=vulkan.ad07xx.so
 *
 * The driver must live in the app's internal files: adrenotools (and
 * Android's linker) refuse to dlopen from /sdcard. A driver that yields no
 * Vulkan device for this GPU falls back to the system driver before the
 * renderer starts. */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include <adrenotools/driver.h>

/* One throw-away instance through the driver: does Turnip itself see a
 * physical device? libadrenotools falls back to the vendor driver inside the
 * same call when the custom one cannot be loaded (Android 10 has no C11
 * call_once for the bundled .so), so the returned handle alone proves
 * nothing -- the device name must say Turnip. */
static int probe_device(PFN_vkGetInstanceProcAddr g)
{
    PFN_vkCreateInstance ci;
    PFN_vkEnumeratePhysicalDevices ep;
    PFN_vkGetPhysicalDeviceProperties gp;
    PFN_vkDestroyInstance di;
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkPhysicalDeviceProperties props;
    VkPhysicalDevice dev = VK_NULL_HANDLE;
    VkInstance inst = VK_NULL_HANDLE;
    uint32_t n = 0;
    int turnip = 0;

    if (!g) return 0;
    ci = (PFN_vkCreateInstance)g(NULL, "vkCreateInstance");
    if (!ci) return 0;
    app.pApplicationName = "ssx3";
    app.apiVersion = VK_API_VERSION_1_1;
    ii.pApplicationInfo = &app;
    if (ci(&ii, NULL, &inst) != VK_SUCCESS) return 0;
    ep = (PFN_vkEnumeratePhysicalDevices)g(inst, "vkEnumeratePhysicalDevices");
    gp = (PFN_vkGetPhysicalDeviceProperties)g(inst, "vkGetPhysicalDeviceProperties");
    di = (PFN_vkDestroyInstance)g(inst, "vkDestroyInstance");
    if (ep) ep(inst, &n, NULL);
    if (n > 0 && ep && gp) {
        n = 1;
        if (ep(inst, &n, &dev) == VK_SUCCESS && n > 0) {
            gp(dev, &props);
            turnip = strncmp(props.deviceName, "Turnip", 6) == 0;
        }
    }
    if (di) di(inst, NULL);
    return turnip;
}

/* NULL: use the phone's libvulkan.so (volk's own loader, src/vk/vkr.c).
 * Otherwise the vkGetInstanceProcAddr of the selected custom driver. */
void *ssx3_vk_custom_proc(void)
{
    const char *drv = getenv("RECOMP_VK_DRIVER");
    const char *dir = getenv("RECOMP_VK_DRIVER_DIR");
    const char *lib = getenv("RECOMP_VK_DRIVER_LIB");
    const char *hooks = getenv("RECOMP_VK_HOOK_DIR");
    char ddir[1024];
    void *h, *p;
    size_t n;

    if (!drv || !*drv || !strcmp(drv, "system")) {
        fprintf(stderr, "[VKDRV] driver=system\n");
        return NULL;
    }
    if (!dir || !*dir || !lib || !*lib || !hooks || !*hooks) {
        fprintf(stderr, "[VKDRV] driver=%s: RECOMP_VK_DRIVER_DIR/LIB/HOOK_DIR not set, using the system driver\n", drv);
        return NULL;
    }
    /* adrenotools concatenates directory and name itself: it must end in /. */
    n = strlen(dir);
    snprintf(ddir, sizeof ddir, "%s%s", dir, (n && dir[n - 1] == '/') ? "" : "/");
    h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM,
                                   NULL, hooks, ddir, lib, NULL, NULL);
    if (!h) {
        fprintf(stderr, "[VKDRV] driver=%s: adrenotools_open_libvulkan failed (hooks %s, driver %s%s), using the system driver\n",
                drv, hooks, ddir, lib);
        return NULL;
    }
    p = dlsym(h, "vkGetInstanceProcAddr");
    if (!p || !probe_device((PFN_vkGetInstanceProcAddr)p)) {
        fprintf(stderr, "[VKDRV] driver=%s: no Vulkan device for this GPU, using the system driver\n", drv);
        return NULL;
    }
    fprintf(stderr, "[VKDRV] driver=%s (%s%s)\n", drv, ddir, lib);
    return p;
}
