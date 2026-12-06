/*
 * hwai-ps5-recomp — Custom PS5-Only Zonai In-Game Menu & L3+R3 FPS Telemetry HUD.
 * Replaces upstream ui/menu.cpp on PS5 with zero edits to hwaoi-recomp:
 *   - Styled after the Age of Imprisonment HUD: Deep Zonai Obsidian (#0c1211),
 *     Sacred Jade (#1f7a5c / #2dc997), Relic Gold (#e2be62 / #f5dc8c), and
 *     Warm Ancient Ivory (#f3ede0) with procedural concentric Zonai ring accents.
 *   - L3 + R3 cycles the custom Zonai FPS/Telemetry HUD (Off -> Compact Pill -> Full PS5 Card).
 *   - Touchpad + Options opens the PS5-only Settings Menu (zero PC-only options).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <atomic>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_vulkan.h"

#include "port_menu_font_data.h"
static_assert(sizeof(roboto_ttf) > 100000, "Roboto-Medium.ttf must be embedded");

extern "C" {
#include "cfg.h"
#include "input.h"
#include "perfmon.h"
#include "platform/platform.h"
#include "port_plat_ps5.h"
#include "ui/menu.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void vk_queue_lock(void);
void vk_queue_unlock(void);
int vk_fg_hud_stats(float *shown_fps, float *made_fps);
int port_pad_slot_connected(int slot);
int32_t sceSystemServiceParamGetInt(int32_t paramId, int32_t *value) __attribute__((weak));
}

/* Upstream cfg.c expects its internal 5-char key prefix when calling cfg_value/cfg_set. */
static const char *cfg_k(char buf[64], const char *bare) {
    static const char pfx[6] = {'T', 'O', 'T', 'K', '_', '\0'};
    snprintf(buf, 64, "%s%s", pfx, bare);
    return buf;
}

static const char *cfg_v(const char *bare) {
    char k[64];
    const char *v = cfg_value(cfg_k(k, bare));
    return v ? v : "";
}

static void cfg_s(const char *bare, const char *val) {
    char k[64];
    cfg_set(cfg_k(k, bare), val);
}

/* ---- PS5 System Language Detection (ES / EN) ---- */
static int g_lang_cached = -1;
static int is_es(void) {
    if (g_lang_cached >= 0) return g_lang_cached;
    const char *lang_cfg = cfg_v("LANG");
    if (lang_cfg && (strncmp(lang_cfg, "es", 2) == 0)) {
        g_lang_cached = 1;
        return 1;
    }
    if (lang_cfg && (strncmp(lang_cfg, "en", 2) == 0)) {
        g_lang_cached = 0;
        return 0;
    }
    int32_t sys_lang = 1;
    if (sceSystemServiceParamGetInt && sceSystemServiceParamGetInt(1, &sys_lang) == 0) {
        /* PS5 system language: 4 = Spanish (Spain), 20 = Spanish (Latin America). */
        g_lang_cached = (sys_lang == 4 || sys_lang == 20) ? 1 : 0;
        return g_lang_cached;
    }
    g_lang_cached = 1;
    return 1;
}

/* ---- Zonai Palette (shared with PS5HwaiBuilder GUI) ---- */
static const ImU32 COL_OBSIDIAN_BG   = IM_COL32(11, 17, 16, 236);
static const ImU32 COL_PANEL_BG      = IM_COL32(17, 26, 24, 244);
static const ImU32 COL_ROW_IDLE      = IM_COL32(22, 34, 31, 210);
static const ImU32 COL_ROW_ACTIVE    = IM_COL32(28, 86, 67, 235);
static const ImU32 COL_JADE          = IM_COL32(36, 152, 114, 255);
static const ImU32 COL_JADE_BRIGHT   = IM_COL32(60, 214, 160, 255);
static const ImU32 COL_GOLD          = IM_COL32(226, 190, 98, 255);
static const ImU32 COL_GOLD_GLOW     = IM_COL32(246, 222, 146, 255);
static const ImU32 COL_GOLD_DIM      = IM_COL32(158, 132, 68, 170);
static const ImU32 COL_RING_WATERMARK= IM_COL32(226, 190, 98, 18);
static const ImU32 COL_IVORY         = IM_COL32(243, 237, 224, 255);
static const ImU32 COL_SAGE_MUTED    = IM_COL32(156, 176, 167, 255);
static const ImU32 COL_WARN_AMBER    = IM_COL32(240, 168, 72, 255);
static const ImU32 COL_CRIT_RED      = IM_COL32(228, 84, 84, 255);

/* ---- State (thread-safe) ---- */
static std::atomic<int> g_open{0};
static std::atomic<int> g_perf_mode{0}; /* 0=off, 1=compact pill, 2=detailed card */
static std::atomic<int> g_perf_synced{0};
static PlatMutex g_open_lock = PLAT_MUTEX_INIT;

/* Discrete startup toast (4.5 s total: 3.5 s solid + 1.0 s alpha fade-out, then 0 GPU cost) */
static constexpr uint64_t BOOT_TOAST_HOLD_NS  = 3500000000ULL;
static constexpr uint64_t BOOT_TOAST_TOTAL_NS = 4500000000ULL;
static std::atomic<uint64_t> g_boot_toast_start_ns{0};
static std::atomic<int> g_boot_toast_active{1};

static int g_ctx_ok = 0;
static int g_vk_ok = 0;
static VkFormat g_vk_fmt = VK_FORMAT_UNDEFINED;
static float g_font_scale = 0.0f;
static ImFont *g_font_main = nullptr;
static ImFont *g_font_title = nullptr;

static int g_tab = 0;       /* 0=Display, 1=HUD/Perf, 2=Pad/System */
static int g_focus = 0;
static uint64_t g_prev_btn = 0;
static uint64_t g_repeat_ns = 0;
static uint64_t g_save_banner_until_ns = 0;
static int g_save_ok_flag = 0;
static int g_restart_needed = 0;

/* Switch button bits from input_pad_read() */
enum {
    SW_A     = 1ull << 0,   /* DualSense Circle / East */
    SW_B     = 1ull << 1,   /* DualSense Cross  / South */
    SW_X     = 1ull << 2,
    SW_Y     = 1ull << 3,
    SW_L     = 1ull << 6,   /* L1 */
    SW_R     = 1ull << 7,   /* R1 */
    SW_LEFT  = 1ull << 12,
    SW_UP    = 1ull << 13,
    SW_RIGHT = 1ull << 14,
    SW_DOWN  = 1ull << 15,
};

extern "C" int menu_is_open(void) {
    return g_open.load(std::memory_order_relaxed);
}

extern "C" int menu_binding_capture(void) {
    return 0;
}

static void sync_perf_mode_from_cfg(void) {
    if (g_perf_synced.exchange(1, std::memory_order_acq_rel) != 0) {
        return;
    }
    const char *v = cfg_v("PERF_OVERLAY");
    int m = 0;
    if (!strcmp(v, "fps")) m = 1;
    else if (!strcmp(v, "full")) m = 2;
    g_perf_mode.store(m, std::memory_order_release);
    perfmon_mode(m);
}

static void set_perf_mode(int m) {
    m = ((m % 3) + 3) % 3;
    g_perf_synced.store(1, std::memory_order_release);
    g_perf_mode.store(m, std::memory_order_release);
    perfmon_mode(m);
    cfg_s("PERF_OVERLAY", m == 0 ? "off" : (m == 1 ? "fps" : "full"));
}

extern "C" void menu_toggle(void) {
    plat_mutex_lock(&g_open_lock);
    int next = !g_open.load(std::memory_order_relaxed);
    g_open.store(next, std::memory_order_release);
    if (next) {
        g_focus = 0;
        g_prev_btn = ~0ull; /* absorb held combo buttons on first open frame */
    }
    input_menu(next);
    plat_mutex_unlock(&g_open_lock);
}

extern "C" void menu_perf_cycle(void) {
    sync_perf_mode_from_cfg();
    int cur = g_perf_mode.load(std::memory_order_relaxed);
    set_perf_mode((cur + 1) % 3);
}

/* Unused desktop event hooks (kept for ui/menu.h ABI completeness) */
extern "C" void menu_event_key(int key, int down) { (void)key; (void)down; }
extern "C" void menu_event_mouse_pos(float x, float y) { (void)x; (void)y; }
extern "C" void menu_event_mouse_button(int button, int down) { (void)button; (void)down; }
extern "C" void menu_event_wheel(float dx, float dy) { (void)dx; (void)dy; }
extern "C" void menu_event_focus(int focused) { (void)focused; }
extern "C" int menu_font_check(void) { return 1; }

/* ---- ImGui + Vulkan Lifecycle ---- */
static void vk_down(void) {
    if (g_vk_ok) {
        ImGui_ImplVulkan_Shutdown();
        g_vk_ok = 0;
        g_vk_fmt = VK_FORMAT_UNDEFINED;
    }
    if (g_ctx_ok) {
        ImGui::DestroyContext();
        g_ctx_ok = 0;
        g_font_scale = 0.0f;
        g_font_main = nullptr;
        g_font_title = nullptr;
    }
}

static int ensure_imgui(const MenuTarget *t) {
    if (!g_ctx_ok) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        g_ctx_ok = 1;
    }
    float scale = (t->height > 0) ? ((float)t->height / 1080.0f) : 1.0f;
    if (scale < 0.65f) scale = 0.65f;
    if (scale > 2.2f) scale = 2.2f;

    if (g_vk_ok && (g_vk_fmt != t->format || fabsf(g_font_scale - scale) > 0.05f)) {
        vk_queue_lock();
        vkQueueWaitIdle(t->queue);
        vk_queue_unlock();
        ImGui_ImplVulkan_Shutdown();
        g_vk_ok = 0;
    }

    if (!g_vk_ok) {
        ImGuiIO &io = ImGui::GetIO();
        io.Fonts->Clear();
        static const ImWchar kRanges[] = {0x0020, 0x00FF, 0x2010, 0x2027, 0};
        ImFontConfig fc;
        fc.FontDataOwnedByAtlas = false;
        g_font_main = io.Fonts->AddFontFromMemoryTTF((void *)roboto_ttf, (int)sizeof(roboto_ttf),
                                                     24.0f * scale, &fc, kRanges);
        g_font_title = io.Fonts->AddFontFromMemoryTTF((void *)roboto_ttf, (int)sizeof(roboto_ttf),
                                                      32.0f * scale, &fc, kRanges);
        io.Fonts->Build();

        ImGui_ImplVulkan_InitInfo ii = {};
        ii.ApiVersion = VK_API_VERSION_1_3;
        ii.Instance = t->instance;
        ii.PhysicalDevice = t->phys;
        ii.Device = t->device;
        ii.QueueFamily = t->queue_family;
        ii.Queue = t->queue;
        ii.DescriptorPoolSize = 16;
        ii.MinImageCount = 2;
        ii.ImageCount = 4;
        ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        ii.UseDynamicRendering = true;
        g_vk_fmt = t->format;
        ii.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        ii.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
        ii.PipelineRenderingCreateInfo.pColorAttachmentFormats = &g_vk_fmt;

        vk_queue_lock();
        bool ok = ImGui_ImplVulkan_Init(&ii);
        vk_queue_unlock();
        if (!ok) {
            rt_log("hwai-menu: ImGui_ImplVulkan_Init failed");
            return 0;
        }
        g_vk_ok = 1;
        g_font_scale = scale;
    }
    return 1;
}

extern "C" void menu_vk_release(void) {
    vk_down();
}

/* ---- Procedural Zonai Drawing Primitives ---- */
static void draw_zonai_crest(ImDrawList *dl, ImVec2 center, float r, ImU32 gold, ImU32 jade) {
    /* Concentric Zonai rings + glowing jade diamond core */
    dl->AddCircle(center, r, gold, 32, 2.0f);
    dl->AddCircle(center, r * 0.64f, COL_GOLD_DIM, 24, 1.4f);
    ImVec2 pts[4] = {
        {center.x, center.y - r * 0.42f},
        {center.x + r * 0.42f, center.y},
        {center.x, center.y + r * 0.42f},
        {center.x - r * 0.42f, center.y},
    };
    dl->AddConvexPolyFilled(pts, 4, jade);
    dl->AddPolyline(pts, 4, gold, ImDrawFlags_Closed, 1.5f);
}

static void draw_zonai_rings_bg(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float s) {
    dl->PushClipRect(p0, p1, true);
    ImVec2 c1(p0.x + 70.0f * s, p0.y + 70.0f * s);
    ImVec2 c2(p1.x - 90.0f * s, p1.y - 80.0f * s);
    for (int i = 1; i <= 4; ++i) {
        dl->AddCircle(c1, (float)i * 42.0f * s, COL_RING_WATERMARK, 48, 1.5f);
        dl->AddCircle(c2, (float)i * 54.0f * s, COL_RING_WATERMARK, 48, 1.5f);
    }
    dl->PopClipRect();
}

static ImU32 fps_color(float fps) {
    if (fps >= 54.0f) return COL_JADE_BRIGHT;
    if (fps >= 28.5f) return COL_GOLD_GLOW;
    return COL_WARN_AMBER;
}

static void fg_mode_tag(int fg_mode, char buf[16]) {
    if (fg_mode == 1) snprintf(buf, 16, "FG Auto");
    else if (fg_mode >= 2) snprintf(buf, 16, "FG %dx", fg_mode);
    else buf[0] = '\0';
}

/* ---- Custom L3 + R3 Zonai FPS & Telemetry HUD ---- */
static void draw_zonai_fps_hud(const MenuTarget *t, int mode, float s) {
    PerfStats ps = {};
    perfmon_snapshot(&ps);

    PortPs5Arena arena = {};
    int has_arena = port_mem_query_arena(&arena);
    unsigned dmem_free_mib = has_arena ? (unsigned)(arena.dmem_free_bytes >> 20) : 0u;
    unsigned fmem_free_mib = has_arena ? (unsigned)(arena.fmem_free_bytes >> 20) : 0u;

    const float fps = ps.fps > 0.0f ? ps.fps : 0.0f;
    const float ms = ps.frame_ms_avg > 0.0f ? ps.frame_ms_avg : 0.0f;
    float fg_shown = 0.0f, fg_made = 0.0f;
    const int fg_mode = vk_fg_hud_stats(&fg_shown, &fg_made);
    const int fg_boosting = (fg_mode > 0 && fg_shown > 0.5f && fg_made >= 1.0f);
    const float disp_fps = fg_boosting ? fg_shown : fps;
    char fg_tag[16];
    fg_mode_tag(fg_mode, fg_tag);
    const int es = is_es();

    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const float pad = 20.0f * s;

    if (mode == 1) {
        /* Compact Zonai Pill */
        char text[160];
        if (fg_boosting) {
            snprintf(text, sizeof(text), "%.1f FPS (%.0f real · %s)   |   %.1f ms   |   %ux%u",
                     disp_fps, fps, fg_tag, ms, (unsigned)t->width, (unsigned)t->height);
        } else if (fg_mode > 0) {
            snprintf(text, sizeof(text), "%.1f FPS (%s)   |   %.1f ms   |   %ux%u",
                     fps, fg_tag, ms, (unsigned)t->width, (unsigned)t->height);
        } else {
            snprintf(text, sizeof(text), "%.1f FPS   |   %.1f ms   |   %ux%u",
                     fps, ms, (unsigned)t->width, (unsigned)t->height);
        }
        ImVec2 tsz = g_font_main->CalcTextSizeA(22.0f * s, FLT_MAX, 0.0f, text);
        float h = 42.0f * s;
        float w = 52.0f * s + tsz.x + 22.0f * s;
        ImVec2 p0(pad, pad);
        ImVec2 p1(pad + w, pad + h);

        dl->AddRectFilled(p0, p1, COL_OBSIDIAN_BG, 10.0f * s);
        dl->AddRectFilled(ImVec2(p0.x, p0.y), ImVec2(p0.x + 5.0f * s, p1.y), COL_JADE_BRIGHT, 10.0f * s,
                          ImDrawFlags_RoundCornersLeft);
        dl->AddRect(p0, p1, COL_GOLD, 10.0f * s, 0, 1.8f * s);
        draw_zonai_crest(dl, ImVec2(p0.x + 26.0f * s, p0.y + h * 0.5f), 11.0f * s, COL_GOLD, COL_JADE_BRIGHT);
        dl->AddText(g_font_main, 22.0f * s, ImVec2(p0.x + 48.0f * s, p0.y + (h - tsz.y) * 0.5f),
                    fps_color(disp_fps), text);
        return;
    }

    /* Mode 2: Detailed PS5 Zonai Telemetry Card */
    const float w = 496.0f * s;
    const float h = 238.0f * s;
    ImVec2 p0(pad, pad);
    ImVec2 p1(pad + w, pad + h);

    dl->AddRectFilled(p0, p1, COL_OBSIDIAN_BG, 12.0f * s);
    draw_zonai_rings_bg(dl, p0, p1, s * 0.65f);
    dl->AddRect(p0, p1, COL_GOLD, 12.0f * s, 0, 2.0f * s);
    /* Top gold/jade header strip */
    dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + 42.0f * s), IM_COL32(20, 44, 37, 235), 12.0f * s,
                      ImDrawFlags_RoundCornersTop);
    dl->AddLine(ImVec2(p0.x + 12.0f * s, p0.y + 42.0f * s), ImVec2(p1.x - 12.0f * s, p0.y + 42.0f * s),
                COL_GOLD_DIM, 1.5f * s);

    draw_zonai_crest(dl, ImVec2(p0.x + 24.0f * s, p0.y + 21.0f * s), 11.0f * s, COL_GOLD, COL_JADE_BRIGHT);
    dl->AddText(g_font_main, 20.0f * s, ImVec2(p0.x + 44.0f * s, p0.y + 10.0f * s),
                COL_GOLD_GLOW, "HYRULE WARRIORS · PS5");

    char fps_str[40];
    if (fg_boosting) {
        snprintf(fps_str, sizeof(fps_str), "FG %.1f FPS", disp_fps);
    } else {
        snprintf(fps_str, sizeof(fps_str), "%.1f FPS", fps);
    }
    ImVec2 fsz = g_font_title->CalcTextSizeA(26.0f * s, FLT_MAX, 0.0f, fps_str);
    dl->AddText(g_font_title, 26.0f * s, ImVec2(p1.x - fsz.x - 16.0f * s, p0.y + 7.0f * s),
                fps_color(disp_fps), fps_str);

    /* Frametime sparkline graph */
    ImVec2 g0(p0.x + 16.0f * s, p0.y + 52.0f * s);
    ImVec2 g1(p1.x - 16.0f * s, p0.y + 114.0f * s);
    dl->AddRectFilled(g0, g1, IM_COL32(8, 13, 12, 220), 6.0f * s);
    dl->AddRect(g0, g1, IM_COL32(36, 152, 114, 110), 6.0f * s);
    /* 16.67 ms (60 FPS) & 33.33 ms (30 FPS) reference lines */
    const float max_ms_scale = 40.0f;
    float y60 = g1.y - (16.67f / max_ms_scale) * (g1.y - g0.y);
    float y30 = g1.y - (33.33f / max_ms_scale) * (g1.y - g0.y);
    dl->AddLine(ImVec2(g0.x, y60), ImVec2(g1.x, y60), IM_COL32(60, 214, 160, 75), 1.0f);
    dl->AddLine(ImVec2(g0.x, y30), ImVec2(g1.x, y30), IM_COL32(226, 190, 98, 65), 1.0f);

    float bw = (g1.x - g0.x - 4.0f * s) / (float)PERF_HISTORY;
    for (int i = 0; i < PERF_HISTORY; ++i) {
        float v = ps.frame_ms[i];
        if (v <= 0.0f) continue;
        float clamped = v > max_ms_scale ? max_ms_scale : v;
        float bh = (clamped / max_ms_scale) * (g1.y - g0.y - 4.0f * s);
        ImU32 bc = (v <= 18.0f) ? COL_JADE_BRIGHT : ((v <= 34.5f) ? COL_GOLD : COL_CRIT_RED);
        float bx = g0.x + 2.0f * s + (float)i * bw;
        dl->AddRectFilled(ImVec2(bx, g1.y - 2.0f * s - bh), ImVec2(bx + (bw > 1.5f ? bw - 0.5f : bw), g1.y - 2.0f * s), bc);
    }

    /* Telemetry rows */
    float y = p0.y + 124.0f * s;
    float lh = 25.0f * s;
    char l1[128], l2[128], l3[128];
    snprintf(l1, sizeof(l1), "Frame: %.1f ms (max %.1f)  |  GPU: %.1f ms  |  Replay: %.1f ms",
             ms, ps.frame_ms_max, ps.gpu_ms >= 0.0f ? ps.gpu_ms : 0.0f, ps.replay_ms);
    snprintf(l2, sizeof(l2), es ? "DMEM Libre: %u MiB  |  FMEM Libre: %u MiB"
                                : "DMEM Free: %u MiB  |  FMEM Free: %u MiB",
             dmem_free_mib, fmem_free_mib);
    if (fg_boosting) {
        snprintf(l3, sizeof(l3), "%ux%u  |  %s: %.0f -> %.0f FPS (+%.0f gen)",
                 (unsigned)t->width, (unsigned)t->height, fg_tag, fps, disp_fps, fg_made);
    } else if (fg_mode > 0) {
        snprintf(l3, sizeof(l3), "%ux%u  |  %s (0 gen)  |  RADV NAVI21",
                 (unsigned)t->width, (unsigned)t->height, fg_tag);
    } else {
        snprintf(l3, sizeof(l3), "%ux%u  |  RADV NAVI21 (UMA Zero-Copy)",
                 (unsigned)t->width, (unsigned)t->height);
    }

    dl->AddText(g_font_main, 19.0f * s, ImVec2(p0.x + 16.0f * s, y), COL_IVORY, l1);
    dl->AddText(g_font_main, 19.0f * s, ImVec2(p0.x + 16.0f * s, y + lh),
                (dmem_free_mib > 400u ? COL_JADE_BRIGHT : COL_WARN_AMBER), l2);
    dl->AddText(g_font_main, 18.0f * s, ImVec2(p0.x + 16.0f * s, y + lh * 2.0f),
                fg_boosting ? COL_GOLD_GLOW : COL_SAGE_MUTED, l3);
    dl->AddText(g_font_main, 16.5f * s, ImVec2(p0.x + 16.0f * s, p1.y - 26.0f * s), COL_GOLD_DIM,
                es ? "L3 + R3: Cambiar / Ocultar   |   Touchpad + Options: Menu PS5"
                   : "L3 + R3: Cycle / Hide   |   Touchpad + Options: PS5 Menu");
}

/* ---- PS5-Only Menu Data Model ---- */
struct ChoiceRow {
    const char *label_es;
    const char *label_en;
    const char *desc_es;
    const char *desc_en;
    const char *cfg_key;
    const char *values[6];
    const char *disp_es[6];
    const char *disp_en[6];
    int count;
    int restart;
};

static const ChoiceRow kTab0Display[] = {
    {
        "Resolucion de salida", "Output Resolution",
        "Resolucion nativa del juego en PS5 (1080p recomendado para 12 GiB DMEM). Requiere reinicio.",
        "Native game resolution on PS5 (1080p recommended for 12 GiB DMEM). Requires restart.",
        "OUTPUT_RES",
        {"1280x720", "1920x1080", "2560x1440"},
        {"720p (1280x720)", "1080p (Recomendado)", "1440p (Experimental)"},
        {"720p (1280x720)", "1080p (Recommended)", "1440p (Experimental)"},
        3, 1
    },
    {
        "Limite de FPS", "FPS Target",
        "Limite de presentacion en tiempo real. 60 FPS es la velocidad nativa del juego.",
        "Real-time presentation cap. 60 FPS matches the game's native simulation speed.",
        "FPS_LIMIT",
        {"30", "60"},
        {"30 FPS", "60 FPS (Nativo)"},
        {"30 FPS", "60 FPS (Native)"},
        2, 0
    },
    {
        "Frame Generation", "Frame Generation",
        "Interpolacion de cuadros por flujo optico en GPU. Auto rellena caidas en batalla hasta el refresco del TV.",
        "GPU optical-flow frame interpolation. Auto fills battle drops up to display refresh (2x doubles 30->60 / 60->120).",
        "FRAME_GEN",
        {"off", "auto", "2x"},
        {"Desactivado", "Auto (Dinamico)", "2x (Fijo)"},
        {"Off", "Auto (Dynamic)", "2x (Fixed)"},
        3, 0
    },
    {
        "Escalado de imagen", "Image Upscaler",
        "Filtro de escalado hacia la salida HDMI de PS5 (FSR 1 recomendado).",
        "Upscaling filter to PS5 HDMI output (FSR 1 recommended).",
        "UPSCALER",
        {"fsr", "bilinear"},
        {"AMD FSR 1", "Bilineal"},
        {"AMD FSR 1", "Bilinear"},
        2, 0
    },
    {
        "Nitidez (FSR)", "Sharpness (FSR)",
        "Intensidad de realce RCAS cuando AMD FSR 1 esta activo.",
        "RCAS sharpening strength when AMD FSR 1 is active.",
        "SHARPNESS",
        {"0", "20", "40", "60", "80", "100"},
        {"0%", "20%", "40%", "60%", "80%", "100%"},
        {"0%", "20%", "40%", "60%", "80%", "100%"},
        6, 0
    },
    {
        "Antialiasing", "Anti-Aliasing",
        "Suavizado de bordes SMAA en post-proceso sobre el frame final.",
        "Post-process SMAA edge anti-aliasing on the final frame.",
        "ANTIALIASING",
        {"off", "smaa"},
        {"Desactivado", "SMAA"},
        {"Off", "SMAA"},
        2, 0
    },
    {
        "Salida HDR10", "HDR10 Output",
        "Mapeo HDR10 hacia pantallas compatibles. Requiere reinicio.",
        "HDR10 output mapping for compatible displays. Requires restart.",
        "HDR",
        {"0", "1"},
        {"Desactivado (SDR)", "Activado (HDR10)"},
        {"Off (SDR)", "On (HDR10)"},
        2, 1
    },
};

static const ChoiceRow kTab2Pad[] = {
    {
        "Vibracion DualSense", "DualSense Vibration",
        "Fuerza de los motores hapticos del control DualSense.",
        "DualSense controller vibration motor intensity.",
        "RUMBLE_STRENGTH",
        {"0", "50", "100", "130", "180"},
        {"Desactivada", "Suave (50%)", "Normal (100%)", "Fuerte (130%)", "Maxima (180%)"},
        {"Off", "Light (50%)", "Normal (100%)", "Strong (130%)", "Max (180%)"},
        5, 0
    },
    {
        "Giroscopio SixAxis", "SixAxis Motion Sensor",
        "Activa el sensor de movimiento del DualSense para apuntado.",
        "Enable DualSense motion sensor for gyro aiming.",
        "MOTION",
        {"1", "0"},
        {"Activado", "Desactivado"},
        {"Enabled", "Disabled"},
        2, 0
    },
    {
        "Idioma del juego", "Game Language",
        "Idioma forzado del juego o deteccion automatica del sistema PS5. Requiere reinicio.",
        "Forced game language or automatic PS5 system detection. Requires restart.",
        "LANG",
        {"", "es-419", "es", "en-US", "ja"},
        {"Automatico (PS5)", "Espanol (LatAm)", "Espanol (Espana)", "English", "Japanese"},
        {"Auto (PS5)", "Spanish (LatAm)", "Spanish (Spain)", "English", "Japanese"},
        5, 1
    },
};

static int find_choice_idx(const ChoiceRow &r) {
    const char *cur = cfg_v(r.cfg_key);
    for (int i = 0; i < r.count; ++i) {
        if (strcmp(cur, r.values[i]) == 0) return i;
    }
    return 0;
}

static void step_choice(const ChoiceRow &r, int delta) {
    int idx = find_choice_idx(r);
    idx = (idx + delta + r.count) % r.count;
    cfg_s(r.cfg_key, r.values[idx]);
    if (strcmp(r.cfg_key, "OUTPUT_RES") == 0) {
        cfg_s("SCENE_RES", r.values[idx]);
        cfg_s("WINDOW_SIZE", r.values[idx]);
    }
    if (r.restart) g_restart_needed = 1;
    g_save_ok_flag = cfg_save();
}

static void restore_ps5_defaults(void) {
    cfg_s("OUTPUT_RES", "1920x1080");
    cfg_s("SCENE_RES", "1920x1080");
    cfg_s("WINDOW_SIZE", "1920x1080");
    cfg_s("FPS_LIMIT", "60");
    cfg_s("FRAME_GEN", "off");
    cfg_s("UPSCALER", "fsr");
    cfg_s("SHARPNESS", "80");
    cfg_s("ANTIALIASING", "off");
    cfg_s("HDR", "0");
    cfg_s("RUMBLE_STRENGTH", "130");
    cfg_s("MOTION", "1");
    cfg_s("GPL", "0");
    cfg_s("VRAM_HEADROOM", "0");
    cfg_s("MEMORY", "import");
    set_perf_mode(g_perf_mode.load(std::memory_order_relaxed));
}

static int tab_item_count(int tab) {
    if (tab == 0) return (int)(sizeof(kTab0Display) / sizeof(kTab0Display[0])) + 3; /* + Save, Continue, Exit */
    if (tab == 1) return 2 + 3; /* FPS HUD mode, Restore Defaults, + Save, Continue, Exit */
    return (int)(sizeof(kTab2Pad) / sizeof(kTab2Pad[0])) + 3;
}

static void handle_menu_gamepad(void) {
    uint64_t btn = 0;
    int32_t lx = 0, ly = 0;
    (void)input_pad_read(&btn, &lx, &ly);
    if (lx < -14000) btn |= SW_LEFT;
    if (lx > 14000)  btn |= SW_RIGHT;
    if (ly > 14000)  btn |= SW_UP;
    if (ly < -14000) btn |= SW_DOWN;

    uint64_t now = plat_now_ns();
    uint64_t newly = btn & ~g_prev_btn;
    uint64_t nav_mask = SW_UP | SW_DOWN | SW_LEFT | SW_RIGHT;
    if ((newly & nav_mask) != 0) {
        g_repeat_ns = now + 260000000ULL;
    } else if ((btn & nav_mask) != 0 && now >= g_repeat_ns) {
        newly |= (btn & nav_mask);
        g_repeat_ns = now + 110000000ULL;
    }
    g_prev_btn = btn;

    int total = tab_item_count(g_tab);
    if (newly & SW_L) {
        g_tab = (g_tab + 2) % 3;
        g_focus = 0;
        return;
    }
    if (newly & SW_R) {
        g_tab = (g_tab + 1) % 3;
        g_focus = 0;
        return;
    }
    if (newly & SW_A) { /* DualSense Circle -> Close menu */
        (void)cfg_save();
        menu_toggle();
        return;
    }
    if (newly & SW_UP) {
        g_focus = (g_focus - 1 + total) % total;
    }
    if (newly & SW_DOWN) {
        g_focus = (g_focus + 1) % total;
    }

    int dir = 0;
    if (newly & SW_LEFT) dir = -1;
    else if (newly & SW_RIGHT) dir = 1;
    int confirm = (newly & SW_B) != 0; /* DualSense Cross */

    int opt_count = total - 3;
    if (g_focus < opt_count) {
        if (dir != 0 || confirm) {
            int step = dir != 0 ? dir : 1;
            if (g_tab == 0) {
                step_choice(kTab0Display[g_focus], step);
            } else if (g_tab == 1) {
                if (g_focus == 0) {
                    set_perf_mode(g_perf_mode.load(std::memory_order_relaxed) + step);
                } else if (g_focus == 1 && confirm) {
                    restore_ps5_defaults();
                    g_save_ok_flag = cfg_save();
                    g_save_banner_until_ns = now + 2500000000ULL;
                }
            } else if (g_tab == 2) {
                step_choice(kTab2Pad[g_focus], step);
            }
        }
    } else if (confirm) {
        int action = g_focus - opt_count;
        if (action == 0) { /* Save hwaoi.ini */
            g_save_ok_flag = cfg_save();
            g_save_banner_until_ns = now + 2500000000ULL;
        } else if (action == 1) { /* Resume */
            menu_toggle();
        } else if (action == 2) { /* Return to PS5 Home */
            (void)cfg_save();
            plat_exit(0);
        }
    }
}

static void draw_ps5_menu(const MenuTarget *t, float s) {
    const int es = is_es();
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const float sw = (float)t->width;
    const float sh = (float)t->height;

    /* Fullscreen dim backdrop */
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(sw, sh), IM_COL32(5, 9, 8, 175));

    const float mw = 920.0f * s;
    const float mh = 760.0f * s;
    const float mx = (sw - mw) * 0.5f;
    const float my = (sh - mh) * 0.5f;
    ImVec2 p0(mx, my), p1(mx + mw, my + mh);

    dl->AddRectFilled(p0, p1, COL_PANEL_BG, 16.0f * s);
    draw_zonai_rings_bg(dl, p0, p1, s);
    dl->AddRect(p0, p1, COL_GOLD, 16.0f * s, 0, 2.2f * s);

    /* Header bar */
    ImVec2 hdr_end(p1.x, p0.y + 84.0f * s);
    dl->AddRectFilled(p0, hdr_end, IM_COL32(18, 38, 32, 240), 16.0f * s, ImDrawFlags_RoundCornersTop);
    dl->AddLine(ImVec2(p0.x + 20.0f * s, hdr_end.y), ImVec2(p1.x - 20.0f * s, hdr_end.y), COL_GOLD, 1.8f * s);
    draw_zonai_crest(dl, ImVec2(p0.x + 48.0f * s, p0.y + 42.0f * s), 20.0f * s, COL_GOLD, COL_JADE_BRIGHT);
    dl->AddText(g_font_title, 30.0f * s, ImVec2(p0.x + 84.0f * s, p0.y + 18.0f * s),
                COL_GOLD_GLOW, "HYRULE WARRIORS: AGE OF IMPRISONMENT");
    dl->AddText(g_font_main, 18.0f * s, ImVec2(p0.x + 84.0f * s, p0.y + 52.0f * s),
                COL_JADE_BRIGHT, es ? "PlayStation 5 Native Recomp  ·  PPSA99202  ·  RADV NAVI21"
                                    : "PlayStation 5 Native Recomp  ·  PPSA99202  ·  RADV NAVI21");
    {
        const char *sub_credit = "github.com/Cloudiny";
        ImVec2 csz = g_font_main->CalcTextSizeA(15.5f * s, FLT_MAX, 0.0f, sub_credit);
        dl->AddText(g_font_main, 15.5f * s,
                    ImVec2(p1.x - csz.x - 24.0f * s, p0.y + 54.0f * s),
                    COL_SAGE_MUTED, sub_credit);
    }

    /* Tab bar (L1 / R1) */
    const char *tabs_es[3] = {"Pantalla y Graficos", "HUD y Rendimiento", "Control y Sistema"};
    const char *tabs_en[3] = {"Display & Graphics", "HUD & Performance", "Pad & System"};
    float ty = hdr_end.y + 16.0f * s;
    float th = 44.0f * s;
    float tw = (mw - 64.0f * s - 24.0f * s) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        float tx = p0.x + 32.0f * s + (float)i * (tw + 12.0f * s);
        ImVec2 tp0(tx, ty), tp1(tx + tw, ty + th);
        int active = (i == g_tab);
        dl->AddRectFilled(tp0, tp1, active ? COL_ROW_ACTIVE : COL_ROW_IDLE, 8.0f * s);
        dl->AddRect(tp0, tp1, active ? COL_GOLD_GLOW : COL_GOLD_DIM, 8.0f * s, 0, active ? 2.0f * s : 1.0f * s);
        const char *tl = es ? tabs_es[i] : tabs_en[i];
        ImVec2 tsz = g_font_main->CalcTextSizeA(21.0f * s, FLT_MAX, 0.0f, tl);
        dl->AddText(g_font_main, 21.0f * s,
                    ImVec2(tx + (tw - tsz.x) * 0.5f, ty + (th - tsz.y) * 0.5f),
                    active ? COL_GOLD_GLOW : COL_SAGE_MUTED, tl);
    }

    /* Rows */
    float ry = ty + th + 20.0f * s;
    float rh = 52.0f * s;
    float gap = 8.0f * s;
    float rx0 = p0.x + 32.0f * s;
    float rx1 = p1.x - 32.0f * s;
    const char *focus_desc = "";

    auto draw_row = [&](int idx, const char *label, const char *val, int is_action, int restart_tag) {
        ImVec2 r0(rx0, ry), r1(rx1, ry + rh);
        int foc = (idx == g_focus);
        dl->AddRectFilled(r0, r1, foc ? COL_ROW_ACTIVE : COL_ROW_IDLE, 8.0f * s);
        dl->AddRect(r0, r1, foc ? COL_GOLD_GLOW : IM_COL32(60, 88, 78, 120), 8.0f * s, 0, foc ? 2.2f * s : 1.0f * s);
        if (foc) {
            dl->AddRectFilled(r0, ImVec2(r0.x + 6.0f * s, r1.y), COL_GOLD_GLOW, 8.0f * s, ImDrawFlags_RoundCornersLeft);
        }
        dl->AddText(g_font_main, 22.0f * s, ImVec2(r0.x + 20.0f * s, r0.y + 13.0f * s),
                    foc ? COL_IVORY : COL_SAGE_MUTED, label);
        if (val && *val) {
            char vbuf[96];
            if (!is_action) {
                snprintf(vbuf, sizeof(vbuf), "<  %s  >", val);
            } else {
                snprintf(vbuf, sizeof(vbuf), "%s", val);
            }
            ImVec2 vsz = g_font_main->CalcTextSizeA(22.0f * s, FLT_MAX, 0.0f, vbuf);
            dl->AddText(g_font_main, 22.0f * s, ImVec2(r1.x - vsz.x - 20.0f * s, r0.y + 13.0f * s),
                        foc ? COL_GOLD_GLOW : COL_JADE_BRIGHT, vbuf);
        }
        if (restart_tag) {
            const char *tag = es ? "[Reinicio]" : "[Restart]";
            ImVec2 tsz = g_font_main->CalcTextSizeA(16.0f * s, FLT_MAX, 0.0f, tag);
            dl->AddText(g_font_main, 16.0f * s, ImVec2(r0.x + 310.0f * s, r0.y + 17.0f * s), COL_WARN_AMBER, tag);
            (void)tsz;
        }
        ry += rh + gap;
    };

    int opt_n = 0;
    if (g_tab == 0) {
        opt_n = (int)(sizeof(kTab0Display) / sizeof(kTab0Display[0]));
        for (int i = 0; i < opt_n; ++i) {
            const ChoiceRow &r = kTab0Display[i];
            int ci = find_choice_idx(r);
            draw_row(i, es ? r.label_es : r.label_en, es ? r.disp_es[ci] : r.disp_en[ci], 0, r.restart);
            if (i == g_focus) focus_desc = es ? r.desc_es : r.desc_en;
        }
    } else if (g_tab == 1) {
        opt_n = 2;
        int pm = g_perf_mode.load(std::memory_order_relaxed);
        const char *pm_es[3] = {"Desactivado", "Compacto (Pildora)", "Detallado (Grafica + DMEM)"};
        const char *pm_en[3] = {"Off", "Compact Pill", "Detailed (Graph + DMEM)"};
        draw_row(0, es ? "Medidor de FPS (L3 + R3)" : "FPS Telemetry HUD (L3 + R3)",
                 es ? pm_es[pm % 3] : pm_en[pm % 3], 0, 0);
        draw_row(1, es ? "Restaurar defaults seguros PS5" : "Restore Recommended PS5 Defaults",
                 es ? "Aplicar (X)" : "Apply (X)", 1, 0);
        if (g_focus == 0) {
            focus_desc = es ? "Alterna el medidor Zonai de FPS y memoria PS5 (atajo rapido: L3 + R3)."
                            : "Cycles the Zonai FPS & PS5 memory overlay (quick shortcut: L3 + R3).";
        } else if (g_focus == 1) {
            focus_desc = es ? "Restaura 1080p, 60 FPS, FSR 1 (80%) y flags seguros RADV NAVI21."
                            : "Restores 1080p, 60 FPS, FSR 1 (80%), and safe RADV NAVI21 defaults.";
        }

        /* Live PS5 Hardware Telemetry summary box */
        PerfStats ps = {};
        perfmon_snapshot(&ps);
        PortPs5Arena ar = {};
        port_mem_query_arena(&ar);
        ImVec2 b0(rx0, ry + 6.0f * s), b1(rx1, ry + 132.0f * s);
        dl->AddRectFilled(b0, b1, IM_COL32(10, 18, 16, 230), 10.0f * s);
        dl->AddRect(b0, b1, COL_GOLD_DIM, 10.0f * s);
        char s1[160], s2[160], s3[160];
        float fg_shown = 0.0f, fg_made = 0.0f;
        int fg_mode = vk_fg_hud_stats(&fg_shown, &fg_made);
        char fg_tag[16];
        fg_mode_tag(fg_mode, fg_tag);
        if (fg_mode > 0 && fg_shown > 0.5f && fg_made >= 1.0f) {
            snprintf(s1, sizeof(s1), es ? "Estado en vivo:  %.1f FPS (%.0f real · %s)  |  %.1f ms  |  %ux%u"
                                        : "Live Status:  %.1f FPS (%.0f real · %s)  |  %.1f ms  |  %ux%u",
                     fg_shown, ps.fps, fg_tag, ps.frame_ms_avg, (unsigned)t->width, (unsigned)t->height);
        } else {
            snprintf(s1, sizeof(s1), es ? "Estado en vivo:  %.1f FPS  |  %.1f ms/frame  |  Salida %ux%u"
                                        : "Live Status:  %.1f FPS  |  %.1f ms/frame  |  Output %ux%u",
                     ps.fps, ps.frame_ms_avg, (unsigned)t->width, (unsigned)t->height);
        }
        snprintf(s2, sizeof(s2), es ? "Memoria PS5:  DMEM Libre %u MiB  |  FMEM Libre %u MiB  |  UMA Zero-Copy"
                                    : "PS5 Memory:  DMEM Free %u MiB  |  FMEM Free %u MiB  |  UMA Zero-Copy",
                 (unsigned)(ar.dmem_free_bytes >> 20), (unsigned)(ar.fmem_free_bytes >> 20));
        snprintf(s3, sizeof(s3), "GPU: PlayStation 5 RADV NAVI21  |  GPL=0  |  SHADOW=0  |  Audio 48 kHz 5.1");
        dl->AddText(g_font_main, 20.0f * s, ImVec2(b0.x + 18.0f * s, b0.y + 16.0f * s), COL_JADE_BRIGHT, s1);
        dl->AddText(g_font_main, 20.0f * s, ImVec2(b0.x + 18.0f * s, b0.y + 50.0f * s), COL_GOLD_GLOW, s2);
        dl->AddText(g_font_main, 18.5f * s, ImVec2(b0.x + 18.0f * s, b0.y + 86.0f * s), COL_SAGE_MUTED, s3);
        ry = b1.y + 16.0f * s;
    } else {
        opt_n = (int)(sizeof(kTab2Pad) / sizeof(kTab2Pad[0]));
        for (int i = 0; i < opt_n; ++i) {
            const ChoiceRow &r = kTab2Pad[i];
            int ci = find_choice_idx(r);
            draw_row(i, es ? r.label_es : r.label_en, es ? r.disp_es[ci] : r.disp_en[ci], 0, r.restart);
            if (i == g_focus) focus_desc = es ? r.desc_es : r.desc_en;
        }
        /* Connected DualSense status box */
        int p1c = port_pad_slot_connected(0);
        int p2c = port_pad_slot_connected(1);
        ImVec2 b0(rx0, ry + 6.0f * s), b1(rx1, ry + 86.0f * s);
        dl->AddRectFilled(b0, b1, IM_COL32(10, 18, 16, 230), 10.0f * s);
        dl->AddRect(b0, b1, COL_GOLD_DIM, 10.0f * s);
        char c1[160], c2[160];
        snprintf(c1, sizeof(c1), es ? "DualSense P1: %s   |   DualSense P2 (Co-op): %s"
                                    : "DualSense P1: %s   |   DualSense P2 (Co-op): %s",
                 p1c ? (es ? "Conectado" : "Connected") : (es ? "Desconectado" : "Disconnected"),
                 p2c ? (es ? "Conectado" : "Connected") : (es ? "Sin asignar" : "Not connected"));
        snprintf(c2, sizeof(c2), es ? "Atajos PS5:  L3 + R3 (FPS HUD)   |   Touchpad + Options (Este menu)"
                                    : "PS5 Shortcuts:  L3 + R3 (FPS HUD)   |   Touchpad + Options (This menu)");
        dl->AddText(g_font_main, 20.0f * s, ImVec2(b0.x + 18.0f * s, b0.y + 14.0f * s), COL_IVORY, c1);
        dl->AddText(g_font_main, 18.5f * s, ImVec2(b0.x + 18.0f * s, b0.y + 46.0f * s), COL_GOLD_DIM, c2);
        ry = b1.y + 16.0f * s;
    }

    /* Action Buttons (Save / Resume / Exit to PS5 Home) */
    const float ay = p1.y - 134.0f * s;
    const float ah = 48.0f * s;
    const float aw = (rx1 - rx0 - 24.0f * s) / 3.0f;
    const char *act_es[3] = {"Guardar ajustes", "Continuar (O)", "Salir a PS5 Home"};
    const char *act_en[3] = {"Save Settings", "Resume (O)", "Exit to PS5 Home"};
    for (int i = 0; i < 3; ++i) {
        int idx = opt_n + i;
        int foc = (idx == g_focus);
        float ax = rx0 + (float)i * (aw + 12.0f * s);
        ImVec2 a0(ax, ay), a1(ax + aw, ay + ah);
        ImU32 bg = foc ? (i == 2 ? IM_COL32(138, 36, 36, 240) : COL_ROW_ACTIVE) : COL_ROW_IDLE;
        dl->AddRectFilled(a0, a1, bg, 8.0f * s);
        dl->AddRect(a0, a1, foc ? COL_GOLD_GLOW : COL_GOLD_DIM, 8.0f * s, 0, foc ? 2.2f * s : 1.0f * s);
        const char *al = es ? act_es[i] : act_en[i];
        ImVec2 asz = g_font_main->CalcTextSizeA(20.5f * s, FLT_MAX, 0.0f, al);
        dl->AddText(g_font_main, 20.5f * s, ImVec2(ax + (aw - asz.x) * 0.5f, ay + (ah - asz.y) * 0.5f),
                    foc ? COL_GOLD_GLOW : COL_IVORY, al);
        if (foc) {
            if (i == 0) focus_desc = es ? "Guarda los ajustes actuales en el almacenamiento de PS5."
                                        : "Saves current settings to PS5 storage.";
            else if (i == 1) focus_desc = es ? "Cierra este menu y regresa inmediatamente al juego."
                                             : "Closes this menu and returns immediately to gameplay.";
            else focus_desc = es ? "Guarda ajustes y sale limpiamente al menu principal de PS5 (sin CE-108255-1)."
                                 : "Saves settings and returns cleanly to the PS5 Home Screen.";
        }
    }

    /* Description / Save status strip */
    uint64_t now = plat_now_ns();
    if (now < g_save_banner_until_ns) {
        const char *msg = g_save_ok_flag
                              ? (es ? "Ajustes guardados en PS5" : "Settings saved on PS5")
                              : (es ? "Error al guardar ajustes" : "Failed to save settings");
        dl->AddText(g_font_main, 19.0f * s, ImVec2(rx0, p1.y - 74.0f * s),
                    g_save_ok_flag ? COL_JADE_BRIGHT : COL_CRIT_RED, msg);
    } else if (g_restart_needed) {
        dl->AddText(g_font_main, 19.0f * s, ImVec2(rx0, p1.y - 74.0f * s), COL_WARN_AMBER,
                    es ? "Nota: Algunos cambios (resolucion/HDR/idioma) se aplican al reiniciar."
                       : "Note: Some changes (resolution/HDR/language) apply on restart.");
    } else if (focus_desc && *focus_desc) {
        dl->AddText(g_font_main, 18.5f * s, ImVec2(rx0, p1.y - 74.0f * s), COL_SAGE_MUTED, focus_desc);
    }

    /* Footer DualSense hints */
    dl->AddLine(ImVec2(rx0, p1.y - 42.0f * s), ImVec2(rx1, p1.y - 42.0f * s), COL_GOLD_DIM, 1.0f * s);
    dl->AddText(g_font_main, 17.5f * s, ImVec2(rx0, p1.y - 32.0f * s), COL_GOLD,
                es ? "L1 / R1: Pestana    D-Pad: Navegar    X: Seleccionar    O: Cerrar    L3 + R3: FPS HUD"
                   : "L1 / R1: Tab    D-Pad: Navigate    X: Select    O: Close    L3 + R3: FPS HUD");
}

/* ---- Discrete 4.5 s Startup Toast (bottom-right, auto-fades out) ---- */
static inline ImU32 scale_col_alpha(ImU32 col, float scale) {
    if (scale <= 0.0f) return col & 0x00FFFFFFu;
    if (scale >= 1.0f) return col;
    uint32_t a = (uint32_t)((float)((col >> IM_COL32_A_SHIFT) & 0xFFu) * scale);
    if (a > 255u) a = 255u;
    return (col & 0x00FFFFFFu) | (a << IM_COL32_A_SHIFT);
}

static void draw_boot_toast(const MenuTarget *t, float s, float alpha_scale) {
    if (alpha_scale <= 0.01f) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const char *label = "PS5 PORT // GITHUB.COM/CLOUDINY";
    const float font_sz = 16.5f * s;
    ImVec2 tsz = g_font_main->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, label);
    const float pad_x = 14.0f * s;
    const float icon_w = 20.0f * s;
    const float w = tsz.x + pad_x * 2.0f + icon_w + 6.0f * s;
    const float h = 34.0f * s;
    const float margin = 22.0f * s;
    const float x = (float)t->width - w - margin;
    const float y = (float)t->height - h - margin;
    ImVec2 p0(x, y), p1(x + w, y + h);

    dl->AddRectFilled(p0, p1, scale_col_alpha(COL_PANEL_BG, alpha_scale * 0.88f), 8.0f * s);
    dl->AddRect(p0, p1, scale_col_alpha(COL_GOLD, alpha_scale * 0.78f), 8.0f * s, 0, 1.4f * s);
    draw_zonai_crest(dl, ImVec2(x + pad_x + 7.0f * s, y + h * 0.5f), 7.5f * s,
                     scale_col_alpha(COL_GOLD, alpha_scale),
                     scale_col_alpha(COL_JADE_BRIGHT, alpha_scale));
    dl->AddText(g_font_main, font_sz,
                ImVec2(x + pad_x + icon_w + 4.0f * s, y + (h - tsz.y) * 0.5f),
                scale_col_alpha(COL_IVORY, alpha_scale), label);
}

/* ---- Main Overlay Entry Point (called from gfx_present.c) ---- */
extern "C" int menu_overlay_frame(uint64_t frame, const MenuTarget *t, const char **shot) {
    (void)frame;
    if (shot) *shot = nullptr;
    sync_perf_mode_from_cfg();

    const int open = g_open.load(std::memory_order_acquire);
    const int pmode = g_perf_mode.load(std::memory_order_acquire);
    int toast_active = g_boot_toast_active.load(std::memory_order_acquire);
    float toast_alpha = 0.0f;

    if (toast_active) {
        uint64_t now_ns = plat_now_ns();
        uint64_t start_ns = g_boot_toast_start_ns.load(std::memory_order_acquire);
        if (start_ns == 0 && now_ns > 0) {
            if (g_boot_toast_start_ns.compare_exchange_strong(start_ns, now_ns, std::memory_order_acq_rel)) {
                start_ns = now_ns;
            }
        }
        uint64_t elapsed = (now_ns >= start_ns) ? (now_ns - start_ns) : 0;
        if (elapsed >= BOOT_TOAST_TOTAL_NS) {
            g_boot_toast_active.store(0, std::memory_order_release);
            toast_active = 0;
        } else if (elapsed <= BOOT_TOAST_HOLD_NS) {
            toast_alpha = 1.0f;
        } else {
            float fade_t = (float)(elapsed - BOOT_TOAST_HOLD_NS) /
                           (float)(BOOT_TOAST_TOTAL_NS - BOOT_TOAST_HOLD_NS);
            toast_alpha = 1.0f - fade_t;
        }
    }

    if (!open && pmode == 0 && !toast_active) {
        return 0;
    }
    if (!t || !t->device || t->width == 0 || t->height == 0) {
        return 0;
    }
    if (!ensure_imgui(t)) {
        return 0;
    }

    if (open) {
        handle_menu_gamepad();
    }

    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)t->width, (float)t->height);
    io.DeltaTime = 1.0f / 60.0f;

    ImGui_ImplVulkan_NewFrame();
    ImGui::NewFrame();

    const float s = g_font_scale > 0.0f ? g_font_scale : 1.0f;
    if (pmode > 0) {
        draw_zonai_fps_hud(t, pmode, s);
    }
    if (g_open.load(std::memory_order_acquire)) {
        draw_ps5_menu(t, s);
    } else if (toast_active && toast_alpha > 0.01f) {
        draw_boot_toast(t, s, toast_alpha);
    }

    ImGui::Render();
    return 1;
}

extern "C" void menu_overlay_draw(VkCommandBuffer cb) {
    if (!g_vk_ok) return;
    ImDrawData *dd = ImGui::GetDrawData();
    if (dd) {
        ImGui_ImplVulkan_RenderDrawData(dd, cb);
    }
}
