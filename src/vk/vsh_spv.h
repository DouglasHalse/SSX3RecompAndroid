#ifndef VSH_SPV_H
#define VSH_SPV_H

#include <stddef.h>
#include <stdint.h>

/* Compile an NV2A vertex program (nins instructions, 8 uint32_t words each)
 * into a standalone Vulkan 1.1 / SPIR-V 1.0 vertex shader module matching
 * xbox_vsh.vert's descriptor/push-constant/varying ABI.
 * Returns a malloc'd SPIR-V word buffer and sets *out_words, or NULL on error. */
uint32_t *vsh_spv_compile(const uint32_t *prog, uint32_t nins, size_t *out_words);

#endif
