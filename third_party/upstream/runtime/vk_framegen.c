// Frame generation (TOTK_FRAME_GEN = auto, 2x to 8x; off by default): frames made between each two of the
// game's, from their motion. A C rewrite of Hookshot's gpu/vk/vk_framegen.cpp (https://github.com/NotRexed/Hookshot @
// fab8cb37641714bd839ae83c2a7bc582bedc4d70, GPL-3.0; Auto, the multipliers above 2x, the sets and the display thread from
// https://git.notrexed.dev/Hookshot/Hookshot @ 7191250b7b0f8a4becd79ee086229a2620872fc7) with its shaders
// fg_{luma,flow,median,synth}_spv.h:
//   1. the crop of the window texture is copied into a history image (RGBA8; the game draws over its texture next
//      frame) and reduced to quarter-size luma;
//   2. block matching of the luma against the frame before: a vector per 16x16 pixels within +-32 pixels, then a 3x3 median;
//   3. a frame at each time t between the two blends the last frame moved back and the new one forward along the vectors.
//
// 2x: one made frame at t = 0.5, shown first, then the game's own frame half an interval later.
// Auto and 3x to 8x (vk_fg_record returns 2): two threads as in Hookshot. Auto gives each of the display's refreshes
// between two game frames a frame made at its place between them (fg_pace_auto_slots), shown one game frame time later
// at its refresh's time; a refresh next to a game frame shows that frame itself.
//
// Every frame goes through the whole present chain (colour, FSR, SMAA, HDR, PS5 Zonai overlay), so the overlay is never
// interpolated. Any failure turns the pass off for the session with one log line, and the present goes on normally.
#include "vk.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "fg_flow_spv.h"
#include "fg_luma_spv.h"
#include "fg_median_spv.h"
#include "fg_pace.h"
#include "fg_synth_spv.h"
#include "flight.h"
#include "host.h"
#include "platform/platform.h"
#include "ui/menu.h"   // gfx_window_present_mode

#define HIST_FMT VK_FORMAT_R8G8B8A8_UNORM
#define SETS 3   // one shown, one waiting its place on the line, one being made: the display thread never holds the game back

typedef struct {
    VkImage img;
    VmaAllocation alloc;
    VkImageView view;
} Image;

typedef struct {
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkPipeline pipe;
    uint32_t samplers;
} Pipe;

typedef struct {
    Image frame[FG_MAX_MULT];
    int n, timed;
    int game[FG_MAX_MULT];
    int64_t due[FG_MAX_MULT];
    uint32_t w, h;
    VkFormat fmt;
    uint64_t frame_no;
    int busy;
} Set;

static struct {
    int tried, dead, said;
    PFN_vkCmdPushDescriptorSetKHR push;
    Pipe luma, flow, median, synth;
    VkSampler nearest, linear;
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkFence fence;
    Image hist[2], luma_img[2], flow_img[2], made;
    Set sets[SETS];
    int frames;
    int next_set;
    int64_t slot_next;
    int said_n;
    uint64_t said_at;
    uint32_t w, h;
    VkFormat img_fmt;
    VkFormat fmt_ok;
    VkFormat fmt_bad;
    int cur;
    int shown;
    int have_prev, fresh;
    uint64_t last_at;
    int64_t interval;
    uint64_t t0, real, made_n, no_hist, hitch, over, crop, cut, late, set_waits;
} S;

static PlatMutex fgl = PLAT_MUTEX_INIT;
enum { SAY_MODE = 2, SAY_FMT = 8, SAY_BLIT = 16, SAY_SLOW = 32 };

static struct {
    PlatMutex mu;
    PlatCond cv;
    int jobs[SETS], at_head, count;
    int64_t job_at[SETS];
    int started, dead;
    uint64_t gen;
} D = {.mu = PLAT_MUTEX_INIT, .cv = PLAT_COND_INIT};

#define FG_HUD_CAP 256
static struct {
    PlatMutex mu;
    uint64_t ts[FG_HUD_CAP];
    uint8_t made[FG_HUD_CAP];
    uint32_t head, count;
    uint64_t first_ts;
} H = {.mu = PLAT_MUTEX_INIT};

static void hud_reset(void) {
    plat_mutex_lock(&H.mu);
    H.head = 0;
    H.count = 0;
    H.first_ts = 0;
    plat_mutex_unlock(&H.mu);
}

static void hud_note_present(uint64_t now_ns, int is_made) {
    plat_mutex_lock(&H.mu);
    if (!H.first_ts) H.first_ts = now_ns;
    H.ts[H.head] = now_ns;
    H.made[H.head] = (uint8_t)(is_made ? 1 : 0);
    H.head = (H.head + 1u) % FG_HUD_CAP;
    if (H.count < FG_HUD_CAP) H.count++;
    plat_mutex_unlock(&H.mu);
}

static void fg_wait_until(uint64_t at) {
    uint64_t now = kern_now_ns();
    if (at > now + 1500000ull) plat_wait_ns(at - now - 1000000ull);
    while (kern_now_ns() < at) plat_yield();
}

static void say(int bit, const char *msg, int arg) {
    if (S.said & bit) return;
    S.said |= bit;
    rt_log(msg, arg);
}

static void display_idle(void) {
    plat_mutex_lock(&D.mu);
    for (;;) {
        int busy = D.count;
        for (int i = 0; i < SETS; i++) busy |= S.sets[i].busy;
        if (!busy || D.dead || !D.started) break;
        plat_cond_wait_ms(&D.cv, &D.mu, 100);
    }
    plat_mutex_unlock(&D.mu);
}

static VkResult make_pipe(VkCtx *c, Pipe *p, const uint32_t *code, size_t size, uint32_t samplers, uint32_t push) {
    VkDescriptorSetLayoutBinding b[4];
    for (uint32_t i = 0; i <= samplers; i++)
        b[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                              .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    b[samplers].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = samplers + 1, .pBindings = b};
    VkResult r = vkCreateDescriptorSetLayout(c->device, &dci, NULL, &p->dsl);
    if (r != VK_SUCCESS) return r;
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, push};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &p->dsl, .pushConstantRangeCount = push ? 1 : 0, .pPushConstantRanges = &pr};
    if ((r = vkCreatePipelineLayout(c->device, &li, NULL, &p->layout)) != VK_SUCCESS) return r;
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
    VkShaderModule m = VK_NULL_HANDLE;
    if ((r = vkCreateShaderModule(c->device, &mi, NULL, &m)) != VK_SUCCESS) return r;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = p->layout};
    r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, &p->pipe);
    vkDestroyShaderModule(c->device, m, NULL);
    p->samplers = samplers;
    return r;
}

static void free_pipe(VkCtx *c, Pipe *p) {
    if (p->pipe) vkDestroyPipeline(c->device, p->pipe, NULL);
    if (p->layout) vkDestroyPipelineLayout(c->device, p->layout, NULL);
    if (p->dsl) vkDestroyDescriptorSetLayout(c->device, p->dsl, NULL);
    memset(p, 0, sizeof *p);
}

static void free_image(VkCtx *c, Image *i) {
    if (i->view) vkDestroyImageView(c->device, i->view, NULL);
    if (i->img) vmaDestroyImage(c->vma, i->img, i->alloc);
    memset(i, 0, sizeof *i);
}

static int make_image(VkCtx *c, Image *i, VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage) {
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                            .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (vmaCreateImage(c->vma, &ci, &ai, &i->img, &i->alloc, NULL) != VK_SUCCESS) {
        i->img = VK_NULL_HANDLE;
        return 0;
    }
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i->img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (vkCreateImageView(c->device, &vi, NULL, &i->view) != VK_SUCCESS) {
        i->view = VK_NULL_HANDLE;
        free_image(c, i);
        return 0;
    }
    return 1;
}

static void free_images(VkCtx *c) {
    for (int i = 0; i < 2; i++) free_image(c, &S.hist[i]), free_image(c, &S.luma_img[i]), free_image(c, &S.flow_img[i]);
    free_image(c, &S.made);
    for (int s = 0; s < SETS; s++)
        for (int i = 0; i < FG_MAX_MULT; i++) free_image(c, &S.sets[s].frame[i]);
    S.w = S.h = 0;
    S.frames = 0;
    S.have_prev = 0;
}

static void free_all(VkCtx *c) {
    free_images(c);
    free_pipe(c, &S.luma), free_pipe(c, &S.flow), free_pipe(c, &S.median), free_pipe(c, &S.synth);
    if (S.nearest) vkDestroySampler(c->device, S.nearest, NULL);
    if (S.linear) vkDestroySampler(c->device, S.linear, NULL);
    if (S.fence) vkDestroyFence(c->device, S.fence, NULL);
    if (S.pool) vkDestroyCommandPool(c->device, S.pool, NULL);
    S.nearest = S.linear = VK_NULL_HANDLE, S.fence = VK_NULL_HANDLE, S.pool = VK_NULL_HANDLE, S.cb = VK_NULL_HANDLE;
}

static int fail(VkCtx *c, const char *what) {
    rt_log("fg: %s: off", what);
    S.dead = 1;
    display_idle();
    vk_sync_flush_submits();
    vk_queue_lock();
    vkDeviceWaitIdle(c->device);
    vk_queue_unlock();
    free_all(c);
    return 0;
}

static int init(VkCtx *c) {
    S.tried = 1;
    S.push = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(c->device, "vkCmdPushDescriptorSetKHR");
    if (!S.push) return fail(c, "no push descriptors");
    const struct { VkFormat f; VkFormatFeatureFlags need; } fmts[] = {
        {VK_FORMAT_R16_SFLOAT, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT},
        {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT},
        {HIST_FMT, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                       VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                       VK_FORMAT_FEATURE_BLIT_DST_BIT},
    };
    for (size_t i = 0; i < sizeof fmts / sizeof *fmts; i++) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(c->phys, fmts[i].f, &fp);
        if ((fp.optimalTilingFeatures & fmts[i].need) != fmts[i].need) {
            char msg[96];
            snprintf(msg, sizeof msg, "format %d lacks storage, sampled or blit support", (int)fmts[i].f);
            return fail(c, msg);
        }
    }
    const struct { Pipe *p; const char *name; const uint32_t *code; size_t size; uint32_t samplers, push; } pipes[] = {
        {&S.luma, "luma", fg_luma_spv, sizeof fg_luma_spv, 1, 8},
        {&S.flow, "flow", fg_flow_spv, sizeof fg_flow_spv, 2, 0},
        {&S.median, "median", fg_median_spv, sizeof fg_median_spv, 1, 0},
        {&S.synth, "synth", fg_synth_spv, sizeof fg_synth_spv, 3, 12},
    };
    for (size_t i = 0; i < sizeof pipes / sizeof *pipes; i++) {
        VkResult r = make_pipe(c, pipes[i].p, pipes[i].code, pipes[i].size, pipes[i].samplers, pipes[i].push);
        if (r != VK_SUCCESS) {
            char msg[64];
            snprintf(msg, sizeof msg, "pipeline %s not made (%d): off for this session", pipes[i].name, (int)r);
            rt_log("fg: %s", msg);
            S.dead = 1;
            free_all(c);
            return 0;
        }
    }
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                              .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.25f};
    VkSamplerCreateInfo li = si;
    li.magFilter = li.minFilter = VK_FILTER_LINEAR;
    VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                  .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = c->gfx_family};
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    VkResult r = vkCreateSampler(c->device, &si, NULL, &S.nearest);
    if (r == VK_SUCCESS) r = vkCreateSampler(c->device, &li, NULL, &S.linear);
    if (r == VK_SUCCESS) r = vkCreateCommandPool(c->device, &pi, NULL, &S.pool);
    if (r == VK_SUCCESS) {
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = S.pool,
                                          .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        r = vkAllocateCommandBuffers(c->device, &ai, &S.cb);
    }
    if (r == VK_SUCCESS) r = vkCreateFence(c->device, &fi, NULL, &S.fence);
    if (r != VK_SUCCESS) {
        char msg[64];
        snprintf(msg, sizeof msg, "set-up failed (%d)", (int)r);
        return fail(c, msg);
    }
    return 1;
}

// TOTK_FRAME_GEN: 0 off, 1 Auto, 2 to FG_MAX_MULT the fixed multiplier. Another value is off.
static int fg_mode(void) {
    const char *v = cfg_value("TOTK_FRAME_GEN");
    if (!v || !*v) return 0;
    if (!strcmp(v, "auto")) return 1;
    if (v[0] >= '2' && v[0] <= '0' + FG_MAX_MULT && v[1] == 'x' && !v[2]) return v[0] - '0';
    return 0;
}

int vk_fg_active_mode(void) {
    if (S.dead) return 0;
    return fg_mode();
}

int vk_fg_hud_stats(float *shown_fps, float *made_fps) {
    if (shown_fps) *shown_fps = 0.0f;
    if (made_fps) *made_fps = 0.0f;
    int mode = vk_fg_active_mode();
    if (!mode) return 0;
    uint64_t now = kern_now_ns();
    uint64_t cutoff = now > 1000000000ull ? now - 1000000000ull : 0;
    uint32_t total = 0, gen = 0;
    uint64_t first_ts = 0;
    plat_mutex_lock(&H.mu);
    first_ts = H.first_ts;
    for (uint32_t i = 0; i < H.count; i++) {
        uint32_t idx = (H.head + FG_HUD_CAP - 1u - i) % FG_HUD_CAP;
        if (H.ts[idx] < cutoff) break;
        total++;
        if (H.made[idx]) gen++;
    }
    plat_mutex_unlock(&H.mu);
    if (total > 0 && first_ts > 0 && now > first_ts) {
        double win = (double)(now - first_ts) / 1e9;
        if (win > 1.0) win = 1.0;
        if (win >= 0.2) {
            if (shown_fps) *shown_fps = (float)((double)total / win);
            if (made_fps) *made_fps = (float)((double)gen / win);
        }
    }
    return mode;
}

static int ensure_images(VkCtx *c, uint32_t w, uint32_t h, int frames, int mode, VkFormat f) {
    if (S.w == w && S.h == h && S.frames == frames && S.img_fmt == f) return 1;
    if (S.w) {
        display_idle();
        vk_sync_flush_submits();
        vk_queue_lock();
        vkDeviceWaitIdle(c->device);
        vk_queue_unlock();
    }
    free_images(c);
    uint32_t qw = (w + 3) / 4, qh = (h + 3) / 4, cw = (qw + 3) / 4, ch = (qh + 3) / 4;
    const VkImageUsageFlags work = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    int ok = 1;
    if (!frames) ok = make_image(c, &S.made, f, w, h, work | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    for (int s = 0; s < SETS && ok; s++)
        for (int i = 0; i < frames && ok; i++)
            ok = make_image(c, &S.sets[s].frame[i], f, w, h,
                            work | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    for (int i = 0; i < 2 && ok; i++)
        ok = make_image(c, &S.hist[i], f, w, h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                          VK_IMAGE_USAGE_TRANSFER_SRC_BIT) &&
             make_image(c, &S.luma_img[i], VK_FORMAT_R16_SFLOAT, qw, qh, work) &&
             make_image(c, &S.flow_img[i], VK_FORMAT_R16G16B16A16_SFLOAT, cw, ch, work);
    if (!ok) {
        char msg[64];
        snprintf(msg, sizeof msg, "images %ux%u not made", w, h);
        return fail(c, msg);
    }
    S.w = w, S.h = h, S.frames = frames, S.img_fmt = f, S.fresh = 1;
    if (mode == 1)
        rt_log("fg: frame generation Auto on: a frame for each display refresh (%.0f Hz; up to %d per game frame), "
               "made at %ux%u, history RGBA8, %d sets", gfx_window_refresh_hz(), frames, w, h, SETS);
    else if (frames)
        rt_log("fg: frame generation %dx on: made at %ux%u, history RGBA8, %d sets", mode, w, h, SETS);
    else
        rt_log("fg: frame generation 2x on: made at %ux%u, history RGBA8", w, h);
    return 1;
}

static void full_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier2 m = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
                          .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          .dstAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &m};
    vkCmdPipelineBarrier2(cb, &d);
}

static void to_general(VkCommandBuffer cb) {
    enum { MOST = 7 + SETS * FG_MAX_MULT };
    const Image *all[MOST] = {&S.hist[0], &S.hist[1], &S.luma_img[0], &S.luma_img[1], &S.flow_img[0], &S.flow_img[1]};
    uint32_t n = 6;
    if (!S.frames) all[n++] = &S.made;
    for (int s = 0; s < SETS; s++)
        for (int i = 0; i < S.frames; i++) all[n++] = &S.sets[s].frame[i];
    VkImageMemoryBarrier2 b[MOST];
    for (uint32_t i = 0; i < n; i++)
        b[i] = (VkImageMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                       .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                       .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                       .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                                       .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                       .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                       .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = all[i]->img,
                                       .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = n, .pImageMemoryBarriers = b};
    vkCmdPipelineBarrier2(cb, &d);
}

static void pass(VkCommandBuffer cb, const Pipe *p, const VkDescriptorImageInfo *in, VkImageView out, uint32_t w,
                 uint32_t h, const void *push, uint32_t push_bytes) {
    VkDescriptorImageInfo oi = {VK_NULL_HANDLE, out, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet ws[4];
    for (uint32_t i = 0; i <= p->samplers; i++)
        ws[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i, .descriptorCount = 1,
                                       .descriptorType = i < p->samplers ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                                                         : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       .pImageInfo = i < p->samplers ? &in[i] : &oi};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p->pipe);
    S.push(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p->layout, 0, p->samplers + 1, ws);
    if (push_bytes) vkCmdPushConstants(cb, p->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes, push);
    vkCmdDispatch(cb, (w + 7) / 8, (h + 7) / 8, 1);
    full_barrier(cb);
}

static void log_stats(uint64_t now) {
    if (!S.t0) S.t0 = now;
    if (now - S.t0 < 5000000000ull) return;
    double s = (double)(now - S.t0) / 1e9;
    if (S.frames)
        rt_log("fg: %.1f s: real %.1f fps, made %u (%.1f/s); no_hist %u, hitch %u, over %u, crop %u, set_waits %u",
               s, (double)S.real / s, (unsigned)S.made_n, (double)S.made_n / s, (unsigned)S.no_hist,
               (unsigned)S.hitch, (unsigned)S.over, (unsigned)S.crop, (unsigned)S.set_waits);
    else
        rt_log("fg: %.1f s: real %.1f fps, shown %.1f fps, made %u; skipped: no_hist %u, hitch %u, over %u, crop %u; "
               "cut %u, late %u",
               s, (double)S.real / s, (double)(S.real + S.made_n) / s, (unsigned)S.made_n, (unsigned)S.no_hist,
               (unsigned)S.hitch, (unsigned)S.over, (unsigned)S.crop, (unsigned)S.cut, (unsigned)S.late);
    S.t0 = now, S.real = S.made_n = S.no_hist = S.hitch = S.over = S.crop = S.cut = S.late = S.set_waits = 0;
}

static void display_main(void *arg) {
    (void)arg;
    int64_t interval = 16666667, last_at = 0, next_show = 0, shown_at = 0, since = 0;
    int on_time = 0, late = 0, skipped = 0, hist[6] = {0};
    plat_mutex_lock(&D.mu);
    for (;;) {
        while (!D.count) plat_cond_wait(&D.cv, &D.mu);
        const int si = D.jobs[D.at_head];
        const int64_t at = D.job_at[D.at_head];
        const uint64_t gen = D.gen;
        D.at_head = (D.at_head + 1) % SETS, D.count--;
        plat_mutex_unlock(&D.mu);
        Set *st = &S.sets[si];
        if (last_at) {
            const int64_t d = at - last_at;
            if (d > 0 && !fg_pace_hitch(d)) interval = fg_pace_interval(interval, d);
        }
        last_at = at;
        if (!since) since = at;
        if (at - since > 5000000000ll) {
            rt_log("fg: display: %d on time, %d late (>2 ms), %d made skipped; apart <7:%d 7-9:%d 9-12:%d 12-17:%d 17-25:%d >25:%d",
                   on_time, late, skipped, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5]);
            memset(hist, 0, sizeof hist);
            on_time = late = skipped = 0, since = at;
        }
        const int timed = st->timed, shown = st->n;
        int tag = shown - 1;
        for (int k = 0; k < shown; k++)
            if (st->game[k]) tag = k;
        const int64_t step = interval / (shown > 1 ? shown : 1);
        for (int k = 0; k < shown; k++) {
            if (!st->game[k] && k != tag) {
                plat_mutex_lock(&D.mu);
                const int newer = D.count > 0;
                plat_mutex_unlock(&D.mu);
                if (newer) {
                    skipped++;
                    continue;
                }
            }
            const int64_t now = (int64_t)kern_now_ns();
            const int64_t due = fg_pace_show_due(timed, st->due[k], next_show, now, at, interval, step);
            fg_wait_until((uint64_t)due);
            const int64_t t = (int64_t)kern_now_ns();
            gfx_window_start();
            vk_present_lock();
            plat_mutex_lock(&D.mu);
            const int live = !D.dead && gen == D.gen;
            plat_mutex_unlock(&D.mu);
            if (live) {
                if (k == tag && st->frame_no) vk_thumbs_frame(st->frame_no);
                vk_present_image_held(st->frame[k].img, VK_IMAGE_LAYOUT_GENERAL, st->fmt, (int)st->w, (int)st->h, NULL);
                hud_note_present((uint64_t)t, !st->game[k]);
            }
            vk_present_unlock();
            if (shown_at) {
                const int64_t d = t - shown_at;
                hist[d < 7000000 ? 0 : d < 9000000 ? 1 : d < 12000000 ? 2 : d < 17000000 ? 3 : d < 25000000 ? 4 : 5]++;
            }
            shown_at = t;
            next_show = t + step;
            if (t - due > 2000000) late++;
            else on_time++;
        }
        plat_mutex_lock(&D.mu);
        st->busy = 0;
        plat_cond_broadcast(&D.cv);
    }
}

static int record(VkImage src, VkFormat fmt, int w, int h, const int crop[4], uint64_t frame_no) {
    VkCtx *c = vk_ctx();
    if (S.dead || !c) return 0;
    if (gfx_window_closing()) return 0;
    const int mode = fg_mode();
    if (!mode) {
        if (S.w) {
            display_idle();
            vk_sync_flush_submits();
            vk_queue_lock();
            vkDeviceWaitIdle(c->device);
            vk_queue_unlock();
            free_images(c);
        }
        hud_reset();
        S.last_at = 0;
        return 0;
    }
    int cx = 0, cy = 0, cw = w, ch = h;
    if (crop && crop[2] > 0 && crop[3] > 0) cx = crop[0], cy = crop[1], cw = crop[2], ch = crop[3];
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx + cw > w) cw = w - cx;
    if (cy + ch > h) ch = h - cy;
    if (cw <= 0 || ch <= 0) return 0;

    const char *pmode = gfx_window_present_mode();
    int skip = 0;
    if (fmt != VK_FORMAT_R8G8B8A8_UNORM && fmt != VK_FORMAT_B8G8R8A8_UNORM &&
        fmt != VK_FORMAT_R8G8B8A8_SRGB && fmt != VK_FORMAT_B8G8R8A8_SRGB)
        skip = 1, say(SAY_FMT, "fg: window texture format %d is not 8-bit RGBA/BGRA: no made frames", (int)fmt);
    else if (!pmode || !*pmode) skip = 1;
    // PS5 VK_KHR_display exposes only VK_PRESENT_MODE_FIFO_KHR; allow Auto (mode=1) and 2x (mode=2) over FIFO
    // because both pace strictly within the display's refresh cadence (fg_pace_auto_slots / fg_pace_over_refresh).
    else if (mode != 1 && mode != 2 && strcmp(pmode, "mailbox") && strcmp(pmode, "immediate"))
        skip = 1, say(SAY_MODE, "fg: present mode fifo: 3x+ needs mailbox or immediate", 0);
    if (skip) {
        S.have_prev = 0, S.last_at = 0;
        return 0;
    }
    if (!S.tried) {
        if (!init(c)) return 0;
        plat_mutex_lock(&D.mu);
        D.dead = 0;
        plat_mutex_unlock(&D.mu);
    }
    if (fmt != S.fmt_ok) {
        if (fmt != S.fmt_bad) {
            VkFormatProperties fp;
            vkGetPhysicalDeviceFormatProperties(c->phys, fmt, &fp);
            S.fmt_bad = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) ? 0 : fmt;
        }
        if (fmt == S.fmt_bad) {
            say(SAY_BLIT, "fg: format %d has no blit source: no made frames", (int)fmt);
            S.have_prev = 0, S.last_at = 0;
            return 0;
        }
        S.fmt_ok = fmt;
    }
    uint64_t now = kern_now_ns();
    const uint64_t before = S.last_at;
    int64_t gap = S.last_at ? (int64_t)(now - S.last_at) : 0;
    int hitch = S.last_at && fg_pace_hitch(gap);
    S.last_at = now;
    log_stats(now);
    if (gap && !hitch) S.interval = fg_pace_interval(S.interval, gap);
    if (S.w && ((uint32_t)cw != S.w || (uint32_t)ch != S.h)) S.crop++;
    if (hitch) S.hitch++;
    const double hz = gfx_window_refresh_hz();
    const int frames = mode == 2 ? 0 : mode == 1 ? fg_pace_auto_cap(hz) : mode;
    if (!ensure_images(c, (uint32_t)cw, (uint32_t)ch, frames, mode, HIST_FMT)) return 0;
    int blend = S.have_prev && !hitch;
    if (!frames && blend && fg_pace_over_refresh(S.interval, hz)) blend = 0, S.over++;
    if (!blend && !hitch && !S.fresh && !S.have_prev) S.no_hist++;
    S.real++;

    Set *st = NULL;
    float t[FG_MAX_MULT];
    int n = 0, any_made = blend;
    if (frames) {
        plat_mutex_lock(&D.mu);
        const uint64_t wait0 = kern_now_ns();
        S.set_waits += S.sets[S.next_set].busy && !D.dead;
        while (S.sets[S.next_set].busy && !D.dead) plat_cond_wait_ms(&D.cv, &D.mu, 100);
        const uint64_t waited = kern_now_ns() - wait0;
        const int dead = D.dead;
        st = &S.sets[S.next_set];
        st->busy = !dead;
        S.next_set = (S.next_set + 1) % SETS;
        plat_mutex_unlock(&D.mu);
        if (dead) return 0;
        if (waited > 1000000000ull) say(SAY_SLOW, "fg: a set waited over 1 s for the display thread", 0);

        st->timed = mode == 1;
        if (blend && mode == 1) {
            int64_t at[FG_MAX_MULT];
            n = fg_pace_auto_slots((int64_t)before, (int64_t)now, (int64_t)(1e9 / (hz > 0 ? hz : 60.0)), &S.slot_next, t, at,
                                   S.frames);
            for (int k = 0; k < n; k++) st->game[k] = t[k] > 0.999f, st->due[k] = at[k] + S.interval;
        } else if (blend) {
            n = fg_pace_fixed_frames(mode, hz, S.interval);
            if (n != S.said_n && (!S.said_n || now - S.said_at > 5000000000ull)) {
                if (n < mode)
                    rt_log("fg: %dx asked, %dx made (%.0f Hz over %.0f fps)", mode, n, hz,
                           S.interval > 0 ? 1e9 / (double)S.interval : 0.0);
                else if (S.said_n) rt_log("fg: %dx made", n);
                S.said_n = n, S.said_at = now;
            }
            if (n < 2) S.over++;
            for (int k = 0; k < n; k++) st->game[k] = k == n - 1, t[k] = (float)(k + 1) / (float)n;
        } else {
            n = 1, st->game[0] = 1, t[0] = 1.0f, st->due[0] = (int64_t)now + S.interval;
            S.slot_next = (int64_t)now + (int64_t)(1e9 / (hz > 0 ? hz : 60.0));
        }
        st->n = n, st->w = (uint32_t)cw, st->h = (uint32_t)ch, st->fmt = S.img_fmt, st->frame_no = frame_no;
        any_made = 0;
        for (int k = 0; k < n; k++) any_made |= !st->game[k];
    }

    if (vkWaitForFences(c->device, 1, &S.fence, VK_TRUE, 5000000000ull) != VK_SUCCESS) {
        if (st) {
            plat_mutex_lock(&D.mu);
            st->busy = 0;
            plat_mutex_unlock(&D.mu);
        }
        return fail(c, "fence wait timed out");
    }
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkResetCommandBuffer(S.cb, 0);
    vkBeginCommandBuffer(S.cb, &bi);
    VkCommandBuffer cb = S.cb;
    if (S.fresh) to_general(cb);
    S.fresh = 0;
    const int cur = S.cur, prev = cur ^ 1;
    const uint32_t uw = (uint32_t)cw, uh = (uint32_t)ch, qw = (uw + 3) / 4, qh = (uh + 3) / 4, fw = (qw + 3) / 4,
                   fh = (qh + 3) / 4;
    full_barrier(cb);
    VkImageBlit region = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                          .srcOffsets = {{cx, cy, 0}, {cx + cw, cy + ch, 1}},
                          .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstOffsets = {{0, 0, 0}, {cw, ch, 1}}};
    vkCmdBlitImage(cb, src, VK_IMAGE_LAYOUT_GENERAL, S.hist[cur].img, VK_IMAGE_LAYOUT_GENERAL, 1, &region, VK_FILTER_NEAREST);
    full_barrier(cb);
    const VkImageLayout G = VK_IMAGE_LAYOUT_GENERAL;
    const struct { int32_t pq; float white; } luma_push = {0, 0.0f};
    VkDescriptorImageInfo in[3];
    in[0] = (VkDescriptorImageInfo){S.nearest, S.hist[cur].view, G};
    pass(cb, &S.luma, in, S.luma_img[cur].view, qw, qh, &luma_push, sizeof luma_push);

    if (any_made) {
        in[0] = (VkDescriptorImageInfo){S.nearest, S.luma_img[prev].view, G};
        in[1] = (VkDescriptorImageInfo){S.nearest, S.luma_img[cur].view, G};
        pass(cb, &S.flow, in, S.flow_img[0].view, fw, fh, NULL, 0);
        in[0] = (VkDescriptorImageInfo){S.nearest, S.flow_img[0].view, G};
        pass(cb, &S.median, in, S.flow_img[1].view, fw, fh, NULL, 0);
        in[0] = (VkDescriptorImageInfo){S.linear, S.hist[prev].view, G};
        in[1] = (VkDescriptorImageInfo){S.linear, S.hist[cur].view, G};
        in[2] = (VkDescriptorImageInfo){S.nearest, S.flow_img[1].view, G};
        if (!frames) {
            const struct { float t; int32_t pq; float white; } half = {0.5f, 0, 0.0f};
            pass(cb, &S.synth, in, S.made.view, uw, uh, &half, sizeof half);
            S.made_n++;
        }
        for (int k = 0; k < n; k++)
            if (!st->game[k]) {
                const struct { float t; int32_t pq; float white; } sp = {t[k], 0, 0.0f};
                pass(cb, &S.synth, in, st->frame[k].view, uw, uh, &sp, sizeof sp);
                S.made_n++;
            }
    }
    for (int k = 0; k < n; k++)
        if (st->game[k]) {
            const VkImageCopy cp = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                    {0, 0, 0}, {uw, uh, 1}};
            vkCmdCopyImage(cb, S.hist[cur].img, G, st->frame[k].img, G, 1, &cp);
        }
    if (frames) full_barrier(cb);
    vkEndCommandBuffer(cb);
    VkCommandBufferSubmitInfo cbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cb};
    VkSubmitInfo2 si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .commandBufferInfoCount = 1, .pCommandBufferInfos = &cbi};
    vkResetFences(c->device, 1, &S.fence);
    vk_sync_flush_submits();
    vk_queue_lock();
    VkResult r = vkQueueSubmit2(c->gfx_queue, 1, &si, S.fence);
    vk_queue_unlock();
    if (r != VK_SUCCESS) {
        if (st) {
            plat_mutex_lock(&D.mu);
            st->busy = 0;
            plat_mutex_unlock(&D.mu);
        }
        char msg[64];
        snprintf(msg, sizeof msg, "submit failed (%d)", (int)r);
        return fail(c, msg);
    }
    S.shown = cur;
    S.cur = prev;
    S.have_prev = 1;
    if (!frames) {
        if (!blend) hud_note_present(now, 0);
        return blend;
    }

    plat_mutex_lock(&D.mu);
    if (!D.started) {
        if (!plat_thread_spawn(display_main, NULL, "vk fg display", 0)) {
            st->busy = 0;
            plat_mutex_unlock(&D.mu);
            return fail(c, "cannot start the display thread");
        }
        D.started = 1;
    }
    const int tail = (D.at_head + D.count) % SETS;
    D.jobs[tail] = (int)(st - S.sets), D.job_at[tail] = (int64_t)now, D.count++;
    plat_cond_broadcast(&D.cv);
    plat_mutex_unlock(&D.mu);
    return 2;
}

int vk_fg_record(VkImage src, VkFormat fmt, int w, int h, const int crop[4], uint64_t frame_no) {
    plat_mutex_lock(&fgl);
    int r = record(src, fmt, w, h, crop, frame_no);
    if (r != 2) display_idle();
    plat_mutex_unlock(&fgl);
    return r;
}

void vk_fg_show(int (*pending)(void), uint64_t frame) {
    plat_mutex_lock(&fgl);
    VkImage made = S.made.img, real = S.hist[S.shown].img;
    int w = (int)S.w, h = (int)S.h;
    const VkFormat fmt = S.img_fmt;
    int64_t interval = S.interval;
    plat_mutex_unlock(&fgl);
    if (!made || !real) return;
    vk_present_image(made, VK_IMAGE_LAYOUT_GENERAL, fmt, w, h, NULL);
    uint64_t made_at = kern_now_ns();
    hud_note_present(made_at, 1);
    if (frame) vk_thumbs_frame(frame);
    vk_present_blit(real, VK_IMAGE_LAYOUT_GENERAL, fmt, w, h, NULL);
    uint64_t due = (uint64_t)fg_pace_due((int64_t)made_at, interval), now;
    int cut = 0;
    while ((now = kern_now_ns()) < due) {
        if (pending()) {
            cut = 1;
            break;
        }
        uint64_t step = due - now;
        plat_wait_ns(step > 1000000ull ? 1000000ull : step);
    }
    vk_present_flip();
    hud_note_present(kern_now_ns(), 0);
    plat_mutex_lock(&fgl);
    S.cut += cut;
    S.late += now > due + 2000000ull;
    plat_mutex_unlock(&fgl);
}

void vk_fg_release(void) {
    plat_mutex_lock(&D.mu);
    D.gen++;
    D.dead = 1;
    for (int s = 0; s < SETS; s++) S.sets[s].busy = 0;
    D.count = 0;
    plat_cond_broadcast(&D.cv);
    plat_mutex_unlock(&D.mu);
    VkCtx *c = vk_ctx();
    plat_mutex_lock(&fgl);
    if (c && S.tried) {
        free_all(c);
        memset(&S, 0, sizeof S);
    }
    hud_reset();
    plat_mutex_unlock(&fgl);
}
