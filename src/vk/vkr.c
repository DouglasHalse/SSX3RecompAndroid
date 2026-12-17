#include "vkr.h"
#include "vkr_compat.h"
#include "vkr_pipekeys.h"
#include "frag_spv.h"
#include "vsh_spv.h"

/* [GPUPROF] lines go to stderr like other log lines (the session log file on
 * Android), not a separate logcat tag. */
#define VKRLOG(...) fprintf(stderr, __VA_ARGS__)
#include "../log.h"
#include "../gpu_profile.h"

#ifdef __ANDROID__
# include <unistd.h>
#endif

#include "vkr_thread.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xbox_vert_spv.h"
#include "xbox_frag_spv.h"
#include "xbox_frag_wdepth_spv.h"
#include "xbox_frag_tags_spv.h"
#include "xbox_frag_wdepth_tags_spv.h"
#include "xbox_vsh_vert_spv.h"
#include "crt_vert_spv.h"
#include "crt_frag_spv.h"
#include "scene_frag_spv.h"
#include "scene_frag_ms_spv.h"
#include "present_vert_spv.h"
#include "present_frag_spv.h"
#include "overlay_vert_spv.h"
#include "overlay_frag_spv.h"
#ifdef __ANDROID__
#include <android/native_window.h>
#endif
#ifdef _WIN32
#include <windows.h>
#define strtok_r strtok_s
#else
#include <time.h>
#include <unistd.h>
#endif

/* Fetched from the device: loaders before Vulkan 1.4 (Ubuntu 24.04's 1.3.275)
 * do not export vkCmdPushDescriptorSet, and a 1.3 driver has only the KHR one.
 * Android runs the KHR extension entry point (stock Adreno 6xx drivers are
 * Vulkan 1.1). */
#ifdef __ANDROID__
#define SSX3_VK_PUSH_DESC_EXT 1
static PFN_vkCmdPushDescriptorSetKHR vkr_push_desc;
/* src/android/vk_driver.c resolves the custom driver's vkGetInstanceProcAddr;
 * weak so a build without it falls back to the system loader. */
extern void *ssx3_vk_custom_proc(void) __attribute__((weak));
#else
static PFN_vkCmdPushDescriptorSet vkr_push_desc;
#endif
#define vkCmdPushDescriptorSet vkr_push_desc

/* Vulkan 1.3 entry points are looked up, never linked. Android binds every
 * import when the library loads, so one 1.3 name in the import table keeps the
 * APK from starting on a 1.1/1.2 loader that would only ever take the render
 * pass path. The dynamic-state setters are spelled ...EXT by the 1.1 extension
 * the render pass path already requires; the fetch tries both spellings. */
static PFN_vkCmdBeginRendering       p_begin_rendering;
static PFN_vkCmdEndRendering         p_end_rendering;
static PFN_vkCmdPipelineBarrier2     p_pipeline_barrier2;
static PFN_vkCmdWriteTimestamp2      p_write_timestamp2;
static PFN_vkCmdSetDepthTestEnable   p_set_depth_test;
static PFN_vkCmdSetDepthWriteEnable  p_set_depth_write;
static PFN_vkCmdSetDepthCompareOp    p_set_depth_compare;
static PFN_vkCmdSetStencilTestEnable p_set_stencil_test;
static PFN_vkCmdSetStencilOp         p_set_stencil_op;

#define vkCmdBeginRendering       p_begin_rendering
#define vkCmdEndRendering         p_end_rendering
#define vkCmdPipelineBarrier2     p_pipeline_barrier2
#define vkCmdWriteTimestamp2      p_write_timestamp2
#define vkCmdSetDepthTestEnable   p_set_depth_test
#define vkCmdSetDepthWriteEnable  p_set_depth_write
#define vkCmdSetDepthCompareOp    p_set_depth_compare
#define vkCmdSetStencilTestEnable p_set_stencil_test
#define vkCmdSetStencilOp         p_set_stencil_op

static double vkr_now_ms(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e3 / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
#endif
}

/* For the slow-frame line in perf.c: how long the flip waited on the GPU, and
 * how many textures have been made (counted, so a slow frame can say how many
 * arrived with it). */
double g_vkr_wait_ms;
unsigned g_vkr_tex_made;

#define VKR_BUF_BYTES (64u << 20)       /* vertex+index staging per frame (32 MB overflowed on
                                          * the first frame of a new area: 15.6 MB game
                                          * textures + 7.3 MB HD + 9.9 MB draws, Snow Jam) */
/* HD replacements (BC7, vkr_tex_create_bc7) may fill the frame's staging
 * only up to this reserve: riding into a new area loads dozens at once,
 * and the draws that no longer fit were dropped for that frame ("upload
 * buffer full", a flicker of missing pieces). A replacement that does not
 * fit waits for the next frame; the original texture shows until then. */
#define VKR_DRAW_RESERVE (12u << 20)

#define VKR_FRAMES 2                    /* frames in flight */
#define VKR_SPEC_WORDS 39               /* xbox.frag SPEC + S0..S37 */
#define VKR_PIPE_WORDS 10               /* 0..7 draw state, 8 baked depth/stencil, 9 vertex program */
#define VKR_PIPE_DS_WORD 8              /* key[8]: the baked depth/stencil state */
#define VKR_PIPE_INDEX 8192
#define VKR_DSET_MAX 8192               /* texture tuples cached per frame */

/* The preload list's records are whole pipeline keys (vkr_pipekeys.h). */
typedef char vkr_pipe_key_words_match[(VKR_PIPE_WORDS + VKR_SPEC_WORDS) == VKR_PIPEKEY_WORDS ? 1 : -1];

struct VkrTex {
    uint64_t key;
    uint32_t w, h;
    uint64_t bytes;                 /* device memory it counts for */
    uint32_t flags;                 /* VKR_TEX_* */
    uint32_t last_use;              /* flip serial of the last lookup/update */
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
};

/* One cached descriptor set: the four textures and their samplers. The
 * uniform buffer rides in as a dynamic offset, so a set stays the same draw
 * after draw until a texture it names is freed. */
typedef struct {
    uint64_t key;                   /* hash of the tuple; 0 = empty slot */
    VkDescriptorSet set;
    VkImageView view[4];
    VkSampler samp[4];
} DscEnt;

/* What one frame in flight owns: recorded while the previous one renders. */
#define VKR_HF_MAX 4             /* images published per game frame, at most (RECOMP_FPS) */

typedef struct {
    VkCommandBuffer cmd;
    VkFence fence;
    VkBuffer buf, rb;
    VkDeviceMemory buf_mem, rb_mem;
    uint8_t *buf_map, *rb_map;
    int rb_noncoherent;             /* cached but not coherent: invalidate before reading */
    VkBuffer rbh;                   /* the full-resolution image (scale != 1) */
    VkDeviceMemory rbh_mem;
    uint8_t *rbh_map;
    int rbh_noncoherent;
    VkDeviceSize rb_bytes, rbh_bytes;   /* what the mappings actually hold */
    uint32_t rbh_w, rbh_h;          /* its size, taken at submit */
    int busy;                       /* submitted, read-back not released yet */
    /* RECOMP_VKR_GPUPROF: a timestamp after every draw of the frame */
    VkQueryPool qp;
    uint32_t nq;
    int qreset;
    uint32_t npass;                 /* render passes begun in the frame */
    uint32_t sw_mark;               /* profiler mark of the offscreen switch */
    struct VkrProfDraw *meta;
    /* Ordinary descriptor sets, where push descriptors are not available: one
     * pool, one cache per frame in flight, so a set is only rewritten after
     * this slot's frame has completed. */
    VkDescriptorPool dpool;
    VkDescriptorSet crt_set, sc_set;    /* the two full-screen passes */
    DscEnt *dent;
    uint32_t dent_cap, dent_n;
    uint32_t dgen;                  /* tex_gen the pool was filled under */
    int sh_tex;                     /* the shared texture the frame was copied into; -1 none */
    int sh_x[VKR_HF_MAX - 1];       /* more of them: the frame's extra images (RECOMP_FPS) */
    int sh_xn;
    uint32_t sh_w, sh_h;
    double submit_ms;               /* when the frame was submitted (RECOMP_FRAME_STATS) */
} VkrFrame;

/* What a profiled draw was (RECOMP_VKR_GPUPROF). */
typedef struct VkrProfDraw {
    uint32_t nidx, topo, vsh, blend, src, dst, eq, mask, stages, final0, alpha;
    uint32_t tw[2], th[2], scw, sch;
    float psize;
    uint32_t tag;                   /* >0: a named mark (prof_mark_at) */
} VkrProfDraw;
#define VKR_PROF_MAX 8192

#define VKR_SHARED 20            /* at most: 4, or 20 for frames above 60 (RECOMP_FPS) */

/* Swapchain present (Android): the finished frame is blitted into a window
 * swapchain image (gamma LUT in the fragment shader) with the 2D overlays
 * (touch pad triangles, port screens) drawn over it, and vkQueuePresentKHR
 * shows it. The full-frame CPU readback, its gamma pass and the SDL texture
 * upload then do not happen. */
#define VKR_PRES_MAXIMG 8
typedef struct VkrPres {
    int ok;                         /* surface + swapchain live */
    int inited;                     /* shaders/layouts/samplers made */
    int want_ok;                    /* the instance has the surface extensions */
    VkSurfaceKHR surf;
    void *window;                   /* ANativeWindow* the swapchain draws to */
    uint32_t win_w, win_h;          /* the window size it was built for */
    VkSwapchainKHR sc;
    VkFormat fmt;
    VkExtent2D ext;
    uint32_t nimg;
    VkImage img[VKR_PRES_MAXIMG];
    VkImageView view[VKR_PRES_MAXIMG];
    VkFramebuffer fb[VKR_PRES_MAXIMG];
    VkRenderPass rp;
    VkRenderPass rp_dc;             /* the same with loadOp DONT_CARE (no clear) */
    VkFramebuffer fb_dc[VKR_PRES_MAXIMG];
    VkSemaphore acq[VKR_FRAMES], done[VKR_FRAMES];
    int cur_img;                    /* the image acquired for the frame being recorded; -1 none */
    int acq_wait;                   /* acq[slot] was signalled: the submit waits it */
    VkDescriptorSetLayout blit_dsl, ovl_dsl;
    VkPipelineLayout blit_pl, ovl_pl;
    VkPipeline pipe_blit, pipe_ovl;
    VkShaderModule vs_blit, fs_blit, vs_ovl, fs_ovl;
    VkSampler samp_lin, samp_near;
    VkImage lut; VkDeviceMemory lut_mem; VkImageView lut_view;
    VkImage otex; VkDeviceMemory otex_mem; VkImageView otex_view; uint32_t otex_w, otex_h;
    VkImage ui; VkDeviceMemory ui_mem; VkImageView ui_view; uint32_t ui_w, ui_h;
    int stale;                      /* swapchain out of date: rebuild at the next flip */
    int lut_ok;                     /* a ramp has been uploaded */
    int otex_first, ui_first;       /* the image was just made: its first upload starts UNDEFINED */
    VkDescriptorPool dpool;         /* the non-push-descriptor path */
    VkDescriptorSet blit_set[VKR_FRAMES], disc_set[VKR_FRAMES], ui_set[VKR_FRAMES];
    /* cross-thread: the window thread posts overlays and the gamma ramp; the
     * next flip takes them */
    pthread_mutex_t lock;
    VkrOvlVert *pv_tex; int pv_ntex;
    VkrOvlVert *pv_sol; int pv_nsol;
    uint32_t *pv_ui; uint32_t pv_uw, pv_uh; int pv_ui_on;
    uint32_t *pv_otex; uint32_t pv_ow, pv_oh; int pv_otex_new;
    uint32_t pv_lut[256]; int pv_lut_new;
    /* The render thread's snapshot of the last posted overlays: drawn on every
     * frame (the window thread only posts changes, the compositor shows every
     * swapchain image). */
    VkrOvlVert *tk_tex; int tk_ntex;
    VkrOvlVert *tk_sol; int tk_nsol;
    uint32_t *tk_ui; uint32_t tk_uw, tk_uh;
    uint32_t *tk_otex; uint32_t tk_ow, tk_oh;
    uint32_t tk_lut[256]; int tk_lut_new, tk_otex_new, tk_ui_new;
    unsigned long pv_gen, tk_gen;
} VkrPres;

struct VkrContext {
    /* Frames shared with the window's D3D11 presenter (Windows, see
     * gpu_present.c): the finished frame is copied into one of these on the
     * GPU instead of being read back for the CPU to copy and upload. */
    int sh_ext;                     /* external memory win32 + keyed mutex enabled */
    uint8_t luid[8];
    int luid_ok;
    VkImage sh_img[VKR_SHARED];
    VkDeviceMemory sh_mem[VKR_SHARED];
    uint32_t sh_w, sh_h;
    int sh_n, sh_next;
    int hf_k;                       /* images per game frame (RECOMP_FPS / 60; 1 = off) */
    /* The blend of the next vsh draws with the previous game frame's
     * (xbox_vsh.vert push constants 84..96): vec4 bases in the upload
     * buffer and t; t = 0 = off (every draw pushes them). */
    uint32_t hf_prev_in, hf_prev_const;     /* set by vkr_draw_vsh from the pointers below */
    float hf_t;
    const float *hf_prev_in_p;              /* the previous frame's inputs (same layout) */
    const float (*hf_prev_const_p)[4];      /* and constants; NULL = no blend */
    float hf_pk_cache[192][4];              /* the last uploaded previous constants ... */
    uint32_t hf_pk_off, hf_pk_serial;       /* ... and where (valid for this upload buffer) */
    int (*sh_claim)(int);           /* the presenter's "texture i is free: mine" (vkr_shared_claim_fn) */
    int hf_extra;                   /* this submit is an image between game frames: shared copy only */
    int hf_replay;                  /* those images are replayed frames: no repeat copies */
    int sh_off;                     /* this submit must not use them (vkr_read_back) */
    int sh_dead;                    /* presenter stopped releasing them: readback for good */
    int sh_timeouts;                /* keyed-mutex timeouts in a row */
    int want_full;                  /* read the full image back as well (recording, tests) */
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfam;
    VkrPres *pres;                  /* swapchain present (Android), NULL until attached */
    VkCommandPool pool;
    VkrFrame fr[VKR_FRAMES];
    int cur;                        /* the frame being recorded */
    pthread_mutex_t lock;           /* fr[].busy */
    pthread_cond_t freed;
    pthread_mutex_t pipe_lock;      /* pipes[] and pipe_index[] */
    uint32_t tex_gen;               /* bumped when every texture is freed */
    volatile int purge_req;         /* vkr_tex_purge: free them all at the next flip */
    uint32_t up_tex, up_hd, up_draw;  /* this frame's staging bytes by kind (overflow report) */
    int up_full_said;
    /* aliases of fr[cur] */
    VkCommandBuffer cmd;
    VkFence fence;
    VkPhysicalDeviceMemoryProperties mem;
    /* The driver's own pipeline cache, kept on disk between runs: without it
     * the first minutes of a route recompile what the last run already built.
     * Keyed by device and driver version, so a driver update starts empty. */
    VkPipelineCache pcache;
    pthread_mutex_t pc_lock;        /* pcache is externally synchronised */
    int pcache_dirty;               /* pipelines since the last save */
    double pcache_saved_at;
    /* Pipeline-key preload list (vkr_pipekeys.c): every created pipeline's
     * key is appended to plist_path; with a warm driver cache the listed
     * keys are built in the background at startup (preload_start). */
    char plist_path[112];
    uint32_t *pl_keys;              /* keys listed so far (loaded + recorded) */
    int npl_keys, cappl_keys;
    int plist_bad;                  /* plist_path could not be written */
    int pcache_warm;                /* the loaded driver cache had data */
    int pl_started, pl_quit, pl_done;
    pthread_mutex_t pl_lock;
    pthread_cond_t pl_cond;

    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkShaderModule vs, fs, fs_wdepth, vs_vsh;  /* fs_wdepth: W-buffered draws */
    VkShaderModule fs_tags[2];                 /* fs, fs_wdepth with rider tags (TAGS) */
    int dual_src;                              /* dualSrcBlend enabled */
    int tags;                                  /* rider tags on: main-target draws write theirs to alpha */

    /* Pipelines by key: blend/topology/... (8 words) + the fragment
     * shader's specialization (VKR_SPEC_WORDS, see spec_words). A
     * specialized one is compiled by the worker (pipe_worker) while draws
     * use the interpreting one; pipe stays VK_NULL_HANDLE until then. */
    struct PipeEntry {
        uint32_t key[VKR_PIPE_WORDS + VKR_SPEC_WORDS];
        VkPipeline pipe;                /* render thread */
        VkPipeline built;               /* the worker's result, under pj_lock */
        struct PipeEntry *next_job;
        int pending;                    /* queued or compiling (render thread) */
    } **pipes;
    int npipes, cappipes;
    int pipe_index[VKR_PIPE_INDEX];     /* open addressing: pipes[] index + 1, 0 = empty */
    int spec, spec_sync;                /* RECOMP_VKR_SPEC (default 1), RECOMP_VKR_SPEC_SYNC */
    int frag_spv;                       /* RECOMP_VKR_FRAG_SPV: generated combiner shaders */
    /* A guest vertex program becomes its own SPIR-V module (vsh_spv.c); the
     * key's program word selects it, 0 keeps xbox_vsh.vert's interpreter. */
    struct { uint32_t hash; VkShaderModule m; } vsjit[64];
    volatile int nvsjit;
    int vsh_spv;                        /* RECOMP_VSH_SPV */
    pthread_mutex_t pj_lock;
    pthread_cond_t pj_cond;
    struct PipeEntry *pj_head, *pj_tail;
    int pj_started, pj_quit, pj_done;
    struct SamplerEntry { uint32_t key; VkSampler s; } samplers[64];
    int nsamplers;

    VkrTex *white;                  /* 1x1 fallback for unbound stages */
    VkrTex **texs;                  /* every texture, for lookup and teardown */
    uint32_t ntexs, captexs;
    uint64_t tex_bytes;
    int bc7;                        /* BC7 sampling: -1 not asked yet */
    float aniso;                    /* RECOMP_ANISO: max anisotropy, 0 = off */
    float aniso_max;                /* the device's limit; 0 = no anisotropic filtering */
    VkSampleCountFlags samples_ok;  /* MSAA counts colour + depth (+ stencil) allow */
    int tex_mips;                   /* RECOMP_TEX_MIPS: -1 not read yet */
    /* Lookup by key: open addressing over indices into texs (-1 empty),
     * a power of two at least twice ntexs. The linear search it replaces
     * scanned every texture ever made, for every stage of every draw --
     * after ~6 minutes of play the cache held tens of thousands and the
     * race fell from 60 to ~23 FPS. */
    int32_t *hidx;
    uint32_t hcap;
    uint32_t flip_serial;

    /* Internal resolution (RECOMP_RES): the target is sw x sh = w x h times
     * scale; positions, the guest's copy and the clip rectangle stay in guest
     * pixels (w x h). */
    float scale, scale_x;           /* scale_x = scale x 4/3 in widescreen */
    float squeeze2d;                /* widescreen: 2D (w == 1) narrowed to 4:3 */
    float squeeze_all;              /* 1: pillarbox -- every vertex narrowed to 4:3 */
    uint32_t gsc[4];                /* the clip rectangle in guest pixels */
    uint32_t sw, sh;
    int wide_lines;
    float max_line;
    VkImage down;                   /* scale != 1: w x h copy for guest memory */
    VkDeviceMemory down_mem;
    VkImageView down_view;

    /* target */
    uint32_t w, h;
    float zmax;
    VkRect2D sc;                    /* current scissor (the NV2A clip rect) */
    VkImage color, depth;           /* what draws go to (multisampled with MSAA) */
    VkDeviceMemory color_mem, depth_mem;
    VkImageView color_view, depth_view;
    /* RECOMP_MSAA: samples per pixel of color/depth (1 = off); the frame is
     * resolved into `resolved` at the flip, and everything that reads the
     * frame (window, guest copy, CRT) reads that. */
    VkSampleCountFlagBits samples;
    /* Offscreen GPU targets (vkr_offscreen_use): the guest surface's address
     * as key; while one is current, the target fields above are its own and
     * the main target's are kept in `main`. */
    struct VkrOff {
        uint32_t key, w, h, sw, sh, valid, in_rt;
        float scale;
        VkImage color, depth;
        VkDeviceMemory color_mem, depth_mem;
        VkImageView color_view, depth_view;
        struct VkrTex *tex;
    } off[8];
    int noff, cur_off;
    struct {
        VkImage color, depth; VkImageView color_view, depth_view;
        uint32_t w, h, sw, sh; float scale, scale_x, squeeze2d, squeeze_all, zmax;
        VkRect2D sc; uint32_t gsc[4]; int color_valid; VkSampleCountFlagBits samples;
    } main;
    VkImage resolved;
    VkDeviceMemory resolved_mem;
    VkImageView resolved_view;
    VkFormat depth_fmt;             /* D32_SFLOAT_S8_UINT (or D24S8; D32 = no stencil) */
    /* No dynamic rendering and no synchronization2: the render pass path. */
    int legacy;
    /* The two axes that are independent of the pass path: a Vulkan 1.3 device
     * can still lack push descriptors. Both fall back rather than refuse. */
    int push_desc;                  /* push descriptors: 1.4 core or KHR */
    int eds;                        /* extended dynamic state: 1.3 or EXT */
    int eds_ext;                    /* ...through the extension (name + feature) */
    char apiver[16];   /* what the settings screen shows the driver gave */
    char devname[256];
    char driverv[32];
    /* The render passes and framebuffers the legacy path begins passes with: a
     * pass is keyed by its attachment formats and sample count, a framebuffer
     * by its pass and views (a target change makes new views). */
    struct RpCache {
        VkFormat cf, df;
        VkSampleCountFlagBits samples;
        int color_only, load;
        VkRenderPass rp;
    /* Four MSAA levels x two load variants x two colour-only variants x two
     * format pairs is 32, and the settings screen can walk every MSAA level:
     * eight entries overflowed and left vkr_draw recording outside any pass. */
    } rps[32];
    int nrps;
    pthread_mutex_t rp_lock;        /* rps[]: the preload worker names passes too */
    struct FbCache {
        VkRenderPass rp;
        VkImageView v[2];
        uint32_t w, h;
        VkFramebuffer fb;
        uint32_t last_use;
    } fbs[32];
    int nfbs;
    uint32_t fb_serial;
    int has_stencil;
    VkImageView depth_sview;        /* depth only, for sampling (the scene pass) */
    int recording, in_pass;
    int color_valid;
    /* A flip has ended the previous frame and nothing has touched the main
     * target since: a full-target colour clear may begin its pass with a
     * clear instead of loading the last frame's colour and depth. */
    int frame_fresh;
    /* RECOMP_VKR_PASSLOG=1: render passes and offscreen target switches per frame */
    unsigned pass_n, pass_sw, plog_frames, plog_passes, plog_sw;
    struct { uint32_t w, h; unsigned n; } plog_sws[6];
    double plog_t0;

    /* per-frame upload buffer (alias of fr[cur]) */
    VkBuffer buf;
    uint8_t *buf_map;
    uint32_t buf_used;
    uint32_t upload_serial;         /* bumped whenever buf_used restarts */

    /* vkr_draw_vsh: the constants and program last uploaded in this
     * recording, reused while unchanged. */
    uint32_t vsh_serial, vsh_const_off, vsh_prog_off, vsh_prog_hash, vsh_prog_n;
    /* RECOMP_VKR_GPUPROF=<ms> */
    double prof_thr, ts_period;
    int prof_max;                   /* frames logged with their top draws (60) */
    unsigned prof_said;
    int prof_frame;                 /* RECOMP_VKR_GPUPROF_FRAME=1: frame start/end only */
    float vsh_consts[192][4];

    /* RECOMP_CRT=1: CRT post-process of the full-resolution image (crt.frag).
     * crt_in: the frame with mips, crt_out: what the window gets. */
    int crt;
    float crt_p[10];                /* curv scan mask vig ab glow bright mpitch flicker noise;
                                     * mpitch 0 = auto */
    VkDescriptorSetLayout crt_dsl;
    VkPipelineLayout crt_layout;
    VkShaderModule crt_vs, crt_fs;
    VkPipeline crt_pipe;
    VkSampler crt_samp;
    VkImage crt_in, crt_out;
    VkDeviceMemory crt_in_mem, crt_out_mem;
    VkImageView crt_in_view, crt_out_view;
    uint32_t crt_levels;

    /* The scene pass (scene.frag): RECOMP_MBLUR, on frames with a camera
     * (vkr_scene_set). sc_in: a copy of the frame for it to read. */
    int scene;
    float sc_p[9];                  /* mblur | near mindist edge cap speed s0 s1 reach */
    float ink_p[4];                 /* Ink & Color: colour, sharpen, lines (0..1), on */
    VkrScene cam;
    int cam_valid;
    VkDescriptorSetLayout sc_dsl;
    VkPipelineLayout sc_layout;
    VkShaderModule sc_fs;
    VkPipeline sc_pipe;
    int scene_done;                 /* ran this frame (before the HUD, vkr_scene_run) */
    VkSampler sc_near, sc_lin;
    VkImage sc_in;
    VkDeviceMemory sc_in_mem;
    VkImageView sc_in_view;
};

/* ---- pipeline cache and bounded waits --------------------------------- */

#define VKR_PCACHE_VERSION 1

static void vkr_fatal_exit(int code)
{
#ifdef _WIN32
    ExitProcess((UINT)code);
#else
    _exit(code);
#endif
}

/* A fence that never signals is a frozen picture with no explanation. Bound
 * the wait so the run can say which device and driver failed to finish. */
static uint64_t wait_timeout_ns(void)
{
    const char *e = getenv("RECOMP_VK_WAIT_MS");
    long ms = e && *e ? atol(e) : 0;

    return (uint64_t)(ms > 0 ? ms : 8000) * 1000000ull;
}

static int wait_fence(VkrContext *c, VkFence f, const char *what)
{
    uint64_t t = wait_timeout_ns();
    VkResult r = vkWaitForFences(c->dev, 1, &f, VK_TRUE, t);

    if (r == VK_SUCCESS)
        return 1;
    fprintf(stderr, "[VKR] %s: the GPU did not finish in %llu ms (VkResult %d) -- %s, "
            "driver %s, Vulkan %s\n", what, (unsigned long long)(t / 1000000ull), (int)r,
            c->devname, c->driverv, c->apiver);
    fprintf(stderr, "[VKR] %s: a submission that never completes cannot be recovered in-process\n",
            what);
    fflush(NULL);
    vkr_fatal_exit(70);
    return 0;
}

static void pcache_name(const VkPhysicalDeviceProperties *p, char *out, size_t n)
{
    snprintf(out, n, "vkr_pipe_%04x_%04x_%u_v%d.bin", p->vendorID, p->deviceID,
             p->driverVersion, VKR_PCACHE_VERSION);
}

/* The pipeline-key list beside the driver cache: same device and driver key,
 * so a driver update starts both from scratch. */
static void plist_name(const VkPhysicalDeviceProperties *p, char *out, size_t n)
{
    snprintf(out, n, "vkr_pipe_keys_%04x_%04x_%u_v%d.bin", p->vendorID, p->deviceID,
             p->driverVersion, (int)VKR_PIPEKEY_VERSION);
}

/* Load the blob for this device and driver, if one was saved. A corrupt or
 * foreign blob is ignored: the driver validates it and starts empty. */
static void pcache_open(VkrContext *c, const VkPhysicalDeviceProperties *p)
{
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    char name[96];
    void *blob = NULL;
    long len = 0;
    FILE *f;

    pcache_name(p, name, sizeof name);
    if ((f = fopen(name, "rb")) != NULL) {
        fseek(f, 0, SEEK_END);
        len = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (len > 64 && len < (64L << 20) && (blob = malloc((size_t)len)) != NULL) {
            if (fread(blob, 1, (size_t)len, f) == (size_t)len) {
                ci.initialDataSize = (size_t)len;
                ci.pInitialData = blob;
            } else {
                free(blob);
                blob = NULL;
                len = 0;
            }
        } else {
            len = 0;
        }
        fclose(f);
    }
    if (vkCreatePipelineCache(c->dev, &ci, NULL, &c->pcache) != VK_SUCCESS) {
        ci.initialDataSize = 0;
        ci.pInitialData = NULL;
        if (vkCreatePipelineCache(c->dev, &ci, NULL, &c->pcache) != VK_SUCCESS)
            c->pcache = VK_NULL_HANDLE;
    }
    c->pcache_warm = c->pcache != VK_NULL_HANDLE && ci.initialDataSize > 0;
    free(blob);
    c->pcache_saved_at = vkr_now_ms();
    fprintf(stderr, "[VKR] pipeline cache %s: %ld bytes\n", name, len);
    plist_name(p, c->plist_path, sizeof c->plist_path);
    c->npl_keys = c->cappl_keys = vkr_pipekey_load(c->plist_path, &c->pl_keys);
    if (c->npl_keys > 0)
        fprintf(stderr, "[VKR] pipeline key list: %d keys (%s)\n", c->npl_keys,
                c->plist_path);
}

/* Write it back through a temporary file, so a kill mid-write cannot leave a
 * truncated cache behind. Called with pc_lock held, like every use of it. */
static void pcache_save_locked(VkrContext *c)
{
    VkPhysicalDeviceProperties p;
    char name[96], tmp[112];
    void *blob;
    size_t n = 0;
    int saved = 0;
    FILE *f;

    if (c->pcache == VK_NULL_HANDLE || c->pcache_dirty == 0)
        return;
    vkGetPhysicalDeviceProperties(c->phys, &p);
    pcache_name(&p, name, sizeof name);
    if (vkGetPipelineCacheData(c->dev, c->pcache, &n, NULL) != VK_SUCCESS || n == 0)
        return;
    if ((blob = malloc(n)) == NULL)
        return;
    if (vkGetPipelineCacheData(c->dev, c->pcache, &n, blob) == VK_SUCCESS) {
        snprintf(tmp, sizeof tmp, "%s.tmp", name);
        if ((f = fopen(tmp, "wb")) != NULL) {
            int ok = fwrite(blob, 1, n, f) == n;
            fclose(f);
            if (ok) {
                remove(name);
                if (rename(tmp, name) == 0) {
                    saved = 1;
                    fprintf(stderr, "[VKR] pipeline cache saved: %s (%zu bytes, %d pipelines)\n",
                            name, n, c->pcache_dirty);
                } else {
                    remove(tmp);
                }
            } else {
                remove(tmp);
            }
        }
    }
    free(blob);
    if (saved) {
        c->pcache_dirty = 0;
        c->pcache_saved_at = vkr_now_ms();
    }
}

/* Record a created pipeline's key in the preload list, once per key. Called
 * after creation from the render thread and from pipe_worker; pc_lock guards
 * the in-memory list and the file append. */
static void preload_record(VkrContext *c, const uint32_t *key)
{
    uint32_t *nk;
    int i;

    if (!c->plist_path[0])
        return;
    pthread_mutex_lock(&c->pc_lock);
    for (i = 0; i < c->npl_keys; i++)
        if (!memcmp(c->pl_keys + (size_t)i * VKR_PIPEKEY_WORDS, key,
                    VKR_PIPEKEY_WORDS * sizeof *key)) {
            pthread_mutex_unlock(&c->pc_lock);
            return;
        }
    if (c->npl_keys >= VKR_PIPEKEY_MAX) {
        pthread_mutex_unlock(&c->pc_lock);
        return;
    }
    if (c->npl_keys == c->cappl_keys) {
        int cap = c->cappl_keys ? c->cappl_keys * 2 : 64;
        if (cap > VKR_PIPEKEY_MAX)
            cap = VKR_PIPEKEY_MAX;
        nk = (uint32_t *)realloc(c->pl_keys, (size_t)cap * VKR_PIPEKEY_WORDS * sizeof *nk);
        if (!nk) {
            pthread_mutex_unlock(&c->pc_lock);
            return;
        }
        c->pl_keys = nk;
        c->cappl_keys = cap;
    }
    memcpy(c->pl_keys + (size_t)c->npl_keys * VKR_PIPEKEY_WORDS, key,
           VKR_PIPEKEY_WORDS * sizeof *key);
    c->npl_keys++;
    if (!vkr_pipekey_append(c->plist_path, key) && !c->plist_bad) {
        c->plist_bad = 1;
        fprintf(stderr, "[VKR] preload list: cannot write %s\n", c->plist_path);
    }
    pthread_mutex_unlock(&c->pc_lock);
}

#ifdef __ANDROID__
/* vkCreateGraphicsPipelines cannot be interrupted. When a driver never returns
 * from it the render thread is gone and the port shows "Loading..." for ever,
 * with no error and no way back; the only exit is out of the process. Leave a
 * note first so the next start uses the software rasteriser instead of hanging
 * again.
 *
 * A compile alone is not the signal: the specialised pipelines are built in the
 * background while frames keep coming, and a render-thread one can block for
 * tens of seconds on an older driver (measured: 20 s+ at the race load on an
 * Adreno 540, seconds on an Xclipse 940). The game is only gone when a compile
 * is in flight AND no frame has reached the screen since it started. */
static volatile int s_pipes_busy;
static double s_pipe_busy_ms;
static double s_frame_ms;                /* the last published frame */
static int s_frame_seen;                 /* one has been published */
static int s_pipe_stall_s = 120;

static void *pipe_stall_watch(void *arg)
{
    (void)arg;
    for (;;) {
        double now = vkr_now_ms();
        /* A cold start may spend minutes in the first pipeline on old
         * hardware (measured: 2.5 min to the first frame on an Adreno 540),
         * and that is not a hang. After the first frame, a game that goes
         * s_pipe_stall_s without presenting is. */
        double limit = s_frame_seen ? s_pipe_stall_s : 300;

        if (s_pipes_busy && now - s_pipe_busy_ms > 1000.0 * limit
                && now - s_frame_ms > 1000.0 * limit) {
            fprintf(stderr, "[VKR] no pipeline in %d s and no frame since it "
                            "started: this driver cannot build the renderer's "
                            "shaders. Writing the software fallback; the next "
                            "start uses it.\n",
                    (int)limit);
            fflush(NULL);
            gpu_profile_persist_software("pipeline compile did not finish");
            /* stderr is a pipe that a thread copies into the log file;
             * _exit below does not wait for it to drain. */
            usleep(300 * 1000);
            _exit(120);
        }
        usleep(100 * 1000);
    }
    return NULL;
}

static void pipe_stall_arm(void)
{
    static int armed;
    static pthread_mutex_t arm_lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_t th;
    const char *e;

    pthread_mutex_lock(&arm_lock);
    if (armed) {
        pthread_mutex_unlock(&arm_lock);
        return;
    }
    armed = 1;
    e = getenv("RECOMP_GPU_STALL_S");
    if (e && atoi(e) > 0)
        s_pipe_stall_s = atoi(e);
    s_pipe_busy_ms = vkr_now_ms();
    s_frame_ms = vkr_now_ms();          /* the boot's first frame is not a stall */
    if (pthread_create(&th, NULL, pipe_stall_watch, NULL) == 0)
        pthread_detach(th);
    pthread_mutex_unlock(&arm_lock);
}
#else
static void pipe_stall_arm(void) {}
#endif

/* A published frame is the stall watch's sign of life: a submitted one can
 * still be minutes away from the screen on a slow device. */
void vkr_frame_published(void)
{
#ifdef __ANDROID__
    s_frame_ms = vkr_now_ms();
    s_frame_seen = 1;
#endif
}

/* Every pipeline goes through here: the cache is externally synchronised, and
 * a save happens off the render thread's critical path when it has grown. */
static VkResult pcache_graphics(VkrContext *c, const VkGraphicsPipelineCreateInfo *pi,
                                VkPipeline *out)
{
    VkResult r;

    pipe_stall_arm();
#ifdef __ANDROID__
    if (s_pipes_busy++ == 0)
        s_pipe_busy_ms = vkr_now_ms();
#endif
    pthread_mutex_lock(&c->pc_lock);
    r = vkCreateGraphicsPipelines(c->dev, c->pcache, 1, pi, NULL, out);
#ifdef __ANDROID__
    s_pipes_busy--;
#endif
    if (r == VK_SUCCESS && ++c->pcache_dirty >= 16
            && vkr_now_ms() - c->pcache_saved_at > 5000.0)
        pcache_save_locked(c);
    pthread_mutex_unlock(&c->pc_lock);
    return r;
}

static VkRenderPass renderpass_for(VkrContext *c, VkFormat cf, VkFormat df,
                                   VkSampleCountFlagBits samples, int color_only, int load);
static VkFramebuffer framebuffer_for(VkrContext *c, VkRenderPass rp, VkImageView color,
                                     VkImageView depth, int color_only, VkExtent2D ex);
static VkRenderPass pipeline_pass(VkrContext *c, VkFormat cf, VkFormat df,
                                  VkSampleCountFlagBits samples);

/* What this driver gave us, for the settings screen: the process runs in the
 * game folder, so a relative name lands beside recomp.cfg. A phone that cannot
 * run the game still shows this, which is the point. */
static void report_write(const char *path, const char *vulkan, const char *device,
                         const char *why)
{
    FILE *f = fopen("vkr_report.txt", "w");

    if (!f)
        return;
    fprintf(f, "path=%s\n", path);
    if (vulkan) fprintf(f, "vulkan=%s\n", vulkan);
    if (device) fprintf(f, "device=%s\n", device);
    if (why) fprintf(f, "why=%s\n", why);
    {
        const char *d = getenv("RECOMP_VK_DRIVER");
        if (d && *d && strcmp(d, "system"))
            fprintf(f, "driver=%s\n", d);
    }
    fclose(f);
}

static VkImageAspectFlags ds_aspect(const VkrContext *c)
{
    return VK_IMAGE_ASPECT_DEPTH_BIT | (c->has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
}

static void use_frame(VkrContext *c, int i)
{
    c->cur = i;
    c->cmd = c->fr[i].cmd;
    c->fence = c->fr[i].fence;
    c->buf = c->fr[i].buf;
    c->buf_map = c->fr[i].buf_map;
}

/* Until no frame is in flight or waiting to be read. */
static void wait_all_free(VkrContext *c)
{
    int i;
    pthread_mutex_lock(&c->lock);
    for (i = 0; i < VKR_FRAMES; i++)
        while (c->fr[i].busy)
            pthread_cond_wait(&c->freed, &c->lock);
    pthread_mutex_unlock(&c->lock);
}

/* A Vulkan call that failed: ERROR, CRITICAL when the device is lost (the
 * driver reset or crashed; nothing renders after it). Once per call site
 * and result. */
static void vk_failed(const char *call, VkResult r, const char *file, int line)
{
    log_msg(r == VK_ERROR_DEVICE_LOST ? LOG_CRITICAL : LOG_ERROR, "VKR", "%s failed: %d%s (%s:%d)", call,
            (int)r, r == VK_ERROR_DEVICE_LOST ? ", device lost (GPU driver reset or crashed)"
                    : r == VK_ERROR_OUT_OF_DEVICE_MEMORY ? ", out of GPU memory"
                    : r == VK_ERROR_OUT_OF_HOST_MEMORY ? ", out of memory" : "", file, line);
}

/* "upload buffer full": what filled this frame's staging, once a frame */
static void up_full(VkrContext *c, uint32_t want)
{
    if (c->up_full_said)
        return;
    c->up_full_said = 1;
    log_msg(LOG_ERROR, "VKR", "upload buffer full: %u KB game textures, %u KB HD textures, %u KB draws this "
            "frame; a request of %u KB did not fit", c->up_tex >> 10, c->up_hd >> 10, c->up_draw >> 10,
            want >> 10);
}

#define CK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { \
    vk_failed(#x, r_, __FILE__, __LINE__); \
    return 0; } } while (0)

/* the same for the per-frame calls: the first failure, then every 600th */
#define CK_FRAME(x, fail) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { \
    static unsigned n_; if (n_++ % 600 == 0) vk_failed(#x, r_, __FILE__, __LINE__); \
    fail; } } while (0)

static int find_mem(VkrContext *c, uint32_t bits, VkMemoryPropertyFlags want)
{
    uint32_t i;
    for (i = 0; i < c->mem.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (c->mem.memoryTypes[i].propertyFlags & want) == want)
            return (int)i;
    return -1;
}

/* readback: the CPU reads it back. Host-visible coherent memory is write-
 * combined (or the GPU's own BAR) on discrete GPUs -- fine for uploads, but
 * reading 1.2 MB of it took ~10 ms per flip (240 ms/s in a race). A readback
 * buffer takes HOST_CACHED memory, coherent if there is such a type, else
 * non-coherent (*noncoherent = 1: invalidate before reading). */
static int make_buffer_ex(VkrContext *c, VkDeviceSize size, VkBufferUsageFlags usage,
                          VkBuffer *b, VkDeviceMemory *m, void **map, int readback,
                          int *noncoherent);

static int make_buffer(VkrContext *c, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkBuffer *b, VkDeviceMemory *m, void **map)
{
    return make_buffer_ex(c, size, usage, b, m, map, 0, NULL);
}

static int make_buffer_ex(VkrContext *c, VkDeviceSize size, VkBufferUsageFlags usage,
                          VkBuffer *b, VkDeviceMemory *m, void **map, int readback,
                          int *noncoherent)
{
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    int t;
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    CK(vkCreateBuffer(c->dev, &bi, NULL, b));
    vkGetBufferMemoryRequirements(c->dev, *b, &mr);
    t = -1;
    if (noncoherent) *noncoherent = 0;
    if (readback) {
        t = find_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                           | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                           | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        if (t < 0) {
            t = find_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                               | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            if (t >= 0 && noncoherent) *noncoherent = 1;
        }
    }
    if (t < 0)
        t = find_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                           | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (t < 0) { fprintf(stderr, "[VKR] no host-visible memory\n"); return 0; }
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)t;
    CK(vkAllocateMemory(c->dev, &ai, NULL, m));
    CK(vkBindBufferMemory(c->dev, *b, *m, 0));
    CK(vkMapMemory(c->dev, *m, 0, VK_WHOLE_SIZE, 0, map));
    return 1;
}

static int make_image_ms(VkrContext *c, VkFormat fmt, VkImageUsageFlags usage,
                         VkImageAspectFlags aspect, VkImage *img, VkDeviceMemory *mem,
                         VkImageView *view, uint32_t width, uint32_t height, uint32_t levels,
                         VkSampleCountFlagBits samples)
{
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    int t;
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt;
    ii.extent.width = width; ii.extent.height = height; ii.extent.depth = 1;
    ii.mipLevels = levels; ii.arrayLayers = 1; ii.samples = samples;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = usage;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    CK(vkCreateImage(c->dev, &ii, NULL, img));
    vkGetImageMemoryRequirements(c->dev, *img, &mr);
    t = find_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) return 0;
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)t;
    CK(vkAllocateMemory(c->dev, &ai, NULL, mem));
    CK(vkBindImageMemory(c->dev, *img, *mem, 0));
    vi.image = *img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = levels; vi.subresourceRange.layerCount = 1;
    CK(vkCreateImageView(c->dev, &vi, NULL, view));
    return 1;
}

static int make_image_ex(VkrContext *c, VkFormat fmt, VkImageUsageFlags usage,
                         VkImageAspectFlags aspect, VkImage *img, VkDeviceMemory *mem,
                         VkImageView *view, uint32_t width, uint32_t height, uint32_t levels)
{
    return make_image_ms(c, fmt, usage, aspect, img, mem, view, width, height, levels,
                         VK_SAMPLE_COUNT_1_BIT);
}

static int make_image(VkrContext *c, VkFormat fmt, VkImageUsageFlags usage,
                      VkImageAspectFlags aspect, VkImage *img, VkDeviceMemory *mem,
                      VkImageView *view, uint32_t width, uint32_t height)
{
    return make_image_ex(c, fmt, usage, aspect, img, mem, view, width, height, 1);
}

/* One image's layout transition: a 1.3 dependency on a device with
 * synchronization2, an ordinary image barrier on one without. */
static void image_barrier2(VkrContext *c, VkImageMemoryBarrier2 *b)
{
    if (c->legacy) {
        VkImageMemoryBarrier b1 = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};

        b1.srcAccessMask = vkr_access1(b->srcAccessMask);
        b1.dstAccessMask = vkr_access1(b->dstAccessMask);
        b1.oldLayout = b->oldLayout; b1.newLayout = b->newLayout;
        b1.srcQueueFamilyIndex = b->srcQueueFamilyIndex;
        b1.dstQueueFamilyIndex = b->dstQueueFamilyIndex;
        b1.image = b->image;
        b1.subresourceRange = b->subresourceRange;
        vkCmdPipelineBarrier(c->cmd, vkr_stage1(b->srcStageMask), vkr_stage1(b->dstStageMask), 0,
                             0, NULL, 0, NULL, 1, &b1);
        return;
    }
    {
        VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};

        d.imageMemoryBarrierCount = 1; d.pImageMemoryBarriers = b;
        vkCmdPipelineBarrier2(c->cmd, &d);
    }
}

/* Colour mip levels [base, base + n) of img. */
static void barrier_mips(VkrContext *c, VkImage img, uint32_t base, uint32_t n,
                         VkImageLayout from, VkImageLayout to,
                         VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                         VkPipelineStageFlags2 ds, VkAccessFlags2 da)
{
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = ss; b.srcAccessMask = sa; b.dstStageMask = ds; b.dstAccessMask = da;
    b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.baseMipLevel = base;
    b.subresourceRange.levelCount = n; b.subresourceRange.layerCount = 1;
    image_barrier2(c, &b);
}

static void barrier(VkrContext *c, VkImage img, VkImageAspectFlags aspect,
                    VkImageLayout from, VkImageLayout to,
                    VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                    VkPipelineStageFlags2 ds, VkAccessFlags2 da)
{
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = ss; b.srcAccessMask = sa; b.dstStageMask = ds; b.dstAccessMask = da;
    b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = 1; b.subresourceRange.layerCount = 1;
    image_barrier2(c, &b);
}

static VkShaderModule shader(VkrContext *c, const unsigned char *code, size_t n)
{
    VkShaderModuleCreateInfo si = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkShaderModule m = VK_NULL_HANDLE;
    si.codeSize = n; si.pCode = (const uint32_t *)code;
    if (vkCreateShaderModule(c->dev, &si, NULL, &m) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return m;
}

static VkBlendFactor blend_factor(uint32_t f)
{
    switch (f) {
    case 0x0000: return VK_BLEND_FACTOR_ZERO;
    case 0x0001: return VK_BLEND_FACTOR_ONE;
    case 0x0300: return VK_BLEND_FACTOR_SRC_COLOR;
    case 0x0301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x0302: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 0x0303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return VK_BLEND_FACTOR_DST_ALPHA;
    case 0x0305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x0306: return VK_BLEND_FACTOR_DST_COLOR;
    case 0x0307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x0308: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    default:     return VK_BLEND_FACTOR_ONE;
    }
}

/* Rider tags: the alpha the game blends with is the second source's */
static VkBlendFactor src1_factor(VkBlendFactor f)
{
    return f == VK_BLEND_FACTOR_SRC_ALPHA ? VK_BLEND_FACTOR_SRC1_ALPHA
         : f == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA
         : f;
}

static VkBlendOp blend_op(uint32_t e)
{
    switch (e) {
    case 0x800A: return VK_BLEND_OP_SUBTRACT;
    case 0x800B: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case 0x8007: return VK_BLEND_OP_MIN;
    case 0x8008: return VK_BLEND_OP_MAX;
    default:     return VK_BLEND_OP_ADD;
    }
}

static int make_layout(VkrContext *c)
{
    VkDescriptorSetLayoutBinding b[3] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        /* the upload buffer, for the GPU vertex program (xbox_vsh.vert) */
        {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL},
    };
    /* Without push descriptors the set is written once and the per-draw uniform
     * offset arrives as a dynamic offset (push has no parameter for one). */
    if (!c->push_desc)
        b[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    VkDescriptorSetLayoutCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkPushConstantRange pcr[3] = {{VK_SHADER_STAGE_VERTEX_BIT, 0, 64},
                                  {VK_SHADER_STAGE_FRAGMENT_BIT, 64, 20},
                                  {VK_SHADER_STAGE_VERTEX_BIT, 84, 12}};   /* high-FPS blend (xbox_vsh.vert) */
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};

    c->vs = shader(c, xbox_vert_spv, xbox_vert_spv_len);
    {
        /* RECOMP_VKR_SPEC=0: one fragment pipeline per blend state that
         * interprets the combiners (spec_words) */
        const char *e = getenv("RECOMP_VKR_SPEC");
        c->spec = !(e && *e == '0');
        /* RECOMP_VKR_SPEC_SYNC=1: compile them on the spot (the draw waits) */
        c->spec_sync = getenv("RECOMP_VKR_SPEC_SYNC") != NULL;
        /* Generated combiner shaders (frag_spv.c): a SPIR-V module per state,
         * no specialization constants, in place of the interpreter module.
         * Needs the spec words. The env var overrides the GPU profile. */
        e = getenv("RECOMP_VKR_FRAG_SPV");
        if (e)
            c->frag_spv = *e != '0';
        if (c->frag_spv)
            c->spec = 1;
        e = getenv("RECOMP_VSH_SPV");
        if (e)
            c->vsh_spv = *e != '0';
    }
    c->fs = shader(c, xbox_frag_spv, xbox_frag_spv_len);
    c->fs_wdepth = shader(c, xbox_frag_wdepth_spv, xbox_frag_wdepth_spv_len);
    c->vs_vsh = shader(c, xbox_vsh_vert_spv, xbox_vsh_vert_spv_len);
    if (!c->vs || !c->fs || !c->fs_wdepth || !c->vs_vsh) { fprintf(stderr, "[VKR] shader module failed\n"); return 0; }
    if (c->dual_src) {
        c->fs_tags[0] = shader(c, xbox_frag_tags_spv, xbox_frag_tags_spv_len);
        c->fs_tags[1] = shader(c, xbox_frag_wdepth_tags_spv, xbox_frag_wdepth_tags_spv_len);
        if (!c->fs_tags[0] || !c->fs_tags[1]) c->dual_src = 0;
    }
    di.flags = c->push_desc ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT : 0;
    di.bindingCount = 3; di.pBindings = b;
    CK(vkCreateDescriptorSetLayout(c->dev, &di, NULL, &c->dsl));
    li.setLayoutCount = 1; li.pSetLayouts = &c->dsl;
    li.pushConstantRangeCount = 3; li.pPushConstantRanges = pcr;
    CK(vkCreatePipelineLayout(c->dev, &li, NULL, &c->layout));
    return 1;
}

/* RECOMP_CRT=1 [RECOMP_CRT_PARAMS=name=value,...]: the CRT post-pass. */
static const char *const crt_names[10] = {
    "curv", "scan", "mask", "vig", "ab", "glow", "bright", "mpitch", "flicker", "noise"};

static void crt_config(VkrContext *c)
{
    static const float def[10] = {0.18f, 0.6f, 0.35f, 0.35f, 0.8f, 0.4f, 1.1f, 0.0f, 0.0f, 0.25f};
    const char *e = getenv("RECOMP_CRT");
    char buf[512], *tok, *save = NULL;
    int i;
    c->crt = e && *e && *e != '0';
    memcpy(c->crt_p, def, sizeof def);
    e = getenv("RECOMP_CRT_PARAMS");
    if (!c->crt || !e)
        return;
    snprintf(buf, sizeof buf, "%s", e);
    for (tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = 0;
        for (i = 0; i < 10; i++)
            if (!strcmp(tok, crt_names[i]))
                c->crt_p[i] = (float)atof(eq + 1);
    }
}

static int make_crt(VkrContext *c)
{
    VkDescriptorSetLayoutBinding b = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                      VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 72};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    VkPipelineShaderStageCreateInfo stg[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, 0, "main", 0},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "main", 0},
    };
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cba = {0};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkFormat cf = VK_FORMAT_B8G8R8A8_UNORM;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};

    c->crt_vs = shader(c, crt_vert_spv, crt_vert_spv_len);
    c->crt_fs = shader(c, crt_frag_spv, crt_frag_spv_len);
    if (!c->crt_vs || !c->crt_fs) { fprintf(stderr, "[VKR] CRT shader module failed\n"); return 0; }
    di.flags = c->push_desc ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT : 0;
    di.bindingCount = 1; di.pBindings = &b;
    CK(vkCreateDescriptorSetLayout(c->dev, &di, NULL, &c->crt_dsl));
    li.setLayoutCount = 1; li.pSetLayouts = &c->crt_dsl;
    li.pushConstantRangeCount = 1; li.pPushConstantRanges = &pcr;
    CK(vkCreatePipelineLayout(c->dev, &li, NULL, &c->crt_layout));
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = VK_LOD_CLAMP_NONE;
    CK(vkCreateSampler(c->dev, &si, NULL, &c->crt_samp));

    stg[0].module = c->crt_vs; stg[1].module = c->crt_fs;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1; vp.scissorCount = 1;
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    cba.colorWriteMask = 0xF;
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &cf;
    pi.subpass = 0;
    pi.renderPass = pipeline_pass(c, cf, VK_FORMAT_UNDEFINED, ms.rasterizationSamples);
    if (c->legacy ? !pi.renderPass : 0) {
        fprintf(stderr, "[VKR] pipeline skipped: no render pass for format %u depth %u\n",
                (unsigned)cf, (unsigned)c->depth_fmt);
        return 0;
    }
    if (!c->legacy)
        pi.pNext = &ri;
    pi.stageCount = 2; pi.pStages = stg;
    pi.pVertexInputState = &vin; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms;
    pi.pColorBlendState = &cb; pi.pDynamicState = &dy; pi.layout = c->crt_layout;
    CK(pcache_graphics(c, &pi, &c->crt_pipe));
    fprintf(stderr, "[VKR] CRT on: curv %.2f scan %.2f mask %.2f vig %.2f ab %.2f glow %.2f "
            "bright %.2f mpitch %.1f (0 = auto) flicker %.3f noise %.2f\n",
            c->crt_p[0], c->crt_p[1], c->crt_p[2], c->crt_p[3], c->crt_p[4],
            c->crt_p[5], c->crt_p[6], c->crt_p[7], c->crt_p[8], c->crt_p[9]);
    return 1;
}

/* The scene pass's knobs: RECOMP_MBLUR=<strength, 1 = the full
 * frame-to-frame motion, 0 = off>; RECOMP_SCENE_PARAMS=name=value,...: near
 * (motion blur starts, world units, 0) mindist (nearer = HUD models, 120)
 * edge (extra blur towards the screen edges: x (1 + edge) in the corners, 1)
 * cap (longest blur, pixels at 1080 lines, 160) speed (radial speed blur at
 * full speed: this fraction of the distance from the focus of expansion,
 * 0.05) s0 s1 (camera speed where it starts / is full, world units per
 * frame: 15 / 45, ~30 / ~100 km/h at 60 Hz) reach (the speed blur is full up
 * to this distance and falls off as reach / distance beyond it, to 15% on
 * the backdrop: 2500). World units are SSX 3's (cm). */
static void scene_config(VkrContext *c)
{
    static const char *const names[8] = {"near", "mindist", "edge", "cap", "speed", "s0", "s1", "reach"};
    const char *e = getenv("RECOMP_MBLUR");
    char buf[512], *tok, *save = NULL;
    int i;
    c->sc_p[0] = e && *e ? (float)atof(e) : 0.0f;
    c->sc_p[1] = 0.0f; c->sc_p[2] = 120.0f; c->sc_p[3] = 1.0f; c->sc_p[4] = 160.0f;
    c->sc_p[5] = 0.05f; c->sc_p[6] = 15.0f; c->sc_p[7] = 45.0f; c->sc_p[8] = 2500.0f;
    e = getenv("RECOMP_SCENE_PARAMS");
    if (e) {
        snprintf(buf, sizeof buf, "%s", e);
        for (tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
            char *eq = strchr(tok, '=');
            if (!eq) continue;
            *eq = 0;
            for (i = 0; i < 8; i++)
                if (!strcmp(tok, names[i]))
                    c->sc_p[1 + i] = (float)atof(eq + 1);
        }
    }
    /* RECOMP_INK=1: the Ink & Color look (specs: ssx3-mods.md), with
     * RECOMP_INK_COLOR / _SHARPEN / _LINES at 0..100 (each 100 when unset). */
    {
        static const char *const ink_env[3] = {"RECOMP_INK_COLOR", "RECOMP_INK_SHARPEN", "RECOMP_INK_LINES"};
        e = getenv("RECOMP_INK");
        c->ink_p[3] = e && *e && *e != '0' ? 1.0f : 0.0f;
        for (i = 0; i < 3; i++) {
            const char *v = getenv(ink_env[i]);
            float x = v && *v ? (float)atof(v) / 100.0f : 1.0f;
            c->ink_p[i] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
        }
    }
    c->scene = c->sc_p[0] > 0.0f || c->ink_p[3] > 0.0f;
}

/* scene.frag as a fullscreen triangle (crt.vert) into the colour target. */
static int make_scene(VkrContext *c)
{
    VkDescriptorSetLayoutBinding b[3] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    VkPipelineShaderStageCreateInfo stg[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, 0, "main", 0},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "main", 0},
    };
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cba = {0};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkFormat cf = VK_FORMAT_B8G8R8A8_UNORM;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    VkShaderModule vs = shader(c, crt_vert_spv, crt_vert_spv_len);

    c->sc_fs = c->samples != VK_SAMPLE_COUNT_1_BIT
              ? shader(c, scene_frag_ms_spv, scene_frag_ms_spv_len)   /* MSAA depth */
              : shader(c, scene_frag_spv, scene_frag_spv_len);
    if (!vs || !c->sc_fs) { fprintf(stderr, "[VKR] scene shader modules failed\n"); return 0; }
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    CK(vkCreateSampler(c->dev, &si, NULL, &c->sc_near));
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    CK(vkCreateSampler(c->dev, &si, NULL, &c->sc_lin));
    di.flags = c->push_desc ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT : 0;
    di.bindingCount = 3; di.pBindings = b;
    CK(vkCreateDescriptorSetLayout(c->dev, &di, NULL, &c->sc_dsl));
    li.setLayoutCount = 1; li.pSetLayouts = &c->sc_dsl;
    CK(vkCreatePipelineLayout(c->dev, &li, NULL, &c->sc_layout));
    stg[0].module = vs; stg[1].module = c->sc_fs;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1; vp.scissorCount = 1;
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    ms.rasterizationSamples = c->samples;   /* draws into the (MSAA) colour target */
    cba.colorWriteMask = 0xF;
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &cf;
    pi.subpass = 0;
    pi.renderPass = pipeline_pass(c, cf, VK_FORMAT_UNDEFINED, ms.rasterizationSamples);
    if (c->legacy ? !pi.renderPass : 0) {
        fprintf(stderr, "[VKR] pipeline skipped: no render pass for format %u depth %u\n",
                (unsigned)cf, (unsigned)c->depth_fmt);
        return 0;
    }
    if (!c->legacy)
        pi.pNext = &ri;
    pi.stageCount = 2; pi.pStages = stg;
    pi.pVertexInputState = &vin; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms;
    pi.pColorBlendState = &cb; pi.pDynamicState = &dy; pi.layout = c->sc_layout;
    CK(pcache_graphics(c, &pi, &c->sc_pipe));
    vkDestroyShaderModule(c->dev, vs, NULL);
    fprintf(stderr, "[VKR] scene pass on: mblur %.2f (near %.0f, mindist %.0f, edge %.2f, cap %.0f,"
            " speed %.3f from %.0f to %.0f, reach %.0f)\n", c->sc_p[0], c->sc_p[1], c->sc_p[2], c->sc_p[3],
            c->sc_p[4], c->sc_p[5], c->sc_p[6], c->sc_p[7], c->sc_p[8]);
    if (c->ink_p[3] > 0.0f)
        fprintf(stderr, "[VKR] Ink & Color on: colour %.0f%%, sharpen %.0f%%, lines %.0f%%\n",
                c->ink_p[0] * 100.0f, c->ink_p[1] * 100.0f, c->ink_p[2] * 100.0f);
    return 1;
}

void vkr_scene_set(VkrContext *c, const VkrScene *s)
{
    c->cam = *s;
    c->cam_valid = 1;
}

/* The fragment shader's specialization constants (xbox.frag SPEC, S0..S37):
 * the combiner words that shape the program, so the compiler folds the
 * interpreter away. Words the shader does not read for this state are 0, so
 * they do not make extra pipelines. All 0 = the interpreter (RECOMP_VKR_SPEC=0). */
static void spec_words(const VkrContext *c, const VkrDrawState *st, uint32_t *w)
{
    const VkrUniforms *u = &st->u;
    uint32_t n = u->control & 255u, s;
    memset(w, 0, VKR_SPEC_WORDS * sizeof *w);
    if (!c->spec)
        return;
    w[0] = 1;
    w[38] = st->alpha_func;
    if (!u->rc_seen) {
        w[36] = u->stage_program & 31u;
        return;
    }
    if (n > 8) n = 8;
    for (s = 0; s < n; s++) {
        w[1 + s] = u->color_icw[s];  w[9 + s] = u->alpha_icw[s];
        w[17 + s] = u->color_ocw[s]; w[25 + s] = u->alpha_ocw[s];
    }
    w[33] = u->final0; w[34] = u->final1;
    w[35] = u->control; w[36] = u->stage_program; w[37] = u->rc_seen;
}

static uint32_t pipe_hash(const uint32_t *key)
{
    uint32_t h = 2166136261u, i;
    for (i = 0; i < VKR_PIPE_WORDS + VKR_SPEC_WORDS; i++)
        h = (h ^ key[i]) * 16777619u;
    return h;
}

static VkStencilOp stencil_op(uint32_t gl);

/* The depth/stencil word of the pipeline key, for drivers without
 * VK_EXT_extended_dynamic_state: the state a draw would otherwise set with a
 * command, canonicalized where it cannot matter (no depth test, no stencil
 * test) so the variant space is what the game actually uses. */
static uint32_t ds_key_word(const VkrDrawState *st, int has_stencil)
{
    uint32_t cmp = st->depth_test && st->depth_func >= 0x200 && st->depth_func <= 0x207
                 ? st->depth_func - 0x200 : (uint32_t)VK_COMPARE_OP_LESS_OR_EQUAL;
    int son = has_stencil && st->stencil_test;
    uint32_t scmp = son && st->stencil_func >= 0x200 && st->stencil_func <= 0x207
                  ? st->stencil_func - 0x200 : (uint32_t)VK_COMPARE_OP_ALWAYS;

    return (uint32_t)(st->depth_test != 0)
         | (uint32_t)(st->depth_write != 0) << 1
         | cmp << 2 | (uint32_t)son << 5 | scmp << 6
         | (son ? (uint32_t)stencil_op(st->stencil_fail) : 0u) << 9
         | (son ? (uint32_t)stencil_op(st->stencil_zpass) : 0u) << 12
         | (son ? (uint32_t)stencil_op(st->stencil_zfail) : 0u) << 15;
}

/* A guest vertex program as a SPIR-V module of its own (vsh_spv.c): the
 * interpreter in xbox_vsh.vert loops over the program in an SSBO for every
 * vertex, which mobile TBDR parts spill. Returns the key's program word (the
 * hash) or 0 (the interpreter) when it cannot build. Render thread only. */
static uint32_t vsh_jit_module(VkrContext *c, const uint32_t *prog, uint32_t nins,
                               uint32_t hash)
{
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkShaderModule m = VK_NULL_HANDLE;
    size_t words = 0;
    uint32_t *spv;
    int i;

    if (!c->vsh_spv || c->hf_k > 1)       /* the blend in xbox_vsh.vert is not in the module */
        return 0;
    for (i = 0; i < c->nvsjit; i++)
        if (c->vsjit[i].hash == hash)
            return hash;
    if (!prog || !nins || c->nvsjit >= (int)(sizeof c->vsjit / sizeof c->vsjit[0]))
        return 0;
    if (!(spv = vsh_spv_compile(prog, nins, &words)))
        return 0;
    ci.codeSize = words * 4;
    ci.pCode = spv;
    if (vkCreateShaderModule(c->dev, &ci, NULL, &m) != VK_SUCCESS)
        m = VK_NULL_HANDLE;
    free(spv);
    if (!m)
        return 0;
    c->vsjit[c->nvsjit].m = m;            /* module first, then hash, then publish the count */
    c->vsjit[c->nvsjit].hash = hash;
    c->nvsjit++;
    return hash;
}

/* The pipeline for a key (get_pipeline). */
static VkPipeline create_pipeline(VkrContext *c, const uint32_t *key)
{
    VkSpecializationMapEntry sme[VKR_SPEC_WORDS];
    VkSpecializationInfo spi;
    VkPipelineShaderStageCreateInfo stg[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, 0, "main", 0},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "main", 0},
    };
    VkVertexInputBindingDescription bind = {0, sizeof(VkrVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription at[8];
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cba = {0};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    /* Depth and stencil enable/compare/op arrive with Vulkan 1.3 or
     * VK_EXT_extended_dynamic_state; viewport, scissor, blend constants and the
     * stencil masks/reference are core 1.0 and stay dynamic on every path. */
    VkDynamicState dyn[11];
    uint32_t ndyn = 0;
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkFormat cf = VK_FORMAT_B8G8R8A8_UNORM;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    VkPipeline pipe;
    VkShaderModule gen_fs = VK_NULL_HANDLE;
    int blend = (int)key[0], gpu_vsh = (int)key[5], w_buffer = (int)(key[7] & 1u), i;
    uint32_t topology = key[6], write_mask = key[4];

    stg[0].module = gpu_vsh ? c->vs_vsh : c->vs;
    if (gpu_vsh && key[9]) {
        VkShaderModule vm = VK_NULL_HANDLE;
        for (i = 0; i < c->nvsjit; i++)
            if (c->vsjit[i].hash == key[9]) { vm = c->vsjit[i].m; break; }
        if (!vm)
            return VK_NULL_HANDLE;
        stg[0].module = vm;
    }
    stg[1].module = w_buffer ? c->fs_wdepth : c->fs;
    if (key[7] & 16u)
        stg[1].module = c->fs_tags[w_buffer];
    if (c->frag_spv && key[VKR_PIPE_WORDS]) {
        /* The combiner state as a generated module (frag_spv.c) instead of
         * the interpreter with specialization constants. */
        size_t nw = 0;
        uint32_t *spv;
        unsigned fv = (w_buffer ? FRAG_SPV_WDEPTH : 0u)
                    | ((key[7] & 16u) ? FRAG_SPV_TAGS : 0u)
                    | ((key[7] >> 8) <= 1u ? FRAG_SPV_ONE_SAMPLE : 0u);
        VkShaderModuleCreateInfo sci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};

        if (!(spv = frag_spv_compile(key + VKR_PIPE_WORDS, fv, &nw))) {
            fprintf(stderr, "[VKR] frag_spv: compile failed (rc_seen %u control %08X)\n",
                    key[VKR_PIPE_WORDS + 37], key[VKR_PIPE_WORDS + 35]);
            return VK_NULL_HANDLE;
        }
        sci.codeSize = nw * sizeof spv[0];
        sci.pCode = spv;
        if (vkCreateShaderModule(c->dev, &sci, NULL, &gen_fs) != VK_SUCCESS)
            gen_fs = VK_NULL_HANDLE;
        free(spv);
        if (!gen_fs) {
            fprintf(stderr, "[VKR] frag_spv: shader module failed\n");
            return VK_NULL_HANDLE;
        }
        stg[1].module = gen_fs;
    }
    for (i = 0; i < VKR_SPEC_WORDS; i++) {
        sme[i].constantID = (uint32_t)i;
        sme[i].offset = (uint32_t)(i * 4);
        sme[i].size = 4;
    }
    spi.mapEntryCount = VKR_SPEC_WORDS; spi.pMapEntries = sme;
    spi.dataSize = VKR_SPEC_WORDS * sizeof key[0]; spi.pData = key + VKR_PIPE_WORDS;
    stg[1].pSpecializationInfo = gen_fs ? NULL : &spi;
    for (i = 0; i < 8; i++) {
        at[i].location = (uint32_t)i; at[i].binding = 0;
        at[i].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        at[i].offset = (uint32_t)i * 16;
    }
    if (!gpu_vsh) {             /* the GPU program pulls its inputs from binding 5 */
        vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bind;
        vin.vertexAttributeDescriptionCount = 8; vin.pVertexAttributeDescriptions = at;
    }
    ia.topology = topology == VKR_TOPO_LINES  ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                : topology == VKR_TOPO_POINTS ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1; vp.scissorCount = 1;
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = c->wide_lines ? (c->scale < c->max_line ? c->scale : c->max_line) : 1.0f;
    ms.rasterizationSamples = (VkSampleCountFlagBits)(key[7] >> 8 ? key[7] >> 8 : 1);  /* MSAA (get_pipeline) */
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (!c->eds) {
        /* the state the draw would set per command, from the key */
        uint32_t s = key[VKR_PIPE_DS_WORD];

        ds.depthTestEnable = (s & 1u) ? VK_TRUE : VK_FALSE;
        ds.depthWriteEnable = (s & 2u) ? VK_TRUE : VK_FALSE;
        ds.depthCompareOp = (VkCompareOp)((s >> 2) & 7u);
        ds.stencilTestEnable = (s & 32u) ? VK_TRUE : VK_FALSE;
        ds.front.compareOp = ds.back.compareOp = (VkCompareOp)((s >> 6) & 7u);
        ds.front.failOp = ds.back.failOp = (VkStencilOp)((s >> 9) & 7u);
        ds.front.passOp = ds.back.passOp = (VkStencilOp)((s >> 12) & 7u);
        ds.front.depthFailOp = ds.back.depthFailOp = (VkStencilOp)((s >> 15) & 7u);
        ds.front.compareMask = ds.back.compareMask = 0xFFu;
        ds.front.writeMask = ds.back.writeMask = 0xFFu;
    }
    cba.colorWriteMask = write_mask & 0xF;
    if (key[7] & 16u) {
        /* rider tags: colour blends with the real alpha (second source),
         * alpha takes the tag; a draw that writes no colour leaves both alone */
        cba.blendEnable = VK_TRUE;
        if (blend) {
            cba.srcColorBlendFactor = src1_factor(blend_factor(key[1]));
            cba.dstColorBlendFactor = src1_factor(blend_factor(key[2]));
            cba.colorBlendOp = blend_op(key[3]);
        } else {
            cba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            cba.colorBlendOp = VK_BLEND_OP_ADD;
        }
        cba.srcAlphaBlendFactor = (key[7] & 32u) ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
        cba.dstAlphaBlendFactor = (key[7] & 32u) ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
        if (cba.colorWriteMask & 7u)
            cba.colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
    } else if (blend) {
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = blend_factor(key[1]);
        cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = blend_factor(key[2]);
        cba.colorBlendOp = cba.alphaBlendOp = blend_op(key[3]);
    }
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    dyn[ndyn++] = VK_DYNAMIC_STATE_VIEWPORT;
    dyn[ndyn++] = VK_DYNAMIC_STATE_SCISSOR;
    if (c->eds) {
        dyn[ndyn++] = VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE;
        dyn[ndyn++] = VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE;
        dyn[ndyn++] = VK_DYNAMIC_STATE_DEPTH_COMPARE_OP;
        dyn[ndyn++] = VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE;
        dyn[ndyn++] = VK_DYNAMIC_STATE_STENCIL_OP;
    }
    dyn[ndyn++] = VK_DYNAMIC_STATE_BLEND_CONSTANTS;
    dyn[ndyn++] = VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK;
    dyn[ndyn++] = VK_DYNAMIC_STATE_STENCIL_WRITE_MASK;
    dyn[ndyn++] = VK_DYNAMIC_STATE_STENCIL_REFERENCE;
    dy.dynamicStateCount = ndyn; dy.pDynamicStates = dyn;
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &cf;
    ri.depthAttachmentFormat = c->depth_fmt;
    if (c->has_stencil)
        ri.stencilAttachmentFormat = c->depth_fmt;
    pi.subpass = 0;
    pi.renderPass = pipeline_pass(c, cf, c->depth_fmt,
                                  (VkSampleCountFlagBits)(key[7] >> 8 ? key[7] >> 8 : 1));
    if (c->legacy ? !pi.renderPass : 0) {
        fprintf(stderr, "[VKR] pipeline skipped: no render pass for format %u depth %u\n",
                (unsigned)cf, (unsigned)c->depth_fmt);
        if (gen_fs)
            vkDestroyShaderModule(c->dev, gen_fs, NULL);
        return 0;
    }
    if (!c->legacy)
        pi.pNext = &ri;
    pi.stageCount = 2; pi.pStages = stg;
    pi.pVertexInputState = &vin; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb; pi.pDynamicState = &dy; pi.layout = c->layout;
    {
        double t0 = vkr_now_ms();
        VkResult pr = pcache_graphics(c, &pi, &pipe);
        if (pr != VK_SUCCESS) {
            /* A driver that refuses a pipeline leaves a black screen and one
             * line saying so. Retry with the state a strict driver is most
             * likely to be refusing dropped, in the order that loses the least:
             * a draw without stencil still draws, a draw without depth draws in
             * the wrong order, and a draw with no colour mask draws nothing.
             * Every recovery and every final refusal is logged with the result
             * code, because a driver says nothing else. */
            static const char *const dropped[] = {"stencil", "depth", "colour mask"};
            VkResult first = pr;
            VkPipelineDepthStencilStateCreateInfo d0 = ds;
            VkPipelineColorBlendAttachmentState c0 = cba;
            int a;

            for (a = 0; a < 3 && pr != VK_SUCCESS; a++) {
                if (a == 0)
                    ds.stencilTestEnable = VK_FALSE;
                else if (a == 1) {
                    ds.depthTestEnable = VK_FALSE;
                    ds.depthWriteEnable = VK_FALSE;
                } else
                    cba.colorWriteMask = 0xF;
                pr = pcache_graphics(c, &pi, &pipe);
                if (pr == VK_SUCCESS)
                    fprintf(stderr, "[VKR] pipeline needed %s dropped (as asked: VkResult %d,"
                            " blend %u topo %u mask %X samples %u ds %u/%u/%u st %u)\n",
                            dropped[a], (int)first, key[0], key[6], key[4],
                            (unsigned)ms.rasterizationSamples,
                            (unsigned)d0.depthTestEnable, (unsigned)d0.depthWriteEnable,
                            (unsigned)d0.depthCompareOp, (unsigned)d0.stencilTestEnable);
            }
            if (pr != VK_SUCCESS) {
                fprintf(stderr, "[VKR] pipeline creation failed: VkResult %d"
                        " (blend %u topo %u mask %X samples %u leg %d ds %u/%u/%u st %u"
                        " pass %p layout %p)\n", (int)first,
                        key[0], key[6], key[4], (unsigned)ms.rasterizationSamples, c->legacy,
                        (unsigned)d0.depthTestEnable, (unsigned)d0.depthWriteEnable,
                        (unsigned)d0.depthCompareOp, (unsigned)d0.stencilTestEnable,
                        (void *)pi.renderPass, (void *)pi.layout);
                (void)c0;
                if (gen_fs)
                    vkDestroyShaderModule(c->dev, gen_fs, NULL);
                return VK_NULL_HANDLE;
            }
        }
        {
            char gap[64] = "";
#ifdef __ANDROID__
            if (s_frame_seen)
                snprintf(gap, sizeof gap, ", %.0f ms since the last frame",
                         vkr_now_ms() - s_frame_ms);
            else
                snprintf(gap, sizeof gap, ", no frame yet");
#endif
            fprintf(stderr, "[VKR] pipeline: %.1f ms (blend %u %u/%u eq %u mask %X vsh %u topo %u wdepth %u"
                    " rc %u stages %u%s)\n", vkr_now_ms() - t0,
                    key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7],
                    key[VKR_PIPE_WORDS], key[VKR_PIPE_WORDS + 35] & 255u, gap);
        }
    }
    if (gen_fs)
        vkDestroyShaderModule(c->dev, gen_fs, NULL);
    return pipe;
}

/* Compiles specialized pipelines in the background: one took ~90 ms on
 * Honeykrisp (once; Mesa's disk cache has it after that). */
static void *pipe_worker(void *arg)
{
    VkrContext *c = (VkrContext *)arg;
    pthread_mutex_lock(&c->pj_lock);
    for (;;) {
        struct PipeEntry *e;
        VkPipeline p;
        while (!c->pj_head && !c->pj_quit)
            pthread_cond_wait(&c->pj_cond, &c->pj_lock);
        if (c->pj_quit)
            break;
        e = c->pj_head;
        c->pj_head = e->next_job;
        if (!c->pj_head)
            c->pj_tail = NULL;
        pthread_mutex_unlock(&c->pj_lock);
        p = create_pipeline(c, e->key);
        if (p)
            preload_record(c, e->key);
        pthread_mutex_lock(&c->pj_lock);
        e->built = p;
        e->next_job = e;                /* done, even if it failed */
    }
    c->pj_done = 1;
    pthread_cond_broadcast(&c->pj_cond);
    pthread_mutex_unlock(&c->pj_lock);
    return NULL;
}

/* Look a key up in the pipeline table; *slot is where a new entry goes.
 * The caller holds pipe_lock. */
static struct PipeEntry *pipe_lookup_locked(VkrContext *c, const uint32_t *key,
                                            uint32_t *slot)
{
    uint32_t s;

    for (s = pipe_hash(key) % VKR_PIPE_INDEX; c->pipe_index[s];
         s = (s + 1) % VKR_PIPE_INDEX)
        if (!memcmp(c->pipes[c->pipe_index[s] - 1]->key, key,
                    (VKR_PIPE_WORDS + VKR_SPEC_WORDS) * sizeof key[0])) {
            if (slot)
                *slot = s;
            return c->pipes[c->pipe_index[s] - 1];
        }
    if (slot)
        *slot = s;
    return NULL;
}

/* Make room for one more entry. The caller holds pipe_lock. */
static int pipe_room_locked(VkrContext *c)
{
    if (c->npipes >= VKR_PIPE_INDEX / 2) {
        fprintf(stderr, "[VKR] pipeline cache full\n");
        return 0;
    }
    if (c->npipes == c->cappipes) {
        struct PipeEntry **np;
        int cap = c->cappipes ? c->cappipes * 2 : 256;
        if (!(np = (struct PipeEntry **)realloc(c->pipes, (size_t)cap * sizeof *np)))
            return 0;
        c->pipes = np;
        c->cappipes = cap;
    }
    return 1;
}

/* Insert `e` at `slot`. The caller holds pipe_lock. */
static void pipe_insert_locked(VkrContext *c, struct PipeEntry *e, uint32_t slot)
{
    c->pipes[c->npipes] = e;
    c->pipe_index[slot] = ++c->npipes;
}

/* The entry for a key, made (and its pipeline created or queued) on a miss.
 * The entry goes into the table before anything is built, so the preload
 * thread (which only inserts finished pipelines) cannot take the key behind
 * the render thread's back. */
static struct PipeEntry *pipe_entry(VkrContext *c, const uint32_t *key)
{
    struct PipeEntry *e;
    uint32_t slot;

    pthread_mutex_lock(&c->pipe_lock);
    e = pipe_lookup_locked(c, key, &slot);
    if (e) {
        pthread_mutex_unlock(&c->pipe_lock);
        return e;
    }
    if (!pipe_room_locked(c) || !(e = (struct PipeEntry *)calloc(1, sizeof *e))) {
        pthread_mutex_unlock(&c->pipe_lock);
        return NULL;
    }
    memcpy(e->key, key, sizeof e->key);
    pipe_insert_locked(c, e, slot);
    pthread_mutex_unlock(&c->pipe_lock);
    if (!key[VKR_PIPE_WORDS] || c->spec_sync || c->frag_spv) {
        e->pipe = create_pipeline(c, key);
        if (e->pipe)
            preload_record(c, key);
    } else {
        int no_worker = 0;
        if (!c->pj_started) {
            pthread_t th;
            pthread_mutex_init(&c->pj_lock, NULL);
            pthread_cond_init(&c->pj_cond, NULL);
            if (pthread_create(&th, NULL, pipe_worker, c) != 0) {
                c->spec_sync = 1;
                no_worker = 1;
            } else {
                pthread_detach(th);
                c->pj_started = 1;
            }
        }
        if (no_worker) {
            e->pipe = create_pipeline(c, key);
            if (e->pipe)
                preload_record(c, key);
        } else {
            pthread_mutex_lock(&c->pj_lock);
            if (c->pj_tail)
                c->pj_tail->next_job = e;
            else
                c->pj_head = e;
            c->pj_tail = e;
            e->pending = 1;
            pthread_cond_signal(&c->pj_cond);
            pthread_mutex_unlock(&c->pj_lock);
        }
    }
    return e;
}

/* Pipeline for one blend/write-mask/combiner combination (depth state is
 * dynamic): the specialized one once it is compiled, until then (or if it
 * failed) the interpreting one. */
static VkPipeline get_pipeline(VkrContext *c, const VkrDrawState *st, int gpu_vsh,
                               uint32_t prog_word)
{
    uint32_t key[VKR_PIPE_WORDS + VKR_SPEC_WORDS];
    struct PipeEntry *e;
    VkPipeline p;

    key[0] = (uint32_t)st->blend_enable; key[1] = st->blend_src; key[2] = st->blend_dst;
    key[3] = st->blend_eq; key[4] = st->write_mask;
    if (!st->blend_enable) key[1] = key[2] = key[3] = 0;
    key[5] = (uint32_t)gpu_vsh;
    key[6] = st->topology;
    key[7] = (uint32_t)(st->w_buffer != 0) | (uint32_t)c->samples << 8;  /* + MSAA vs offscreen */
    if (c->tags) {
        /* tagged: the tag goes to alpha where the draw writes depth, the
         * alpha underneath stays where it does not */
        key[7] |= 16u;
        if (st->depth_test && st->depth_write)
            key[7] |= 32u;
    }
    /* depth/stencil is a key word only where it has to be baked */
    key[8] = c->eds ? 0 : ds_key_word(st, c->has_stencil);
    key[9] = prog_word;
    spec_words(c, st, key + VKR_PIPE_WORDS);
    if (!(e = pipe_entry(c, key)))
        return VK_NULL_HANDLE;
    if (e->pending) {
        pthread_mutex_lock(&c->pj_lock);
        if (e->next_job == e) {
            e->pipe = e->built;
            e->pending = 0;
        }
        pthread_mutex_unlock(&c->pj_lock);
    }
    if ((p = e->pipe) || !key[VKR_PIPE_WORDS] || c->frag_spv)
        return p;
    memset(key + VKR_PIPE_WORDS, 0, VKR_SPEC_WORDS * sizeof key[0]);
    e = pipe_entry(c, key);
    return e ? e->pipe : VK_NULL_HANDLE;
}

/* ---- pipeline-key preload list ----------------------------------------
 * Every created pipeline's key is appended to the list beside the driver
 * cache (preload_record). When the driver cache is warm (a later run: on a
 * first run the compile has to happen wherever it happens anyway), the
 * listed keys that still match this configuration are built here in the
 * background, so a race finds finished pipelines instead of compiling them
 * mid-descent. The render thread's entry in the table wins if both reach
 * the same key. */

typedef struct {
    VkrContext *c;
    uint32_t   *keys;
    int         n;
} PreloadJob;

static void *pipe_preload_worker(void *arg)
{
    PreloadJob *job = (PreloadJob *)arg;
    VkrContext *c = job->c;
    int i, built = 0, skipped = 0, stopped = 0;
    double t0 = vkr_now_ms();

    for (i = 0; i < job->n; i++) {
        const uint32_t *key = job->keys + (size_t)i * VKR_PIPEKEY_WORDS;
        struct PipeEntry *e;
        VkPipeline p;
        uint32_t slot;

        pthread_mutex_lock(&c->pl_lock);
        stopped = c->pl_quit;
        pthread_mutex_unlock(&c->pl_lock);
        if (stopped)
            break;
        pthread_mutex_lock(&c->pipe_lock);
        if (pipe_lookup_locked(c, key, &slot) || c->npipes >= VKR_PIPE_INDEX / 2) {
            pthread_mutex_unlock(&c->pipe_lock);
            skipped++;
            continue;
        }
        pthread_mutex_unlock(&c->pipe_lock);
        p = create_pipeline(c, key);
        if (!p) {
            skipped++;
            continue;
        }
        if (!(e = (struct PipeEntry *)calloc(1, sizeof *e))) {
            vkDestroyPipeline(c->dev, p, NULL);
            skipped++;
            continue;
        }
        memcpy(e->key, key, sizeof e->key);
        e->pipe = p;
        pthread_mutex_lock(&c->pipe_lock);
        if (!pipe_lookup_locked(c, key, &slot) && pipe_room_locked(c)) {
            pipe_insert_locked(c, e, slot);
            pthread_mutex_unlock(&c->pipe_lock);
            built++;
            continue;
        }
        pthread_mutex_unlock(&c->pipe_lock);
        vkDestroyPipeline(c->dev, p, NULL);
        free(e);
        skipped++;
    }
    pthread_mutex_lock(&c->pl_lock);
    c->pl_done = 1;
    pthread_cond_broadcast(&c->pl_cond);
    pthread_mutex_unlock(&c->pl_lock);
    if (!stopped)
        fprintf(stderr, "[VKR] preload: %d built, %d skipped of %d listed pipelines in %.0f ms\n",
                built, skipped, job->n, vkr_now_ms() - t0);
    free(job->keys);
    free(job);
    return NULL;
}

/* Called once at the end of vkr_create, on the render thread. */
static void preload_start(VkrContext *c)
{
    const char *e = getenv("RECOMP_VKR_PRELOAD");
    VkrPipeKeyConfig cfg;
    PreloadJob *job;
    pthread_t th;
    uint32_t *keys;
    int n = 0, i;

    if (e && *e == '0')
        return;
    if (!c->pcache_warm) {
        if (c->npl_keys > 0)
            fprintf(stderr, "[VKR] preload: skipped, the pipeline cache is cold (%d listed keys)\n",
                    c->npl_keys);
        return;
    }
    if (c->npl_keys <= 0)
        return;
    if (!(keys = (uint32_t *)malloc((size_t)c->npl_keys * VKR_PIPEKEY_WORDS * sizeof *keys)))
        return;
    cfg.samples = (unsigned)c->samples;
    cfg.tags = c->tags;
    cfg.eds = c->eds;
    cfg.spec = c->spec;
    for (i = 0; i < c->npl_keys; i++) {
        const uint32_t *key = c->pl_keys + (size_t)i * VKR_PIPEKEY_WORDS;
        int w, dup = 0;

        if (!vkr_pipekey_usable(key, &cfg))
            continue;
        for (w = 0; w < n && !dup; w++)
            dup = !memcmp(keys + (size_t)w * VKR_PIPEKEY_WORDS, key,
                          VKR_PIPEKEY_WORDS * sizeof *key);
        if (!dup)
            memcpy(keys + (size_t)n++ * VKR_PIPEKEY_WORDS, key,
                   VKR_PIPEKEY_WORDS * sizeof *key);
    }
    if (!n) {
        fprintf(stderr, "[VKR] preload: no listed pipeline matches this configuration (%d listed)\n",
                c->npl_keys);
        free(keys);
        return;
    }
    if (c->legacy) {
        /* pipeline_pass() names a render pass: build the ones these keys
         * need on this thread before the worker reads the pass cache. */
        for (i = 0; i < n; i++) {
            const uint32_t *key = keys + (size_t)i * VKR_PIPEKEY_WORDS;
            VkSampleCountFlagBits s = (VkSampleCountFlagBits)(key[7] >> 8 ? key[7] >> 8 : 1);
            if (!pipeline_pass(c, VK_FORMAT_B8G8R8A8_UNORM, c->depth_fmt, s)) {
                free(keys);
                return;
            }
        }
    }
    if (!(job = (PreloadJob *)calloc(1, sizeof *job))) {
        free(keys);
        return;
    }
    job->c = c;
    job->keys = keys;
    job->n = n;
    pthread_mutex_init(&c->pl_lock, NULL);
    pthread_cond_init(&c->pl_cond, NULL);
    if (pthread_create(&th, NULL, pipe_preload_worker, job) != 0) {
        pthread_mutex_destroy(&c->pl_lock);
        pthread_cond_destroy(&c->pl_cond);
        free(keys);
        free(job);
        return;
    }
    pthread_detach(th);
    c->pl_started = 1;
    fprintf(stderr, "[VKR] preload: %d of %d listed pipelines building in the background\n",
            n, c->npl_keys);
}

static VkSampler get_sampler(VkrContext *c, uint32_t au, uint32_t av, int linear)
{
    uint32_t key = (au & 7) | (av & 7) << 3 | (uint32_t)(linear != 0) << 6
                 | (uint32_t)(linear && c->aniso > 1.0f ? c->aniso : 0.0f) << 8;
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    VkSamplerAddressMode m[2];
    uint32_t a[2] = {au, av}, k;
    int i;

    for (i = 0; i < c->nsamplers; i++)
        if (c->samplers[i].key == key)
            return c->samplers[i].s;
    if (c->nsamplers == 64)
        return c->samplers[0].s;
    for (k = 0; k < 2; k++)
        switch (a[k]) {
        case 2:  m[k] = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT; break;
        case 3: case 5: m[k] = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; break;
        case 4:  m[k] = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER; break;
        default: m[k] = VK_SAMPLER_ADDRESS_MODE_REPEAT; break;
        }
    si.magFilter = si.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    /* Mip levels where a texture has them (the HD replacements, vkr_hdtex.c);
     * the game's own textures are one level, so this changes nothing there. */
    si.mipmapMode = linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.maxLod = VK_LOD_CLAMP_NONE;
    if (linear && c->aniso > 1.0f) {
        si.anisotropyEnable = VK_TRUE;
        si.maxAnisotropy = c->aniso;
    }
    si.addressModeU = m[0]; si.addressModeV = m[1]; si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (vkCreateSampler(c->dev, &si, NULL, &c->samplers[c->nsamplers].s) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    c->samplers[c->nsamplers].key = key;
    return c->samplers[c->nsamplers++].s;
}

/* A device entry point under either spelling, or NULL. */
static void *vkr_devfn(VkDevice d, const char *name, const char *alt)
{
    void *fn = (void *)vkGetDeviceProcAddr(d, name);
    if (!fn && alt)
        fn = (void *)vkGetDeviceProcAddr(d, alt);
    return fn;
}

/* --------------------------------------------------------- descriptor sets
 * What one push command does, for drivers that have no push descriptors: a set
 * per texture tuple, written once, bound with the draw's uniform offset as a
 * dynamic offset. One pool and one cache per frame in flight, so a set is only
 * rewritten after that slot's frame has completed. */

static void dset_clear(VkrFrame *fr)
{
    if (fr->dent)
        memset(fr->dent, 0, (size_t)fr->dent_cap * sizeof *fr->dent);
    fr->dent_n = 0;
}

static uint64_t dset_hash(const VkDescriptorImageInfo *di)
{
    uint64_t h = 1469598103934665603ull;
    int k;

    for (k = 0; k < 4; k++) {
        h = (h ^ (uint64_t)(uintptr_t)di[k].imageView) * 1099511628211ull;
        h = (h ^ (uint64_t)(uintptr_t)di[k].sampler) * 1099511628211ull;
    }
    return h ? h : 1;
}

static VkDescriptorSet dset_get(VkrContext *c, const VkDescriptorImageInfo *di,
                                const VkDescriptorBufferInfo *bi, const VkDescriptorBufferInfo *sb)
{
    VkrFrame *fr = &c->fr[c->cur];
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    VkDescriptorBufferInfo b0 = *bi;
    VkWriteDescriptorSet w[3];
    VkDescriptorSet s;
    uint64_t h = dset_hash(di);
    uint32_t slot = (uint32_t)h & (fr->dent_cap - 1), k;

    for (; fr->dent[slot].key; slot = (slot + 1) & (fr->dent_cap - 1))
        if (fr->dent[slot].key == h && fr->dent[slot].view[0] == di[0].imageView
            && fr->dent[slot].view[1] == di[1].imageView
            && fr->dent[slot].view[2] == di[2].imageView
            && fr->dent[slot].view[3] == di[3].imageView
            && fr->dent[slot].samp[0] == di[0].sampler
            && fr->dent[slot].samp[1] == di[1].sampler
            && fr->dent[slot].samp[2] == di[2].sampler
            && fr->dent[slot].samp[3] == di[3].sampler)
            return fr->dent[slot].set;

    ai.descriptorPool = fr->dpool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &c->dsl;
    if (vkAllocateDescriptorSets(c->dev, &ai, &s) != VK_SUCCESS) {
        static int said;
        if (!said++)
            fprintf(stderr, "[VKR] descriptor pool exhausted\n");
        return VK_NULL_HANDLE;
    }
    b0.offset = 0;                  /* the draw's offset rides as a dynamic offset */
    memset(w, 0, sizeof w);
    w[0].sType = w[1].sType = w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = w[1].dstSet = w[2].dstSet = s;
    w[0].dstBinding = 0; w[0].descriptorCount = 4;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = di;
    w[1].dstBinding = 4; w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w[1].pBufferInfo = &b0;
    w[2].dstBinding = 5; w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[2].pBufferInfo = sb;
    vkUpdateDescriptorSets(c->dev, 3, w, 0, NULL);

    if (fr->dent_n * 2 < fr->dent_cap) {
        for (slot = (uint32_t)h & (fr->dent_cap - 1); fr->dent[slot].key;
             slot = (slot + 1) & (fr->dent_cap - 1))
            ;
        fr->dent[slot].key = h;
        fr->dent[slot].set = s;
        for (k = 0; k < 4; k++) {
            fr->dent[slot].view[k] = di[k].imageView;
            fr->dent[slot].samp[k] = di[k].sampler;
        }
        fr->dent_n++;
    }
    return s;
}

/* The two full-screen passes: one set each, allocated on first use in a slot
 * and dropped when that slot's pool is reset. */
static VkDescriptorSet dset_aux(VkrContext *c, VkDescriptorSetLayout lay, VkDescriptorSet *dst)
{
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};

    if (*dst)
        return *dst;
    ai.descriptorPool = c->fr[c->cur].dpool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &lay;
    if (vkAllocateDescriptorSets(c->dev, &ai, dst) != VK_SUCCESS) {
        *dst = VK_NULL_HANDLE;
        return VK_NULL_HANDLE;
    }
    return *dst;
}

static int make_pools(VkrContext *c)
{
    VkDescriptorPoolSize ps[4] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4u * VKR_DSET_MAX + 16u},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VKR_DSET_MAX},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VKR_DSET_MAX},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 8u},        /* the scene pass */
    };
    VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    int f;

    pi.maxSets = VKR_DSET_MAX + 8;
    pi.poolSizeCount = 4; pi.pPoolSizes = ps;
    for (f = 0; f < VKR_FRAMES; f++) {
        if (vkCreateDescriptorPool(c->dev, &pi, NULL, &c->fr[f].dpool) != VK_SUCCESS)
            return 0;
        c->fr[f].dent = (DscEnt *)calloc(VKR_DSET_MAX, sizeof *c->fr[f].dent);
        if (!c->fr[f].dent)
            return 0;
        c->fr[f].dent_cap = VKR_DSET_MAX;
    }
    return 1;
}

VkrContext *vkr_create(void)
{
    VkrContext *c = (VkrContext *)calloc(1, sizeof *c);
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkPhysicalDevice devs[8];
    uint32_t n = 8, i, nq = 0;
    VkQueueFamilyProperties qp[16];
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT feds =
        {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT};
#ifndef SSX3_VK_PUSH_DESC_EXT
    VkPhysicalDeviceVulkan14Features f14 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES};
#endif
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    void *map;
    int f, push_core, gpu_tier = 2;
    uint32_t dev_api;

    if (!c) return NULL;
    c->bc7 = -1;
    c->tex_mips = -1;
    c->cur_off = -1;
#ifdef __ANDROID__
    {
        void *proc = ssx3_vk_custom_proc ? ssx3_vk_custom_proc() : NULL;
        if (proc)
            volkInitializeCustom((PFN_vkGetInstanceProcAddr)proc);
        else if (volkInitialize() != VK_SUCCESS)
            goto fail;
    }
#else
    if (volkInitialize() != VK_SUCCESS)
        goto fail;
#endif
    if (!vkCreateInstance) {
        fprintf(stderr, "[VKR] no vkCreateInstance from the loader\n");
        goto fail;
    }
    app.pApplicationName = "ssx3";
    app.apiVersion = VK_API_VERSION_1_3;
#ifdef __ANDROID__
    {
        /* A 1.1 loader refuses the instance for asking 1.3, so ask for what it
         * has; the physical device below decides which render path runs. */
        uint32_t have = VK_API_VERSION_1_0;

        if (vkEnumerateInstanceVersion && vkEnumerateInstanceVersion(&have) == VK_SUCCESS
                && have < app.apiVersion)
            app.apiVersion = have;
    }
#else
    app.apiVersion = VK_API_VERSION_1_4;
#endif
    ii.pApplicationInfo = &app;
#ifdef __ANDROID__
    {
        /* The window present (swapchain) needs these two; a loader without
         * them still runs offscreen. */
        static const char *surf_ext[] = {"VK_KHR_surface", "VK_KHR_android_surface"};
        ii.enabledExtensionCount = 2;
        ii.ppEnabledExtensionNames = surf_ext;
        if (vkCreateInstance(&ii, NULL, &c->inst) != VK_SUCCESS) {
            fprintf(stderr, "[VKR] instance: surface extensions unavailable, no window present\n");
            ii.enabledExtensionCount = 0;
            ii.ppEnabledExtensionNames = NULL;
            if (vkCreateInstance(&ii, NULL, &c->inst) != VK_SUCCESS) goto fail;
        }
    }
#else
    if (vkCreateInstance(&ii, NULL, &c->inst) != VK_SUCCESS) goto fail;
#endif
    volkLoadInstance(c->inst);
    if (vkEnumeratePhysicalDevices(c->inst, &n, devs) < 0 || !n) goto fail;
    /* Prefer a real GPU over llvmpipe. */
    c->phys = devs[0];
    for (i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[i], &p);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU
            || p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            c->phys = devs[i];
            break;
        }
    }
    {
        VkPhysicalDeviceProperties p;
        VkPhysicalDeviceVulkan13Features have =
            {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 fq = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        const char *e = getenv("RECOMP_VK_LEGACY");
        const char *ea = getenv("RECOMP_VK_API");

        vkGetPhysicalDeviceProperties(c->phys, &p);
        dev_api = p.apiVersion;
        {
            /* RECOMP_VK_API=1.1 makes the port believe the device is older, so
             * a legacy path can be exercised on hardware that has the
             * extensions: every gate below reads dev_api, and the device is
             * created at the same version, so the driver behaves as claimed. */
            const char *a = ea;
            if (a && a[0] == '1' && a[1] == '.' && a[2] >= '0' && a[2] <= '4') {
                uint32_t want = VK_MAKE_API_VERSION(0, 1, (uint32_t)(a[2] - '0'), 0);
                if (want < dev_api)
                    dev_api = want;
            }
        }
        fq.pNext = &have;
        vkGetPhysicalDeviceFeatures2(c->phys, &fq);
        c->legacy = vkr_use_legacy_path(dev_api, have.dynamicRendering ? 1 : 0,
                                        have.synchronization2 ? 1 : 0, p.vendorID, e);
        {
            const char *why = "";
            if (e && *e)
                why = " (RECOMP_VK_LEGACY)";
            else if (ea && *ea)
                why = " (RECOMP_VK_API)";
            else if (p.vendorID == 0x5143u && dev_api >= VK_API_VERSION_1_3
                     && have.dynamicRendering && have.synchronization2)
                why = " (Adreno: cached render passes)";
            /* NVIDIA packs the driver version 10.8.8.6 bits, others like Vulkan */
            if (p.vendorID == 0x10DE)
                fprintf(stderr, "[VKR] device: %s (Vulkan %u.%u, driver %u.%u)%s%s\n", p.deviceName,
                        VK_VERSION_MAJOR(dev_api), VK_VERSION_MINOR(dev_api),
                        p.driverVersion >> 22, (p.driverVersion >> 14) & 0xFF,
                        c->legacy ? ", render pass path" : ", dynamic rendering", why);
            else
                fprintf(stderr, "[VKR] device: %s (Vulkan %u.%u, driver %u.%u.%u, vendor %04X)%s%s\n",
                        p.deviceName, VK_VERSION_MAJOR(dev_api), VK_VERSION_MINOR(dev_api),
                        VK_VERSION_MAJOR(p.driverVersion), VK_VERSION_MINOR(p.driverVersion),
                        VK_VERSION_PATCH(p.driverVersion), p.vendorID,
                        c->legacy ? ", render pass path" : ", dynamic rendering", why);
        }
        snprintf(c->apiver, sizeof c->apiver, "%u.%u", VK_VERSION_MAJOR(dev_api),
                 VK_VERSION_MINOR(p.apiVersion));
        snprintf(c->devname, sizeof c->devname, "%s", p.deviceName);
        snprintf(c->driverv, sizeof c->driverv, "%u.%u.%u",
                 VK_VERSION_MAJOR(p.driverVersion), VK_VERSION_MINOR(p.driverVersion),
                 VK_VERSION_PATCH(p.driverVersion));
        {
            GpuProfile gp = gpu_profile_classify(p.deviceName, p.vendorID,
                                                 VK_VERSION_MAJOR(p.apiVersion),
                                                 VK_VERSION_MINOR(p.apiVersion),
                                                 VK_VERSION_MAJOR(p.driverVersion),
                                                 VK_VERSION_MINOR(p.driverVersion));

            if (gp.use_sw) {
                fprintf(stderr, "[VKR] software rasteriser kept (\%s): %s\n",
                        gp.family, gp.reason);
                report_write("software", c->apiver, c->devname, gp.reason);
                vkDestroyInstance(c->inst, NULL);
                c->inst = VK_NULL_HANDLE;
                goto fail;
            }
            fprintf(stderr, "[VKR] profile: %s, tier %d (%s)\n",
                    gp.family, gp.tier, gp.reason);
            gpu_tier = gp.tier;
            /* The generated shaders a GPU generation needs (env overrides in
             * make_layout, which runs after this). */
            c->frag_spv = gp.frag_spv;
            c->vsh_spv = gp.vsh_spv;
        }
    }
    vkGetPhysicalDeviceMemoryProperties(c->phys, &c->mem);
    vkGetPhysicalDeviceQueueFamilyProperties(c->phys, &nq, NULL);
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(c->phys, &nq, qp);
    for (i = 0; i < nq && !(qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT); i++)
        ;
    if (i == nq) goto fail;
    c->qfam = i;
    qi.queueFamilyIndex = i; qi.queueCount = 1; qi.pQueuePriorities = &prio;
    {
        /* RECOMP_RES: the internal resolution, as a frame height (1080 =
         * x2.25 of 480) or a factor (2 = x2). Default x1. */
        const char *r = getenv("RECOMP_RES");
        double v = r ? atof(r) : 0;
        c->scale = v >= 240 ? (float)(v / 480.0) : (v >= 1.0 && v <= 8.0) ? (float)v : 1.0f;
        /* RECOMP_RES_AUTO=1 marks the Android launcher's "Panel" choice: its
         * height is capped by the GPU tier (480 lines on tier 0, 720 on tier
         * 1). An explicit resolution, or no marker, is left alone. */
        {
            const char *a = getenv("RECOMP_RES_AUTO");
            if (a && *a == '1') {
                int h = (int)(480.0f * c->scale + 0.5f);
                int cap = gpu_profile_default_height(gpu_tier, h);
                if (cap > 0 && cap < h) {
                    fprintf(stderr, "[VKR] render height %dp capped to %dp (GPU tier %d; "
                            "RECOMP_RES_AUTO=1, pick a resolution to override)\n",
                            h, cap, gpu_tier);
                    c->scale = (float)cap / 480.0f;
                }
            }
        }
        /* RECOMP_ASPECT (main.c, from RECOMP_WIDESCREEN): a target that
         * wide (16:9, 32:9, ...); the game renders that view squeezed into
         * 640x480 (ssx3_overrides.c sub_0024EA13). */
        r = getenv("RECOMP_ASPECT");
        vkr_set_aspect(c, r ? (float)atof(r) : 0.0f);
    }
    {
        VkPhysicalDeviceFeatures pf;
        VkPhysicalDeviceProperties pp;
        static VkPhysicalDeviceFeatures en;
        vkGetPhysicalDeviceFeatures(c->phys, &pf);
        vkGetPhysicalDeviceProperties(c->phys, &pp);
        if (pf.dualSrcBlend) {          /* RECOMP_MBLUR rider tags */
            en.dualSrcBlend = VK_TRUE;
            di.pEnabledFeatures = &en;
            c->dual_src = 1;
        }
        if (pf.wideLines) {             /* lines as wide as the scale */
            en.wideLines = VK_TRUE;
            c->wide_lines = 1;
            c->max_line = pp.limits.lineWidthRange[1];
        }
        en.textureCompressionBC = pf.textureCompressionBC;   /* HD textures */
        {
            /* RECOMP_ANISO (default 16; 0 or 1 = off): anisotropic filtering
             * on every linear-filtered sampler -- the slopes are seen at
             * grazing angles, where plain filtering blurs a few metres ahead. */
            const char *e = getenv("RECOMP_ANISO");
            float want = e && *e ? (float)atof(e) : 16.0f;
            if (pf.samplerAnisotropy) {
                /* enabled whatever was asked: the settings menu may turn it on */
                en.samplerAnisotropy = VK_TRUE;
                c->aniso_max = pp.limits.maxSamplerAnisotropy;
            }
            if (pf.samplerAnisotropy && want > 1.0f)
                c->aniso = want < pp.limits.maxSamplerAnisotropy ? want
                                                                 : pp.limits.maxSamplerAnisotropy;
            fprintf(stderr, "[VKR] anisotropic filtering %s (%.0fx)\n",
                    c->aniso > 1.0f ? "on" : "off", c->aniso > 1.0f ? c->aniso : 1.0f);
        }
        if (!pf.textureCompressionBC)
            c->bc7 = 0;
        di.pEnabledFeatures = &en;
    }
    {
        /* Both axes run whatever the pass path, and both have a fallback: a
         * driver that lacks them is described, not refused. */
        VkExtensionProperties ex[512];
        uint32_t have = 0, k;
        int has_push = 0, has_eds = 0;
        const char *e;

        vkEnumerateDeviceExtensionProperties(c->phys, NULL, &have, NULL);
        if (have > (uint32_t)(sizeof ex / sizeof ex[0]))
            have = (uint32_t)(sizeof ex / sizeof ex[0]);
        vkEnumerateDeviceExtensionProperties(c->phys, NULL, &have, ex);
        for (k = 0; k < have; k++) {
            if (!strcmp(ex[k].extensionName, "VK_KHR_push_descriptor"))
                has_push = 1;
            if (!strcmp(ex[k].extensionName, "VK_EXT_extended_dynamic_state"))
                has_eds = 1;
        }
        push_core = VK_API_VERSION_MAJOR(dev_api) > 1 || VK_API_VERSION_MINOR(dev_api) >= 4;
#ifdef SSX3_VK_PUSH_DESC_EXT
        c->push_desc = has_push;        /* 1.4 core is not in this loader */
#else
        c->push_desc = push_core || has_push;
#endif
        c->eds = dev_api >= VK_API_VERSION_1_3 || has_eds;
        c->eds_ext = c->eds && dev_api < VK_API_VERSION_1_3 && has_eds;
        /* Run a fallback on a driver that has the feature instead: the desktop
         * build never executes one otherwise. */
        if ((e = getenv("RECOMP_VK_NOPUSH")) && *e && *e != '0')
            c->push_desc = 0;
        if ((e = getenv("RECOMP_VK_NOEDS")) && *e && *e != '0')
            c->eds = c->eds_ext = 0;
    }
    {
        /* The feature chain carries what this path uses and nothing else: a
         * Vulkan 1.1 driver must not see a 1.3 struct it cannot parse. */
        void *next = NULL;

#ifndef SSX3_VK_PUSH_DESC_EXT
        f14.pushDescriptor = c->push_desc && push_core ? VK_TRUE : VK_FALSE;
        next = &f14;
#endif
        if (!c->legacy) {
            f13.dynamicRendering = VK_TRUE;
            f13.synchronization2 = VK_TRUE;
            f13.pNext = next;
            next = &f13;
        }
        if (c->eds_ext) {
            /* Vulkan 1.1 has no core extended dynamic state: the extension name
             * alone does nothing, the feature enables it. */
            feds.extendedDynamicState = VK_TRUE;
            feds.pNext = next;
            next = &feds;
        }
        di.pNext = next;
    }
    {
        /* Device extensions, together: the push-descriptor one a Vulkan 1.3
         * driver needs (above), the extended-dynamic-state one a 1.1 driver
         * does, the two frame sharing needs on Windows (PR #26;
         * RECOMP_PRESENT_SHARED=0: not even asked for, plus the device's LUID to
         * check the window's D3D11 device is on the same GPU), and MoltenVK's
         * portability subset (macOS, PR #33: the spec requires it when the
         * device lists it). */
        static const char *exts[8];
        static VkExtensionProperties ep[1024];
        uint32_t ne = 1024, k, n_ext = 0;
        if (vkEnumerateDeviceExtensionProperties(c->phys, NULL, &ne, ep) < 0)
            ne = 0;
#ifdef _WIN32
        {
            const char *e = getenv("RECOMP_PRESENT_SHARED");
            uint32_t shave = 0;
            VkPhysicalDeviceIDProperties idp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
            VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
            if (!(e && e[0] == '0')) {
                for (k = 0; k < ne; k++)
                    if (!strcmp(ep[k].extensionName, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME)
                        || !strcmp(ep[k].extensionName, VK_KHR_WIN32_KEYED_MUTEX_EXTENSION_NAME))
                        shave++;
                if (shave == 2) {
                    exts[n_ext++] = VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
                    exts[n_ext++] = VK_KHR_WIN32_KEYED_MUTEX_EXTENSION_NAME;
                    c->sh_ext = 1;
                }
            }
            p2.pNext = &idp;
            vkGetPhysicalDeviceProperties2(c->phys, &p2);
            if (idp.deviceLUIDValid) {
                memcpy(c->luid, idp.deviceLUID, 8);
                c->luid_ok = 1;
            }
        }
#endif
        if (c->push_desc) {
#ifdef SSX3_VK_PUSH_DESC_EXT
            exts[n_ext++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
#else
            if (!push_core)
                exts[n_ext++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
#endif
        }
        if (c->eds_ext)
            exts[n_ext++] = "VK_EXT_extended_dynamic_state";
#ifdef __ANDROID__
        /* The window swapchain (src/vk/vkr_present_inc.h). */
        for (k = 0; k < ne; k++)
            if (!strcmp(ep[k].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
                exts[n_ext++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
                break;
            }
#endif
        for (k = 0; k < ne; k++)
            if (!strcmp(ep[k].extensionName, "VK_KHR_portability_subset")) {
                exts[n_ext++] = "VK_KHR_portability_subset";
                fprintf(stderr, "[VKR] portability subset enabled\n");
                break;
            }
        di.enabledExtensionCount = n_ext;
        di.ppEnabledExtensionNames = n_ext ? exts : NULL;
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
    }
    if (vkCreateDevice(c->phys, &di, NULL, &c->dev) != VK_SUCCESS) goto fail;
    volkLoadDevice(c->dev);
    if (c->push_desc) {
#ifdef SSX3_VK_PUSH_DESC_EXT
        vkr_push_desc = (PFN_vkCmdPushDescriptorSetKHR)
            vkGetDeviceProcAddr(c->dev, "vkCmdPushDescriptorSetKHR");
#else
        vkr_push_desc = (PFN_vkCmdPushDescriptorSet)
            vkGetDeviceProcAddr(c->dev, "vkCmdPushDescriptorSet");
        if (!vkr_push_desc)
            vkr_push_desc = (PFN_vkCmdPushDescriptorSet)
                vkGetDeviceProcAddr(c->dev, "vkCmdPushDescriptorSetKHR");
#endif
        if (!vkr_push_desc) {           /* the name was there, the command is not */
            fprintf(stderr, "[VKR] the driver has no push descriptors\n");
            c->push_desc = 0;
        }
    }
    vkGetDeviceQueue(c->dev, c->qfam, 0, &c->queue);
    {
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(c->phys, &pp);
        pcache_open(c, &pp);
    }

    /* The per-draw state setters: core names on Vulkan 1.3, the extension's
     * spelling on the render pass path. Vulkan 1.1 has no other way to set
     * depth and stencil state per draw. */
    p_set_depth_test = (PFN_vkCmdSetDepthTestEnable)
        vkr_devfn(c->dev, "vkCmdSetDepthTestEnable", "vkCmdSetDepthTestEnableEXT");
    p_set_depth_write = (PFN_vkCmdSetDepthWriteEnable)
        vkr_devfn(c->dev, "vkCmdSetDepthWriteEnable", "vkCmdSetDepthWriteEnableEXT");
    p_set_depth_compare = (PFN_vkCmdSetDepthCompareOp)
        vkr_devfn(c->dev, "vkCmdSetDepthCompareOp", "vkCmdSetDepthCompareOpEXT");
    p_set_stencil_test = (PFN_vkCmdSetStencilTestEnable)
        vkr_devfn(c->dev, "vkCmdSetStencilTestEnable", "vkCmdSetStencilTestEnableEXT");
    p_set_stencil_op = (PFN_vkCmdSetStencilOp)
        vkr_devfn(c->dev, "vkCmdSetStencilOp", "vkCmdSetStencilOpEXT");
    if (!p_set_depth_test || !p_set_depth_write || !p_set_depth_compare ||
        !p_set_stencil_test || !p_set_stencil_op)
        c->eds = 0;                  /* baked into the pipeline instead */
    {
        char path[96];

        snprintf(path, sizeof path, "%s, %s, %s",
                 c->legacy ? "render pass path" : "dynamic rendering",
                 c->push_desc ? "push descriptors" : "descriptor sets",
                 c->eds ? "dynamic state" : "baked state");
        fprintf(stderr, "[VKR] path: %s\n", path);
        report_write(path, c->apiver, c->devname, NULL);
    }
    p_write_timestamp2 = (PFN_vkCmdWriteTimestamp2)
        vkr_devfn(c->dev, "vkCmdWriteTimestamp2", NULL);
    if (!c->legacy) {
        p_begin_rendering = (PFN_vkCmdBeginRendering)
            vkr_devfn(c->dev, "vkCmdBeginRendering", NULL);
        p_end_rendering = (PFN_vkCmdEndRendering)
            vkr_devfn(c->dev, "vkCmdEndRendering", NULL);
        p_pipeline_barrier2 = (PFN_vkCmdPipelineBarrier2)
            vkr_devfn(c->dev, "vkCmdPipelineBarrier2", NULL);
        if (!p_begin_rendering || !p_end_rendering || !p_pipeline_barrier2 ||
            !p_write_timestamp2) {
            fprintf(stderr, "[VKR] the driver reports Vulkan 1.3 without its entry points\n");
            goto fail;
        }
    }
    pci.queueFamilyIndex = c->qfam;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(c->dev, &pci, NULL, &c->pool) != VK_SUCCESS) goto fail;
    cai.commandPool = c->pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    for (f = 0; f < VKR_FRAMES; f++) {
        VkrFrame *fr = &c->fr[f];
        if (vkAllocateCommandBuffers(c->dev, &cai, &fr->cmd) != VK_SUCCESS) goto fail;
        if (vkCreateFence(c->dev, &fi, NULL, &fr->fence) != VK_SUCCESS) goto fail;
        if (!make_buffer(c, VKR_BUF_BYTES, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
                         | VK_BUFFER_USAGE_INDEX_BUFFER_BIT
                         | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
                         | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &fr->buf, &fr->buf_mem, &map))
            goto fail;
        fr->buf_map = (uint8_t *)map;
    }
    {
        /* RECOMP_VKR_GPUPROF=<ms>: GPU time per draw from timestamps; a
         * frame whose GPU work took longer than <ms> is logged with its most
         * expensive draws ([GPUPROF], vkr_frame_pixels). */
        const char *e = getenv("RECOMP_VKR_GPUPROF");
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(c->phys, &pp);
        if (e && atof(e) > 0 && qp[c->qfam].timestampValidBits && pp.limits.timestampPeriod > 0) {
            VkQueryPoolCreateInfo qpi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qpi.queryType = VK_QUERY_TYPE_TIMESTAMP; qpi.queryCount = VKR_PROF_MAX;
            c->prof_thr = atof(e);
            c->prof_max = 60;
            e = getenv("RECOMP_VKR_GPUPROF_MAX");
            if (e && atoi(e) > 0)
                c->prof_max = atoi(e);
            c->prof_frame = getenv("RECOMP_VKR_GPUPROF_FRAME") != NULL;
            c->ts_period = pp.limits.timestampPeriod;
            for (f = 0; f < VKR_FRAMES; f++) {
                if (vkCreateQueryPool(c->dev, &qpi, NULL, &c->fr[f].qp) != VK_SUCCESS
                    || !(c->fr[f].meta = (VkrProfDraw *)calloc(VKR_PROF_MAX, sizeof(VkrProfDraw)))) {
                    c->prof_thr = 0;
                    break;
                }
            }
            fprintf(stderr, "[VKR] GPU profiler %s: frames over %.1f ms\n",
                    c->prof_thr > 0 ? "on" : "failed", c->prof_thr);
        }
    }
    {
        /* The NV2A's Z24S8 has a stencil buffer that SSX 3 uses (the snow
         * trail surfaces fix up depth through it); a format with stencil. */
        static const VkFormat cand[] = {VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT};
        int k;
        c->depth_fmt = VK_FORMAT_D32_SFLOAT;
        for (k = 0; k < 2; k++) {
            VkFormatProperties fp;
            vkGetPhysicalDeviceFormatProperties(c->phys, cand[k], &fp);
            if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                c->depth_fmt = cand[k];
                c->has_stencil = 1;
                break;
            }
        }
        if (!c->has_stencil)
            fprintf(stderr, "[VKR] no depth-stencil format: stencil ignored\n");
    }
    {
        /* RECOMP_MSAA=0/2/4/8 (default off, as the launcher writes it):
        * multisampled edges, at most what the GPU offers for colour, depth
        * and stencil together. */
        VkPhysicalDeviceProperties pp;
        const char *e = getenv("RECOMP_MSAA");
        int want = e && *e ? atoi(e) : 0;
        VkSampleCountFlags ok;
        vkGetPhysicalDeviceProperties(c->phys, &pp);
        ok = pp.limits.framebufferColorSampleCounts & pp.limits.framebufferDepthSampleCounts
           & (c->has_stencil ? pp.limits.framebufferStencilSampleCounts : ~0u);
        c->samples = VK_SAMPLE_COUNT_1_BIT;
        c->samples_ok = ok;
        for (int n = 8; n > 1; n >>= 1)
            if (want >= n && (ok & (VkSampleCountFlags)n)) {
                c->samples = (VkSampleCountFlagBits)n;
                break;
            }
        fprintf(stderr, "[VKR] MSAA %ux%s\n", (unsigned)c->samples,
                c->samples == VK_SAMPLE_COUNT_1_BIT ? " (off)" : "");
    }
    pthread_mutex_init(&c->lock, NULL);
    pthread_mutex_init(&c->pc_lock, NULL);
    pthread_mutex_init(&c->pipe_lock, NULL);
    pthread_mutex_init(&c->rp_lock, NULL);
    pthread_cond_init(&c->freed, NULL);
    use_frame(c, 0);
    if (!make_layout(c)) goto fail;
    /* Ordinary sets exist only where push descriptors do not. */
    if (!c->push_desc && !make_pools(c)) goto fail;
    crt_config(c);
    if (c->crt && !make_crt(c))
        c->crt = 0;
    scene_config(c);
    if (c->scene && !make_scene(c))
        c->scene = 0;
    /* Rider tags: the motion blur leaves riders sharp by them;
     * RECOMP_MBLUR_TAGS=0 off (then only the near distance does) */
    {
        const char *e = getenv("RECOMP_MBLUR_TAGS");
        c->tags = c->scene && c->dual_src && !(e && *e == '0');
        if (c->scene)
            fprintf(stderr, "[VKR] rider tags %s\n", c->tags ? "on" : c->dual_src ? "off" : "off (no dualSrcBlend)");
    }
    preload_start(c);
    return c;
fail:
    fprintf(stderr, "[VKR] init failed\n");
    free(c->pl_keys);
    free(c);
    return NULL;
}

static void free_target(VkrContext *c)
{
    int f;
    if (!c->color) return;
    wait_all_free(c);
    for (int i = 0; i < c->nfbs; i++)
        vkDestroyFramebuffer(c->dev, c->fbs[i].fb, NULL);
    c->nfbs = 0;
    vkDeviceWaitIdle(c->dev);
    vkDestroyImageView(c->dev, c->color_view, NULL);
    vkDestroyImageView(c->dev, c->depth_view, NULL);
    vkDestroyImageView(c->dev, c->depth_sview, NULL);
    vkDestroyImage(c->dev, c->color, NULL);
    vkDestroyImage(c->dev, c->depth, NULL);
    vkFreeMemory(c->dev, c->color_mem, NULL);
    vkFreeMemory(c->dev, c->depth_mem, NULL);
    for (f = 0; f < VKR_FRAMES; f++) {
        vkDestroyBuffer(c->dev, c->fr[f].rb, NULL);
        vkFreeMemory(c->dev, c->fr[f].rb_mem, NULL);
        /* The mappings went with the memory. Left set, a target change that
         * fails half way hands a freed pointer to the flip's memcpy. */
        c->fr[f].rb_map = NULL;
        c->fr[f].rb_bytes = 0;
        if (c->fr[f].rbh) {
            vkDestroyBuffer(c->dev, c->fr[f].rbh, NULL);
            vkFreeMemory(c->dev, c->fr[f].rbh_mem, NULL);
            c->fr[f].rbh = VK_NULL_HANDLE;
        }
        c->fr[f].rbh_map = NULL;
        c->fr[f].rbh_bytes = 0;
    }
    if (c->down) {
        vkDestroyImageView(c->dev, c->down_view, NULL);
        vkDestroyImage(c->dev, c->down, NULL);
        vkFreeMemory(c->dev, c->down_mem, NULL);
        c->down = VK_NULL_HANDLE;
    }
    if (c->crt_in) {
        vkDestroyImageView(c->dev, c->crt_in_view, NULL);
        vkDestroyImage(c->dev, c->crt_in, NULL);
        vkFreeMemory(c->dev, c->crt_in_mem, NULL);
        vkDestroyImageView(c->dev, c->crt_out_view, NULL);
        vkDestroyImage(c->dev, c->crt_out, NULL);
        vkFreeMemory(c->dev, c->crt_out_mem, NULL);
        c->crt_in = c->crt_out = VK_NULL_HANDLE;
    }
    if (c->resolved) {
        vkDestroyImageView(c->dev, c->resolved_view, NULL);
        vkDestroyImage(c->dev, c->resolved, NULL);
        vkFreeMemory(c->dev, c->resolved_mem, NULL);
        c->resolved = VK_NULL_HANDLE;
    }
    if (c->sc_in) {
        vkDestroyImageView(c->dev, c->sc_in_view, NULL);
        vkDestroyImage(c->dev, c->sc_in, NULL);
        vkFreeMemory(c->dev, c->sc_in_mem, NULL);
        c->sc_in = VK_NULL_HANDLE;
    }
    c->color = c->depth = VK_NULL_HANDLE;
}

void vkr_info(VkrContext *c, uint32_t *w, uint32_t *h, uint32_t *msaa, uint64_t *tex_bytes)
{
    *w = c->sw;
    *h = c->sh;
    *msaa = (uint32_t)c->main.samples;
    *tex_bytes = c->tex_bytes;
}

void vkr_tex_purge(VkrContext *c)
{
    c->purge_req = 1;
}

uint32_t vkr_tex_generation(VkrContext *c)
{
    return c->tex_gen;
}

static void tex_free_all(VkrContext *c)
{
    c->tex_gen++;
    uint32_t i;
    for (i = 0; i < c->ntexs; i++) {
        VkrTex *t = c->texs[i];
        vkDestroyImageView(c->dev, t->view, NULL);
        vkDestroyImage(c->dev, t->img, NULL);
        vkFreeMemory(c->dev, t->mem, NULL);
        free(t);
    }
    free(c->texs);
    c->texs = NULL; c->ntexs = c->captexs = 0; c->tex_bytes = 0; c->white = NULL;
    free(c->hidx);
    c->hidx = NULL; c->hcap = 0;
}

static uint32_t tex_slot(uint64_t key, uint32_t cap)
{
    key ^= key >> 33; key *= 0xff51afd7ed558ccdull; key ^= key >> 33;
    return (uint32_t)key & (cap - 1);
}

/* (Re)build the key index for the current texs. */
static int tex_rehash(VkrContext *c)
{
    uint32_t cap = 1024, i;
    while (cap < c->ntexs * 2 + 2)
        cap <<= 1;
    free(c->hidx);
    c->hidx = (int32_t *)malloc(cap * sizeof *c->hidx);
    if (!c->hidx) { c->hcap = 0; return 0; }
    c->hcap = cap;
    for (i = 0; i < cap; i++)
        c->hidx[i] = -1;
    for (i = 0; i < c->ntexs; i++) {
        uint32_t h = tex_slot(c->texs[i]->key, cap);
        while (c->hidx[h] >= 0)
            h = (h + 1) & (cap - 1);
        c->hidx[h] = (int32_t)i;
    }
    return 1;
}

static void tex_free_one(VkrContext *c, VkrTex *t)
{
    vkDestroyImageView(c->dev, t->view, NULL);
    vkDestroyImage(c->dev, t->img, NULL);
    vkFreeMemory(c->dev, t->mem, NULL);
    c->tex_bytes -= t->bytes;
    free(t);
}

/* Textures not used for `age` flips: certainly not in flight (two frames
 * at most), and very likely dead -- a texture whose content changes every
 * frame gets a new key each time. Freed, the index rebuilt, and the
 * generation bumped so the backend drops the pointers it keeps. */
static void tex_evict_old(VkrContext *c, uint32_t age)
{
    uint32_t i, k = 0, freed = 0;
    for (i = 0; i < c->ntexs; i++) {
        VkrTex *t = c->texs[i];
        if (t != c->white && c->flip_serial - t->last_use > age) {
            tex_free_one(c, t);
            freed++;
        } else
            c->texs[k++] = t;
    }
    if (!freed)
        return;
    c->ntexs = k;
    c->tex_gen++;
    tex_rehash(c);
}

void vkr_destroy(VkrContext *c)
{
    if (!c) return;
    free_target(c);
    vkDeviceWaitIdle(c->dev);
    tex_free_all(c);
    if (c->pj_started) {
        pthread_mutex_lock(&c->pj_lock);
        c->pj_quit = 1;
        pthread_cond_broadcast(&c->pj_cond);
        while (!c->pj_done)
            pthread_cond_wait(&c->pj_cond, &c->pj_lock);
        pthread_mutex_unlock(&c->pj_lock);
    }
    if (c->pl_started) {
        pthread_mutex_lock(&c->pl_lock);
        c->pl_quit = 1;
        pthread_cond_broadcast(&c->pl_cond);
        while (!c->pl_done)
            pthread_cond_wait(&c->pl_cond, &c->pl_lock);
        pthread_mutex_unlock(&c->pl_lock);
        pthread_mutex_destroy(&c->pl_lock);
        pthread_cond_destroy(&c->pl_cond);
    }
    free(c->pl_keys);
    for (int i = 0; i < c->npipes; i++) {
        if (c->pipes[i]->pipe)
            vkDestroyPipeline(c->dev, c->pipes[i]->pipe, NULL);
        free(c->pipes[i]);
    }
    free(c->pipes);
    for (int i = 0; i < c->nsamplers; i++)
        vkDestroySampler(c->dev, c->samplers[i].s, NULL);
    vkDestroyShaderModule(c->dev, c->vs, NULL);
    vkDestroyShaderModule(c->dev, c->fs, NULL);
    vkDestroyShaderModule(c->dev, c->fs_wdepth, NULL);
    vkDestroyShaderModule(c->dev, c->vs_vsh, NULL);
    vkDestroyPipelineLayout(c->dev, c->layout, NULL);
    vkDestroyDescriptorSetLayout(c->dev, c->dsl, NULL);
    if (c->crt_pipe) vkDestroyPipeline(c->dev, c->crt_pipe, NULL);
    if (c->crt_samp) vkDestroySampler(c->dev, c->crt_samp, NULL);
    if (c->crt_layout) vkDestroyPipelineLayout(c->dev, c->crt_layout, NULL);
    if (c->crt_dsl) vkDestroyDescriptorSetLayout(c->dev, c->crt_dsl, NULL);
    if (c->crt_vs) vkDestroyShaderModule(c->dev, c->crt_vs, NULL);
    if (c->crt_fs) vkDestroyShaderModule(c->dev, c->crt_fs, NULL);
    for (int i = 0; i < 2; i++)
        if (c->fs_tags[i]) vkDestroyShaderModule(c->dev, c->fs_tags[i], NULL);
    if (c->sc_pipe) vkDestroyPipeline(c->dev, c->sc_pipe, NULL);
    if (c->sc_layout) vkDestroyPipelineLayout(c->dev, c->sc_layout, NULL);
    if (c->sc_dsl) vkDestroyDescriptorSetLayout(c->dev, c->sc_dsl, NULL);
    if (c->sc_near) vkDestroySampler(c->dev, c->sc_near, NULL);
    if (c->sc_lin) vkDestroySampler(c->dev, c->sc_lin, NULL);
    if (c->sc_fs) vkDestroyShaderModule(c->dev, c->sc_fs, NULL);
    for (int i = 0; i < VKR_FRAMES; i++) {
        vkDestroyBuffer(c->dev, c->fr[i].buf, NULL);
        vkFreeMemory(c->dev, c->fr[i].buf_mem, NULL);
        vkDestroyFence(c->dev, c->fr[i].fence, NULL);
        free(c->fr[i].dent);
        if (c->fr[i].dpool)
            vkDestroyDescriptorPool(c->dev, c->fr[i].dpool, NULL);
    }
    for (int i = 0; i < c->nrps; i++)
        vkDestroyRenderPass(c->dev, c->rps[i].rp, NULL);
    pthread_mutex_lock(&c->pc_lock);
    pcache_save_locked(c);
    if (c->pcache)
        vkDestroyPipelineCache(c->dev, c->pcache, NULL);
    pthread_mutex_unlock(&c->pc_lock);
    pthread_mutex_destroy(&c->pc_lock);
    pthread_mutex_destroy(&c->pipe_lock);
    pthread_mutex_destroy(&c->rp_lock);
    vkDestroyCommandPool(c->dev, c->pool, NULL);
    vkDestroyDevice(c->dev, NULL);
    vkDestroyInstance(c->inst, NULL);
    free(c);
}

static void end_pass(VkrContext *c);

/* Submit what has been recorded and wait for it. Texture uploads are in
 * there: dropping the commands left those textures without content, and
 * they stayed cached that way (magenta HUD in races after a resize). */
static int flush_wait(VkrContext *c)
{
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    if (!c->recording) return 1;
    end_pass(c);
    CK(vkEndCommandBuffer(c->cmd));
    c->recording = 0;
    si.commandBufferCount = 1; si.pCommandBuffers = &c->cmd;
    CK(vkQueueSubmit(c->queue, 1, &si, c->fence));
    if (!wait_fence(c, c->fence, "upload flush"))
        return 0;
    c->buf_used = 0;
    c->up_tex = c->up_hd = c->up_draw = 0;
    c->up_full_said = 0;
    c->upload_serial++;
    return 1;
}

/* Room for bytes more in the upload buffer, submitting what is recorded to
 * empty it when not: a texture pack's large textures at a race start filled
 * it, and the draws after them were dropped. */
static int buf_room(VkrContext *c, size_t bytes)
{
    if (((c->buf_used + 255) & ~255u) + bytes <= VKR_BUF_BYTES)
        return 1;
    return bytes + 256 <= VKR_BUF_BYTES && flush_wait(c) && !c->buf_used;
}

void vkr_offscreen_done(VkrContext *c);

int vkr_set_target(VkrContext *c, uint32_t w, uint32_t h, float zmax)
{
    void *map;
    int f;
    vkr_offscreen_done(c);
    if (c->color && !flush_wait(c))
        return 0;
    free_target(c);
    c->w = w; c->h = h; c->zmax = zmax;
    c->sw = (uint32_t)((float)w * c->scale_x + 0.5f);
    c->sh = (uint32_t)((float)h * c->scale + 0.5f);
    c->sc.offset.x = c->sc.offset.y = 0; c->sc.extent.width = c->sw; c->sc.extent.height = c->sh;
    c->gsc[0] = c->gsc[1] = 0; c->gsc[2] = w; c->gsc[3] = h;
    if (!make_image_ms(c, VK_FORMAT_B8G8R8A8_UNORM,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                       | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &c->color, &c->color_mem, &c->color_view,
                       c->sw, c->sh, 1, c->samples))
        return 0;
    if (!make_image_ms(c, c->depth_fmt, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                       | VK_IMAGE_USAGE_SAMPLED_BIT, ds_aspect(c), &c->depth, &c->depth_mem,
                       &c->depth_view, c->sw, c->sh, 1, c->samples))
        return 0;
    {
        /* the scene pass samples depth: a depth-only view (a depth+stencil
         * view cannot be sampled); multisampled with MSAA (scene_ms.frag) */
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = c->depth;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = c->depth_fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        CK(vkCreateImageView(c->dev, &vi, NULL, &c->depth_sview));
    }
    if (c->samples != VK_SAMPLE_COUNT_1_BIT
        && !make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                       | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &c->resolved, &c->resolved_mem,
                       &c->resolved_view, c->sw, c->sh))
        return 0;
    if (c->scene
        && !make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &c->sc_in, &c->sc_in_mem, &c->sc_in_view,
                       c->sw, c->sh))
        return 0;
    if ((c->scale != 1.0f || c->scale_x != 1.0f)
        && !make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &c->down, &c->down_mem, &c->down_view, w, h))
        return 0;
    if (c->crt && (c->scale != 1.0f || c->scale_x != 1.0f)) {
        uint32_t m = c->sw > c->sh ? c->sw : c->sh;
        for (c->crt_levels = 1; m > 1; m >>= 1)
            c->crt_levels++;
        if (!make_image_ex(c, VK_FORMAT_B8G8R8A8_UNORM,
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                           | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                           &c->crt_in, &c->crt_in_mem, &c->crt_in_view, c->sw, c->sh, c->crt_levels)
            || !make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                           | VK_IMAGE_USAGE_SAMPLED_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &c->crt_out, &c->crt_out_mem,
                           &c->crt_out_view, c->sw, c->sh))
            return 0;
    } else if (c->crt) {
        static int said;
        if (!said++)
            fprintf(stderr, "[VKR] CRT needs an internal resolution above the guest's (RECOMP_RES)\n");
    }
    for (f = 0; f < VKR_FRAMES; f++) {
        if (!make_buffer_ex(c, (VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                            &c->fr[f].rb, &c->fr[f].rb_mem, &map, 1, &c->fr[f].rb_noncoherent))
            return 0;
        c->fr[f].rb_map = (uint8_t *)map;
        c->fr[f].rb_bytes = (VkDeviceSize)w * h * 4;
        if (c->scale != 1.0f || c->scale_x != 1.0f) {
            if (!make_buffer_ex(c, (VkDeviceSize)c->sw * c->sh * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                &c->fr[f].rbh, &c->fr[f].rbh_mem, &map, 1, &c->fr[f].rbh_noncoherent))
                return 0;
            c->fr[f].rbh_map = (uint8_t *)map;
            c->fr[f].rbh_bytes = (VkDeviceSize)c->sw * c->sh * 4;
        }
    }
    if (c->scale != 1.0f || c->scale_x != 1.0f)
        fprintf(stderr, "[VKR] internal resolution %ux%u (x%.2f/x%.2f of %ux%u)%s\n", c->sw, c->sh,
                c->scale_x, c->scale, w, h, c->squeeze2d != 1.0f ? ", widescreen" : "");
    /* The main target's own numbers, so a flip before any offscreen pass still
     * has them: vkr_frame_pixels_full reads main.sw/main.sh, and a screen that
     * never renders offscreen (the frontend) left them zero -- the window then
     * got no full-resolution frame and fell back to the 640-wide guest image,
     * which pillarboxes the picture a second time. */
    c->main.w = c->w; c->main.h = c->h; c->main.sw = c->sw; c->main.sh = c->sh;
    c->main.scale = c->scale; c->main.scale_x = c->scale_x;
    c->main.squeeze2d = c->squeeze2d; c->main.squeeze_all = c->squeeze_all;
    c->main.color = c->color; c->main.depth = c->depth;
    c->main.color_view = c->color_view; c->main.depth_view = c->depth_view;
    c->main.color_valid = 0; c->main.zmax = c->zmax;
    c->recording = c->in_pass = c->color_valid = 0;
    return 1;
}

/* RECOMP_VKR_GPUPROF: a timestamp once everything recorded so far has run;
 * the difference to the previous one is (about) that draw's GPU time. */
static void prof_mark(VkrContext *c, const VkrDrawState *st, uint32_t nidx, int vsh)
{
    VkrFrame *fr = &c->fr[c->cur];
    VkrProfDraw *m;
    if (c->prof_thr <= 0 || !fr->qreset || fr->nq >= VKR_PROF_MAX || (st && c->prof_frame))
        return;
    m = &fr->meta[fr->nq];
    memset(m, 0, sizeof *m);
    if (st) {
        int k;
        m->nidx = nidx; m->topo = st->topology; m->vsh = (uint32_t)vsh;
        m->blend = (uint32_t)st->blend_enable; m->src = st->blend_src; m->dst = st->blend_dst;
        m->eq = st->blend_eq; m->mask = st->write_mask; m->stages = st->u.stage_program;
        m->final0 = st->u.final0; m->alpha = st->alpha_func;
        m->psize = st->point_params ? -1.0f : st->point_size;
        for (k = 0; k < 2; k++)
            if (st->tex[k]) { m->tw[k] = st->tex[k]->w; m->th[k] = st->tex[k]->h; }
        m->scw = c->sc.extent.width; m->sch = c->sc.extent.height;
    }
    if (c->legacy)
        vkCmdWriteTimestamp(c->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, fr->qp, fr->nq);
    else
        vkCmdWriteTimestamp2(c->cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, fr->qp, fr->nq);
    fr->nq++;
}

/* Named marks for what has no draw to name it (the frame's tail): printed by
 * prof_report instead of a draw description. */
static const char *const s_prof_tags[] = { "", "copy to guest", "present pass", "frame end",
                                           "present: picture", "present: overlays" };
static void prof_mark_at(VkrContext *c, uint32_t tag)
{
    VkrFrame *fr = &c->fr[c->cur];
    uint32_t nq = fr->nq;
    if (c->prof_thr <= 0 || !fr->qreset || !fr->nq)
        return;
    if (c->prof_frame && tag != 3)      /* frame start/end only */
        return;
    prof_mark(c, NULL, 0, -1);
    if (fr->nq > nq)
        fr->meta[nq].tag = tag;
}

static void prof_report(VkrContext *c, int slot)
{
    VkrFrame *fr = &c->fr[slot];
    static uint64_t ts[VKR_PROF_MAX];
    int top[8], k;
    uint32_t i, n = fr->nq;
    double total;
    if (c->prof_thr <= 0 || n < 2)
        return;
    if (vkGetQueryPoolResults(c->dev, fr->qp, 0, n, n * sizeof ts[0], ts, sizeof ts[0],
                              VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return;
    total = (double)(ts[n - 1] - ts[0]) * c->ts_period / 1e6;
    {
        /* every 120 frames: the GPU frame time's average and maximum */
        static double sum, mx;
        static unsigned nf, passes;
        sum += total; nf++;
        passes += fr->npass;
        if (total > mx) mx = total;
        if (nf == 120) {
            VKRLOG("[GPUPROF] 120 frames: GPU avg %.2f ms, max %.2f ms, %.1f passes\n",
                    sum / nf, mx, (double)passes / nf);
            sum = mx = 0; nf = passes = 0;
        }
    }
    if (total < c->prof_thr || c->prof_said >= c->prof_max)
        return;
    c->prof_said++;
    for (k = 0; k < 8; k++) top[k] = -1;
    for (i = 1; i < n; i++) {
        uint64_t d = ts[i] - ts[i - 1];
        for (k = 0; k < 8; k++) {
            if (top[k] < 0 || d > ts[top[k]] - ts[top[k] - 1]) {
                int j;
                for (j = 7; j > k; j--) top[j] = top[j - 1];
                top[k] = (int)i;
                break;
            }
        }
    }
    if (fr->sw_mark)
        VKRLOG("[GPUPROF] frame GPU %.1f ms, %u draws, target %ux%u, offscreen switch at mark %u; top draws:\n",
                total, n - 2, c->sw, c->sh, fr->sw_mark);
    else
        VKRLOG("[GPUPROF] frame GPU %.1f ms, %u draws, target %ux%u; top draws:\n",
                total, n - 2, c->sw, c->sh);
    for (k = 0; k < 8 && top[k] > 0; k++) {
        const VkrProfDraw *m = &fr->meta[top[k]];
        if (m->tag && m->tag < sizeof s_prof_tags / sizeof s_prof_tags[0]) {
            VKRLOG("[GPUPROF]   #%d %.2f ms %s\n", top[k],
                    (double)(ts[top[k]] - ts[top[k] - 1]) * c->ts_period / 1e6, s_prof_tags[m->tag]);
            continue;
        }
        VKRLOG("[GPUPROF]   #%d %.2f ms %s n %u %s blend %u %X/%X eq %X mask %X"
                " stages %05X final0 %08X alpha %X tex %ux%u %ux%u clip %ux%u psize %.1f\n",
                top[k], (double)(ts[top[k]] - ts[top[k] - 1]) * c->ts_period / 1e6,
                m->topo == 2 ? "points" : m->topo == 1 ? "lines" : "tris", m->nidx,
                !m->nidx ? "-" : m->vsh ? "vsh" : "cpu", m->blend, m->src, m->dst, m->eq, m->mask,
                m->stages, m->final0, m->alpha, m->tw[0], m->th[0], m->tw[1], m->th[1],
                m->scw, m->sch, m->psize);
    }
}

static int begin_cmd(VkrContext *c)
{
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (c->recording) return 1;
    /* The frame's previous use must be rendered and read back. */
    pthread_mutex_lock(&c->lock);
    while (c->fr[c->cur].busy)
        pthread_cond_wait(&c->freed, &c->lock);
    pthread_mutex_unlock(&c->lock);
    CK(vkResetFences(c->dev, 1, &c->fence));
    CK(vkResetCommandBuffer(c->cmd, 0));
    if (!c->push_desc && c->fr[c->cur].dgen != c->tex_gen) {
        /* a texture one of this slot's sets names was freed: its view is gone */
        CK(vkResetDescriptorPool(c->dev, c->fr[c->cur].dpool, 0));
        dset_clear(&c->fr[c->cur]);
        c->fr[c->cur].dgen = c->tex_gen;
        c->fr[c->cur].crt_set = c->fr[c->cur].sc_set = VK_NULL_HANDLE;
    }
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CK(vkBeginCommandBuffer(c->cmd, &bi));
    c->recording = 1;
    if (c->prof_thr > 0 && !c->fr[c->cur].qreset) {
        vkCmdResetQueryPool(c->cmd, c->fr[c->cur].qp, 0, VKR_PROF_MAX);
        c->fr[c->cur].qreset = 1;
        c->fr[c->cur].nq = 0;
        c->fr[c->cur].npass = 0;
        c->fr[c->cur].sw_mark = 0;
        prof_mark(c, NULL, 0, -1);
    }
    barrier(c, c->color, VK_IMAGE_ASPECT_COLOR_BIT,
            c->color_valid ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier(c, c->depth, ds_aspect(c),
            c->color_valid ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    return 1;
}

/* The render pass for one attachment set, built on first use. A target
 * re-created at another size reuses it: formats and samples are the key.
 * Caller holds rp_lock (the preload worker names passes through
 * pipeline_pass too). */
static VkRenderPass renderpass_for_locked(VkrContext *c, VkFormat cf, VkFormat df,
                                          VkSampleCountFlagBits samples, int color_only,
                                          int load)
{
    struct RpCache *e;
    VkAttachmentDescription at[2];
    VkAttachmentReference cr, dr;
    VkSubpassDescription sp = {0};
    VkSubpassDependency dep = {0};
    VkRenderPassCreateInfo ri = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    int i, n = 1;

    for (i = 0; i < c->nrps; i++) {
        e = &c->rps[i];
        if (e->cf == cf && e->df == df && e->samples == samples
                && e->color_only == color_only && e->load == load)
            return e->rp;
    }
    if (c->nrps == (int)(sizeof c->rps / sizeof c->rps[0])) {
        fprintf(stderr, "[VKR] render pass cache full: no pass for this target\n");
        return VK_NULL_HANDLE;
    }
    memset(at, 0, sizeof at);
    at[0].format = cf;
    at[0].samples = samples;
    at[0].loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    at[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    at[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[0].initialLayout = load ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                              : VK_IMAGE_LAYOUT_UNDEFINED;
    at[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    cr.attachment = 0; cr.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr;
    if (!color_only) {
        at[1].format = df;
        at[1].samples = samples;
        at[1].loadOp = at[0].loadOp;
        at[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        at[1].stencilLoadOp = at[0].loadOp;
        at[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        at[1].initialLayout = load ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                   : VK_IMAGE_LAYOUT_UNDEFINED;
        at[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        dr.attachment = 1; dr.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        sp.pDepthStencilAttachment = &dr;
        n = 2;
    }
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                       | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep.dstStageMask = dep.srcStageMask;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                        | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = dep.srcAccessMask | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT
                        | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    ri.attachmentCount = (uint32_t)n; ri.pAttachments = at;
    ri.subpassCount = 1; ri.pSubpasses = &sp;
    ri.dependencyCount = 1; ri.pDependencies = &dep;
    e = &c->rps[c->nrps];
    if (vkCreateRenderPass(c->dev, &ri, NULL, &e->rp) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    e->cf = cf; e->df = df; e->samples = samples;
    e->color_only = color_only; e->load = load;
    c->nrps++;
    return e->rp;
}

static VkRenderPass renderpass_for(VkrContext *c, VkFormat cf, VkFormat df,
                                   VkSampleCountFlagBits samples, int color_only, int load)
{
    VkRenderPass rp;

    pthread_mutex_lock(&c->rp_lock);
    rp = renderpass_for_locked(c, cf, df, samples, color_only, load);
    pthread_mutex_unlock(&c->rp_lock);
    return rp;
}

/* The framebuffer for a pass and its views, on first use. A target change
 * makes new views, so the oldest entry is the one to drop. */
static VkFramebuffer framebuffer_for(VkrContext *c, VkRenderPass rp, VkImageView color,
                                     VkImageView depth, int color_only, VkExtent2D ex)
{
    VkImageView at[2];
    VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    struct FbCache *e;
    int i, slot = -1;

    at[0] = color; at[1] = depth;
    for (i = 0; i < c->nfbs; i++) {
        e = &c->fbs[i];
        if (e->rp == rp && e->v[0] == color && (!color_only ? e->v[1] == depth : 1)
                && e->w == ex.width && e->h == ex.height) {
            e->last_use = ++c->fb_serial;
            return e->fb;
        }
    }
    if (c->nfbs < (int)(sizeof c->fbs / sizeof c->fbs[0]))
        slot = c->nfbs++;
    else {
        uint32_t oldest = c->fbs[0].last_use;

        slot = 0;
        for (i = 1; i < c->nfbs; i++)
            if (c->fbs[i].last_use < oldest) { oldest = c->fbs[i].last_use; slot = i; }
        vkDestroyFramebuffer(c->dev, c->fbs[slot].fb, NULL);
    }
    fi.renderPass = rp;
    fi.attachmentCount = color_only ? 1u : 2u;
    fi.pAttachments = at;
    fi.width = ex.width; fi.height = ex.height; fi.layers = 1;
    e = &c->fbs[slot];
    if (vkCreateFramebuffer(c->dev, &fi, NULL, &e->fb) != VK_SUCCESS) {
        memset(e, 0, sizeof *e);
        if (slot == c->nfbs - 1) c->nfbs--;
        return VK_NULL_HANDLE;
    }
    e->rp = rp; e->v[0] = color; e->v[1] = color_only ? VK_NULL_HANDLE : depth;
    e->w = ex.width; e->h = ex.height; e->last_use = ++c->fb_serial;
    return e->fb;
}

/* Begins a pass into a colour view (and the depth view, unless color_only):
 * the render pass path on a device without dynamic rendering, the same
 * attachments as a VkRenderingInfo on one with it. */
static int pass_begin(VkrContext *c, VkImageView color, VkImageView depth,
                      int color_only, int load, VkSampleCountFlagBits samples,
                      VkFormat df)
{
    VkRect2D area = {{0, 0}, {c->sw, c->sh}};

    if (c->legacy) {
        VkRenderPass rp = renderpass_for(c, VK_FORMAT_B8G8R8A8_UNORM,
                                         color_only ? VK_FORMAT_UNDEFINED : df,
                                         samples, color_only, load);
        VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        VkClearValue cv[2];

        if (!rp)
            return 0;
        bi.renderPass = rp;
        bi.framebuffer = framebuffer_for(c, rp, color, depth, color_only,
                                         (VkExtent2D){c->sw, c->sh});
        if (!bi.framebuffer)
            return 0;
        memset(cv, 0, sizeof cv);
        cv[0].color.float32[3] = 1.0f;
        cv[1].depthStencil.depth = 1.0f;
        bi.renderArea = area;
        bi.clearValueCount = color_only ? 1u : 2u;
        bi.pClearValues = cv;
        vkCmdBeginRenderPass(c->cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        return 1;
    }
    {
        VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        VkRenderingAttachmentInfo da = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO};

        ca.imageView = color; ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ca.clearValue.color.float32[3] = 1.0f;
        ri.renderArea = area; ri.layerCount = 1;
        ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
        if (!color_only) {
            da.imageView = depth;
            da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            da.loadOp = ca.loadOp;
            da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            da.clearValue.depthStencil.depth = 1.0f;
            ri.pDepthAttachment = &da;
            if (c->has_stencil)
                ri.pStencilAttachment = &da;
        }
        vkCmdBeginRendering(c->cmd, &ri);
        return 1;
    }
}

static void pass_end(VkrContext *c)
{
    if (c->legacy)
        vkCmdEndRenderPass(c->cmd);
    else
        vkCmdEndRendering(c->cmd);
}

/* On the render pass path a pipeline names the pass it will be used in, and
 * the formats that would have gone into VkPipelineRenderingCreateInfo become
 * the pass's attachments instead. */
static VkRenderPass pipeline_pass(VkrContext *c, VkFormat cf, VkFormat df,
                                  VkSampleCountFlagBits samples)
{
    if (!c->legacy)
        return VK_NULL_HANDLE;
    return renderpass_for(c, cf, df, samples, df == VK_FORMAT_UNDEFINED, 1);
}

static void begin_pass(VkrContext *c)
{
    VkViewport vp = {0, 0, (float)c->sw, (float)c->sh, 0.0f, 1.0f};
    if (c->in_pass) return;
    c->fr[c->cur].npass++;
    c->pass_n++;
    if (!pass_begin(c, c->color_view, c->depth_view, 0, c->color_valid,
                    c->samples, c->depth_fmt))
        return;
    vkCmdSetViewport(c->cmd, 0, 1, &vp);
    vkCmdSetScissor(c->cmd, 0, 1, &c->sc);
    c->in_pass = 1;
    c->color_valid = 1;
}

static void end_pass(VkrContext *c)
{
    if (c->in_pass) { pass_end(c); c->in_pass = 0; }
}

/* Draws and clears stay inside the NV2A clip rectangle; the target stays the
 * whole surface (a smaller clip must not recreate it mid-frame). */
static void apply_scissor(VkrContext *c)
{
    uint32_t x = c->gsc[0], y = c->gsc[1], w = c->gsc[2], h = c->gsc[3];
    if (x >= c->w || y >= c->h) { x = y = 0; w = h = 0; }
    if (x + w > c->w) w = c->w - x;
    if (y + h > c->h) h = c->h - y;
    if (c->scale != 1.0f || c->scale_x != 1.0f) {   /* guest pixels -> target pixels */
        /* Pillarbox: the guest frame is the 4:3 middle of the target. */
        float sx = c->squeeze_all > 0.5f ? c->scale : c->scale_x;
        float ox = c->squeeze_all > 0.5f ? ((float)c->sw - (float)c->w * c->scale) * 0.5f : 0.0f;
        uint32_t x1 = (uint32_t)(ox + (float)(x + w) * sx + 0.5f);
        uint32_t y1 = (uint32_t)((float)(y + h) * c->scale + 0.5f);
        x = (uint32_t)(ox + (float)x * sx + 0.5f);
        y = (uint32_t)((float)y * c->scale + 0.5f);
        if (x1 > c->sw) x1 = c->sw;
        if (y1 > c->sh) y1 = c->sh;
        w = x1 > x ? x1 - x : 0;
        h = y1 > y ? y1 - y : 0;
    }
    if (c->sc.offset.x == (int32_t)x && c->sc.offset.y == (int32_t)y
        && c->sc.extent.width == w && c->sc.extent.height == h)
        return;
    c->sc.offset.x = (int32_t)x; c->sc.offset.y = (int32_t)y;
    c->sc.extent.width = w; c->sc.extent.height = h;
    if (c->in_pass)
        vkCmdSetScissor(c->cmd, 0, 1, &c->sc);
}

void vkr_set_scissor(VkrContext *c, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    c->gsc[0] = x; c->gsc[1] = y; c->gsc[2] = w; c->gsc[3] = h;
    apply_scissor(c);
}

void vkr_clear(VkrContext *c, const float rgba[4], int clear_depth, float depth)
{
    VkClearAttachment ca[2];
    VkClearRect cr = {c->sc, 0, 1};
    uint32_t n = 1;
    if (c->frame_fresh && !c->in_pass && c->cur_off < 0 && c->color_valid
            && c->gsc[0] == 0 && c->gsc[1] == 0 && c->gsc[2] >= c->w && c->gsc[3] >= c->h) {
        /* The frame's first op is a full-target colour clear: begin its pass
         * with a clear (begin_pass load=0) instead of loading the last frame's
         * colour and depth only to overwrite them. */
        c->color_valid = 0;
    }
    c->frame_fresh = 0;
    if (!begin_cmd(c)) return;
    begin_pass(c);
    if (!c->in_pass) return;
    ca[0].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ca[0].colorAttachment = 0;
    memcpy(ca[0].clearValue.color.float32, rgba, 16);
    if (c->tags)
        ca[0].clearValue.color.float32[3] = 0.0f;   /* the rider tag: none */
    if (clear_depth) {
        ca[1].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT; ca[1].colorAttachment = 0;
        ca[1].clearValue.depthStencil.depth = depth; ca[1].clearValue.depthStencil.stencil = 0;
        n = 2;
    }
    vkCmdClearAttachments(c->cmd, n, ca, 1, &cr);
}

void vkr_clear_ds(VkrContext *c, int clear_depth, float depth, int clear_stencil, uint32_t stencil)
{
    VkClearAttachment ca = {0};
    VkClearRect cr = {c->sc, 0, 1};
    if (clear_depth)
        ca.aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if (clear_stencil && c->has_stencil)
        ca.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    if (!ca.aspectMask) return;
    if (!begin_cmd(c)) return;
    begin_pass(c);
    if (!c->in_pass) return;
    ca.clearValue.depthStencil.depth = depth;
    ca.clearValue.depthStencil.stencil = stencil;
    vkCmdClearAttachments(c->cmd, 1, &ca, 1, &cr);
}

/* ---- offscreen targets ---------------------------------------------------
 * A guest render target the title later samples as a texture (SSX 3's rider
 * shadow maps, 128x128), drawn on the GPU at `scale` times its size instead
 * of in software: vkr_offscreen_use(key) makes it the current target (draws,
 * clears and the scissor go there, in its guest pixels), vkr_offscreen_done
 * goes back to the main target, and vkr_offscreen_tex hands its image to a
 * draw that samples it. Nothing is written back to guest memory. */
static void off_to_read(VkrContext *c, struct VkrOff *o)
{
    if (!o->in_rt)
        return;
    barrier(c, o->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    o->in_rt = 0;
}

void vkr_offscreen_done(VkrContext *c)
{
    struct VkrOff *o;
    if (c->cur_off < 0)
        return;
    o = &c->off[c->cur_off];
    end_pass(c);
    o->valid = c->color_valid;
    off_to_read(c, o);
    c->color = c->main.color; c->depth = c->main.depth;
    c->color_view = c->main.color_view; c->depth_view = c->main.depth_view;
    c->w = c->main.w; c->h = c->main.h; c->sw = c->main.sw; c->sh = c->main.sh;
    c->scale = c->main.scale; c->scale_x = c->main.scale_x;
    c->squeeze2d = c->main.squeeze2d; c->squeeze_all = c->main.squeeze_all;
    c->zmax = c->main.zmax; c->sc = c->main.sc; memcpy(c->gsc, c->main.gsc, sizeof c->gsc);
    c->color_valid = c->main.color_valid; c->samples = c->main.samples;
    c->cur_off = -1;
}

int vkr_offscreen_use(VkrContext *c, uint32_t key, uint32_t w, uint32_t h, float scale, float zmax)
{
    struct VkrOff *o = NULL;
    int i;
    if (!c->color || !begin_cmd(c))
        return 0;
    for (i = 0; i < c->noff; i++)
        if (c->off[i].key == key && c->off[i].w == w && c->off[i].h == h)
            o = &c->off[i];
    if (c->cur_off >= 0 && o == &c->off[c->cur_off])
        return 1;
    c->pass_sw++;
    c->fr[c->cur].sw_mark = c->fr[c->cur].nq;
    {
        /* RECOMP_VKR_PASSLOG: which offscreen targets the switches went to */
        int k;
        for (k = 0; k < 6; k++) {
            if (c->plog_sws[k].n && c->plog_sws[k].w == w && c->plog_sws[k].h == h) break;
            if (!c->plog_sws[k].n) { c->plog_sws[k].w = w; c->plog_sws[k].h = h; break; }
        }
        if (k < 6 && c->plog_sws[k].w == w && c->plog_sws[k].h == h) c->plog_sws[k].n++;
    }
    vkr_offscreen_done(c);
    if (!o) {
        if (c->noff == 8)
            return 0;
        o = &c->off[c->noff];
        memset(o, 0, sizeof *o);
        o->key = key; o->w = w; o->h = h; o->scale = scale;
        o->sw = (uint32_t)((float)w * scale + 0.5f); o->sh = (uint32_t)((float)h * scale + 0.5f);
        end_pass(c);
        if (!make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                        VK_IMAGE_ASPECT_COLOR_BIT, &o->color, &o->color_mem, &o->color_view,
                        o->sw, o->sh)
            || !make_image(c, c->depth_fmt, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                           ds_aspect(c), &o->depth, &o->depth_mem, &o->depth_view, o->sw, o->sh))
            return 0;
        o->tex = (VkrTex *)calloc(1, sizeof *o->tex);
        o->tex->img = o->color; o->tex->view = o->color_view;
        o->tex->w = o->sw; o->tex->h = o->sh; o->tex->key = 0x0FF5C0000000000ull | key;
        barrier(c, o->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        barrier(c, o->depth, ds_aspect(c), VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        fprintf(stderr, "[VKR] offscreen target %08X %ux%u on the GPU at %ux%u\n", key, w, h, o->sw, o->sh);
        c->noff++;
    }
    end_pass(c);
    c->main.color = c->color; c->main.depth = c->depth;
    c->main.color_view = c->color_view; c->main.depth_view = c->depth_view;
    c->main.w = c->w; c->main.h = c->h; c->main.sw = c->sw; c->main.sh = c->sh;
    c->main.scale = c->scale; c->main.scale_x = c->scale_x;
    c->main.squeeze2d = c->squeeze2d; c->main.squeeze_all = c->squeeze_all;
    c->main.zmax = c->zmax; c->main.sc = c->sc; memcpy(c->main.gsc, c->gsc, sizeof c->gsc);
    c->main.color_valid = c->color_valid; c->main.samples = c->samples;
    barrier(c, o->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    o->in_rt = 1;
    c->color = o->color; c->depth = o->depth;
    c->color_view = o->color_view; c->depth_view = o->depth_view;
    c->w = o->w; c->h = o->h; c->sw = o->sw; c->sh = o->sh;
    c->scale = c->scale_x = o->scale;
    c->squeeze2d = 1.0f; c->squeeze_all = 0.0f;
    if (zmax > 0.0f)
        c->zmax = zmax;
    c->color_valid = o->valid;
    c->samples = VK_SAMPLE_COUNT_1_BIT;
    c->cur_off = (int)(o - c->off);
    c->sc.offset.x = c->sc.offset.y = 0; c->sc.extent.width = o->sw; c->sc.extent.height = o->sh;
    c->gsc[0] = c->gsc[1] = 0; c->gsc[2] = w; c->gsc[3] = h;
    return 1;
}

/* 1 and its guest size if key is an offscreen target already. */
int vkr_offscreen_size(VkrContext *c, uint32_t key, uint32_t *w, uint32_t *h)
{
    int i;
    for (i = 0; i < c->noff; i++)
        if (c->off[i].key == key) {
            *w = c->off[i].w; *h = c->off[i].h;
            return 1;
        }
    return 0;
}

VkrTex *vkr_offscreen_tex(VkrContext *c, uint32_t key)
{
    int i;
    for (i = 0; i < c->noff; i++)
        if (c->off[i].key == key && c->off[i].valid) {
            if (c->cur_off == i)
                return NULL;            /* sampling the target being drawn: not supported */
            return c->off[i].tex;
        }
    return NULL;
}

VkrTex *vkr_tex_find(VkrContext *c, uint64_t key)
{
    uint32_t h;
    if (!c->hcap)
        return NULL;
    for (h = tex_slot(key, c->hcap); c->hidx[h] >= 0; h = (h + 1) & (c->hcap - 1)) {
        VkrTex *t = c->texs[c->hidx[h]];
        if (t->key == key) {
            t->last_use = c->flip_serial;
            return t;
        }
    }
    return NULL;
}

/* Into texs and the key index. */
static void tex_index_add(VkrContext *c, VkrTex *t)
{
    if (c->ntexs == c->captexs) {
        c->captexs = c->captexs ? c->captexs * 2 : 256;
        c->texs = (VkrTex **)realloc(c->texs, c->captexs * sizeof *c->texs);
    }
    c->texs[c->ntexs++] = t;
    if (c->ntexs * 2 + 2 > c->hcap)
        tex_rehash(c);
    else {
        uint32_t h = tex_slot(t->key, c->hcap);
        while (c->hidx[h] >= 0)
            h = (h + 1) & (c->hcap - 1);
        c->hidx[h] = (int32_t)(c->ntexs - 1);
    }
}

/* New contents for an existing texture of the same size (a render target
 * the title redraws every frame: its shadow maps). Draws recorded before
 * this still read the old contents -- the copy is ordered after them. */
int vkr_tex_update(VkrContext *c, VkrTex *t, uint64_t key, const uint32_t *pixels)
{
    VkBufferImageCopy cp = {0};
    uint32_t off, bytes = t->w * t->h * 4;
    if (!buf_room(c, bytes) || !begin_cmd(c))
        return 0;
    off = (c->buf_used + 15) & ~15u;
    end_pass(c);
    memcpy(c->buf_map + off, pixels, bytes);
    c->up_tex += off + bytes - c->buf_used;
    c->buf_used = off + bytes;
    barrier(c, t->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    cp.bufferOffset = off;
    cp.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cp.imageSubresource.layerCount = 1;
    cp.imageExtent.width = t->w; cp.imageExtent.height = t->h; cp.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(c->cmd, c->buf, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier(c, t->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    t->last_use = c->flip_serial;
    if (t->key != key) {
        t->key = key;
        tex_rehash(c);                  /* the index is by key */
    }
    return 1;
}

VkrTex *vkr_tex_create(VkrContext *c, uint64_t key, uint32_t w, uint32_t h,
                       const uint32_t *pixels)
{
    g_vkr_tex_made++;
    return vkr_tex_create_ex(c, key, w, h, pixels, 0);
}

/* mips: also build the mip chain on the GPU (linear blits, level by level).
 * The backend decodes only a texture's base level, and without smaller
 * levels distant surfaces shimmer and anisotropic filtering has nothing to
 * blend. Not for textures later rewritten with vkr_tex_update. Off with
 * RECOMP_TEX_MIPS=0. */
/* RECOMP_VKR_STATS: time in vkAllocateMemory for textures (vkr_backend.c's
 * [VKRSTAT] line takes and clears it once a second; PR #24/#26). */
double g_vkr_alloc_ms;
unsigned g_vkr_allocs;

VkrTex *vkr_tex_create_ex(VkrContext *c, uint64_t key, uint32_t w, uint32_t h,
                          const uint32_t *pixels, int mips)
{
    VkrTex *t = (VkrTex *)calloc(1, sizeof *t);
    uint32_t levels = 1, l;
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkBufferImageCopy cp = {0};
    uint32_t off, bytes = w * h * 4;
    int m;

    if (!t || !w || !h || !buf_room(c, bytes)) { free(t); return NULL; }
    off = (c->buf_used + 15) & ~15u;
    if (c->tex_mips < 0) {
        const char *e = getenv("RECOMP_TEX_MIPS");
        c->tex_mips = !(e && *e == '0');
    }
    if (mips && c->tex_mips)
        for (l = w > h ? w : h; l > 1; l >>= 1)
            levels++;
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_B8G8R8A8_UNORM;
    ii.extent.width = w; ii.extent.height = h; ii.extent.depth = 1;
    ii.mipLevels = levels; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
             | (levels > 1 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(c->dev, &ii, NULL, &t->img) != VK_SUCCESS) { free(t); return NULL; }
    vkGetImageMemoryRequirements(c->dev, t->img, &mr);
    m = find_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)(m < 0 ? 0 : m);
    {
        double a0 = vkr_now_ms();
        VkResult ar = vkAllocateMemory(c->dev, &ai, NULL, &t->mem);
        g_vkr_alloc_ms += vkr_now_ms() - a0;
        g_vkr_allocs++;
        if (ar != VK_SUCCESS) {
            vkDestroyImage(c->dev, t->img, NULL); free(t); return NULL;
        }
    }
    vkBindImageMemory(c->dev, t->img, t->mem, 0);
    vi.image = t->img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = ii.format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = levels; vi.subresourceRange.layerCount = 1;
    vkCreateImageView(c->dev, &vi, NULL, &t->view);
    t->key = key; t->w = w; t->h = h;

    if (!begin_cmd(c)) return NULL;
    end_pass(c);                         /* copies are not allowed inside a pass */
    memcpy(c->buf_map + off, pixels, bytes);
    c->up_tex += off + bytes - c->buf_used;
    c->buf_used = off + bytes;
    barrier_mips(c, t->img, 0, levels, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT);
    cp.bufferOffset = off;
    cp.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cp.imageSubresource.layerCount = 1;
    cp.imageExtent.width = w; cp.imageExtent.height = h; cp.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(c->cmd, c->buf, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    {
        int32_t mw = (int32_t)w, mh = (int32_t)h;
        for (l = 1; l < levels; l++) {
            VkImageBlit bl = {0};
            barrier_mips(c, t->img, l - 1, 1,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            bl.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bl.srcSubresource.layerCount = 1;
            bl.srcSubresource.mipLevel = l - 1;
            bl.dstSubresource = bl.srcSubresource; bl.dstSubresource.mipLevel = l;
            bl.srcOffsets[1].x = mw; bl.srcOffsets[1].y = mh; bl.srcOffsets[1].z = 1;
            mw = mw > 1 ? mw / 2 : 1; mh = mh > 1 ? mh / 2 : 1;
            bl.dstOffsets[1].x = mw; bl.dstOffsets[1].y = mh; bl.dstOffsets[1].z = 1;
            vkCmdBlitImage(c->cmd, t->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
        }
        if (levels > 1)
            barrier_mips(c, t->img, 0, levels - 1,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    barrier_mips(c, t->img, levels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    t->last_use = c->flip_serial;
    if (levels > 1)
        bytes += bytes / 3;              /* the chain: a third more */
    c->tex_bytes += bytes;
    t->bytes = bytes;
    tex_index_add(c, t);
    return t;
}

int vkr_has_bc7(VkrContext *c)
{
    if (c->bc7 < 0) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(c->phys, VK_FORMAT_BC7_UNORM_BLOCK, &fp);
        c->bc7 = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
        if (!c->bc7)
            fprintf(stderr, "[VKR] this GPU cannot sample BC7: no HD textures\n");
    }
    return c->bc7;
}

/* A BC7 texture with its mip chain (HD replacements, vkr_hdtex.c): data
 * holds the levels one after another, as in a DDS file. NULL when the
 * device cannot sample BC7 or the frame's staging buffer has no room left
 * (the caller tries again on a later frame). */
uint32_t vkr_tex_flags(const VkrTex *t)
{
    return t ? t->flags : 0;
}

VkrTex *vkr_tex_create_bc7(VkrContext *c, uint64_t key, uint32_t w, uint32_t h,
                           uint32_t mips, const void *data, size_t size, uint32_t flags)
{
    VkrTex *t;
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkBufferImageCopy cp[16];
    uint32_t off, l, lw, lh;
    size_t pos = 0;
    int m;

    /* HD replacements keep VKR_DRAW_RESERVE free for the frame's draws and
     * wait for the next frame when they do not fit (no mid-frame submit). */
    if (!vkr_has_bc7(c) || !w || !h || !mips || mips > 16
        || ((c->buf_used + 15) & ~15u) + size > VKR_BUF_BYTES - VKR_DRAW_RESERVE)
        return NULL;
    off = (c->buf_used + 15) & ~15u;
    for (l = 0, lw = w, lh = h; l < mips; l++) {       /* the levels fit in data */
        pos += (size_t)((lw + 3) / 4) * ((lh + 3) / 4) * 16;
        lw = lw > 1 ? lw / 2 : 1; lh = lh > 1 ? lh / 2 : 1;
    }
    if (pos > size || !(t = (VkrTex *)calloc(1, sizeof *t)))
        return NULL;
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_BC7_UNORM_BLOCK;
    ii.extent.width = w; ii.extent.height = h; ii.extent.depth = 1;
    ii.mipLevels = mips; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(c->dev, &ii, NULL, &t->img) != VK_SUCCESS) { free(t); return NULL; }
    vkGetImageMemoryRequirements(c->dev, t->img, &mr);
    m = find_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)(m < 0 ? 0 : m);
    if (vkAllocateMemory(c->dev, &ai, NULL, &t->mem) != VK_SUCCESS) {
        vkDestroyImage(c->dev, t->img, NULL); free(t); return NULL;
    }
    vkBindImageMemory(c->dev, t->img, t->mem, 0);
    vi.image = t->img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = ii.format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = mips; vi.subresourceRange.layerCount = 1;
    vkCreateImageView(c->dev, &vi, NULL, &t->view);
    t->key = key; t->w = w; t->h = h; t->bytes = pos; t->flags = flags;

    if (!begin_cmd(c)) { tex_free_one(c, t); return NULL; }
    end_pass(c);
    memcpy(c->buf_map + off, data, pos);
    c->up_hd += off + (uint32_t)pos - c->buf_used;
    c->buf_used = off + (uint32_t)pos;
    memset(cp, 0, sizeof cp);
    for (l = 0, lw = w, lh = h, pos = 0; l < mips; l++) {
        cp[l].bufferOffset = off + pos;
        cp[l].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        cp[l].imageSubresource.mipLevel = l;
        cp[l].imageSubresource.layerCount = 1;
        cp[l].imageExtent.width = lw; cp[l].imageExtent.height = lh; cp[l].imageExtent.depth = 1;
        pos += (size_t)((lw + 3) / 4) * ((lh + 3) / 4) * 16;
        lw = lw > 1 ? lw / 2 : 1; lh = lh > 1 ? lh / 2 : 1;
    }
    barrier_mips(c, t->img, 0, mips, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(c->cmd, c->buf, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mips, cp);
    barrier_mips(c, t->img, 0, mips, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    t->last_use = c->flip_serial;
    c->tex_bytes += t->bytes;
    tex_index_add(c, t);
    return t;
}

/* NV2A stencil state -> dynamic Vulkan stencil state (both faces). */
static VkStencilOp stencil_op(uint32_t gl)
{
    switch (gl) {
    case 0x0000: return VK_STENCIL_OP_ZERO;
    case 0x1E01: return VK_STENCIL_OP_REPLACE;
    case 0x1E02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case 0x1E03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case 0x150A: return VK_STENCIL_OP_INVERT;
    case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default:     return VK_STENCIL_OP_KEEP;
    }
}

static void set_stencil(VkrContext *c, const VkrDrawState *st)
{
    VkStencilFaceFlags f = VK_STENCIL_FACE_FRONT_AND_BACK;
    int on = c->has_stencil && st->stencil_test;

    /* Enable and op are 1.3/EXT dynamic state; baked into the pipeline when the
     * driver has neither. The masks and the reference are core 1.0. */
    if (c->eds) {
        vkCmdSetStencilTestEnable(c->cmd, on ? VK_TRUE : VK_FALSE);
        if (c->has_stencil)
            vkCmdSetStencilOp(c->cmd, f, stencil_op(st->stencil_fail), stencil_op(st->stencil_zpass),
                              stencil_op(st->stencil_zfail),
                              st->stencil_func >= 0x200 && st->stencil_func <= 0x207
                                  ? (VkCompareOp)(st->stencil_func - 0x200) : VK_COMPARE_OP_ALWAYS);
    }
    if (!c->has_stencil)
        return;
    vkCmdSetStencilCompareMask(c->cmd, f, st->stencil_read_mask);
    vkCmdSetStencilWriteMask(c->cmd, f, on ? st->stencil_write_mask : 0);
    vkCmdSetStencilReference(c->cmd, f, st->stencil_ref);
}

int vkr_draw(VkrContext *c, const VkrVertex *v, uint32_t nverts,
             const uint32_t *idx, uint32_t nidx, const VkrDrawState *st)
{
    uint32_t vb, ib, ub, end, k;
    VkDeviceSize off;
    VkPipeline pipe;
    float pcv[8];
    uint32_t pcf[5];
    VkDescriptorImageInfo di[4];
    VkDescriptorBufferInfo bi;
    VkWriteDescriptorSet w[2];

    pipe = get_pipeline(c, st, 0, 0);
    if (!pipe) return 0;
    if (!c->white) {
        static const uint32_t white = 0xFFFFFFFFu;
        c->white = vkr_tex_create(c, 0x77686974ull, 1, 1, &white);
        if (!c->white) return 0;
    }
    buf_room(c, (size_t)nverts * sizeof *v + (size_t)nidx * 4 + sizeof st->u + 512);
    c->frame_fresh = 0;
    if (!begin_cmd(c)) return 0;
    begin_pass(c);
    if (!c->in_pass) return 0;
    vb = (c->buf_used + 15) & ~15u;
    ib = vb + nverts * (uint32_t)sizeof *v;
    ub = (ib + nidx * 4 + 255) & ~255u;
    end = ub + (uint32_t)sizeof st->u;
    if (end > VKR_BUF_BYTES) {
        up_full(c, end - c->buf_used);
        return 0;
    }
    off = vb;
    memcpy(c->buf_map + vb, v, nverts * sizeof *v);
    memcpy(c->buf_map + ib, idx, nidx * 4);
    memcpy(c->buf_map + ub, &st->u, sizeof st->u);
    c->up_draw += end - c->buf_used;
    c->buf_used = end;

    vkCmdBindPipeline(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    pcv[0] = 1.0f / (float)c->w; pcv[1] = 1.0f / (float)c->h;
    pcv[2] = 1.0f / c->zmax;
    pcv[3] = st->u.fog_enable ? st->u.fog_param[2] : 0.0f;
    pcv[4] = st->u.fog_param[0]; pcv[5] = st->u.fog_param[1];
    pcv[6] = st->point_size * c->scale; pcv[7] = st->point_params ? c->scale : 0.0f;
    vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 32, pcv);
    {
        float sq[4] = {c->squeeze2d, c->squeeze_all, c->squeeze_all > 0.5f ? 0.0f : st->hud_shift,
                       st->keep_edges ? 1.0f : 0.0f};
        vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_VERTEX_BIT, 48, 16, sq);
    }
    pcf[0] = st->alpha_func; pcf[1] = st->alpha_ref;
    {
        /* W-buffering: depth is the interpolated clip w in depth-buffer
         * units, scaled into 0..1 like z. */
        float ws = st->w_buffer ? 1.0f / c->zmax : 0.0f;
        memcpy(&pcf[2], &ws, 4);
    }
    /* bit 0: point sprite; bits 8+: MSAA samples (alpha-test coverage) */
    pcf[3] = (uint32_t)(st->topology == VKR_TOPO_POINTS && st->point_sprite)
           | (uint32_t)(st->clip2d != 0) << 1 | (uint32_t)c->samples << 8;
    pcf[4] = (uint32_t)st->rider;
    vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 20, pcf);

    for (k = 0; k < 4; k++) {
        VkrTex *t = st->tex[k] ? st->tex[k] : c->white;
        di[k].sampler = get_sampler(c, st->addr_u[k], st->addr_v[k], st->linear[k]);
        di[k].imageView = t->view;
        di[k].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    bi.buffer = c->buf; bi.offset = ub; bi.range = sizeof st->u;
    memset(w, 0, sizeof w);
    w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstBinding = 0; w[0].descriptorCount = 4;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = di;
    w[1].dstBinding = 4; w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w[1].pBufferInfo = &bi;
    if (c->push_desc) {
        vkCmdPushDescriptorSet(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->layout, 0, 2, w);
    } else {
        VkDescriptorBufferInfo whole = {c->buf, 0, VK_WHOLE_SIZE};
        VkDescriptorSet s = dset_get(c, di, &bi, &whole);

        if (!s) return 0;
        vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->layout, 0,
                                1, &s, 1, &ub);
    }

    if (c->eds) {
        vkCmdSetDepthTestEnable(c->cmd, st->depth_test ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthWriteEnable(c->cmd, st->depth_write ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthCompareOp(c->cmd, st->depth_func >= 0x200 && st->depth_func <= 0x207
                                           ? (VkCompareOp)(st->depth_func - 0x200)
                                           : VK_COMPARE_OP_LESS_OR_EQUAL);
    }
    set_stencil(c, st);
    vkCmdSetBlendConstants(c->cmd, st->blend_color);
    vkCmdBindVertexBuffers(c->cmd, 0, 1, &c->buf, &off);
    vkCmdBindIndexBuffer(c->cmd, c->buf, ib, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(c->cmd, nidx, 1, 0, 0, 0);
    prof_mark(c, st, nidx, 0);
    return 1;
}

/* The same draw with the vertex program run on the GPU (xbox_vsh.vert): in is
 * nverts x nin float4 inputs; prog is nins x 8 words (nv2a_vsh_export);
 * consts the 192 constants. The program and constants are uploaded once per
 * recording while they stay the same. */
int vkr_draw_vsh(VkrContext *c, const float *in, uint32_t nverts, uint32_t nin,
                 const uint32_t *prog, uint32_t nins, uint32_t prog_hash,
                 const float (*consts)[4], const uint32_t *idx, uint32_t nidx,
                 const VkrDrawState *st)
{
    uint32_t vb, ib, ub, end, k, po, co, pword;
    uint32_t in_bytes = nverts * (nin ? nin : 1) * 16, prog_bytes = nins * 32;
    VkPipeline pipe;
    float pcv[8];
    uint32_t pcu[4], pcf[5];
    VkDescriptorImageInfo di[4];
    VkDescriptorBufferInfo bi, sb;
    VkWriteDescriptorSet w[3];

    pword = vsh_jit_module(c, prog, nins, prog_hash);
    pipe = get_pipeline(c, st, 1, pword);
    if (!pipe) return 0;
    if (!c->white) {
        static const uint32_t white = 0xFFFFFFFFu;
        c->white = vkr_tex_create(c, 0x77686974ull, 1, 1, &white);
        if (!c->white) return 0;
    }
    {
        int blend = c->hf_t > 0.0f && c->hf_prev_in_p && c->hf_prev_const_p;
        buf_room(c, (size_t)in_bytes * (blend ? 2 : 1) + (size_t)nidx * 4 + prog_bytes
                    + sizeof c->vsh_consts * (blend ? 2 : 1) + sizeof st->u + 544);
    }
    c->frame_fresh = 0;
    if (!begin_cmd(c)) return 0;
    begin_pass(c);
    if (!c->in_pass) return 0;
    if (c->vsh_serial != c->upload_serial) {
        c->vsh_serial = c->upload_serial;
        c->vsh_const_off = c->vsh_prog_off = 0xFFFFFFFFu;
    }
    end = (c->buf_used + 15) & ~15u;
    co = c->vsh_const_off;
    if (co == 0xFFFFFFFFu || memcmp(c->vsh_consts, consts, sizeof c->vsh_consts)) {
        co = end;
        end += (uint32_t)sizeof c->vsh_consts;
    }
    po = c->vsh_prog_off;
    if (po == 0xFFFFFFFFu || c->vsh_prog_hash != prog_hash || c->vsh_prog_n != nins) {
        po = end;
        end += prog_bytes;
    }
    vb = end;
    ib = vb + in_bytes;
    ub = (ib + nidx * 4 + 255) & ~255u;
    end = ub + (uint32_t)sizeof st->u;
    c->hf_prev_in = c->hf_prev_const = 0;
    if (c->hf_t > 0.0f && c->hf_prev_in_p && c->hf_prev_const_p) {
        /* High frame rates: the previous frame's inputs and constants next
         * to this draw's; the shader blends them by hf_t. */
        uint32_t pi = (end + 15) & ~15u, pk;
        int reuse = c->hf_pk_serial == c->upload_serial && c->hf_pk_off
                    && !memcmp(c->hf_pk_cache, c->hf_prev_const_p, sizeof c->hf_pk_cache);
        end = pi + in_bytes;
        pk = reuse ? c->hf_pk_off : end;           /* the previous constants: shared by draws in a row */
        if (!reuse)
            end = pk + (uint32_t)sizeof c->vsh_consts;
        if (end <= VKR_BUF_BYTES) {
            memcpy(c->buf_map + pi, c->hf_prev_in_p, in_bytes);
            if (!reuse) {
                memcpy(c->buf_map + pk, c->hf_prev_const_p, sizeof c->vsh_consts);
                memcpy(c->hf_pk_cache, c->hf_prev_const_p, sizeof c->hf_pk_cache);
                c->hf_pk_off = pk;
                c->hf_pk_serial = c->upload_serial;
            }
            c->hf_prev_in = pi / 16;
            c->hf_prev_const = pk / 16;
        }
    }
    if (end > VKR_BUF_BYTES) {
        up_full(c, end - c->buf_used);
        return 0;
    }
    if (co != c->vsh_const_off) {
        memcpy(c->buf_map + co, consts, sizeof c->vsh_consts);
        memcpy(c->vsh_consts, consts, sizeof c->vsh_consts);
        c->vsh_const_off = co;
    }
    if (po != c->vsh_prog_off) {
        memcpy(c->buf_map + po, prog, prog_bytes);
        c->vsh_prog_off = po;
        c->vsh_prog_hash = prog_hash;
        c->vsh_prog_n = nins;
    }
    memcpy(c->buf_map + vb, in, in_bytes);
    memcpy(c->buf_map + ib, idx, nidx * 4);
    memcpy(c->buf_map + ub, &st->u, sizeof st->u);
    c->up_draw += end - c->buf_used;
    c->buf_used = end;

    vkCmdBindPipeline(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    pcv[0] = 1.0f / (float)c->w; pcv[1] = 1.0f / (float)c->h;
    pcv[2] = 1.0f / c->zmax;
    pcv[3] = st->u.fog_enable ? st->u.fog_param[2] : 0.0f;
    pcv[4] = st->u.fog_param[0]; pcv[5] = st->u.fog_param[1];
    pcv[6] = st->point_size * c->scale; pcv[7] = st->point_params ? c->scale : 0.0f;
    vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 32, pcv);
    {
        float sq[4] = {c->squeeze2d, c->squeeze_all, c->squeeze_all > 0.5f ? 0.0f : st->hud_shift,
                       st->keep_edges ? 1.0f : 0.0f};
        vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_VERTEX_BIT, 48, 16, sq);
    }
    pcu[0] = vb / 16; pcu[1] = nin ? nin : 1; pcu[2] = po / 16; pcu[3] = co / 16;
    vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_VERTEX_BIT, 32, 16, pcu);
    {
        uint32_t hf[3];
        float t = c->hf_prev_in ? c->hf_t : 0.0f;    /* no previous data: unblended */
        hf[0] = c->hf_prev_in; hf[1] = c->hf_prev_const;
        memcpy(&hf[2], &t, 4);
        vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_VERTEX_BIT, 84, 12, hf);
    }
    pcf[0] = st->alpha_func; pcf[1] = st->alpha_ref;
    {
        float ws = st->w_buffer ? 1.0f / c->zmax : 0.0f;
        memcpy(&pcf[2], &ws, 4);
    }
    /* bit 0: point sprite; bits 8+: MSAA samples (alpha-test coverage) */
    pcf[3] = (uint32_t)(st->topology == VKR_TOPO_POINTS && st->point_sprite)
           | (uint32_t)(st->clip2d != 0) << 1 | (uint32_t)c->samples << 8;
    pcf[4] = (uint32_t)st->rider;
    vkCmdPushConstants(c->cmd, c->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 20, pcf);

    for (k = 0; k < 4; k++) {
        VkrTex *t = st->tex[k] ? st->tex[k] : c->white;
        di[k].sampler = get_sampler(c, st->addr_u[k], st->addr_v[k], st->linear[k]);
        di[k].imageView = t->view;
        di[k].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    bi.buffer = c->buf; bi.offset = ub; bi.range = sizeof st->u;
    sb.buffer = c->buf; sb.offset = 0; sb.range = VK_WHOLE_SIZE;
    memset(w, 0, sizeof w);
    w[0].sType = w[1].sType = w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstBinding = 0; w[0].descriptorCount = 4;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = di;
    w[1].dstBinding = 4; w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w[1].pBufferInfo = &bi;
    w[2].dstBinding = 5; w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[2].pBufferInfo = &sb;
    if (c->push_desc) {
        vkCmdPushDescriptorSet(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->layout, 0, 3, w);
    } else {
        VkDescriptorSet s = dset_get(c, di, &bi, &sb);

        if (!s) return 0;
        vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->layout, 0,
                                1, &s, 1, &ub);
    }

    if (c->eds) {
        vkCmdSetDepthTestEnable(c->cmd, st->depth_test ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthWriteEnable(c->cmd, st->depth_write ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthCompareOp(c->cmd, st->depth_func >= 0x200 && st->depth_func <= 0x207
                                           ? (VkCompareOp)(st->depth_func - 0x200)
                                           : VK_COMPARE_OP_LESS_OR_EQUAL);
    }
    set_stencil(c, st);
    vkCmdSetBlendConstants(c->cmd, st->blend_color);
    vkCmdBindIndexBuffer(c->cmd, c->buf, ib, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(c->cmd, nidx, 1, 0, 0, 0);
    prof_mark(c, st, nidx, 1);
    return 1;
}

/* Widescreen target: 1 = pillarbox (narrow every vertex to the 4:3 middle),
 * 0 = widescreen (only 2D ones). */
void vkr_set_pillarbox(VkrContext *c, int on)
{
    float v = on && c->squeeze2d != 1.0f ? 1.0f : 0.0f;
    if (v != c->squeeze_all) {
        c->squeeze_all = v;
        apply_scissor(c);
    }
}

/* The target's shape (width / height): wider than 4:3 widens the target
 * and narrows 2D back to 4:3; anything else is the plain 4:3 target. Takes
 * effect at the next vkr_set_target. */
void vkr_set_aspect(VkrContext *c, float aspect)
{
    c->scale_x = c->scale;
    c->squeeze2d = 1.0f;
    if (aspect > 4.0f / 3.0f + 0.01f) {
        float f = aspect * 0.75f;
        c->scale_x = c->scale * f;
        c->squeeze2d = 1.0f / f;
    }
}

/* ---- settings changed while running (the in-game settings menu) ----------
 * Called on the render thread between frames; a 1 return means the target
 * has to be rebuilt (vkr_set_target) before the next draw. */

/* Internal resolution as a frame height (480 = the guest's own). */
uint32_t vkr_render_height(VkrContext *c)
{
    return c ? (uint32_t)(480.0f * c->scale + 0.5f) : 0;
}

int vkr_live_height(VkrContext *c, uint32_t height)
{
    float s = height >= 240 ? (float)height / 480.0f : 1.0f, f;
    if (s < 1.0f) s = 1.0f;
    if (s > 8.0f) s = 8.0f;
    if (s == c->scale)
        return 0;
    f = c->scale > 0.0f ? c->scale_x / c->scale : 1.0f;   /* the widescreen factor stays */
    c->scale = s;
    c->scale_x = s * f;
    fprintf(stderr, "[VKR] live: internal resolution x%.2f (%u lines)\n", s, (unsigned)(480.0f * s));
    return 1;
}

/* MSAA 0/1 (off), 2, 4 or 8, at most what the device allows. */
int vkr_live_msaa(VkrContext *c, int n)
{
    VkSampleCountFlagBits want = VK_SAMPLE_COUNT_1_BIT;
    for (int k = 8; k > 1; k >>= 1)
        if (n >= k && (c->samples_ok & (VkSampleCountFlags)k)) {
            want = (VkSampleCountFlagBits)k;
            break;
        }
    if (want == c->samples)
        return 0;
    c->samples = want;                  /* pipelines are keyed by it */
    fprintf(stderr, "[VKR] live: MSAA %ux\n", (unsigned)want);
    return 1;
}

/* Anisotropic filtering, 0/1 = off; new samplers from the next draw. */
void vkr_live_aniso(VkrContext *c, float v)
{
    float a = v > 1.0f && c->aniso_max > 1.0f ? (v < c->aniso_max ? v : c->aniso_max) : 0.0f;
    if (a != c->aniso) {
        c->aniso = a;
        fprintf(stderr, "[VKR] live: anisotropic filtering %s (%.0fx)\n", a > 1.0f ? "on" : "off",
                a > 1.0f ? a : 1.0f);
    }
}

/* Motion blur strength, 0 = off. The pass is built the first time. */
int vkr_live_mblur(VkrContext *c, float strength)
{
    int was = c->scene;
    if (strength > 0.0f && !c->sc_pipe && !make_scene(c))
        return 0;
    c->sc_p[0] = strength;
    /* the scene pass also carries Ink & Color (RECOMP_INK) */
    c->scene = (strength > 0.0f || c->ink_p[3] > 0.0f) && c->sc_pipe;
    c->tags = c->scene && c->dual_src;
    fprintf(stderr, "[VKR] live: motion blur %s\n", strength > 0.0f ? "on" : "off");
    return c->scene != was;             /* its image comes with the target */
}

/* The CRT shader on or off. Built the first time. */
int vkr_live_crt(VkrContext *c, int on)
{
    if (on && !c->crt_pipe && !make_crt(c))
        return 0;
    if ((on != 0) == (c->crt != 0))
        return 0;
    c->crt = on != 0;
    fprintf(stderr, "[VKR] live: CRT %s\n", c->crt ? "on" : "off");
    return 1;
}

uint32_t vkr_width(const VkrContext *c) { return c->w; }
uint32_t vkr_height(const VkrContext *c) { return c->h; }

/* At a flip, c->color in TRANSFER_SRC: crt_in = c->color with mips, then
 * crt.frag into crt_out, left in TRANSFER_SRC for the read-back. */
static void crt_pass(VkrContext *c, VkImage src)
{
    VkImageCopy ic = {0};

    VkDescriptorImageInfo dii = {c->crt_samp, c->crt_in_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    VkViewport vp;
    VkRect2D sc = {{0, 0}, {c->sw, c->sh}};
    struct { float rect[4], tsize[2], curv, scan, mask, vig, ab, glow, bright, time,
             mpitch, lines, flicker, noise; } pc;
    int32_t mw = (int32_t)c->sw, mh = (int32_t)c->sh;
    uint32_t i;
    int ok;

    barrier_mips(c, c->crt_in, 0, c->crt_levels,
                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    ic.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ic.srcSubresource.layerCount = 1;
    ic.dstSubresource = ic.srcSubresource;
    ic.extent.width = c->sw; ic.extent.height = c->sh; ic.extent.depth = 1;
    vkCmdCopyImage(c->cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   c->crt_in, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
    for (i = 1; i < c->crt_levels; i++) {
        VkImageBlit bl = {0};
        barrier_mips(c, c->crt_in, i - 1, 1,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        bl.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bl.srcSubresource.layerCount = 1;
        bl.srcSubresource.mipLevel = i - 1;
        bl.dstSubresource = bl.srcSubresource; bl.dstSubresource.mipLevel = i;
        bl.srcOffsets[1].x = mw; bl.srcOffsets[1].y = mh; bl.srcOffsets[1].z = 1;
        mw = mw > 1 ? mw / 2 : 1; mh = mh > 1 ? mh / 2 : 1;
        bl.dstOffsets[1].x = mw; bl.dstOffsets[1].y = mh; bl.dstOffsets[1].z = 1;
        vkCmdBlitImage(c->cmd, c->crt_in, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       c->crt_in, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
    }
    barrier_mips(c, c->crt_in, c->crt_levels - 1, 1,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier_mips(c, c->crt_in, 0, c->crt_levels,
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    barrier(c, c->crt_out, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    /* The picture: the 4:3 middle when pillarboxed, else the whole target. */
    pc.rect[2] = c->squeeze_all > 0.5f ? (float)c->w * c->scale : (float)c->sw;
    pc.rect[3] = (float)c->sh;
    pc.rect[0] = ((float)c->sw - pc.rect[2]) * 0.5f;
    pc.rect[1] = 0.0f;
    pc.tsize[0] = (float)c->sw; pc.tsize[1] = (float)c->sh;
    pc.curv = c->crt_p[0];
    pc.scan = c->crt_p[1]; pc.mask = c->crt_p[2]; pc.vig = c->crt_p[3];
    pc.ab = c->crt_p[4]; pc.glow = c->crt_p[5]; pc.bright = c->crt_p[6];
    pc.time = (float)(vkr_now_ms() * 1e-3);
    /* One RGB triad per guest pixel (auto), at least 3 target pixels: a
     * slot under one pixel wide only aliases. */
    pc.mpitch = c->crt_p[7] > 0.0f ? c->crt_p[7] : pc.rect[2] / (float)c->w;
    if (pc.mpitch < 3.0f) pc.mpitch = 3.0f;
    pc.lines = (float)c->h;          /* the guest's scanlines */
    pc.flicker = c->crt_p[8]; pc.noise = c->crt_p[9];

    if (!pass_begin(c, c->crt_out_view, VK_NULL_HANDLE, 1, 0,
                    VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_UNDEFINED))
        return;
    vp.x = pc.rect[0]; vp.y = 0.0f; vp.width = pc.rect[2]; vp.height = pc.rect[3];
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    vkCmdSetViewport(c->cmd, 0, 1, &vp);
    vkCmdSetScissor(c->cmd, 0, 1, &sc);
    vkCmdBindPipeline(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->crt_pipe);
    w.dstBinding = 0; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &dii;
    ok = 0;
    if (c->push_desc) {
        vkCmdPushDescriptorSet(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->crt_layout, 0, 1, &w);
        ok = 1;
    } else {
        VkDescriptorSet s = dset_aux(c, c->crt_dsl, &c->fr[c->cur].crt_set);

        if (s) {
            w.dstSet = s;
            vkUpdateDescriptorSets(c->dev, 1, &w, 0, NULL);
            vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->crt_layout,
                                    0, 1, &s, 0, NULL);
            ok = 1;
        }
    }
    if (ok) {
        vkCmdPushConstants(c->cmd, c->crt_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(c->cmd, 3, 1, 0, 0);
    }
    pass_end(c);
    barrier(c, c->crt_out, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
}

/* RECOMP_MBLUR: scene.frag into c->color, on a frame with a camera; it reads
 * a copy of the frame (sc_in) and the depth. c->color in COLOR_ATTACHMENT
 * and depth in DEPTH_ATTACHMENT before and after. */
static void scene_pass(VkrContext *c)
{
    static const uint32_t bind[3] = {0, 1, 4};   /* img, dep, S */
    VkDescriptorImageInfo ii[2];
    VkDescriptorBufferInfo bi;
    VkWriteDescriptorSet wr[3];
    VkImageCopy ic = {0};

    VkViewport vp = {0, 0, (float)c->sw, (float)c->sh, 0.0f, 1.0f};
    VkRect2D sc = {{0, 0}, {c->sw, c->sh}};
    float u[72];
    uint32_t off, k;
    if (!buf_room(c, sizeof u) || !begin_cmd(c))
        return;
    off = (c->buf_used + 255) & ~255u;
    memcpy(u, c->cam.inv_m, 64);
    memcpy(u + 16, c->cam.prev_m, 64);
    u[32] = c->sc_p[0]; u[33] = c->sc_p[1]; u[34] = c->sc_p[2]; u[35] = c->tags ? 1.0f : 0.0f;
    u[36] = (float)c->w; u[37] = (float)c->h; u[38] = 1.0f / c->scale_x; u[39] = 1.0f / c->scale;
    u[40] = c->zmax; u[41] = (float)c->sw; u[42] = (float)c->sh;
    u[43] = (float)((long long)vkr_now_ms() % 100000) * 1e-3f;
    u[44] = c->sc_p[3]; u[45] = c->sc_p[4]; u[46] = u[47] = 0.0f;
    {
        /* speed blur: none below s0, full from s1 (smoothstep) */
        float t = c->sc_p[7] > c->sc_p[6] ? (c->cam.speed - c->sc_p[6]) / (c->sc_p[7] - c->sc_p[6]) : 0.0f;
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        u[48] = c->cam.foe[0]; u[49] = c->cam.foe[1];
        u[50] = c->cam.speed > 0.0f ? c->sc_p[5] * t * t * (3.0f - 2.0f * t) : 0.0f;
        u[51] = c->sc_p[8];
    }
    for (k = 0; k < 8; k++) {           /* the riders' own motion (tags 1..7) */
        u[52 + 2 * k] = c->cam.rider_v[k][0];
        u[53 + 2 * k] = c->cam.rider_v[k][1];
    }
    memcpy(u + 68, c->ink_p, sizeof c->ink_p);
    memcpy(c->buf_map + off, u, sizeof u);
    c->buf_used = off + (uint32_t)sizeof u;

    /* the frame so far, copied for the pass to read */
    barrier(c, c->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier(c, c->sc_in, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    ic.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ic.srcSubresource.layerCount = 1;
    ic.dstSubresource = ic.srcSubresource;
    ic.extent.width = c->sw; ic.extent.height = c->sh; ic.extent.depth = 1;
    if (c->samples != VK_SAMPLE_COUNT_1_BIT) {
        /* MSAA: the pass reads the resolved frame (a multisampled image
         * cannot be copied into a plain one) */
        VkImageResolve rv = {0};
        rv.srcSubresource = ic.srcSubresource; rv.dstSubresource = ic.dstSubresource;
        rv.extent = ic.extent;
        vkCmdResolveImage(c->cmd, c->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          c->sc_in, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rv);
    } else
        vkCmdCopyImage(c->cmd, c->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       c->sc_in, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
    barrier(c, c->sc_in, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    barrier(c, c->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier(c, c->depth, ds_aspect(c),
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    ii[0].sampler = c->sc_lin; ii[0].imageView = c->sc_in_view;
    ii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    ii[1].sampler = c->sc_near; ii[1].imageView = c->depth_sview;
    ii[1].imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    bi.buffer = c->buf; bi.offset = off; bi.range = sizeof u;
    memset(wr, 0, sizeof wr);
    for (k = 0; k < 3; k++) {
        wr[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[k].dstBinding = bind[k]; wr[k].descriptorCount = 1;
        wr[k].descriptorType = k < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                     : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if (k < 2) wr[k].pImageInfo = &ii[k]; else wr[k].pBufferInfo = &bi;
    }
    if (!pass_begin(c, c->color_view, VK_NULL_HANDLE, 1, 0,
                    VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_UNDEFINED))
        return;
    vkCmdSetViewport(c->cmd, 0, 1, &vp);
    vkCmdSetScissor(c->cmd, 0, 1, &sc);
    vkCmdBindPipeline(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->sc_pipe);
    if (c->push_desc) {
        vkCmdPushDescriptorSet(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->sc_layout, 0, 3, wr);
    } else {
        VkDescriptorSet s = dset_aux(c, c->sc_dsl, &c->fr[c->cur].sc_set);

        if (!s) {
            pass_end(c);
            return;
        }
        for (k = 0; k < 3; k++)
            wr[k].dstSet = s;
        vkUpdateDescriptorSets(c->dev, 3, wr, 0, NULL);
        vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c->sc_layout,
                                0, 1, &s, 0, NULL);
    }
    vkCmdDraw(c->cmd, 3, 1, 0, 0);
    pass_end(c);

    barrier(c, c->depth, ds_aspect(c),
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
}

/* Before the first 2D draw after the world (vkr_backend.c): the scene pass
 * on what is drawn so far, so the HUD is drawn on top of it untouched.
 * Once per frame; a frame that never gets here has it at the flip. */
void vkr_scene_run(VkrContext *c)
{
    if (!c->scene || !c->cam_valid || c->cam.off || c->scene_done || !c->sc_in || !c->recording)
        return;
    if (c->cur_off >= 0)
        return;                          /* drawing a shadow map: the frame comes later */
    end_pass(c);
    scene_pass(c);
    c->scene_done = 1;
}

/* ---- Shared frames (Windows) ---- */
static void shared_free(VkrContext *c)
{
    int i;
    for (i = 0; i < c->sh_n; i++) {
        if (c->sh_img[i]) vkDestroyImage(c->dev, c->sh_img[i], NULL);
        if (c->sh_mem[i]) vkFreeMemory(c->dev, c->sh_mem[i], NULL);
        c->sh_img[i] = VK_NULL_HANDLE;
        c->sh_mem[i] = VK_NULL_HANDLE;
    }
    c->sh_n = 0;
    c->sh_w = c->sh_h = 0;
}

int vkr_shared_wanted(VkrContext *c, uint32_t *w, uint32_t *h, uint8_t luid[8])
{
    if (!c->sh_ext || !c->luid_ok || (c->scale == 1.0f && c->scale_x == 1.0f))
        return 0;
    *w = c->sw; *h = c->sh;
    memcpy(luid, c->luid, 8);
    return c->sh_n == 0 || c->sh_w != c->sw || c->sh_h != c->sh;
}

/* Import the presenter's four textures (NT handles of D3D11 textures with a
 * keyed mutex each), w x h. 1 on success; 0 leaves sharing off. */
int vkr_shared_import(VkrContext *c, void *const handles[VKR_SHARED], int n, uint32_t w, uint32_t h,
                      const uint8_t luid[8])
{
#ifdef _WIN32
    PFN_vkGetMemoryWin32HandlePropertiesKHR props_fn =
        (PFN_vkGetMemoryWin32HandlePropertiesKHR)vkGetDeviceProcAddr(c->dev,
                                                                     "vkGetMemoryWin32HandlePropertiesKHR");
    int i;
    vkDeviceWaitIdle(c->dev);
    shared_free(c);
    if (!c->sh_ext || !props_fn || memcmp(luid, c->luid, 8)) {
        if (memcmp(luid, c->luid, 8))
            fprintf(stderr, "[VKR] the window's D3D11 device is on another GPU: frames are copied through the CPU\n");
        return 0;
    }
    if (n > VKR_SHARED)
        n = VKR_SHARED;
    {
        /* RECOMP_FPS (docs/HIGH-FPS.md): K images per game frame -- 120 -> 2,
         * 240 or 0 (unlimited) -> 4; each needs its own texture in flight. */
        const char *f = getenv("RECOMP_FPS");
        int fps = f && *f ? atoi(f) : 60;
        c->hf_k = fps == 60 ? 1 : fps <= 0 ? VKR_HF_MAX : (fps + 30) / 60;
        if (c->hf_k < 1) c->hf_k = 1;
        if (c->hf_k > VKR_HF_MAX) c->hf_k = VKR_HF_MAX;
        if (c->hf_k > 1 && n < 20)
            c->hf_k = 1;
    }
    for (i = 0; i < n; i++) {
        VkExternalMemoryImageCreateInfo emi = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        VkMemoryWin32HandlePropertiesKHR hp = {VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
        VkImportMemoryWin32HandleInfoKHR imp = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
        VkMemoryDedicatedAllocateInfo ded = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        VkMemoryRequirements mr;
        uint32_t t, bits;
        emi.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
        ii.pNext = &emi;
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_B8G8R8A8_UNORM;
        ii.extent.width = w; ii.extent.height = h; ii.extent.depth = 1;
        ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(c->dev, &ii, NULL, &c->sh_img[i]) != VK_SUCCESS)
            goto fail;
        c->sh_n = i + 1;
        vkGetImageMemoryRequirements(c->dev, c->sh_img[i], &mr);
        if (props_fn(c->dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, (HANDLE)handles[i], &hp)
            != VK_SUCCESS)
            goto fail;
        bits = mr.memoryTypeBits & hp.memoryTypeBits;
        for (t = 0; t < c->mem.memoryTypeCount && !(bits & (1u << t)); t++)
            ;
        if (t == c->mem.memoryTypeCount)
            goto fail;
        imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
        imp.handle = (HANDLE)handles[i];
        ded.image = c->sh_img[i];
        imp.pNext = &ded;
        ai.pNext = &imp;
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = t;
        if (vkAllocateMemory(c->dev, &ai, NULL, &c->sh_mem[i]) != VK_SUCCESS
            || vkBindImageMemory(c->dev, c->sh_img[i], c->sh_mem[i], 0) != VK_SUCCESS)
            goto fail;
    }
    c->sh_w = w; c->sh_h = h; c->sh_next = 0;
    fprintf(stderr, "[VKR] frames shared with the window (%ux%u, %d textures): no CPU copies\n",
            w, h, n);
    return 1;
fail:
    fprintf(stderr, "[VKR] importing the window's frame textures failed: frames are copied through the CPU\n");
    shared_free(c);
    c->sh_ext = 0;                          /* do not try again */
    return 0;
#else
    (void)c; (void)handles; (void)w; (void)h; (void)luid;
    return 0;
#endif
}

void vkr_want_full(VkrContext *c, int on)
{
    c->want_full = on;
}

/* The shared texture frame slot's image went into (its size in *w, *h), or -1. */
int vkr_frame_shared(VkrContext *c, int slot, uint32_t *w, uint32_t *h)
{
    *w = c->fr[slot].sh_w; *h = c->fr[slot].sh_h;
    return c->fr[slot].sh_tex;
}

/* The frame's extra images (RECOMP_FPS): how many, and the k-th's texture. */
int vkr_frame_shared_extra(VkrContext *c, int slot, int k)
{
    return k >= 0 && k < c->fr[slot].sh_xn ? c->fr[slot].sh_x[k] : (k < 0 ? c->fr[slot].sh_xn : -1);
}

/* Copy src (TRANSFER_SRC_OPTIMAL, sw x sh) into the next shared texture.
 * 1 when done; the submit then takes the texture's keyed mutex. */
static int shared_copy_to(VkrContext *c, VkImage src);

static int shared_copy(VkrContext *c, int slot, VkImage src)
{
    int t = shared_copy_to(c, src), k;
    c->fr[slot].sh_xn = 0;
    if (t < 0)
        return 0;
    c->fr[slot].sh_tex = t;
    c->fr[slot].sh_w = c->sw; c->fr[slot].sh_h = c->sh;
    /* RECOMP_FPS: the frame's extra images (repeats until interpolation,
     * docs/HIGH-FPS.md items 3-5), each into its own texture. */
    for (k = 1; k < (c->hf_replay || c->hf_extra ? 1 : c->hf_k); k++) {
        int x = shared_copy_to(c, src);
        if (x < 0)
            break;
        c->fr[slot].sh_x[c->fr[slot].sh_xn++] = x;
    }
    return 1;
}

/* Copy src into the next shared texture: its index, or -1. */
static int shared_copy_to(VkrContext *c, VkImage src)
{
    VkImageCopy ic = {0};
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    int t = c->sh_next;
    if (!c->sh_n || c->sh_off || c->sh_dead || c->sh_w != c->sw || c->sh_h != c->sh)
        return -1;
    if (c->sh_claim) {
        /* Only a texture the presenter has handed back (it may still hold
         * queued frames' textures): claimed, or none this time. */
        int tries;
        for (tries = 0; tries < c->sh_n && !c->sh_claim(t); tries++)
            t = (t + 1) % c->sh_n;
        if (tries == c->sh_n) {
            static int said;
            if (said < 5 && ++said)
                fprintf(stderr, "[VKR] no shared texture free (all %d with the window): this frame read back\n",
                        c->sh_n);
            return -1;
        }
    }
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1; b.subresourceRange.layerCount = 1;
    b.image = c->sh_img[t];
    /* From the presenter (the external queue family); its contents are not kept. */
    b.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT; b.srcAccessMask = 0;
    b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT; b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL; b.dstQueueFamilyIndex = c->qfam;
    di.imageMemoryBarrierCount = 1; di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(c->cmd, &di);
    ic.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ic.srcSubresource.layerCount = 1;
    ic.dstSubresource = ic.srcSubresource;
    ic.extent.width = c->sw; ic.extent.height = c->sh; ic.extent.depth = 1;
    vkCmdCopyImage(c->cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   c->sh_img[t], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
    /* To the presenter. */
    b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT; b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT; b.dstAccessMask = 0;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = c->qfam; b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    vkCmdPipelineBarrier2(c->cmd, &di);
    c->sh_next = (t + 1) % c->sh_n;
    return t;
}

#include "vkr_present_inc.h"

int vkr_flip_submit(VkrContext *c)
{
    VkBufferImageCopy cp = {0};
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    int slot = c->cur;
    VkImage frame;                       /* the finished, single-sample image */
    int pres_on;
    c->frame_fresh = 0;
    vkr_offscreen_done(c);               /* the frame is the main target's */
    if (!begin_cmd(c)) return -1;
    frame = c->resolved ? c->resolved : c->color;
    pres_on = c->pres && c->pres->ok && !c->sh_off && !c->hf_extra;
    if (c->squeeze_all > 0.5f) {
        /* Pillarboxed frame: the bars are black (nothing draws there).
         * The right bar also takes the menus' overscan strip: SSX 3's menu
         * backgrounds stop ~9 guest pixels short of x = 640 (hidden by a TV's
         * overscan), and what the game still draws there -- the end of the
         * title rule, bits of snowflakes, a stray mark -- showed as broken
         * lines at the picture's right edge on a monitor (the Windows build
         * too). RECOMP_MENU_CROP_R=<guest px> (default 9, 0 = off). */
        static int crop_r = -1;
        VkClearAttachment ca = {VK_IMAGE_ASPECT_COLOR_BIT, 0, {{{0, 0, 0, 1}}}};
        uint32_t bw = (uint32_t)(((float)c->sw - (float)c->w * c->scale) * 0.5f), bwr;
        if (crop_r < 0) {
            const char *e = getenv("RECOMP_MENU_CROP_R");
            crop_r = e && *e ? atoi(e) : 9;
            if (crop_r < 0 || crop_r > 64) crop_r = 9;
        }
        bwr = bw + (uint32_t)((float)crop_r * c->scale + 0.5f);
        if (bwr > c->sw / 2) bwr = bw;
        VkClearRect cr[2] = {{{{0, 0}, {bw, c->sh}}, 0, 1},
                             {{{(int32_t)(c->sw - bwr), 0}, {bwr, c->sh}}, 0, 1}};
        if (bw) {
            begin_pass(c);
            vkCmdClearAttachments(c->cmd, 1, &ca, 2, cr);
        }
    }
    end_pass(c);
    if (c->scene && c->cam_valid && !c->cam.off && c->sc_in && !c->scene_done)
        scene_pass(c);
    c->scene_done = 0;
    c->cam_valid = 0;
    barrier(c, c->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    if (c->resolved) {
        /* MSAA: the samples averaged once per frame, here; draws keep
         * accumulating into the multisampled target until then. */
        VkImageResolve rs = {0};
        barrier(c, c->resolved, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        rs.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; rs.srcSubresource.layerCount = 1;
        rs.dstSubresource = rs.srcSubresource;
        rs.extent.width = c->sw; rs.extent.height = c->sh; rs.extent.depth = 1;
        vkCmdResolveImage(c->cmd, c->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          c->resolved, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rs);
        barrier(c, c->resolved, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    cp.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cp.imageSubresource.layerCount = 1;
    cp.imageExtent.depth = 1;
    /* The flip thread reads the slot later, when c->sw/sh may be a
     * render-to-texture target's (a 512x512 shadow map): the frame keeps its
     * own size, set where it is read back (#14); 0 = not read back (it went
     * to a shared texture, #26). */
    c->fr[slot].rbh_w = c->fr[slot].rbh_h = 0;
    c->fr[slot].sh_tex = -1;
    c->fr[slot].sh_xn = 0;
    if (c->scale == 1.0f && c->scale_x == 1.0f) {
        cp.imageExtent.width = c->w; cp.imageExtent.height = c->h;
        vkCmdCopyImageToBuffer(c->cmd, frame, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               c->fr[slot].rb, 1, &cp);
    } else {
        /* The full image for the presenter, and a filtered guest-size copy
         * for guest memory (what the title and the screenshots read). The
         * full image goes to a shared texture on the GPU when there is one,
         * else it is read back for the CPU path. */
        VkImageBlit bl = {0};
        VkImage out = frame;
        cp.imageExtent.width = c->sw; cp.imageExtent.height = c->sh;
        if (c->crt_in) {
            crt_pass(c, frame);
            out = c->crt_out;
        }
        int sh_ok = shared_copy(c, slot, out);
        if (((!sh_ok && !pres_on) && !c->hf_extra) || c->want_full) {
            c->fr[slot].rbh_w = c->sw; c->fr[slot].rbh_h = c->sh;
            vkCmdCopyImageToBuffer(c->cmd, out, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   c->fr[slot].rbh, 1, &cp);
        }
        if (!c->hf_extra) {             /* an image between game frames: the window's only */
        barrier(c, c->down, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        bl.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bl.srcSubresource.layerCount = 1;
        bl.dstSubresource = bl.srcSubresource;
        bl.srcOffsets[1].x = (int32_t)c->sw; bl.srcOffsets[1].y = (int32_t)c->sh; bl.srcOffsets[1].z = 1;
        bl.dstOffsets[1].x = (int32_t)c->w;  bl.dstOffsets[1].y = (int32_t)c->h;  bl.dstOffsets[1].z = 1;
        vkCmdBlitImage(c->cmd, frame, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       c->down, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
        barrier(c, c->down, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        cp.imageExtent.width = c->w; cp.imageExtent.height = c->h;
        vkCmdCopyImageToBuffer(c->cmd, c->down, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               c->fr[slot].rb, 1, &cp);
        }
    }
    prof_mark_at(c, 1);
    if (pres_on) {
        VkImage pimg = c->crt_in ? c->crt_out : frame;
        VkImageView pview = c->crt_in ? c->crt_out_view
                          : c->resolved ? c->resolved_view : c->color_view;
        pres_record(c, slot, pimg, pview);
        prof_mark_at(c, 2);
    }
    barrier(c, c->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    prof_mark_at(c, 3);
    CK_FRAME(vkEndCommandBuffer(c->cmd), return -1);
    c->recording = 0;
    si.commandBufferCount = 1; si.pCommandBuffers = &c->cmd;
#ifdef _WIN32
    /* The shared texture's hand-over: take key 0 (the presenter gave it
     * back), give key 1 (for the presenter). */
    VkWin32KeyedMutexAcquireReleaseInfoKHR km = {VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR};
    uint64_t key0 = 0, key1 = 1;
    uint32_t timeout = 100;
    VkDeviceMemory kmem[VKR_HF_MAX];
    uint64_t k0s[VKR_HF_MAX] = {0}, k1s[VKR_HF_MAX] = {1, 1, 1, 1};
    uint32_t tos[VKR_HF_MAX] = {100, 100, 100, 100};
    if (c->fr[slot].sh_tex >= 0) {
        uint32_t n = 1, k;
        kmem[0] = c->sh_mem[c->fr[slot].sh_tex];
        for (k = 0; k < (uint32_t)c->fr[slot].sh_xn; k++)   /* the extra images (RECOMP_FPS) */
            kmem[n++] = c->sh_mem[c->fr[slot].sh_x[k]];
        km.acquireCount = n; km.pAcquireSyncs = kmem;
        km.pAcquireKeys = k0s; km.pAcquireTimeouts = tos;
        km.releaseCount = n; km.pReleaseSyncs = kmem;
        km.pReleaseKeys = k1s;
        si.pNext = &km;
    }
    (void)key0; (void)key1; (void)timeout;
#endif
    c->fr[slot].submit_ms = vkr_now_ms();
    {
        VkPipelineStageFlags pst = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        if (pres_on && c->pres->cur_img >= 0 && c->pres->acq_wait) {
            si.waitSemaphoreCount = 1; si.pWaitSemaphores = &c->pres->acq[slot];
            si.pWaitDstStageMask = &pst;
            si.signalSemaphoreCount = 1; si.pSignalSemaphores = &c->pres->done[slot];
        }
    }
    {
        VkResult r = vkQueueSubmit(c->queue, 1, &si, c->fence);
        /* VK_TIMEOUT: the shared texture's keyed mutex was not released in
         * 100 ms. Once now and then at start-up (that frame is dropped);
         * every time after the presenter lost its device (a driver reset):
         * then frames go back to the readback path for good. */
        if (r == VK_TIMEOUT && c->fr[slot].sh_tex >= 0 && ++c->sh_timeouts >= 5 && !c->sh_dead) {
            c->sh_dead = 1;
            log_msg(LOG_WARN, "VKR", "shared presentation stopped answering (keyed mutex timeouts); "
                    "frames go through readback from now on");
        }
        if (r == VK_SUCCESS)
            c->sh_timeouts = 0;
        CK_FRAME(r, return -1);
    }
    if (pres_on && c->pres->cur_img >= 0) {
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        VkResult pr;
        pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &c->pres->done[slot];
        pi.swapchainCount = 1; pi.pSwapchains = &c->pres->sc;
        pi.pImageIndices = (uint32_t *)&c->pres->cur_img;
        pr = vkQueuePresentKHR(c->queue, &pi);
        if (pr == VK_ERROR_OUT_OF_DATE_KHR)
            c->pres->stale = 1;
        else if (pr == VK_SUBOPTIMAL_KHR) {
            /* The surface's transform differs from the swapchain's (we asked
             * for IDENTITY on a ROTATE_90 surface): the picture is right, the
             * compositor does the rotation. Not a reason to rebuild. */
            static int sub_n;
            if (sub_n++ == 0)
                fprintf(stderr, "[VKR] present: suboptimal present (surface transform), kept\n");
        } else if (pr != VK_SUCCESS)
            CK_FRAME(pr, (void)0);
        c->pres->cur_img = -1;
        c->pres->acq_wait = 0;
    } else if (c->pres && c->pres->cur_img >= 0) {
        c->pres->cur_img = -1;
        c->pres->acq_wait = 0;
    }
    pthread_mutex_lock(&c->lock);
    c->fr[slot].busy = 1;
    pthread_mutex_unlock(&c->lock);
    use_frame(c, (slot + 1) % VKR_FRAMES);
    c->fr[c->cur].qreset = 0;   /* its queries are reset when it is next begun */
    c->buf_used = 0;
    c->up_tex = c->up_hd = c->up_draw = 0;
    c->up_full_said = 0;
    c->upload_serial++;
    if (++c->flip_serial % 120 == 0)     /* every ~2 s: textures unused for 5 s */
        tex_evict_old(c, 300);
    if (c->tex_bytes > (768ull << 20) || c->purge_req) {  /* drop the cache once nothing is in flight */
        c->purge_req = 0;
        vkDeviceWaitIdle(c->dev);
        tex_free_all(c);
    }
    c->frame_fresh = 1;
    {
        /* RECOMP_VKR_PASSLOG=1: how many render passes and offscreen target
         * switches a frame costs (a tile-based GPU pays for each one). */
        static int pl = -1;
        if (pl < 0)
            pl = getenv("RECOMP_VKR_PASSLOG") != NULL;
        if (pl) {
            double now = vkr_now_ms();
            if (!c->plog_t0) c->plog_t0 = now;
            c->plog_frames++; c->plog_passes += c->pass_n; c->plog_sw += c->pass_sw;
            if (now - c->plog_t0 >= 1000.0) {
                char brk[160];
                int k, bl = 0;
                brk[0] = 0;
                for (k = 0; k < 6 && c->plog_sws[k].n; k++)
                    bl += snprintf(brk + bl, sizeof brk - (size_t)bl, "%s%ux%u x%d",
                                   k ? ", " : "", c->plog_sws[k].w, c->plog_sws[k].h, c->plog_sws[k].n);
                fprintf(stderr, "[VKR] passes/frame %.1f, offscreen switches/frame %.1f (%u frames)%s%s\n",
                        (double)c->plog_passes / c->plog_frames,
                        (double)c->plog_sw / c->plog_frames, c->plog_frames,
                        bl ? "; targets: " : "", brk);
                memset(c->plog_sws, 0, sizeof c->plog_sws);
                c->plog_frames = c->plog_passes = c->plog_sw = 0;
                c->plog_t0 = now;
            }
        }
        c->pass_n = c->pass_sw = 0;
    }
    return slot;
}

const uint8_t *vkr_frame_pixels(VkrContext *c, int slot)
{
    double w0 = vkr_now_ms();
    if (!wait_fence(c, c->fr[slot].fence, "frame readback"))
        return NULL;
    g_vkr_wait_ms = vkr_now_ms() - w0;
    prof_report(c, slot);
    if (!c->fr[slot].rb_map || (VkDeviceSize)c->main.w * c->main.h * 4 > c->fr[slot].rb_bytes) {
        static int said;
        if (!said++)
            fprintf(stderr, "[VKR] readback %ux%u does not fit its %llu-byte buffer; frame skipped\n",
                    c->main.w, c->main.h, (unsigned long long)c->fr[slot].rb_bytes);
        return NULL;
    }
    {
        /* Submit to done, the second's worst (RECOMP_FRAME_STATS): a frame
         * copied into a shared texture also waits there for the window to
         * hand that texture back. */
        static double worst, since;
        static int stats = -1;
        double now = vkr_now_ms(), d = now - c->fr[slot].submit_ms;
        if (stats < 0)
            stats = getenv("RECOMP_FRAME_STATS") != NULL;
        if (stats && c->fr[slot].submit_ms > 0.0) {
            if (d > worst) worst = d;
            if (now - since >= 1000.0) {
                fprintf(stderr, "[VKR] submit->done worst %.1f ms%s\n", worst,
                        c->sh_n ? " (shared frames)" : "");
                worst = 0.0;
                since = now;
            }
        }
    }
    if (c->fr[slot].rb_noncoherent) {
        VkMappedMemoryRange mr = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        mr.memory = c->fr[slot].rb_mem; mr.offset = 0; mr.size = VK_WHOLE_SIZE;
        vkInvalidateMappedMemoryRanges(c->dev, 1, &mr);
    }
    return c->fr[slot].rb_map;
}

/* After vkr_frame_pixels: the full-resolution image of the same frame
 * (*w x *h), or NULL when the internal resolution is the guest's. */
const uint8_t *vkr_frame_pixels_full(VkrContext *c, int slot, uint32_t *w, uint32_t *h)
{
    if ((c->scale == 1.0f && c->scale_x == 1.0f) || !c->fr[slot].rbh_w || !c->fr[slot].rbh_map)
        return NULL;
    /* c->sw/sh is whatever target is being drawn -- an offscreen one mid-pass --
     * while rbh holds the main target's pixels; asking for the offscreen size
     * copied past the end of the buffer, into a guard page (race end). */
    if ((VkDeviceSize)c->main.sw * c->main.sh * 4 > c->fr[slot].rbh_bytes) {
        static int said;
        if (!said++)
            fprintf(stderr, "[VKR] full-resolution readback %ux%u does not fit its %llu-byte buffer; "
                    "frame skipped\n", c->main.sw, c->main.sh,
                    (unsigned long long)c->fr[slot].rbh_bytes);
        return NULL;
    }
    if (c->fr[slot].rbh_noncoherent) {
        VkMappedMemoryRange mr = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        mr.memory = c->fr[slot].rbh_mem; mr.offset = 0; mr.size = VK_WHOLE_SIZE;
        vkInvalidateMappedMemoryRanges(c->dev, 1, &mr);
    }
    *w = c->fr[slot].rbh_w; *h = c->fr[slot].rbh_h;
    return c->fr[slot].rbh_map;
}

void vkr_frame_release(VkrContext *c, int slot)
{
    pthread_mutex_lock(&c->lock);
    c->fr[slot].busy = 0;
    pthread_cond_broadcast(&c->freed);
    pthread_mutex_unlock(&c->lock);
}

int vkr_read_back(VkrContext *c, uint8_t *out)
{
    int slot;
    c->sh_off = 1;                      /* nothing publishes this frame: no shared texture */
    slot = vkr_flip_submit(c);
    c->sh_off = 0;
    const uint8_t *px = slot < 0 ? NULL : vkr_frame_pixels(c, slot);
    if (px)
        memcpy(out, px, (size_t)c->w * c->h * 4);
    if (slot >= 0)
        vkr_frame_release(c, slot);
    return px != NULL;
}

/* The presenter's claim for a shared texture (1 = free, now the renderer's);
 * NULL = always copy into the next one. */
/* 1 while frames go to the window through the shared textures (not at the
 * native resolution, not after the presenter stopped handing them back). */
int vkr_shared_active(const VkrContext *c)
{
    return c && c->sh_n && !c->sh_dead && c->sh_w == c->sw && c->sh_h == c->sh
           && !(c->scale == 1.0f && c->scale_x == 1.0f);
}

void vkr_shared_claim_fn(VkrContext *c, int (*claim)(int))
{
    c->sh_claim = claim;
}

/* High frame rates (docs/HIGH-FPS.md): the next submit is (1) / is not (0)
 * an image between game frames -- copied into a shared texture only (no
 * guest copy, no readback); replay = 1 while such images are replayed
 * frames (the game frame's own submit then makes no repeat copies). */
void vkr_hf_extra(VkrContext *c, int extra, int replay)
{
    c->hf_extra = extra;
    c->hf_replay = replay;
}

/* The blend of the next vsh draws with the previous frame (xbox_vsh.vert):
 * vec4 bases of the previous inputs / constants in the upload buffer, and
 * t (0 = off). */
void vkr_hf_blend(VkrContext *c, const float *prev_in, const float (*prev_const)[4], float t)
{
    c->hf_prev_in_p = prev_in; c->hf_prev_const_p = prev_const; c->hf_t = t;
}
