/* Swapchain present (Android): included by vkr.c before vkr_flip_submit.
 *
 * The frame vkr_flip_submit produced (the resolved target, or the CRT output)
 * is blitted into a swapchain image on the window with the title's gamma ramp
 * applied from a 256x1 LUT in the fragment shader, the 2D overlays are drawn
 * over it (touch pad triangles, the port's CPU-drawn UI image), and
 * vkQueuePresentKHR shows it. The full-frame readback, its CPU gamma pass and
 * the SDL texture upload are then skipped; the guest-size copy stays. */

static void pres_destroy_sc(VkrContext *c, VkrPres *p)
{
    uint32_t i;
    int s;
    if (p->pipe_blit) vkDestroyPipeline(c->dev, p->pipe_blit, NULL);
    if (p->pipe_ovl) vkDestroyPipeline(c->dev, p->pipe_ovl, NULL);
    p->pipe_blit = p->pipe_ovl = VK_NULL_HANDLE;
    for (i = 0; i < (uint32_t)VKR_PRES_MAXIMG; i++) {
        if (p->fb[i]) vkDestroyFramebuffer(c->dev, p->fb[i], NULL);
        if (p->fb_dc[i]) vkDestroyFramebuffer(c->dev, p->fb_dc[i], NULL);
        if (p->view[i]) vkDestroyImageView(c->dev, p->view[i], NULL);
        p->fb[i] = p->fb_dc[i] = VK_NULL_HANDLE; p->view[i] = VK_NULL_HANDLE;
    }
    if (p->rp) vkDestroyRenderPass(c->dev, p->rp, NULL);
    if (p->rp_dc) vkDestroyRenderPass(c->dev, p->rp_dc, NULL);
    p->rp = p->rp_dc = VK_NULL_HANDLE;
    for (s = 0; s < VKR_FRAMES; s++) {
        if (p->acq[s]) vkDestroySemaphore(c->dev, p->acq[s], NULL);
        if (p->done[s]) vkDestroySemaphore(c->dev, p->done[s], NULL);
        p->acq[s] = p->done[s] = VK_NULL_HANDLE;
    }
    if (p->sc) vkDestroySwapchainKHR(c->dev, p->sc, NULL);
    if (p->surf) vkDestroySurfaceKHR(c->inst, p->surf, NULL);
    p->sc = VK_NULL_HANDLE; p->surf = VK_NULL_HANDLE;
    p->cur_img = -1; p->acq_wait = 0;
    p->ok = 0; p->stale = 0;
}

/* Shaders, layouts, samplers and the gamma LUT image: once per context. */
static int pres_init_once(VkrContext *c, VkrPres *p)
{
    VkDescriptorSetLayoutBinding bb[2];
    VkDescriptorSetLayoutCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
    VkPushConstantRange pcrv = {VK_SHADER_STAGE_VERTEX_BIT, 0, 16};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};

    if (p->inited)
        return 1;
    p->vs_blit = shader(c, present_vert_spv, present_vert_spv_len);
    p->fs_blit = shader(c, present_frag_spv, present_frag_spv_len);
    p->vs_ovl = shader(c, overlay_vert_spv, overlay_vert_spv_len);
    p->fs_ovl = shader(c, overlay_frag_spv, overlay_frag_spv_len);
    if (!p->vs_blit || !p->fs_blit || !p->vs_ovl || !p->fs_ovl) {
        fprintf(stderr, "[VKR] present: shaders failed (blit %p/%p, overlay %p/%p)\n",
                (void *)p->vs_blit, (void *)p->fs_blit, (void *)p->vs_ovl, (void *)p->fs_ovl);
        return 0;
    }
    di.flags = c->push_desc ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT : 0;
    memset(bb, 0, sizeof bb);
    bb[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bb[0].descriptorCount = 1; bb[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bb[1] = bb[0]; bb[1].binding = 1;
    di.bindingCount = 2; di.pBindings = bb;
    CK(vkCreateDescriptorSetLayout(c->dev, &di, NULL, &p->blit_dsl));
    di.bindingCount = 1;
    CK(vkCreateDescriptorSetLayout(c->dev, &di, NULL, &p->ovl_dsl));
    li.setLayoutCount = 1; li.pSetLayouts = &p->blit_dsl;
    li.pushConstantRangeCount = 1; li.pPushConstantRanges = &pcr;
    CK(vkCreatePipelineLayout(c->dev, &li, NULL, &p->blit_pl));
    li.pSetLayouts = &p->ovl_dsl; li.pPushConstantRanges = &pcrv;
    CK(vkCreatePipelineLayout(c->dev, &li, NULL, &p->ovl_pl));
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    CK(vkCreateSampler(c->dev, &si, NULL, &p->samp_lin));
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    CK(vkCreateSampler(c->dev, &si, NULL, &p->samp_near));
    if (!make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, &p->lut, &p->lut_mem, &p->lut_view, 256, 1)) {
        fprintf(stderr, "[VKR] present: gamma LUT image failed\n");
        return 0;
    }
    if (!c->push_desc) {
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
        VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        int s;
        pi.maxSets = 8; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
        CK(vkCreateDescriptorPool(c->dev, &pi, NULL, &p->dpool));
        for (s = 0; s < VKR_FRAMES; s++) {
            VkDescriptorSetLayout lay[3] = {p->blit_dsl, p->ovl_dsl, p->ovl_dsl};
            VkDescriptorSet dst[3];
            VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = p->dpool; ai.descriptorSetCount = 3; ai.pSetLayouts = lay;
            CK(vkAllocateDescriptorSets(c->dev, &ai, dst));
            p->blit_set[s] = dst[0]; p->disc_set[s] = dst[1]; p->ui_set[s] = dst[2];
        }
    }
    p->inited = 1;
    return 1;
}

/* Render pass, framebuffers and the two pipelines for the swapchain format. */
static int pres_make_pipes(VkrContext *c, VkrPres *p)
{
    VkAttachmentDescription at = {0};
    VkAttachmentReference cr = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {0};
    VkSubpassDependency dep = {0};
    VkRenderPassCreateInfo ri = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    VkPipelineShaderStageCreateInfo stg[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, 0, "main", 0},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "main", 0},
    };
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkVertexInputBindingDescription vbd = {0, sizeof(VkrOvlVert), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription vat[3] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, 8},
        {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
    };
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cba = {0};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    uint32_t i;

    at.format = p->fmt; at.samples = VK_SAMPLE_COUNT_1_BIT;
    at.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    at.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr;
    dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = dep.srcStageMask;
    dep.srcAccessMask = 0;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    ri.attachmentCount = 1; ri.pAttachments = &at;
    ri.subpassCount = 1; ri.pSubpasses = &sp;
    ri.dependencyCount = 1; ri.pDependencies = &dep;
    CK(vkCreateRenderPass(c->dev, &ri, NULL, &p->rp));
    for (i = 0; i < p->nimg; i++) {
        VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = p->rp; fi.attachmentCount = 1; fi.pAttachments = &p->view[i];
        fi.width = p->ext.width; fi.height = p->ext.height; fi.layers = 1;
        CK(vkCreateFramebuffer(c->dev, &fi, NULL, &p->fb[i]));
    }
    /* The frame fills the swapchain image (no bars): the blit covers every
     * pixel, so the pass does not clear it first. */
    at.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    CK(vkCreateRenderPass(c->dev, &ri, NULL, &p->rp_dc));
    for (i = 0; i < p->nimg; i++) {
        VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = p->rp_dc; fi.attachmentCount = 1; fi.pAttachments = &p->view[i];
        fi.width = p->ext.width; fi.height = p->ext.height; fi.layers = 1;
        CK(vkCreateFramebuffer(c->dev, &fi, NULL, &p->fb_dc[i]));
    }
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1; vp.scissorCount = 1;
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    cba.colorWriteMask = 0xF;
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    pi.renderPass = p->rp; pi.subpass = 0;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms;
    pi.pColorBlendState = &cb; pi.pDynamicState = &dy;
    pi.pViewportState = &vp; pi.pInputAssemblyState = &ia;

    /* the frame blit: no vertex buffers, one fullscreen triangle */
    stg[0].module = p->vs_blit; stg[1].module = p->fs_blit;
    pi.stageCount = 2; pi.pStages = stg;
    pi.pVertexInputState = &vin; pi.layout = p->blit_pl;
    CK(pcache_graphics(c, &pi, &p->pipe_blit));

    /* the overlay: textured or solid by push constant, alpha blended */
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.blendEnable = VK_TRUE;
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &vbd;
    vin.vertexAttributeDescriptionCount = 3; vin.pVertexAttributeDescriptions = vat;
    stg[0].module = p->vs_ovl; stg[1].module = p->fs_ovl;
    pi.pVertexInputState = &vin; pi.layout = p->ovl_pl;
    CK(pcache_graphics(c, &pi, &p->pipe_ovl));
    return 1;
}

#ifdef __ANDROID__
/* Surface, swapchain, views, semaphores and pipelines for one window. */
static int pres_make_sc(VkrContext *c, VkrPres *p, void *window, uint32_t w, uint32_t h)
{
    PFN_vkCreateAndroidSurfaceKHR mk = (PFN_vkCreateAndroidSurfaceKHR)
        vkGetInstanceProcAddr(c->inst, "vkCreateAndroidSurfaceKHR");
    VkAndroidSurfaceCreateInfoKHR si = {VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    VkSurfaceCapabilitiesKHR caps;
    VkSurfaceFormatKHR fmts[32], fm = {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    VkSwapchainCreateInfoKHR ci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    VkBool32 sup = 0;
    uint32_t nf = 32, i, n;
    int have_fmt = 0;

    if (!mk) {
        fprintf(stderr, "[VKR] present: vkCreateAndroidSurfaceKHR is not available on this loader\n");
        return 0;
    }
    si.window = (ANativeWindow *)window;
    {
        VkResult sr = vkCreateAndroidSurfaceKHR(c->inst, &si, NULL, &p->surf);
        if (sr != VK_SUCCESS) {
            fprintf(stderr, "[VKR] present: vkCreateAndroidSurfaceKHR failed (%d)\n", (int)sr);
            p->surf = VK_NULL_HANDLE;
            return 0;
        }
    }
    if (vkGetPhysicalDeviceSurfaceSupportKHR(c->phys, c->qfam, p->surf, &sup) != VK_SUCCESS || !sup) {
        fprintf(stderr, "[VKR] present: the graphics queue cannot present to the window\n");
        pres_destroy_sc(c, p);
        return 0;
    }
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(c->phys, p->surf, &caps) != VK_SUCCESS) {
        pres_destroy_sc(c, p);
        return 0;
    }
    p->ext = caps.currentExtent;
    fprintf(stderr, "[VKR] present: caps extent %ux%u (want %ux%u) transform %u supported %u imageCount %u-%u\n",
            caps.currentExtent.width, caps.currentExtent.height, w, h,
            (unsigned)caps.currentTransform, (unsigned)caps.supportedTransforms,
            caps.minImageCount, caps.maxImageCount);
    if (p->ext.width == 0xFFFFFFFFu || p->ext.width == 0 || p->ext.height == 0) {
        p->ext.width = w; p->ext.height = h;
        if (p->ext.width < caps.minImageExtent.width) p->ext.width = caps.minImageExtent.width;
        if (p->ext.width > caps.maxImageExtent.width) p->ext.width = caps.maxImageExtent.width;
        if (p->ext.height < caps.minImageExtent.height) p->ext.height = caps.minImageExtent.height;
        if (p->ext.height > caps.maxImageExtent.height) p->ext.height = caps.maxImageExtent.height;
    }
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(c->phys, p->surf, &nf, fmts) == VK_SUCCESS && nf) {
        if (nf > 32) nf = 32;
        for (i = 0; i < nf; i++)
            if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM) { fm = fmts[i]; have_fmt = 1; }
        for (i = 0; i < nf && !have_fmt; i++)
            if (fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM) { fm = fmts[i]; have_fmt = 1; }
        if (!have_fmt) fm = fmts[0];
    }
    p->fmt = fm.format;
    n = caps.minImageCount + 1;
    if (n < 3) n = 3;
    if (caps.maxImageCount && n > caps.maxImageCount) n = caps.maxImageCount;
    if (n > VKR_PRES_MAXIMG) n = VKR_PRES_MAXIMG;
    ci.surface = p->surf;
    ci.minImageCount = n;
    ci.imageFormat = p->fmt;
    ci.imageColorSpace = fm.colorSpace;
    ci.imageExtent = p->ext;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    /* currentTransform describes the surface's rotation against the device's
     * natural orientation (on this phone ROTATE_90 even though the Activity is
     * landscape: the compositor then rotates the image and scales the rotated
     * 1080x2340 buffer onto the 2340x1080 display). Asking for IDENTITY when
     * the surface allows it gives images in display orientation directly. */
    if (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    } else {
        ci.preTransform = caps.currentTransform;
        fprintf(stderr, "[VKR] present: no identity pre-transform (supported %u), content will be rotated\n",
                (unsigned)caps.supportedTransforms);
    }
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                        ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    if (vkCreateSwapchainKHR(c->dev, &ci, NULL, &p->sc) != VK_SUCCESS) {
        fprintf(stderr, "[VKR] present: vkCreateSwapchainKHR failed\n");
        pres_destroy_sc(c, p);
        return 0;
    }
    n = VKR_PRES_MAXIMG;
    if (vkGetSwapchainImagesKHR(c->dev, p->sc, &n, p->img) != VK_SUCCESS || !n) {
        fprintf(stderr, "[VKR] present: vkGetSwapchainImagesKHR failed\n");
        pres_destroy_sc(c, p);
        return 0;
    }
    p->nimg = n;
    for (i = 0; i < n; i++) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = p->img[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = p->fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        if (vkCreateImageView(c->dev, &vi, NULL, &p->view[i]) != VK_SUCCESS) {
            fprintf(stderr, "[VKR] present: image view failed\n");
            pres_destroy_sc(c, p);
            return 0;
        }
    }
    {
        VkSemaphoreCreateInfo sei = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        int s;
        for (s = 0; s < VKR_FRAMES; s++) {
            if (vkCreateSemaphore(c->dev, &sei, NULL, &p->acq[s]) != VK_SUCCESS
                || vkCreateSemaphore(c->dev, &sei, NULL, &p->done[s]) != VK_SUCCESS) {
                fprintf(stderr, "[VKR] present: semaphore failed\n");
                pres_destroy_sc(c, p);
                return 0;
            }
        }
    }
    if (!pres_make_pipes(c, p)) {
        fprintf(stderr, "[VKR] present: pipelines failed (format %u)\n", (unsigned)p->fmt);
        pres_destroy_sc(c, p);
        return 0;
    }
    p->window = window;
    p->win_w = w; p->win_h = h;
    p->ok = 1; p->stale = 0; p->cur_img = -1;
    fprintf(stderr, "[VKR] present: swapchain %ux%u, %u images, format %u\n",
            p->ext.width, p->ext.height, p->nimg, (unsigned)p->fmt);
    return 1;
}
#else
static int pres_make_sc(VkrContext *c, VkrPres *p, void *window, uint32_t w, uint32_t h)
{
    (void)c; (void)p; (void)window; (void)w; (void)h;
    return 0;
}
#endif

static VkrPres *pres_of(VkrContext *c)
{
    if (!c->pres) {
        VkrPres *p = (VkrPres *)calloc(1, sizeof *p);
        if (!p) return NULL;
        pthread_mutex_init(&p->lock, NULL);
        p->cur_img = -1;
        c->pres = p;
    }
    return c->pres;
}

int vkr_present_attach(VkrContext *c, void *window, uint32_t w, uint32_t h)
{
    VkrPres *p = pres_of(c);
    if (!p || !window)
        return 0;
    if (p->ok && p->window == window && p->win_w == w && p->win_h == h)
        return 1;
    if (p->ok) {
        vkDeviceWaitIdle(c->dev);
        pres_destroy_sc(c, p);
    }
    if (!pres_init_once(c, p))
        return 0;
    return pres_make_sc(c, p, window, w, h);
}

void vkr_present_window(VkrContext *c, void *window, uint32_t w, uint32_t h)
{
    VkrPres *p = c->pres;
    if (!p)
        return;
    if (!window) {
        if (p->ok) {
            vkDeviceWaitIdle(c->dev);
            pres_destroy_sc(c, p);
            p->window = NULL;
            fprintf(stderr, "[VKR] present: window gone, paused\n");
        }
        return;
    }
    if (p->ok && !p->stale && p->window == window && p->win_w == w && p->win_h == h)
        return;
    if (!p->ok) {
        /* The boot attach failed: retry at most once per 2 s (a window or
         * surface swap is retried at once). */
        static void *lw; static uint32_t lww, lwh; static double lt = -1e9;
        double now = vkr_now_ms() / 1000.0;
        if (lw == window && lww == w && lwh == h && now - lt < 2.0)
            return;
        lw = window; lww = w; lwh = h; lt = now;
    }
    vkDeviceWaitIdle(c->dev);
    pres_destroy_sc(c, p);
    p->window = NULL;
    if (!pres_init_once(c, p))
        return;
    if (!pres_make_sc(c, p, window, w, h))
        fprintf(stderr, "[VKR] present: could not rebuild the swapchain\n");
}

void vkr_present_reset(VkrContext *c)
{
    VkrPres *p = c->pres;
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    free(p->pv_tex); p->pv_tex = NULL; p->pv_ntex = 0;
    free(p->pv_sol); p->pv_sol = NULL; p->pv_nsol = 0;
    free(p->pv_ui);  p->pv_ui = NULL;  p->pv_ui_on = 0;
    pthread_mutex_unlock(&p->lock);
}

int vkr_present_active(VkrContext *c)
{
    return c->pres && c->pres->ok;
}

void vkr_present_target_size(VkrContext *c, uint32_t *w, uint32_t *h)
{
    *w = c->sw; *h = c->sh;
}

void vkr_present_gamma(VkrContext *c, const uint32_t *texels256)
{
    VkrPres *p = c->pres;
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    memcpy(p->pv_lut, texels256, 256 * 4);
    p->pv_lut_new = 1;
    p->pv_gen++;
    pthread_mutex_unlock(&p->lock);
}

void vkr_present_overlay_tex(VkrContext *c, const uint32_t *rgba, int w, int h)
{
    VkrPres *p = c->pres;
    if (!p || !rgba || w <= 0 || h <= 0) return;
    pthread_mutex_lock(&p->lock);
    free(p->pv_otex);
    p->pv_otex = (uint32_t *)malloc((size_t)w * h * 4);
    if (p->pv_otex) {
        memcpy(p->pv_otex, rgba, (size_t)w * h * 4);
        p->pv_ow = (uint32_t)w; p->pv_oh = (uint32_t)h; p->pv_otex_new = 1;
        p->pv_gen++;
    }
    pthread_mutex_unlock(&p->lock);
}

void vkr_present_overlays(VkrContext *c, const VkrOvlVert *tex, int ntex,
                          const VkrOvlVert *sol, int nsol,
                          const uint32_t *rgba, int w, int h)
{
    VkrPres *p = c->pres;
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    free(p->pv_tex); p->pv_tex = NULL; p->pv_ntex = 0;
    free(p->pv_sol); p->pv_sol = NULL; p->pv_nsol = 0;
    free(p->pv_ui);  p->pv_ui = NULL;  p->pv_ui_on = 0;
    if (tex && ntex > 0) {
        p->pv_tex = (VkrOvlVert *)malloc((size_t)ntex * sizeof *tex);
        if (p->pv_tex) { memcpy(p->pv_tex, tex, (size_t)ntex * sizeof *tex); p->pv_ntex = ntex; }
    }
    if (sol && nsol > 0) {
        p->pv_sol = (VkrOvlVert *)malloc((size_t)nsol * sizeof *sol);
        if (p->pv_sol) { memcpy(p->pv_sol, sol, (size_t)nsol * sizeof *sol); p->pv_nsol = nsol; }
    }
    if (rgba && w > 0 && h > 0) {
        p->pv_ui = (uint32_t *)malloc((size_t)w * h * 4);
        if (p->pv_ui) {
            memcpy(p->pv_ui, rgba, (size_t)w * h * 4);
            p->pv_uw = (uint32_t)w; p->pv_uh = (uint32_t)h; p->pv_ui_on = 1;
        }
    }
    p->pv_gen++;
    pthread_mutex_unlock(&p->lock);
}

/* Stage bytes in the frame's upload buffer (256-aligned); -1 when full. */
static long pres_stage(VkrContext *c, const void *src, size_t bytes)
{
    uint32_t off = (c->buf_used + 255) & ~255u;
    if ((size_t)off + bytes > (size_t)VKR_BUF_BYTES - VKR_DRAW_RESERVE)
        return -1;
    memcpy(c->buf_map + off, src, bytes);
    c->buf_used = off + (uint32_t)bytes;
    return (long)off;
}

static void pres_del_tex(VkrContext *c, VkImage *img, VkDeviceMemory *mem, VkImageView *view)
{
    if (*img) {
        if (*view) vkDestroyImageView(c->dev, *view, NULL);
        vkDestroyImage(c->dev, *img, NULL);
        vkFreeMemory(c->dev, *mem, NULL);
    }
    *img = VK_NULL_HANDLE; *mem = VK_NULL_HANDLE; *view = VK_NULL_HANDLE;
}

/* Upload texels from a staging offset into an image; it ends in
 * SHADER_READ_ONLY_OPTIMAL (starts UNDEFINED when from_layout == 0). */
static void pres_upload(VkrContext *c, VkImage img, long off, uint32_t w, uint32_t h, int from_layout)
{
    VkBufferImageCopy cp = {0};
    VkImageLayout old = from_layout == 0 ? VK_IMAGE_LAYOUT_UNDEFINED
                                         : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    cp.bufferOffset = (VkDeviceSize)off;
    cp.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cp.imageSubresource.layerCount = 1;
    cp.imageExtent.width = w; cp.imageExtent.height = h; cp.imageExtent.depth = 1;
    barrier(c, img, VK_IMAGE_ASPECT_COLOR_BIT, old, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(c->cmd, c->buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier(c, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

static void pres_dset1(VkrContext *c, VkDescriptorSet set, uint32_t binding,
                       VkImageView v, VkSampler s)
{
    VkDescriptorImageInfo ii;
    VkWriteDescriptorSet w;
    ii.sampler = s; ii.imageView = v; ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&w, 0, sizeof w);
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set; w.dstBinding = binding; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    vkUpdateDescriptorSets(c->dev, 1, &w, 0, NULL);
}

static void pres_push2(VkrContext *c, VkPipelineLayout pl, VkImageView v0, VkSampler s0,
                       VkImageView v1, VkSampler s1)
{
    VkDescriptorImageInfo ii[2];
    VkWriteDescriptorSet w[2];
    memset(w, 0, sizeof w);
    ii[0].sampler = s0; ii[0].imageView = v0; ii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    ii[1].sampler = s1; ii[1].imageView = v1; ii[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstBinding = 0; w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii[0];
    w[1].dstBinding = 1; w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo = &ii[1];
    vkCmdPushDescriptorSet(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 2, w);
}

static void pres_push1(VkrContext *c, VkPipelineLayout pl, VkImageView v0, VkSampler s0)
{
    VkDescriptorImageInfo ii;
    VkWriteDescriptorSet w;
    ii.sampler = s0; ii.imageView = v0; ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&w, 0, sizeof w);
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstBinding = 0; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    vkCmdPushDescriptorSet(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &w);
}

/* Take the overlay state under the lock. The posted overlays stay in pv_*
 * (the window thread replaces them on a change); the frame draws the snapshot
 * tk_* every time. */
typedef struct {
    VkrOvlVert *tex; int ntex;
    VkrOvlVert *sol; int nsol;
    uint32_t *ui; uint32_t uw, uh; int ui_new;
    uint32_t *otex; uint32_t ow, oh; int otex_new;
    uint32_t lut[256]; int lut_new;
} PresTake;

static void pres_take(VkrPres *p, PresTake *t)
{
    memset(t, 0, sizeof *t);
    pthread_mutex_lock(&p->lock);
    if (p->pv_gen != p->tk_gen) {
        p->tk_gen = p->pv_gen;
        free(p->tk_tex); p->tk_tex = NULL; p->tk_ntex = 0;
        free(p->tk_sol); p->tk_sol = NULL; p->tk_nsol = 0;
        free(p->tk_ui);  p->tk_ui = NULL;  p->tk_uw = p->tk_uh = 0;
        free(p->tk_otex); p->tk_otex = NULL; p->tk_ow = p->tk_oh = 0;
        p->tk_lut_new = p->tk_otex_new = p->tk_ui_new = 0;
        if (p->pv_tex && p->pv_ntex > 0) {
            p->tk_tex = (VkrOvlVert *)malloc((size_t)p->pv_ntex * sizeof *p->pv_tex);
            if (p->tk_tex) { memcpy(p->tk_tex, p->pv_tex, (size_t)p->pv_ntex * sizeof *p->pv_tex); p->tk_ntex = p->pv_ntex; }
        }
        if (p->pv_sol && p->pv_nsol > 0) {
            p->tk_sol = (VkrOvlVert *)malloc((size_t)p->pv_nsol * sizeof *p->pv_sol);
            if (p->tk_sol) { memcpy(p->tk_sol, p->pv_sol, (size_t)p->pv_nsol * sizeof *p->pv_sol); p->tk_nsol = p->pv_nsol; }
        }
        if (p->pv_ui && p->pv_ui_on) {
            p->tk_ui = (uint32_t *)malloc((size_t)p->pv_uw * p->pv_uh * 4);
            if (p->tk_ui) {
                memcpy(p->tk_ui, p->pv_ui, (size_t)p->pv_uw * p->pv_uh * 4);
                p->tk_uw = p->pv_uw; p->tk_uh = p->pv_uh; p->tk_ui_new = 1;
            }
        }
        if (p->pv_otex && p->pv_otex_new) {
            p->tk_otex = (uint32_t *)malloc((size_t)p->pv_ow * p->pv_oh * 4);
            if (p->tk_otex) {
                memcpy(p->tk_otex, p->pv_otex, (size_t)p->pv_ow * p->pv_oh * 4);
                p->tk_ow = p->pv_ow; p->tk_oh = p->pv_oh; p->tk_otex_new = 1;
            }
        }
        if (p->pv_lut_new) { memcpy(p->tk_lut, p->pv_lut, sizeof p->tk_lut); p->tk_lut_new = 1; }
    }
    pthread_mutex_unlock(&p->lock);
    t->tex = p->tk_tex; t->ntex = p->tk_ntex;
    t->sol = p->tk_sol; t->nsol = p->tk_nsol;
    t->ui = p->tk_ui; t->uw = p->tk_uw; t->uh = p->tk_uh; t->ui_new = p->tk_ui_new;
    t->otex = p->tk_otex; t->ow = p->tk_ow; t->oh = p->tk_oh; t->otex_new = p->tk_otex_new;
    memcpy(t->lut, p->tk_lut, sizeof t->lut); t->lut_new = p->tk_lut_new;
    p->tk_lut_new = p->tk_otex_new = p->tk_ui_new = 0;
}

/* Acquire a swapchain image and record the present pass for the frame being
 * recorded (render thread, inside vkr_flip_submit; `out` is in
 * TRANSFER_SRC_OPTIMAL and goes back to it). */
static void pres_record(VkrContext *c, int slot, VkImage out, VkImageView out_view)
{
    VkrPres *p = c->pres;
    PresTake t;
    VkrOvlVert ui_q[6];
    VkResult r;
    VkViewport vp;
    VkRect2D sc;
    VkClearValue cv;
    VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    long off_lut = -1, off_t = -1, off_s = -1, off_ui = -1, off_uii = -1;
    uint32_t idx = 0, fw, fh, dx, dy, dw, dh, ow, oh;
    float pc[4];
    int use_lut;

    p->cur_img = -1;
    p->acq_wait = 0;
    if (!p->ok)
        return;
    pres_take(p, &t);

    r = vkAcquireNextImageKHR(c->dev, p->sc, 50000000ull, p->acq[slot], VK_NULL_HANDLE, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        p->stale = 1;
        goto done;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        goto done;                      /* no image this frame */
    if (idx >= p->nimg)
        goto done;
    p->cur_img = (int)idx;
    p->acq_wait = 1;

    /* uploads through the frame's staging buffer */
    if (t.lut_new && (off_lut = pres_stage(c, t.lut, sizeof t.lut)) >= 0) {
        if (p->fmt == VK_FORMAT_R8G8B8A8_SRGB || p->fmt == VK_FORMAT_B8G8R8A8_SRGB) {
            /* An sRGB swapchain image encodes linear to sRGB on write: keep
             * the ramp's linear values in the LUT so the image shows the ramp
             * (a driver that offers no UNORM format). */
            uint8_t *b = (uint8_t *)c->buf_map + off_lut;
            int k;
            for (k = 0; k < 256; k++) {
                int ch;
                for (ch = 0; ch < 3; ch++) {
                    float v = b[k * 4 + ch] * (1.0f / 255.0f);
                    v = v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
                    b[k * 4 + ch] = (uint8_t)(v * 255.0f + 0.5f);
                }
            }
        }
        pres_upload(c, p->lut, off_lut, 256, 1, p->lut_ok);
        p->lut_ok = 1;
    }
    if (t.otex_new && t.otex) {
        off_ui = pres_stage(c, t.otex, (size_t)t.ow * t.oh * 4);
        if (off_ui >= 0) {
            if (p->otex_w != t.ow || p->otex_h != t.oh || !p->otex) {
                pres_del_tex(c, &p->otex, &p->otex_mem, &p->otex_view);
                if (make_image(c, VK_FORMAT_R8G8B8A8_UNORM,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, &p->otex, &p->otex_mem, &p->otex_view,
                               t.ow, t.oh)) {
                    p->otex_w = t.ow; p->otex_h = t.oh; p->otex_first = 0;
                }
            }
            if (p->otex) {
                pres_upload(c, p->otex, off_ui, t.ow, t.oh, p->otex_first ? 1 : 0);
                p->otex_first = 1;
            }
        }
    }
    if (t.ui_new && t.ui) {
        off_uii = pres_stage(c, t.ui, (size_t)t.uw * t.uh * 4);
        if (off_uii >= 0) {
            if (p->ui_w != t.uw || p->ui_h != t.uh || !p->ui) {
                pres_del_tex(c, &p->ui, &p->ui_mem, &p->ui_view);
                if (make_image(c, VK_FORMAT_B8G8R8A8_UNORM,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, &p->ui, &p->ui_mem, &p->ui_view,
                               t.uw, t.uh)) {
                    p->ui_w = t.uw; p->ui_h = t.uh; p->ui_first = 0;
                }
            }
            if (p->ui) {
                pres_upload(c, p->ui, off_uii, t.uw, t.uh, p->ui_first ? 1 : 0);
                p->ui_first = 1;
            }
        }
    }

    /* the picture's rectangle in the swapchain image, aspect preserved */
    ow = p->ext.width; oh = p->ext.height;
    fw = c->sw; fh = c->sh;
    if (fw < 1) fw = 1;
    if (fh < 1) fh = 1;
    {
        float sa = (float)fw / (float)fh, ea = (float)ow / (float)oh;
        if (ea > sa) { fh = (uint32_t)((float)oh + 0.5f); fw = (uint32_t)((float)oh * sa + 0.5f); }
        else         { fw = ow; fh = (uint32_t)((float)ow / sa + 0.5f); }
    }
    dw = fw < 1 ? 1 : fw;
    dh = fh < 1 ? 1 : fh;
    dx = (ow - dw) / 2; dy = (oh - dh) / 2;

    /* the UI image as a quad over the picture (pixels = swapchain) */
    if (t.ui && p->ui && p->ui_first) {
        ui_q[0] = (VkrOvlVert){(float)dx, (float)dy, 0, 0, 1, 1, 1, 1};
        ui_q[1] = (VkrOvlVert){(float)(dx + dw), (float)dy, 1, 0, 1, 1, 1, 1};
        ui_q[2] = (VkrOvlVert){(float)(dx + dw), (float)(dy + dh), 1, 1, 1, 1, 1, 1};
        ui_q[3] = (VkrOvlVert){(float)dx, (float)dy, 0, 0, 1, 1, 1, 1};
        ui_q[4] = (VkrOvlVert){(float)(dx + dw), (float)(dy + dh), 1, 1, 1, 1, 1, 1};
        ui_q[5] = (VkrOvlVert){(float)dx, (float)(dy + dh), 0, 1, 1, 1, 1, 1};
    }

    barrier(c, out, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    memset(&cv, 0, sizeof cv);
    cv.color.float32[3] = 1.0f;
    {
        /* RECOMP_VKR_PRES_CLEAR=1: the clearing pass always (A/B). */
        static int force_clear = -1;
        int full = dx == 0 && dy == 0 && dw == ow && dh == oh;
        if (force_clear < 0)
            force_clear = getenv("RECOMP_VKR_PRES_CLEAR") != NULL;
        if (force_clear)
            full = 0;
        bi.renderPass = full ? p->rp_dc : p->rp;
        bi.framebuffer = (full ? p->fb_dc : p->fb)[idx];
    }
    bi.renderArea.offset.x = 0; bi.renderArea.offset.y = 0;
    bi.renderArea.extent = p->ext;
    bi.clearValueCount = 1; bi.pClearValues = &cv;
    vkCmdBeginRenderPass(c->cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);

    /* the frame */
    vp.x = (float)dx; vp.y = (float)dy; vp.width = (float)dw; vp.height = (float)dh;
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    sc.offset.x = (int32_t)dx; sc.offset.y = (int32_t)dy;
    sc.extent.width = dw; sc.extent.height = dh;
    vkCmdSetViewport(c->cmd, 0, 1, &vp);
    vkCmdSetScissor(c->cmd, 0, 1, &sc);
    vkCmdBindPipeline(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipe_blit);
    use_lut = p->lut_ok ? 1 : 0;
    if (c->push_desc) {
        pres_push2(c, p->blit_pl, out_view, p->samp_lin, p->lut_view, p->samp_near);
    } else {
        VkDescriptorImageInfo ii[2];
        VkWriteDescriptorSet w[2];
        memset(w, 0, sizeof w);
        ii[0].sampler = p->samp_lin; ii[0].imageView = out_view; ii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ii[1].sampler = p->samp_near; ii[1].imageView = p->lut_view; ii[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = p->blit_set[slot]; w[0].dstBinding = 0; w[0].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii[0];
        w[1].dstSet = p->blit_set[slot]; w[1].dstBinding = 1; w[1].descriptorCount = 1;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo = &ii[1];
        vkUpdateDescriptorSets(c->dev, 2, w, 0, NULL);
        vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->blit_pl, 0, 1,
                                &p->blit_set[slot], 0, NULL);
    }
    pc[0] = use_lut ? 1.0f : 0.0f; pc[1] = pc[2] = pc[3] = 0.0f;
    vkCmdPushConstants(c->cmd, p->blit_pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
    vkCmdDraw(c->cmd, 3, 1, 0, 0);
    prof_mark_at(c, 4);

    /* the overlays: full swapchain extent */
    vp.x = 0.0f; vp.y = 0.0f; vp.width = (float)ow; vp.height = (float)oh;
    sc.offset.x = 0; sc.offset.y = 0; sc.extent.width = ow; sc.extent.height = oh;
    vkCmdSetViewport(c->cmd, 0, 1, &vp);
    vkCmdSetScissor(c->cmd, 0, 1, &sc);
    vkCmdBindPipeline(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipe_ovl);
    {
        VkDeviceSize voff;
        pc[0] = (float)ow; pc[1] = (float)oh; pc[2] = 0.0f; pc[3] = 0.0f;
        if (t.sol && t.nsol > 0 && (off_s = pres_stage(c, t.sol, (size_t)t.nsol * sizeof *t.sol)) >= 0) {
            vkCmdPushConstants(c->cmd, p->ovl_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
            voff = (VkDeviceSize)off_s;
            vkCmdBindVertexBuffers(c->cmd, 0, 1, &c->buf, &voff);
            vkCmdDraw(c->cmd, (uint32_t)t.nsol, 1, 0, 0);
        }
        if (t.tex && t.ntex > 0 && p->otex
            && (off_t = pres_stage(c, t.tex, (size_t)t.ntex * sizeof *t.tex)) >= 0) {
            if (c->push_desc) {
                pres_push1(c, p->ovl_pl, p->otex_view, p->samp_lin);
            } else {
                pres_dset1(c, p->disc_set[slot], 0, p->otex_view, p->samp_lin);
                vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->ovl_pl, 0, 1,
                                        &p->disc_set[slot], 0, NULL);
            }
            pc[2] = 1.0f;
            vkCmdPushConstants(c->cmd, p->ovl_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
            voff = (VkDeviceSize)off_t;
            vkCmdBindVertexBuffers(c->cmd, 0, 1, &c->buf, &voff);
            vkCmdDraw(c->cmd, (uint32_t)t.ntex, 1, 0, 0);
        }
        if (t.ui && p->ui && p->ui_first
            && (off_ui = pres_stage(c, ui_q, sizeof ui_q)) >= 0) {
            if (c->push_desc) {
                pres_push1(c, p->ovl_pl, p->ui_view, p->samp_near);
            } else {
                pres_dset1(c, p->ui_set[slot], 0, p->ui_view, p->samp_near);
                vkCmdBindDescriptorSets(c->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->ovl_pl, 0, 1,
                                        &p->ui_set[slot], 0, NULL);
            }
            pc[2] = 1.0f;
            vkCmdPushConstants(c->cmd, p->ovl_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
            voff = (VkDeviceSize)off_ui;
            vkCmdBindVertexBuffers(c->cmd, 0, 1, &c->buf, &voff);
            vkCmdDraw(c->cmd, 6, 1, 0, 0);
        }
    }
    prof_mark_at(c, 5);
    vkCmdEndRenderPass(c->cmd);
    barrier(c, out, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
done:
    (void)0;
}
