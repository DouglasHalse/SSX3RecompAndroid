#ifndef VKR_COMPAT_H
#define VKR_COMPAT_H

#ifdef _WIN32
/* vulkan_win32.h (via volk.h) needs the Win32 types first. */
# include <windows.h>
#endif
#include "volk.h"             /* vendored, third_party/volk; no VK prototypes */

/* The 1.x masks that mean the same as a Vulkan 1.3 stage/access mask. The
 * render pass path cannot call vkCmdPipelineBarrier2, and its barriers name
 * exactly the masks vkr.c passes today; anything else is a bug, not something
 * to guess at. */
VkPipelineStageFlags vkr_stage1(VkPipelineStageFlags2 stage2);
VkAccessFlags        vkr_access1(VkAccessFlags2 access2);

/* 1 = render pass path (VkRenderPass and framebuffers), 0 = dynamic rendering.
 * A device without Vulkan 1.3 dynamic rendering and synchronization2 has no
 * choice; Qualcomm Adreno (vendor 0x5143) prefers the cached render passes
 * even with them: vkCmdBeginRendering costs the driver an allocation per
 * pass there. override_env is RECOMP_VK_LEGACY: when set, "0" forces dynamic
 * rendering, anything else the render pass path, over these rules. */
int vkr_use_legacy_path(unsigned dev_api, int has_dynamic_rendering,
                        int has_synchronization2, unsigned vendor_id,
                        const char *override_env);

#endif
