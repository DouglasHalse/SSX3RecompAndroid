# Vulkan renderer. Standalone: `cmake -S src/vk -B build-vk && ninja -C build-vk`
# builds vkr_selftest. The game links the vkr library target.
cmake_minimum_required(VERSION 3.20)
if(NOT PROJECT_NAME)
    project(vkr C)
    set(CMAKE_C_STANDARD 11)
    set(CMAKE_C_STANDARD_REQUIRED ON)
endif()

# glslc comes from PATH (the Vulkan SDK); the Vulkan headers and the loader
# wrapper (volk) are vendored so the Android build gets Vulkan 1.4 headers
# (the NDK ships 1.3.275) and no direct libvulkan import remains.
find_program(GLSLC glslc REQUIRED)
set(VKR_VOLK "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/volk")
if(NOT EXISTS "${VKR_VOLK}/volk.c")
    message(FATAL_ERROR "no volk at ${VKR_VOLK}; see third_party/volk/PIN.txt")
endif()

set(VKR_GEN "${CMAKE_CURRENT_BINARY_DIR}/vkr_gen")
file(MAKE_DIRECTORY "${VKR_GEN}")

# vkr_shader(<stage> [<base>]): shaders/<base>.<stage> (default base xbox)
# -> vkr_gen/<name>_spv.h with the array <name>_spv, name = xbox_<stage>, or
# <base>_<stage> for another base.
function(vkr_shader stage)
    set(base "xbox")
    set(name "xbox_${stage}")
    if(ARGC GREATER 1)
        set(base "${ARGV1}")
        set(name "${ARGV1}_${stage}")
    endif()
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${base}.${stage}")
    set(spv "${VKR_GEN}/${name}.spv")
    set(hdr "${VKR_GEN}/${name}_spv.h")
    add_custom_command(
        OUTPUT "${hdr}"
        COMMAND ${GLSLC} --target-env=vulkan1.1 -O -o "${spv}" "${src}"
        COMMAND ${CMAKE_COMMAND} -DIN=${spv} -DOUT=${hdr} -DNAME=${name}_spv
                -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spv.cmake"
        DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/embed_spv.cmake"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_common.glsl"
        VERBATIM)
    set(VKR_HEADERS ${VKR_HEADERS} "${hdr}" PARENT_SCOPE)
endfunction()
# vkr_shader_variant(<stage> <base> <name> <define> [<define>...]): the same
# source built with -D<define> into <name>_spv.
function(vkr_shader_variant stage base name def)
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${base}.${stage}")
    set(spv "${VKR_GEN}/${name}.spv")
    set(hdr "${VKR_GEN}/${name}_spv.h")
    set(defs "")
    foreach(d ${def} ${ARGN})
        list(APPEND defs "-D${d}")
    endforeach()
    add_custom_command(
        OUTPUT "${hdr}"
        COMMAND ${GLSLC} --target-env=vulkan1.1 -O ${defs} -o "${spv}" "${src}"
        COMMAND ${CMAKE_COMMAND} -DIN=${spv} -DOUT=${hdr} -DNAME=${name}_spv
                -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spv.cmake"
        DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/embed_spv.cmake"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_common.glsl"
        VERBATIM)
    set(VKR_HEADERS ${VKR_HEADERS} "${hdr}" PARENT_SCOPE)
endfunction()
vkr_shader(vert)
vkr_shader(frag)
vkr_shader_variant(frag xbox xbox_frag_wdepth W_DEPTH)
# RECOMP_MBLUR rider tags: the draw's tag in the frame's alpha, the real alpha
# as the second blend source
vkr_shader_variant(frag xbox xbox_frag_tags TAGS)
vkr_shader_variant(frag xbox xbox_frag_wdepth_tags W_DEPTH TAGS)
vkr_shader(vert xbox_vsh)
vkr_shader(vert crt)
vkr_shader(frag crt)
vkr_shader(frag scene)
# with MSAA the depth it reads is multisampled
vkr_shader_variant(frag scene scene_frag_ms MS_DEPTH)
# swapchain present: the frame blit (gamma LUT) and the 2D overlay
vkr_shader(vert present)
vkr_shader(frag present)
vkr_shader(vert overlay)
vkr_shader(frag overlay)

add_library(vkr STATIC vkr.c vkr_compat.c vkr_pipekeys.c frag_spv.c vsh_spv.c
            "${VKR_VOLK}/volk.c" ${VKR_HEADERS})
# vkr_backend.c is added by the game build (needs the toolkit headers).
target_include_directories(vkr PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
                            PUBLIC "${VKR_VOLK}" "${VKR_VOLK}/include"
                            PRIVATE "${VKR_GEN}")
if(ANDROID)
    target_compile_definitions(vkr PUBLIC VK_USE_PLATFORM_ANDROID_KHR)
elseif(WIN32)
    target_compile_definitions(vkr PUBLIC VK_USE_PLATFORM_WIN32_KHR)
endif()
if(UNIX AND NOT APPLE)
    target_link_libraries(vkr PUBLIC ${CMAKE_DL_LIBS})
endif()

add_executable(vkr_selftest vkr_selftest.c)
target_link_libraries(vkr_selftest PRIVATE vkr)
if(ANDROID)
    # vkr.c's instrumentation reports through logcat on Android
    target_link_libraries(vkr_selftest PRIVATE log)
endif()
target_sources(vkr_selftest PRIVATE ../log.c ../gpu_profile.c
               ../../third_party/xboxrecomp/src/kernel/nv2a_combiner.c)   # vkr.c logs through log_msg, and classifies the device; the combiner check follows its CPU reference
target_include_directories(vkr_selftest PRIVATE
                           ../../third_party/xboxrecomp/src/kernel ../../tests)

if(PROJECT_NAME STREQUAL "vkr")
    # Host unit tests, run from the standalone build: no Vulkan needed.
    add_executable(frag_spv_test ../../tests/frag_spv_test.c frag_spv.c)
    target_include_directories(frag_spv_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_executable(vkr_pipekeys_test ../../tests/vkr_pipekeys_test.c vkr_pipekeys.c)
    target_include_directories(vkr_pipekeys_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/build_info.h" "#define SSX3_BUILD_COMMIT \"test\"\n")
    add_executable(gpu_profile_test ../../tests/gpu_profile_test.c ../gpu_profile.c)
    target_include_directories(gpu_profile_test PRIVATE
                               ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
endif()
