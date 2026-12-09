#ifndef VKR_COMPAT_H
#define VKR_COMPAT_H

#include <vulkan/vulkan.h>

/* The 1.x masks that mean the same as a Vulkan 1.3 stage/access mask. The
 * render pass path cannot call vkCmdPipelineBarrier2, and its barriers name
 * exactly the masks vkr.c passes today; anything else is a bug, not something
 * to guess at. */
VkPipelineStageFlags vkr_stage1(VkPipelineStageFlags2 stage2);
VkAccessFlags        vkr_access1(VkAccessFlags2 access2);

#endif
