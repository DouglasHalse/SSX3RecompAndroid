#include "vkr_compat.h"

int vkr_use_legacy_path(unsigned dev_api, int has_dynamic_rendering,
                        int has_synchronization2, unsigned vendor_id,
                        const char *override_env)
{
    if (override_env && *override_env)
        return override_env[0] != '0';
    if (dev_api < VK_API_VERSION_1_3 || !has_dynamic_rendering || !has_synchronization2)
        return 1;
    return vendor_id == 0x5143u;        /* Qualcomm Adreno */
}

VkPipelineStageFlags vkr_stage1(VkPipelineStageFlags2 s)
{
    VkPipelineStageFlags o = 0;

    if (s & VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)             o |= VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    if (s & VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT)              o |= VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (s & VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT)           o |= VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (s & VK_PIPELINE_STAGE_2_TRANSFER_BIT)                 o |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (s & VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT)            o |= VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    if (s & VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT)          o |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    if (s & VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT)     o |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    if (s & VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT)      o |= VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    if (s & VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT)
        o |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (s & VK_PIPELINE_STAGE_2_HOST_BIT)                     o |= VK_PIPELINE_STAGE_HOST_BIT;
    return o ? o : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
}

VkAccessFlags vkr_access1(VkAccessFlags2 a)
{
    VkAccessFlags o = 0;

    if (a & VK_ACCESS_2_MEMORY_READ_BIT)   o |= VK_ACCESS_MEMORY_READ_BIT;
    if (a & VK_ACCESS_2_MEMORY_WRITE_BIT)  o |= VK_ACCESS_MEMORY_WRITE_BIT;
    if (a & VK_ACCESS_2_TRANSFER_READ_BIT) o |= VK_ACCESS_TRANSFER_READ_BIT;
    if (a & VK_ACCESS_2_TRANSFER_WRITE_BIT) o |= VK_ACCESS_TRANSFER_WRITE_BIT;
    if (a & VK_ACCESS_2_SHADER_READ_BIT)   o |= VK_ACCESS_SHADER_READ_BIT;
    /* The 1.x umbrella bit above is not the one sync2 call sites use: a texture
     * read in a shader is VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, which is a
     * different bit entirely. Mapping only the umbrella left dstAccessMask = 0
     * on every texture barrier, so a device without sync2 had no memory
     * dependency between the upload and the draw that samples it. */
    if (a & VK_ACCESS_2_SHADER_SAMPLED_READ_BIT) o |= VK_ACCESS_SHADER_READ_BIT;
    if (a & VK_ACCESS_2_SHADER_STORAGE_READ_BIT) o |= VK_ACCESS_SHADER_READ_BIT;
    if (a & VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT) o |= VK_ACCESS_SHADER_WRITE_BIT;
    if (a & VK_ACCESS_2_UNIFORM_READ_BIT)  o |= VK_ACCESS_UNIFORM_READ_BIT;
    if (a & VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT)  o |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    if (a & VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT) o |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    if (a & VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT)
        o |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    if (a & VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)
        o |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    return o;
}
