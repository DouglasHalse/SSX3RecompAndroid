/* src/gpu_profile.c: the renderer table, the gpu.cfg record and RECOMP_GPU. */
#include "../src/gpu_profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "test_tmp.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char root[512];

static void rm(const char *rel)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    test_unlink(p);
}

static void put(const char *rel, const char *text)
{
    char p[512];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", root, rel);
    if (!(f = fopen(p, "w"))) { perror(p); exit(2); }
    fputs(text, f);
    fclose(f);
}

static GpuProfile classify(const char *name)
{
    return gpu_profile_classify(name, 0x5143, 1, 1, 512, 415);
}

int main(void)
{
    GpuProfile g;

    if (!test_tmpdir(root, sizeof root, "gpu_profile_test")) { perror("tmpdir"); return 2; }
    gpu_profile_set_conf_dir(root);
    test_unsetenv("RECOMP_GPU");

    /* Adreno generations, from the name alone. */
    CHECK(classify("Adreno (TM) 540").use_sw == 0);
    CHECK(!strcmp(classify("Adreno (TM) 540").family, "adreno-5xx"));
    CHECK(classify("Adreno (TM) 540").frag_spv == 1);
    CHECK(classify("Adreno (TM) 540").vsh_spv == 1);
    CHECK(classify("Adreno (TM) 505").use_sw == 0);
    CHECK(classify("Adreno (TM) 530").use_sw == 0);
    CHECK(classify("Adreno (TM) 610").use_sw == 0);
    CHECK(!strcmp(classify("Adreno (TM) 610").family, "adreno-6xx"));
    CHECK(classify("Adreno (TM) 610").frag_spv == 1);
    CHECK(classify("Adreno (TM) 610").vsh_spv == 1);
    CHECK(classify("Adreno (TM) 650").use_sw == 0);
    CHECK(!strcmp(classify("Adreno (TM) 740").family, "adreno-7xx"));
    CHECK(classify("Adreno (TM) 740").frag_spv == 1);
    CHECK(!strcmp(classify("Adreno (TM) 830").family, "adreno-8xx"));
    CHECK(classify("Adreno (TM) 830").vsh_spv == 1);

    /* Other vendors keep the GPU, and every family draws with the generated
     * shaders. */
    CHECK(classify("Mali-G72").use_sw == 0);
    CHECK(!strcmp(classify("Mali-G72").family, "mali"));
    CHECK(classify("Mali-G72").frag_spv == 1);
    CHECK(classify("Mali-G72").vsh_spv == 1);
    CHECK(classify("Xclipse 940").use_sw == 0);
    CHECK(!strcmp(classify("Xclipse 940").family, "xclipse"));
    CHECK(classify("Xclipse 940").frag_spv == 1);
    CHECK(classify("Xclipse 940").vsh_spv == 1);
    CHECK(!strcmp(classify("PowerVR Rogue GE8320").family, "powervr"));
    CHECK(classify("PowerVR Rogue GE8320").frag_spv == 1);
    CHECK(classify("PowerVR Rogue GE8320").vsh_spv == 1);
    CHECK(classify("PowerVR Rogue GE8320").tier == 0);

    /* A software Vulkan device is slower than this port's own rasteriser. */
    CHECK(classify("SwiftShader Device (Subzero)").use_sw == 1);
    CHECK(!strcmp(classify("llvmpipe (LLVM 15.0.7, 256 bits)").family, "software-vulkan"));

    /* Unknown devices are tried as a normal GPU. */
    CHECK(classify("Some New GPU").use_sw == 0);
    CHECK(!strcmp(classify("Some New GPU").family, "unknown"));
    CHECK(classify("Some New GPU").frag_spv == 1);
    CHECK(classify("Some New GPU").vsh_spv == 1);

    /* First-run render height: the panel's height, capped by GPU tier. */
    CHECK(gpu_profile_default_height(2, 1440) == 1440);
    CHECK(gpu_profile_default_height(2, 720) == 720);
    CHECK(gpu_profile_default_height(1, 1440) == 720);
    CHECK(gpu_profile_default_height(1, 720) == 720);
    CHECK(gpu_profile_default_height(1, 480) == 480);
    CHECK(gpu_profile_default_height(0, 1440) == 480);
    CHECK(gpu_profile_default_height(0, 480) == 480);
    CHECK(gpu_profile_default_height(1, 0) == 0);

    /* RECOMP_GPU beats both the table and the record. */
    test_setenv("RECOMP_GPU", "vk");
    CHECK(classify("Adreno (TM) 540").use_sw == 0);
    test_setenv("RECOMP_GPU", "auto");
    CHECK(classify("Adreno (TM) 540").use_sw == 0);
    test_setenv("RECOMP_GPU", "sw");
    CHECK(classify("Adreno (TM) 640").use_sw == 1);
    test_unsetenv("RECOMP_GPU");

    /* A recorded failure turns a GPU into software, and its reason is reported. */
    gpu_profile_persist_software("pipeline compile did not finish");
    g = classify("Adreno (TM) 640");
    CHECK(g.use_sw == 1);
    CHECK(strstr(g.reason, "pipeline") != NULL);
    rm("gpu.cfg");
    CHECK(classify("Adreno (TM) 640").use_sw == 0);

    /* A record made with one Vulkan driver does not send another driver to
     * the software rasteriser: a Turnip stall never blocks the system driver. */
    test_setenv("RECOMP_VK_DRIVER", "turnip");
    gpu_profile_persist_software("turnip pipeline stalled");
    CHECK(classify("Turnip Adreno (TM) 610").use_sw == 1);
    test_setenv("RECOMP_VK_DRIVER", "system");
    CHECK(classify("Adreno (TM) 610").use_sw == 0);
    test_setenv("RECOMP_VK_DRIVER", "turnip");
    rm("gpu.cfg");
    test_unsetenv("RECOMP_VK_DRIVER");
    /* Turnip names itself "Turnip Adreno (TM) 610": same family and tier. */
    CHECK(!strcmp(classify("Turnip Adreno (TM) 610").family, "adreno-6xx"));
    CHECK(classify("Turnip Adreno (TM) 610").tier == 1);
    CHECK(classify("Turnip Adreno (TM) 610").frag_spv == 1);
    CHECK(classify("Turnip Adreno (TM) 610").use_sw == 0);

    /* Without a config directory nothing is written and nothing crashes. */
    gpu_profile_set_conf_dir(NULL);
    gpu_profile_persist_software("nowhere to write");
    CHECK(classify("Adreno (TM) 640").use_sw == 0);

    if (fails) { fprintf(stderr, "%d check(s) failed\n", fails); return 1; }
    puts("gpu_profile_test: ok");
    return 0;
}
