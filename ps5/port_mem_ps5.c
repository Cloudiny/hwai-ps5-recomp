/*
 * ps5-switch-recomp-template — PS5 virtual memory, DMEM backing, and memory telemetry layer.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "port_plat_ps5.h"

#include <ps5platform/heap.h>
#include <ps5platform/kernel.h>
#include <ps5platform/klog.h>
#include <ps5platform/memory.h>

#include <stddef.h>
#include <stdint.h>
#include <string.h>

int port_mem_avail_floor_ok(const PortPs5Arena *arena) {
    if (arena == NULL) {
        return 0;
    }
    const uint32_t floor_mb = (arena->floor_mb > 0u) ? arena->floor_mb : PORT_PS5_MEM_FLOOR_MB;
    const uint64_t floor_bytes = (uint64_t)floor_mb * 1024ULL * 1024ULL;
    return (arena->dmem_free_bytes >= floor_bytes) ? 1 : 0;
}

int port_mem_query_arena(PortPs5Arena *out) {
    struct ps5_memory_stats stats = {0};

    if (out == NULL) {
        return 0;
    }

    *out = (PortPs5Arena){0};
    out->floor_mb = PORT_PS5_MEM_FLOOR_MB;

    if (!ps5_memory_query(&stats)) {
        return 0;
    }

    out->dmem_total_bytes = stats.total_bytes;
    out->dmem_free_bytes = stats.free_bytes;
    out->dmem_largest_bytes = stats.largest_bytes;
    out->fmem_free_bytes = stats.flexible_bytes;
    out->free_ranges = (uint32_t)stats.free_ranges;
    out->floor_ok = port_mem_avail_floor_ok(out);
    return 1;
}

int port_mem_query_heap(PortPs5HeapInfo *out) {
    struct ps5_heap_stats hs;

    if (out == NULL) {
        return 0;
    }

    memset(&hs, 0, sizeof(hs));
    ps5_heap_stats(&hs);
    out->mapped_bytes = (uint64_t)hs.mapped_bytes;
    out->peak_bytes = (uint64_t)hs.peak_bytes;
    out->in_use_bytes = (uint64_t)hs.in_use_bytes;
    out->libc_fallbacks = (uint64_t)hs.libc_fallbacks;
    out->arenas = (uint32_t)hs.arenas;
    out->segments = (uint32_t)hs.segments;
    return 1;
}

#if __has_include("platform/platform.h")

#include "platform/platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <ps5platform/context.h>
#include <ps5platform/libc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>
#include <unistd.h>

/* ---- Sparse 2-level page-state table covering [0, 2^39) without a 128 MiB flat array ----
 *
 * Address decomposition below PORT_PS5_GUEST_VA_LIMIT (512 GiB = 2^39):
 *   bits [38:30] -> L1 index (512 entries, 1 GiB each; 4 KiB static table)
 *   bits [29:21] -> L2 index (512 entries per L1, 2 MiB block each; allocated on demand)
 *   bits [20:12] -> subpage index inside 2 MiB block (512 x 4 KiB logical pages)
 *   bits [20:16] -> direct memory unit index inside 2 MiB block (32 x 64 KiB physical units)
 */

#define PORT_PG_4K 0x1000ULL
#define PORT_PG_16K ((uint64_t)PORT_PS5_PAGE_SIZE)
#define PORT_UNIT_64K ((uint64_t)PORT_PS5_DIRECT_UNIT)
#define PORT_BLOCK_2M (2ULL << 20)
#define PORT_L1_SLOTS 512u
#define PORT_L2_SLOTS 512u
#define PORT_SUBPAGES_PER_BLOCK 512u
#define PORT_UNITS_PER_BLOCK 32u

#define PORT_ST_RESERVED 0u
#define PORT_ST_NONE 1u
#define PORT_ST_READ 2u
#define PORT_ST_RW 3u

#define PORT_HW_PROT_GPU (PS5_KERNEL_PROT_GPU_READ | PS5_KERNEL_PROT_GPU_WRITE)
#define PORT_HW_PROT_RW (PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE | PORT_HW_PROT_GPU)
#define PORT_HW_PROT_RO (PS5_KERNEL_PROT_CPU_READ | PORT_HW_PROT_GPU)

#define PORT_HW_PAGES_PER_BLOCK 128u

typedef struct PortPageBlock {
    uint8_t state[PORT_SUBPAGES_PER_BLOCK];
    volatile uint8_t hw_clean[PORT_HW_PAGES_PER_BLOCK]; /* 0=dirty/RW, 1=armed RO, 2=thawing */
    volatile uint64_t dirty_hw_mask[2]; /* bit hp (0..127) set iff hw_clean[hp]==0 or any sub_is_dirty */
    uint8_t dirty_bits[PORT_SUBPAGES_PER_BLOCK / 8u];
    int64_t dmem_off[PORT_UNITS_PER_BLOCK];
} PortPageBlock;

static inline void hw_mark_dirty(PortPageBlock *blk, uint32_t hp) {
    __atomic_fetch_or(&blk->dirty_hw_mask[hp >> 6], 1ULL << (hp & 63u), __ATOMIC_RELEASE);
}

static inline int sub_is_dirty(const PortPageBlock *blk, uint32_t sub) {
    return (blk->dirty_bits[sub >> 3] & (uint8_t)(1u << (sub & 7u))) != 0u;
}
static inline void sub_set_dirty(PortPageBlock *blk, uint32_t sub) {
    blk->dirty_bits[sub >> 3] |= (uint8_t)(1u << (sub & 7u));
    hw_mark_dirty(blk, sub >> 2);
}
static inline void sub_clear_dirty(PortPageBlock *blk, uint32_t sub) {
    blk->dirty_bits[sub >> 3] &= (uint8_t)~(1u << (sub & 7u));
}
static inline void clear_hw_clean_locked(PortPageBlock *blk, uint32_t hp) {
    while (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) == 2u) {
        __asm__ volatile("pause");
    }
    hw_mark_dirty(blk, hp);
    __atomic_store_n(&blk->hw_clean[hp], 0u, __ATOMIC_RELEASE);
}

typedef struct PortL2Table {
    PortPageBlock *blocks[PORT_L2_SLOTS];
} PortL2Table;

typedef struct PortReservedRange {
    uint64_t base;
    uint64_t size;
    int watch;
} PortReservedRange;

#define PORT_MAX_RANGES 128

static PortL2Table *g_pt_l1[PORT_L1_SLOTS];
static PortReservedRange g_ranges[PORT_MAX_RANGES];
static volatile int g_range_count = 0;
static pthread_mutex_t g_vm_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile uint32_t g_vm_owner_tid = 0u;
static volatile int g_demand_commit = 1;
static volatile uint64_t g_ww_queries = 0u;
static volatile uint64_t g_ww_thaws = 0u;
static volatile uint32_t g_ww_thawing_now = 0u;

void port_ps5_mem_stall_diag(uint32_t *vm_owner, uint64_t *ww_q, uint64_t *ww_thaw, uint32_t *ww_busy) {
    if (vm_owner) *vm_owner = __atomic_load_n(&g_vm_owner_tid, __ATOMIC_ACQUIRE);
    if (ww_q) *ww_q = __atomic_load_n(&g_ww_queries, __ATOMIC_RELAXED);
    if (ww_thaw) *ww_thaw = __atomic_load_n(&g_ww_thaws, __ATOMIC_RELAXED);
    if (ww_busy) *ww_busy = __atomic_load_n(&g_ww_thawing_now, __ATOMIC_RELAXED);
}

static inline void vm_lock(void) {
    pthread_mutex_lock(&g_vm_mu);
    __atomic_store_n(&g_vm_owner_tid, plat_thread_id(), __ATOMIC_RELEASE);
}

static inline void vm_unlock(void) {
    __atomic_store_n(&g_vm_owner_tid, 0u, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_vm_mu);
}

static int (*volatile g_fault_hook)(uint64_t addr) = NULL;
static void (*volatile g_crash_hook)(const PlatCrash *c) = NULL;
static volatile int g_sig_installed = 0;

void port_ps5_set_demand_commit(int enabled) {
    __atomic_store_n(&g_demand_commit, enabled ? 1 : 0, __ATOMIC_RELEASE);
}

int port_ps5_get_demand_commit(void) {
    return __atomic_load_n(&g_demand_commit, __ATOMIC_ACQUIRE);
}

static inline uint64_t align_down_u64(uint64_t v, uint64_t a) {
    return v & ~(a - 1ULL);
}

static inline uint64_t align_up_u64(uint64_t v, uint64_t a) {
    return (v + a - 1ULL) & ~(a - 1ULL);
}

static int64_t dmem_pool_limit(void) {
    static int64_t cached = 0;
    int64_t v = __atomic_load_n(&cached, __ATOMIC_RELAXED);
    if (v <= 0) {
        v = sceKernelGetDirectMemorySize();
        if (v > 0) {
            __atomic_store_n(&cached, v, __ATOMIC_RELAXED);
        }
    }
    return v;
}

static PortReservedRange *find_range_locked(uint64_t addr) {
    int n = __atomic_load_n(&g_range_count, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; ++i) {
        if (addr >= g_ranges[i].base && addr < g_ranges[i].base + g_ranges[i].size) {
            return &g_ranges[i];
        }
    }
    return NULL;
}

static int range_overlaps_locked(uint64_t base, uint64_t size) {
    uint64_t end = base + size;
    int n = __atomic_load_n(&g_range_count, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; ++i) {
        uint64_t r0 = g_ranges[i].base;
        uint64_t r1 = r0 + g_ranges[i].size;
        if (base < r1 && end > r0) {
            return 1;
        }
    }
    return 0;
}

static PortPageBlock *pt_get_block_locked(uint64_t addr, int create) {
    if (addr >= PORT_PS5_GUEST_VA_LIMIT) {
        return NULL;
    }
    uint32_t l1 = (uint32_t)((addr >> 30) & (PORT_L1_SLOTS - 1u));
    uint32_t l2 = (uint32_t)((addr >> 21) & (PORT_L2_SLOTS - 1u));
    PortL2Table *t2 = g_pt_l1[l1];
        if (!t2) {
            if (!create) {
                return NULL;
            }
            t2 = (PortL2Table *)calloc(1, sizeof(*t2));
            if (!t2) {
                return NULL;
            }
            __atomic_store_n(&g_pt_l1[l1], t2, __ATOMIC_RELEASE);
        }
        PortPageBlock *blk = t2->blocks[l2];
        if (!blk && create) {
            blk = (PortPageBlock *)calloc(1, sizeof(*blk));
            if (!blk) {
                return NULL;
            }
            for (uint32_t u = 0; u < PORT_UNITS_PER_BLOCK; ++u) {
                blk->dmem_off[u] = -1;
            }
            __atomic_store_n(&t2->blocks[l2], blk, __ATOMIC_RELEASE);
        }
    return blk;
}

static int hw_prot_for_16k_locked(const PortPageBlock *blk, uint32_t hp_in_block) {
    uint32_t base_sub = hp_in_block << 2;
    uint8_t mx = PORT_ST_RESERVED;
    for (uint32_t k = 0; k < 4u; ++k) {
        uint8_t s = blk->state[base_sub + k];
        if (s > mx) {
            mx = s;
        }
    }
    if (mx >= PORT_ST_RW) {
        return PORT_HW_PROT_RW;
    }
    if (mx == PORT_ST_READ) {
        return PORT_HW_PROT_RO;
    }
    return 0;
}

static int eff_hw_prot_for_16k_locked(const PortPageBlock *blk, uint32_t hp_in_block) {
    int prot = hw_prot_for_16k_locked(blk, hp_in_block);
    if (prot == PORT_HW_PROT_RW && __atomic_load_n(&blk->hw_clean[hp_in_block], __ATOMIC_ACQUIRE) != 0u) {
        return PORT_HW_PROT_RO;
    }
    return prot;
}

static void sync_hw_prot_locked(uint64_t lo, uint64_t hi) {
    uint64_t cur = align_down_u64(lo, PORT_PG_16K);
    uint64_t end = align_up_u64(hi, PORT_PG_16K);
    while (cur < end) {
        PortPageBlock *blk = pt_get_block_locked(cur, 0);
        uint32_t unit_idx = (uint32_t)((cur >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
        if (!blk || blk->dmem_off[unit_idx] < 0) {
            cur = align_down_u64(cur, PORT_UNIT_64K) + PORT_UNIT_64K;
            continue;
        }
        uint32_t hp = (uint32_t)((cur >> 14) & 127u);
        int prot = eff_hw_prot_for_16k_locked(blk, hp);
        uint64_t run_end = cur + PORT_PG_16K;
        while (run_end < end) {
            PortPageBlock *nblk = pt_get_block_locked(run_end, 0);
            uint32_t nunit = (uint32_t)((run_end >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
            if (!nblk || nblk->dmem_off[nunit] < 0) {
                break;
            }
            uint32_t nhp = (uint32_t)((run_end >> 14) & 127u);
            if (eff_hw_prot_for_16k_locked(nblk, nhp) != prot) {
                break;
            }
            run_end += PORT_PG_16K;
        }
        (void)sceKernelMprotect((void *)(uintptr_t)cur, (size_t)(run_end - cur), prot);
        cur = run_end;
    }
}

static int ensure_unit_backed_locked(uint64_t unit_addr, PortPageBlock *blk) {
    uint32_t unit_idx = (uint32_t)((unit_addr >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
    if (blk->dmem_off[unit_idx] >= 0) {
        return 1;
    }
    int64_t limit = dmem_pool_limit();
    if (limit <= 0) {
        return 0;
    }
    int64_t phys = 0;
    int32_t rc = sceKernelAllocateDirectMemory(
        0, limit, (size_t)PORT_UNIT_64K, (size_t)PORT_UNIT_64K,
        PS5_KERNEL_DIRECT_TYPE_CPU, &phys
    );
    if (rc != 0) {
        return 0;
    }
    /* Zero physical DMEM via a private temporary mapping BEFORE publishing at the
     * shared guest VA `unit_addr`. Mapping RW at `unit_addr` before memset(0) lets
     * concurrent guest threads observe unzeroed DMEM or have their live writes wiped. */
    void *tmp = NULL;
    rc = sceKernelMapDirectMemory(
        &tmp, (size_t)PORT_UNIT_64K,
        PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE,
        0, phys, (size_t)PORT_UNIT_64K
    );
    if (rc != 0 || tmp == NULL) {
        (void)sceKernelReleaseDirectMemory(phys, (size_t)PORT_UNIT_64K);
        return 0;
    }
    memset(tmp, 0, (size_t)PORT_UNIT_64K);
    (void)sceKernelMunmap(tmp, (size_t)PORT_UNIT_64K);

    /* Compute uniform 16 KiB protection for this 64 KiB unit; if mixed, map PROT_NONE
     * and let sync_hw_prot_locked() apply exact per-16 KiB protections. */
    uint32_t hp0 = unit_idx << 2;
    int prot0 = hw_prot_for_16k_locked(blk, hp0);
    int uniform = 1;
    for (uint32_t k = 1u; k < 4u; ++k) {
        if (hw_prot_for_16k_locked(blk, hp0 + k) != prot0) {
            uniform = 0;
            break;
        }
    }
    int map_prot = uniform ? prot0 : 0;

    void *va = (void *)(uintptr_t)unit_addr;
    rc = sceKernelMapDirectMemory(
        &va, (size_t)PORT_UNIT_64K, map_prot, PS5_KERNEL_MAP_FIXED,
        phys, (size_t)PORT_UNIT_64K
    );
    if (rc != 0 || (uint64_t)(uintptr_t)va != unit_addr) {
        (void)sceKernelReleaseDirectMemory(phys, (size_t)PORT_UNIT_64K);
        return 0;
    }
    blk->dmem_off[unit_idx] = phys;
    if (!uniform) {
        sync_hw_prot_locked(unit_addr, unit_addr + PORT_UNIT_64K);
    }
    return 1;
}

static int commit_range_locked(uint64_t addr, uint64_t n, int eager_back) {
    if (n == 0) {
        return 1;
    }
    if (addr + n < addr || addr + n > PORT_PS5_GUEST_VA_LIMIT) {
        return 0;
    }
    PortReservedRange *r = find_range_locked(addr);
    if (!r || addr + n > r->base + r->size) {
        return 0;
    }

    uint64_t p_lo = align_down_u64(addr, PORT_PG_4K);
    uint64_t p_hi = align_up_u64(addr + n, PORT_PG_4K);

    uint64_t u_cur = align_down_u64(p_lo, PORT_UNIT_64K);
    uint64_t u_end = align_up_u64(p_hi, PORT_UNIT_64K);
    if (eager_back) {
        for (uint64_t u = u_cur; u < u_end; u += PORT_UNIT_64K) {
            PortPageBlock *blk = pt_get_block_locked(u, 1);
            if (!blk || !ensure_unit_backed_locked(u, blk)) {
                return 0;
            }
        }
    }

    for (uint64_t p = p_lo; p < p_hi; p += PORT_PG_4K) {
        PortPageBlock *blk = pt_get_block_locked(p, 1);
        if (!blk) {
            return 0;
        }
        uint32_t sub = (uint32_t)((p >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
        blk->state[sub] = PORT_ST_RW;
        sub_set_dirty(blk, sub);
        clear_hw_clean_locked(blk, sub >> 2);
    }

    sync_hw_prot_locked(u_cur, u_end);
    return 1;
}

int port_ps5_mem_back_range(uint64_t addr, uint64_t n, int require_rw) {
    if (n == 0 || addr >= PORT_PS5_GUEST_VA_LIMIT) {
        return 1;
    }
    if (addr + n < addr) {
        return 0;
    }
    vm_lock();
    __atomic_add_fetch(&g_ww_queries, 1u, __ATOMIC_RELAXED);
    PortReservedRange *r = find_range_locked(addr);
    if (!r) {
        vm_unlock();
        return 1;
    }
    uint64_t lim = addr + n;
    if (lim > r->base + r->size) {
        vm_unlock();
        return 0;
    }

    uint64_t p_lo = align_down_u64(addr, PORT_PG_4K);
    uint64_t p_hi = align_up_u64(lim, PORT_PG_4K);
    for (uint64_t p = p_lo; p < p_hi; p += PORT_PG_4K) {
        PortPageBlock *blk = pt_get_block_locked(p, 0);
        uint8_t st = blk ? blk->state[(p >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u)] : PORT_ST_RESERVED;
        if (require_rw ? (st != PORT_ST_RW) : (st < PORT_ST_READ)) {
            vm_unlock();
            return 0;
        }
    }

    uint64_t u_lo = align_down_u64(p_lo, PORT_UNIT_64K);
    uint64_t u_hi = align_up_u64(p_hi, PORT_UNIT_64K);
    int backed_any = 0;
    for (uint64_t u = u_lo; u < u_hi; u += PORT_UNIT_64K) {
        PortPageBlock *blk = pt_get_block_locked(u, 1);
        uint32_t unit_idx = (uint32_t)((u >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
        if (!blk) {
            vm_unlock();
            return 0;
        }
        if (blk->dmem_off[unit_idx] < 0) {
            if (!ensure_unit_backed_locked(u, blk)) {
                vm_unlock();
                return 0;
            }
            backed_any = 1;
        }
    }
    int thawed_any = 0;
    if (require_rw) {
        uint64_t hp_lo = align_down_u64(p_lo, PORT_PG_16K);
        uint64_t hp_hi = align_up_u64(p_hi, PORT_PG_16K);
        for (uint64_t hp_addr = hp_lo; hp_addr < hp_hi; hp_addr += PORT_PG_16K) {
            PortPageBlock *blk = pt_get_block_locked(hp_addr, 0);
            if (!blk) continue;
            uint32_t hp = (uint32_t)((hp_addr >> 14) & 127u);
            if (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) != 0u) {
                clear_hw_clean_locked(blk, hp);
                thawed_any = 1;
            }
            for (uint32_t k = 0; k < 4u; ++k) {
                uint32_t sub = (hp << 2) + k;
                if (blk->state[sub] == PORT_ST_RW) {
                    sub_set_dirty(blk, sub);
                }
            }
        }
    }
    if (backed_any || thawed_any) {
        sync_hw_prot_locked(u_lo, u_hi);
    }
    vm_unlock();
    return 1;
}

/* Back every 64 KiB DMEM unit overlapping an outward-aligned VK_EXT_external_memory_host
 * import [addr, addr + n). Unlike port_ps5_mem_back_range(), this tolerates 4 KiB
 * PORT_ST_RESERVED alignment padding introduced when vk_memory.c rounds a 4 KiB-aligned
 * Switch pool outwards to PS5's 16 KiB minImportedHostPointerAlignment, without mutating
 * the logical 4 KiB software page table. Every 16 KiB hardware page in [addr, addr + n)
 * is guaranteed physically backed and at least RO/GPU-accessible before RADV pins it. */
int port_ps5_mem_back_import(uint64_t addr, uint64_t n) {
    if (n == 0 || addr >= PORT_PS5_GUEST_VA_LIMIT) {
        return 1;
    }
    if (addr + n < addr) {
        return 0;
    }
    vm_lock();
    __atomic_add_fetch(&g_ww_queries, 1u, __ATOMIC_RELAXED);
    PortReservedRange *r = find_range_locked(addr);
    if (!r) {
        vm_unlock();
        return 1;
    }
    uint64_t lim = addr + n;
    if (lim > r->base + r->size) {
        vm_unlock();
        return 0;
    }

    uint64_t u_lo = align_down_u64(addr, PORT_UNIT_64K);
    uint64_t u_hi = align_up_u64(lim, PORT_UNIT_64K);
    int backed_any = 0;
    for (uint64_t u = u_lo; u < u_hi; u += PORT_UNIT_64K) {
        PortPageBlock *blk = pt_get_block_locked(u, 1);
        uint32_t unit_idx = (uint32_t)((u >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
        if (!blk) {
            vm_unlock();
            return 0;
        }
        if (blk->dmem_off[unit_idx] < 0) {
            if (!ensure_unit_backed_locked(u, blk)) {
                vm_unlock();
                return 0;
            }
            backed_any = 1;
        }
    }
    if (backed_any) {
        sync_hw_prot_locked(u_lo, u_hi);
    }

    /* Guarantee no 16 KiB hardware page inside [addr, lim) remains PROT_NONE when RADV pins it. */
    uint64_t hp_lo = align_down_u64(addr, PORT_PG_16K);
    uint64_t hp_hi = align_up_u64(lim, PORT_PG_16K);
    for (uint64_t hp_addr = hp_lo; hp_addr < hp_hi; hp_addr += PORT_PG_16K) {
        PortPageBlock *blk = pt_get_block_locked(hp_addr, 0);
        uint32_t hp = (uint32_t)((hp_addr >> 14) & 127u);
        int prot = blk ? hw_prot_for_16k_locked(blk, hp) : 0;
        if (prot == 0) {
            (void)sceKernelMprotect((void *)(uintptr_t)hp_addr, (size_t)PORT_PG_16K, PORT_HW_PROT_RO);
        }
    }
    vm_unlock();
    return 1;
}

static void setup_alt_sigstack(void) {
    stack_t cur;
    if (sigaltstack(NULL, &cur) == 0 && !(cur.ss_flags & SS_DISABLE)) {
        return;
    }
    const size_t sz = 64u << 10;
    void *sp = calloc(1, sz);
    if (!sp) {
        return;
    }
    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp = sp;
    ss.ss_size = sz;
    ss.ss_flags = 0;
    (void)sigaltstack(&ss, NULL);
}

static void ps5_fault_signal_handler(int sig, siginfo_t *si, void *uctx) {
    const ucontext_t *uc = (const ucontext_t *)uctx;
    uint64_t fault_addr = (uint64_t)(uintptr_t)(si ? si->si_addr : NULL);
    uint64_t mc_err = uc ? (uint64_t)uc->uc_mcontext.mc_err : 0ULL;
    uintptr_t rip = uc ? (uintptr_t)uc->uc_mcontext.mc_rip : 0u;

    if (sig == SIGSEGV && fault_addr != 0) {
        static _Thread_local uint64_t tl_last_addr = 0;
        static _Thread_local uintptr_t tl_last_rip = 0;
        static _Thread_local uint32_t tl_repeat_count = 0;
        if (fault_addr == tl_last_addr && rip == tl_last_rip) {
            ++tl_repeat_count;
        } else {
            tl_last_addr = fault_addr;
            tl_last_rip = rip;
            tl_repeat_count = 0;
        }

        if (tl_repeat_count < 4u) {
            /* 0) Lock-free fast path for PS5 hardware write-watch: state 1 (CLEAN) -> 2 (THAWING) -> 0 (DIRTY). */
            if ((mc_err & 2ULL) != 0ULL && fault_addr < PORT_PS5_GUEST_VA_LIMIT) {
                uint32_t l1 = (uint32_t)((fault_addr >> 30) & (PORT_L1_SLOTS - 1u));
                PortL2Table *t2 = __atomic_load_n(&g_pt_l1[l1], __ATOMIC_ACQUIRE);
                if (t2) {
                    uint32_t l2 = (uint32_t)((fault_addr >> 21) & (PORT_L2_SLOTS - 1u));
                    PortPageBlock *blk = __atomic_load_n(&t2->blocks[l2], __ATOMIC_ACQUIRE);
                    if (blk) {
                        uint32_t hp = (uint32_t)((fault_addr >> 14) & 127u);
                        uint8_t cur = __atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE);
                        if (cur == 1u) {
                            uint8_t exp = 1u;
                            if (__atomic_compare_exchange_n(&blk->hw_clean[hp], &exp, 2u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                                __atomic_add_fetch(&g_ww_thawing_now, 1u, __ATOMIC_RELAXED);
                                uint64_t hp_va = align_down_u64(fault_addr, PORT_PG_16K);
                                (void)sceKernelMprotect((void *)(uintptr_t)hp_va, (size_t)PORT_PG_16K, PORT_HW_PROT_RW);
                                hw_mark_dirty(blk, hp);
                                __atomic_store_n(&blk->hw_clean[hp], 0u, __ATOMIC_RELEASE);
                                __atomic_sub_fetch(&g_ww_thawing_now, 1u, __ATOMIC_RELAXED);
                                __atomic_add_fetch(&g_ww_thaws, 1u, __ATOMIC_RELAXED);
                            } else {
                                while (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) == 2u) {
                                    __asm__ volatile("pause");
                                }
                            }
                            return;
                        }
                        if (cur == 2u) {
                            while (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) == 2u) {
                                __asm__ volatile("pause");
                            }
                            return;
                        }
                    }
                }
            }

            /* 1) Lazy demand-commit MUST run BEFORE g_fault_hook (thaw_fault):
             *    thaw_fault checks plat_mem_state() == PLAT_PROT_RW and returns 1
             *    for watched ranges (stack/heap/alias), which would skip backing! */
            if (__atomic_load_n(&g_demand_commit, __ATOMIC_ACQUIRE) &&
                fault_addr < PORT_PS5_GUEST_VA_LIMIT &&
                __atomic_load_n(&g_vm_owner_tid, __ATOMIC_ACQUIRE) != plat_thread_id()) {
                vm_lock();
                int handled = 0;
                PortReservedRange *r = find_range_locked(fault_addr);
                if (r != NULL) {
                    PortPageBlock *blk = pt_get_block_locked(fault_addr, 0);
                    uint32_t sub = (uint32_t)((fault_addr >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
                    uint8_t st = blk ? blk->state[sub] : PORT_ST_RESERVED;
                    int is_write = ((mc_err & 2ULL) != 0ULL);
                    int permitted = (st == PORT_ST_RW) || (!is_write && st == PORT_ST_READ);
                    if (blk && permitted) {
                        uint64_t u_addr = align_down_u64(fault_addr, PORT_UNIT_64K);
                        uint32_t unit_idx = (uint32_t)((u_addr >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
                        if (blk->dmem_off[unit_idx] < 0) {
                            if (ensure_unit_backed_locked(u_addr, blk)) {
                                sync_hw_prot_locked(u_addr, u_addr + PORT_UNIT_64K);
                                handled = 1;
                            }
                        } else if (tl_repeat_count < 3u) {
                            /* Another thread may have just backed it or raced Pass 2 mprotect(RO) vs thaw. */
                            sync_hw_prot_locked(u_addr, u_addr + PORT_UNIT_64K);
                            handled = 1;
                        }
                    }
                }
                vm_unlock();
                if (handled) {
                    return;
                }
            }

            /* 2) Write-watch / freeze thaw hook on already-backed pages. */
            int (*fhook)(uint64_t) = __atomic_load_n(&g_fault_hook, __ATOMIC_ACQUIRE);
            if (fhook && (mc_err & 2ULL) != 0ULL && fhook(fault_addr)) {
                return;
            }
        }
    }

    void (*chook)(const PlatCrash *) = __atomic_load_n(&g_crash_hook, __ATOMIC_ACQUIRE);
    if (chook) {
        Dl_info at;
        Dl_info self;
        memset(&at, 0, sizeof(at));
        memset(&self, 0, sizeof(self));
        int known = ps5_dladdr((const void *)rip, &at) && at.dli_fbase != NULL;
        (void)ps5_dladdr((const void *)&plat_crash_hook, &self);

        PlatCrash c;
        memset(&c, 0, sizeof(c));
        c.what = (sig == SIGSEGV) ? "access violation"
               : (sig == SIGBUS)  ? "bus error"
               : (sig == SIGILL)  ? "illegal instruction"
                                  : "arithmetic exception";
        c.code = (uint32_t)sig;
        c.rip = rip;
        c.offset = known ? (rip - (uintptr_t)at.dli_fbase) : rip;
        c.access = -1;
        if (sig == SIGSEGV || sig == SIGBUS) {
            c.access = (mc_err & 16ULL) ? 8 : ((mc_err & 2ULL) ? 1 : 0);
            c.addr = fault_addr;
        }
        (void)self;
        chook(&c);
    }

    char msg[192];
    snprintf(
        msg, sizeof(msg),
        "[" PORT_DATA_SLUG "] FATAL signal=%d addr=0x%llx rip=0x%llx err=0x%llx\n",
        sig, (unsigned long long)fault_addr, (unsigned long long)rip, (unsigned long long)mc_err
    );
    port_ps5_klog_signal_safe(msg);
    _exit(128 + sig);
}

static void install_fault_handlers(void) {
    int expected = 0;
    if (!__atomic_compare_exchange_n(&g_sig_installed, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return;
    }
    setup_alt_sigstack();
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = ps5_fault_signal_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGSEGV, &sa, NULL);
    (void)sigaction(SIGBUS, &sa, NULL);
    (void)sigaction(SIGILL, &sa, NULL);
    (void)sigaction(SIGFPE, &sa, NULL);
    (void)sigaction(SIGABRT, &sa, NULL);
}

int plat_mem_reserve(uint64_t addr, uint64_t n, int watch) {
    if (n == 0 || addr + n < addr || addr + n > PORT_PS5_GUEST_VA_LIMIT) {
        return 0;
    }
    uint64_t aligned_addr = align_down_u64(addr, PORT_UNIT_64K);
    uint64_t aligned_end = align_up_u64(addr + n, PORT_UNIT_64K);
    if (aligned_end <= aligned_addr || aligned_end > PORT_PS5_GUEST_VA_LIMIT) {
        return 0;
    }
    uint64_t aligned_size = aligned_end - aligned_addr;

    vm_lock();
    int cur_n = __atomic_load_n(&g_range_count, __ATOMIC_RELAXED);
    if (cur_n >= PORT_MAX_RANGES || range_overlaps_locked(aligned_addr, aligned_size)) {
        vm_unlock();
        return 0;
    }

    /* PS5 FW 13.59 rejects contiguous sceKernelReserveVirtualRange() > 16 GiB (0x80ff0101).
     * Reserve large guest windows (e.g. 64 GiB alias region) in contiguous <= 16 GiB slices
     * and roll back all slices atomically if any slice fails or relocates. */
    const uint64_t k_max_slice = 16ULL << 30;
    uint64_t reserved = 0;
    while (reserved < aligned_size) {
        uint64_t remain = aligned_size - reserved;
        uint64_t slice = (remain > k_max_slice) ? k_max_slice : remain;
        uint64_t want = aligned_addr + reserved;
        void *va = (void *)(uintptr_t)want;
        int32_t rc = sceKernelReserveVirtualRange(&va, (size_t)slice, 0, (size_t)PORT_UNIT_64K);
        if (rc != 0 || (uint64_t)(uintptr_t)va != want) {
            if (rc == 0 && va != NULL) {
                (void)sceKernelMunmap(va, (size_t)slice);
            }
            if (reserved > 0) {
                (void)sceKernelMunmap((void *)(uintptr_t)aligned_addr, (size_t)reserved);
            }
            vm_unlock();
            return 0;
        }
        reserved += slice;
    }

    g_ranges[cur_n].base = aligned_addr;
    g_ranges[cur_n].size = aligned_size;
    g_ranges[cur_n].watch = watch ? 1 : 0;
    __atomic_store_n(&g_range_count, cur_n + 1, __ATOMIC_RELEASE);
    vm_unlock();

    {
        char rmsg[160];
        snprintf(rmsg, sizeof(rmsg), "[" PORT_DATA_SLUG "] vm: reserved [0x%llx, 0x%llx) (%.2f GiB, watch=%d)\n",
                 (unsigned long long)aligned_addr, (unsigned long long)(aligned_addr + aligned_size),
                 (double)aligned_size / (1024.0 * 1024.0 * 1024.0), watch ? 1 : 0);
        port_ps5_klog(rmsg);
    }

    install_fault_handlers();
    return 1;
}

int plat_mem_reserve_in(uint64_t lo, uint64_t hi, uint64_t n, uint64_t align, int watch, uint64_t *at) {
    if (!n || !at || hi <= lo || n > hi - lo) {
        return 0;
    }
    if (hi > PORT_PS5_GUEST_VA_LIMIT) {
        hi = PORT_PS5_GUEST_VA_LIMIT;
        if (hi <= lo || n > hi - lo) {
            return 0;
        }
    }
    if (align == 0) {
        align = PORT_UNIT_64K;
    }
    if ((align & (align - 1ULL)) != 0ULL) {
        return 0;
    }
    if (align < PORT_UNIT_64K) {
        align = PORT_UNIT_64K;
    }

    uint64_t start = align_up_u64(lo, align);
    if (start < lo) {
        return 0;
    }

    for (uint64_t a = start; a <= hi - n;) {
        /* Skip already-reserved ranges quickly without kernel round trips. */
        uint64_t skip_to = 0;
        vm_lock();
        int cnt = __atomic_load_n(&g_range_count, __ATOMIC_ACQUIRE);
        uint64_t cand_end = align_up_u64(a + n, PORT_UNIT_64K);
        for (int i = 0; i < cnt; ++i) {
            uint64_t r0 = g_ranges[i].base;
            uint64_t r1 = r0 + g_ranges[i].size;
            if (a < r1 && cand_end > r0 && r1 > skip_to) {
                skip_to = r1;
            }
        }
        vm_unlock();

        if (skip_to > a) {
            uint64_t next = align_up_u64(skip_to, align);
            if (next <= a) {
                break;
            }
            a = next;
            continue;
        }

        if (plat_mem_reserve(a, n, watch)) {
            *at = a;
            return 1;
        }
        if (hi - n - a < align) {
            break;
        }
        a += align;
    }
    return 0;
}

typedef struct {
    void *va;
    int64_t phys;
    size_t aligned;
} PortDmemAllocRec;

#define PORT_MAX_DMEM_ALLOCS 512u
static PortDmemAllocRec g_dmem_allocs[PORT_MAX_DMEM_ALLOCS];
static uint32_t g_dmem_alloc_count = 0;

void *plat_mem_alloc(size_t n) {
    if (n == 0) {
        return NULL;
    }
    int64_t limit = dmem_pool_limit();
    if (limit <= 0) {
        return calloc(1, n);
    }
    size_t aligned = (size_t)align_up_u64((uint64_t)n, PORT_UNIT_64K);
    if (aligned < n) {
        return NULL;
    }
    int64_t phys = 0;
    if (sceKernelAllocateDirectMemory(0, limit, aligned, (size_t)PORT_UNIT_64K,
                                      PS5_KERNEL_DIRECT_TYPE_CPU, &phys) != 0) {
        return calloc(1, n);
    }
    void *va = NULL;
    if (sceKernelMapDirectMemory(&va, aligned, PORT_HW_PROT_RW, 0, phys, (size_t)PORT_UNIT_64K) != 0 || !va) {
        (void)sceKernelReleaseDirectMemory(phys, aligned);
        return calloc(1, n);
    }
    memset(va, 0, aligned);
    vm_lock();
    if (g_dmem_alloc_count < PORT_MAX_DMEM_ALLOCS) {
        g_dmem_allocs[g_dmem_alloc_count++] = (PortDmemAllocRec){va, phys, aligned};
    }
    vm_unlock();
    return va;
}

void plat_mem_free(void *p, size_t n) {
    (void)n;
    if (!p) {
        return;
    }
    int found = 0;
    int64_t phys = 0;
    size_t aligned = 0;
    vm_lock();
    for (uint32_t i = 0; i < g_dmem_alloc_count; ++i) {
        if (g_dmem_allocs[i].va == p) {
            phys = g_dmem_allocs[i].phys;
            aligned = g_dmem_allocs[i].aligned;
            g_dmem_allocs[i] = g_dmem_allocs[--g_dmem_alloc_count];
            found = 1;
            break;
        }
    }
    vm_unlock();
    if (found) {
        (void)sceKernelMunmap(p, aligned);
        (void)sceKernelReleaseDirectMemory(phys, aligned);
    } else {
        free(p);
    }
}

void plat_commit_in(const uint64_t *base, const uint64_t *size, int n, uint64_t *in) {
    (void)base;
    (void)size;
    if (in && n > 0) {
        memset(in, 0, (size_t)n * sizeof(*in));
    }
}

void plat_trim_working_set(void) {}

int plat_mem_commit(uint64_t addr, size_t n) {
    int eager = (__atomic_load_n(&g_demand_commit, __ATOMIC_ACQUIRE) == 0);
    vm_lock();
    int ok = commit_range_locked(addr, (uint64_t)n, eager);
    vm_unlock();
    return ok;
}

static int unit_64k_all_reserved_locked(const PortPageBlock *blk, uint32_t unit_idx) {
    uint32_t base_sub = unit_idx << 4;
    for (uint32_t k = 0; k < 16u; ++k) {
        if (blk->state[base_sub + k] != PORT_ST_RESERVED) {
            return 0;
        }
    }
    return 1;
}

int plat_mem_decommit(uint64_t addr, uint64_t n) {
    if (n == 0) {
        return 1;
    }
    if (addr + n < addr || addr + n > PORT_PS5_GUEST_VA_LIMIT) {
        return 0;
    }
    vm_lock();
    __atomic_add_fetch(&g_ww_queries, 1u, __ATOMIC_RELAXED);
    PortReservedRange *r = find_range_locked(addr);
    if (!r || addr + n > r->base + r->size) {
        vm_unlock();
        return 0;
    }

    uint64_t p_lo = align_down_u64(addr, PORT_PG_4K);
    uint64_t p_hi = align_up_u64(addr + n, PORT_PG_4K);

    for (uint64_t p = p_lo; p < p_hi; p += PORT_PG_4K) {
        PortPageBlock *blk = pt_get_block_locked(p, 0);
        if (blk) {
            uint32_t sub = (uint32_t)((p >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
            blk->state[sub] = PORT_ST_RESERVED;
            sub_clear_dirty(blk, sub);
            clear_hw_clean_locked(blk, sub >> 2);
        }
    }

    uint64_t u_lo = align_down_u64(p_lo, PORT_UNIT_64K);
    uint64_t u_hi = align_up_u64(p_hi, PORT_UNIT_64K);
    for (uint64_t u = u_lo; u < u_hi; u += PORT_UNIT_64K) {
        PortPageBlock *blk = pt_get_block_locked(u, 0);
        if (!blk) {
            continue;
        }
        uint32_t unit_idx = (uint32_t)((u >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
        int64_t phys = blk->dmem_off[unit_idx];
        if (phys < 0) {
            continue;
        }
        if (unit_64k_all_reserved_locked(blk, unit_idx)) {
            void *va = (void *)(uintptr_t)u;
            (void)sceKernelMunmap(va, (size_t)PORT_UNIT_64K);
            (void)sceKernelReleaseDirectMemory(phys, (size_t)PORT_UNIT_64K);
            blk->dmem_off[unit_idx] = -1;
            /* Re-reserve the 64 KiB hole so the virtual range stays claimed. */
            void *re_va = (void *)(uintptr_t)u;
            int32_t rrc = sceKernelReserveVirtualRange(&re_va, (size_t)PORT_UNIT_64K, 0, (size_t)PORT_UNIT_64K);
            if (rrc == 0 && (uint64_t)(uintptr_t)re_va != u && re_va != NULL) {
                (void)sceKernelMunmap(re_va, (size_t)PORT_UNIT_64K);
            }
        } else {
            /* Adjacent live 4 KiB pages exist in this 64 KiB unit: zero only the decommitted subpages. */
            uint64_t z0 = (u > p_lo) ? u : p_lo;
            uint64_t z1 = (u + PORT_UNIT_64K < p_hi) ? (u + PORT_UNIT_64K) : p_hi;
            if (z0 < z1) {
                uint64_t hw0 = align_down_u64(z0, PORT_PG_16K);
                uint64_t hw1 = align_up_u64(z1, PORT_PG_16K);
                (void)sceKernelMprotect((void *)(uintptr_t)hw0, (size_t)(hw1 - hw0), PORT_HW_PROT_RW);
                memset((void *)(uintptr_t)z0, 0, (size_t)(z1 - z0));
                sync_hw_prot_locked(z0, z1);
            }
        }
    }

    vm_unlock();
    return 1;
}

int plat_mem_protect(uint64_t addr, uint64_t n, int prot) {
    if (n == 0) {
        return 1;
    }
    uint8_t st = PORT_ST_NONE;
    if (prot == PLAT_PROT_READ) {
        st = PORT_ST_READ;
    } else if (prot == PLAT_PROT_RW) {
        st = PORT_ST_RW;
    }

    vm_lock();
    __atomic_add_fetch(&g_ww_queries, 1u, __ATOMIC_RELAXED);
    PortReservedRange *r = find_range_locked(addr);
    if (!r || addr + n < addr || addr + n > r->base + r->size) {
        vm_unlock();
        /* Outside our reserved guest ranges (e.g. plat_mem_alloc): apply hardware mprotect directly. */
        uint64_t hw0 = align_down_u64(addr, PORT_PG_16K);
        uint64_t hw1 = align_up_u64(addr + n, PORT_PG_16K);
        int hw_p = (prot == PLAT_PROT_RW) ? PORT_HW_PROT_RW
                 : (prot == PLAT_PROT_READ) ? PORT_HW_PROT_RO : 0;
        return (sceKernelMprotect((void *)(uintptr_t)hw0, (size_t)(hw1 - hw0), hw_p) == 0) ? 1 : 0;
    }

    uint64_t p_lo = align_down_u64(addr, PORT_PG_4K);
    uint64_t p_hi = align_up_u64(addr + n, PORT_PG_4K);
    int eager = (__atomic_load_n(&g_demand_commit, __ATOMIC_ACQUIRE) == 0);
    int backed_new_unit = 0;

    for (uint64_t p = p_lo; p < p_hi; p += PORT_PG_4K) {
        PortPageBlock *blk = pt_get_block_locked(p, st >= PORT_ST_READ ? 1 : 0);
        if (!blk) {
            if (st >= PORT_ST_READ) {
                vm_unlock();
                return 0;
            }
            continue;
        }
        uint32_t sub = (uint32_t)((p >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
        if (blk->state[sub] == PORT_ST_RESERVED) {
            if (st < PORT_ST_READ) {
                continue;
            }
            if (eager) {
                uint64_t u_addr = align_down_u64(p, PORT_UNIT_64K);
                uint32_t unit_idx = (uint32_t)((u_addr >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
                int was_unbacked = (blk->dmem_off[unit_idx] < 0);
                if (!ensure_unit_backed_locked(u_addr, blk)) {
                    vm_unlock();
                    return 0;
                }
                if (was_unbacked) {
                    backed_new_unit = 1;
                }
            }
        }
        blk->state[sub] = st;
        if (st == PORT_ST_RW) {
            sub_set_dirty(blk, sub);
        } else {
            sub_clear_dirty(blk, sub);
        }
        clear_hw_clean_locked(blk, sub >> 2);
    }

    if (backed_new_unit) {
        sync_hw_prot_locked(align_down_u64(p_lo, PORT_UNIT_64K), align_up_u64(p_hi, PORT_UNIT_64K));
    } else {
        sync_hw_prot_locked(p_lo, p_hi);
    }
    vm_unlock();
    return 1;
}

static int decode_state(uint8_t st) {
    if (st == PORT_ST_RESERVED) {
        return PLAT_MEM_RESERVED;
    }
    if (st == PORT_ST_NONE) {
        return PLAT_PROT_NONE;
    }
    if (st == PORT_ST_READ) {
        return PLAT_PROT_READ;
    }
    return PLAT_PROT_RW;
}

int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end) {
    if (addr >= limit || addr >= PORT_PS5_GUEST_VA_LIMIT) {
        if (end) {
            *end = limit;
        }
        return PLAT_MEM_FREE;
    }
    uint64_t lim = (limit < PORT_PS5_GUEST_VA_LIMIT) ? limit : PORT_PS5_GUEST_VA_LIMIT;

    vm_lock();
    __atomic_add_fetch(&g_ww_queries, 1u, __ATOMIC_RELAXED);
    PortReservedRange *r = find_range_locked(addr);
    if (!r) {
        uint64_t next_start = lim;
        int cnt = __atomic_load_n(&g_range_count, __ATOMIC_ACQUIRE);
        for (int i = 0; i < cnt; ++i) {
            if (g_ranges[i].base > addr && g_ranges[i].base < next_start) {
                next_start = g_ranges[i].base;
            }
        }
        vm_unlock();
        if (end) {
            *end = next_start;
        }
        return PLAT_MEM_FREE;
    }

    uint64_t r_end = r->base + r->size;
    if (r_end < lim) {
        lim = r_end;
    }

    uint64_t cur = align_down_u64(addr, PORT_PG_4K);
    PortPageBlock *blk0 = pt_get_block_locked(cur, 0);
    uint8_t s0 = blk0 ? blk0->state[(cur >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u)] : PORT_ST_RESERVED;

    while (cur < lim) {
        PortPageBlock *blk = pt_get_block_locked(cur, 0);
        if (!blk) {
            if (s0 != PORT_ST_RESERVED) {
                break;
            }
            uint64_t next_blk = align_down_u64(cur, PORT_BLOCK_2M) + PORT_BLOCK_2M;
            cur = (next_blk < lim) ? next_blk : lim;
            continue;
        }
        uint32_t sub = (uint32_t)((cur >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
        if (blk->state[sub] != s0) {
            break;
        }
        cur += PORT_PG_4K;
    }

    vm_unlock();
    if (end) {
        *end = (cur < lim) ? cur : lim;
    }
    return decode_state(s0);
}

#define PORT_BLOCK_BYTES (2ULL << 20)

static inline void block_hp_range_mask(uint32_t s, uint32_t e, uint64_t *m0, uint64_t *m1) {
    uint64_t lo = 0ULL, hi = 0ULL;
    if (s < 64u) {
        uint32_t e0 = (e < 64u) ? e : 64u;
        uint32_t cnt = e0 - s;
        lo = (cnt >= 64u) ? ~0ULL : (((1ULL << cnt) - 1ULL) << s);
    }
    if (e > 64u) {
        uint32_t s1 = (s > 64u) ? (s - 64u) : 0u;
        uint32_t cnt = (e - 64u) - s1;
        hi = (cnt >= 64u) ? ~0ULL : (((1ULL << cnt) - 1ULL) << s1);
    }
    *m0 = lo;
    *m1 = hi;
}

static inline void hw_try_clear_dirty_bit(PortPageBlock *blk, uint32_t hp) {
    if (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) != 1u) {
        return;
    }
    uint32_t base_sub = hp << 2;
    for (uint32_t k = 0; k < 4u; ++k) {
        if (sub_is_dirty(blk, base_sub + k)) {
            return;
        }
    }
    __atomic_fetch_and(&blk->dirty_hw_mask[hp >> 6], ~(1ULL << (hp & 63u)), __ATOMIC_ACQ_REL);
    if (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) != 1u) {
        hw_mark_dirty(blk, hp);
    }
}

static void arm_ro_run_and_verify_locked(uint64_t wp_start, uint64_t wp_end) {
    if (wp_end <= wp_start) return;
    (void)sceKernelMprotect((void *)(uintptr_t)wp_start, (size_t)(wp_end - wp_start), PORT_HW_PROT_RO);
    /* Close the coalesced-mprotect race: if a concurrent writer thawed any 16 KiB page in
     * [wp_start, wp_end) AFTER we set hw_clean=1 and BEFORE sceKernelMprotect(RO) landed,
     * hw_clean is now 0 while the PTE is RO. Restore RW immediately for any such page. */
    for (uint64_t va = wp_start; va < wp_end; va += PORT_PG_16K) {
        PortL2Table *t2 = g_pt_l1[(va >> 30) & (PORT_L1_SLOTS - 1u)];
        if (!t2) continue;
        PortPageBlock *blk = t2->blocks[(va >> 21) & (PORT_L2_SLOTS - 1u)];
        if (!blk) continue;
        uint32_t hp = (uint32_t)((va >> 14) & 127u);
        if (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) != 1u) {
            (void)sceKernelMprotect((void *)(uintptr_t)va, (size_t)PORT_PG_16K, PORT_HW_PROT_RW);
        }
    }
}

/* 16 KiB-safe PS5 hardware write-watch (2 MiB dirty_hw_mask skip + 3-pass RO-arm + lock-free SIGSEGV thaw). */
uint64_t plat_mem_written(uint64_t addr, uint64_t n, uint64_t *pages, uint64_t max, int reset) {
    if (!max || !n) {
        return 0;
    }
    if (addr + n < addr || addr + n > PORT_PS5_GUEST_VA_LIMIT) {
        return UINT64_MAX;
    }

    vm_lock();
    __atomic_add_fetch(&g_ww_queries, 1u, __ATOMIC_RELAXED);
    PortReservedRange *r = find_range_locked(addr);
    if (!r || !r->watch || addr + n > r->base + r->size) {
        vm_unlock();
        return UINT64_MAX;
    }

    uint64_t p_lo = align_down_u64(addr, PORT_PG_4K);
    uint64_t p_hi = align_up_u64(addr + n, PORT_PG_4K);
    uint64_t hp_lo = align_down_u64(p_lo, PORT_PG_16K);
    uint64_t hp_hi = align_up_u64(p_hi, PORT_PG_16K);

    /* Pass 1: scan 2 MiB blocks via dirty_hw_mask, find max-bounded prefix [hp_lo, hp_lim),
     * and promote !hw_clean RW sub-pages to dirty. */
    uint64_t total_need = 0;
    uint64_t hp_lim = hp_lo;
    int hit_max = 0;
    for (uint64_t bva = align_down_u64(hp_lo, PORT_BLOCK_BYTES); bva < hp_hi && !hit_max; bva += PORT_BLOCK_BYTES) {
        uint64_t b_end = (bva + PORT_BLOCK_BYTES < hp_hi) ? (bva + PORT_BLOCK_BYTES) : hp_hi;
        PortL2Table *t2 = g_pt_l1[(bva >> 30) & (PORT_L1_SLOTS - 1u)];
        if (!t2) {
            uint64_t l1_end = (bva & ~((1ULL << 30) - 1ULL)) + (1ULL << 30);
            hp_lim = (l1_end < hp_hi) ? l1_end : hp_hi;
            bva = hp_lim - PORT_BLOCK_BYTES;
            continue;
        }
        PortPageBlock *blk = t2->blocks[(bva >> 21) & (PORT_L2_SLOTS - 1u)];
        if (!blk) {
            hp_lim = b_end;
            continue;
        }
        uint64_t b_start = (bva > hp_lo) ? bva : hp_lo;
        uint32_t hs = (uint32_t)((b_start - bva) >> 14);
        uint32_t he = (uint32_t)((b_end - bva) >> 14);
        uint64_t rm0, rm1;
        block_hp_range_mask(hs, he, &rm0, &rm1);
        uint64_t w[2] = {
            __atomic_load_n(&blk->dirty_hw_mask[0], __ATOMIC_ACQUIRE) & rm0,
            __atomic_load_n(&blk->dirty_hw_mask[1], __ATOMIC_ACQUIRE) & rm1,
        };
        if ((w[0] | w[1]) == 0ULL) {
            hp_lim = b_end;
            continue;
        }
        for (int half = 0; half < 2 && !hit_max; ++half) {
            uint64_t bits = w[half];
            while (bits) {
                uint32_t bit = (uint32_t)__builtin_ctzll(bits);
                bits &= bits - 1ULL;
                uint32_t hp = (uint32_t)(half * 64) + bit;
                uint64_t hp_va = bva + ((uint64_t)hp << 14);
                uint32_t unit_idx = hp >> 2;
                if (blk->dmem_off[unit_idx] < 0) {
                    __atomic_fetch_and(&blk->dirty_hw_mask[half], ~(1ULL << bit), __ATOMIC_RELAXED);
                    continue;
                }
                if (hw_prot_for_16k_locked(blk, hp) != PORT_HW_PROT_RW) {
                    continue;
                }
                int is_clean = (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) != 0u);
                uint32_t base_sub = hp << 2;
                if (!is_clean) {
                    for (uint32_t k = 0; k < 4u; ++k) {
                        uint32_t sub = base_sub + k;
                        if (blk->state[sub] == PORT_ST_RW) {
                            sub_set_dirty(blk, sub);
                        }
                    }
                }
                uint64_t q0 = (hp_va > p_lo) ? hp_va : p_lo;
                uint64_t q1 = (hp_va + PORT_PG_16K < p_hi) ? (hp_va + PORT_PG_16K) : p_hi;
                uint64_t need = 0;
                for (uint64_t sp = q0; sp < q1; sp += PORT_PG_4K) {
                    uint32_t sub = (uint32_t)((sp >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
                    if (blk->state[sub] == PORT_ST_RW && sub_is_dirty(blk, sub)) {
                        need++;
                    }
                }
                if (total_need + need > max) {
                    hp_lim = hp_va;
                    hit_max = 1;
                    break;
                }
                total_need += need;
            }
        }
        if (!hit_max) {
            hp_lim = b_end;
        }
    }

    if (total_need == 0 && !reset) {
        vm_unlock();
        return 0;
    }

    /* Pass 2 (when reset=1): arm RO + hw_clean=1 BEFORE clearing dirty_bits so concurrent writes
     * before sceKernelMprotect(RO) are still reported by Pass 3, and writes after trap via SIGSEGV. */
    if (reset) {
        uint64_t wp_start = 0, wp_end = 0;
        for (uint64_t bva = align_down_u64(hp_lo, PORT_BLOCK_BYTES); bva < hp_lim; bva += PORT_BLOCK_BYTES) {
            uint64_t b_end = (bva + PORT_BLOCK_BYTES < hp_lim) ? (bva + PORT_BLOCK_BYTES) : hp_lim;
            PortL2Table *t2 = g_pt_l1[(bva >> 30) & (PORT_L1_SLOTS - 1u)];
            if (!t2) {
                uint64_t l1_end = (bva & ~((1ULL << 30) - 1ULL)) + (1ULL << 30);
                uint64_t next = (l1_end < hp_lim) ? l1_end : hp_lim;
                bva = next - PORT_BLOCK_BYTES;
                continue;
            }
            PortPageBlock *blk = t2->blocks[(bva >> 21) & (PORT_L2_SLOTS - 1u)];
            if (!blk) continue;
            uint64_t b_start = (bva > hp_lo) ? bva : hp_lo;
            uint32_t hs = (uint32_t)((b_start - bva) >> 14);
            uint32_t he = (uint32_t)((b_end - bva) >> 14);
            uint64_t rm0, rm1;
            block_hp_range_mask(hs, he, &rm0, &rm1);
            uint64_t w[2] = {
                __atomic_load_n(&blk->dirty_hw_mask[0], __ATOMIC_ACQUIRE) & rm0,
                __atomic_load_n(&blk->dirty_hw_mask[1], __ATOMIC_ACQUIRE) & rm1,
            };
            if ((w[0] | w[1]) == 0ULL) continue;
            for (int half = 0; half < 2; ++half) {
                uint64_t bits = w[half];
                while (bits) {
                    uint32_t bit = (uint32_t)__builtin_ctzll(bits);
                    bits &= bits - 1ULL;
                    uint32_t hp = (uint32_t)(half * 64) + bit;
                    uint64_t hp_va = bva + ((uint64_t)hp << 14);
                    uint32_t unit_idx = hp >> 2;
                    if (blk->dmem_off[unit_idx] < 0) continue;
                    if (hw_prot_for_16k_locked(blk, hp) != PORT_HW_PROT_RW) continue;
                    if (__atomic_load_n(&blk->hw_clean[hp], __ATOMIC_ACQUIRE) != 0u) continue;

                    uint64_t q0 = (hp_va > p_lo) ? hp_va : p_lo;
                    uint64_t q1 = (hp_va + PORT_PG_16K < p_hi) ? (hp_va + PORT_PG_16K) : p_hi;
                    int outside_dirty = 0;
                    for (uint32_t k = 0; k < 4u; ++k) {
                        uint64_t sp = hp_va + ((uint64_t)k << 12);
                        if (sp >= q0 && sp < q1) continue;
                        uint32_t sub = (hp << 2) + k;
                        if (blk->state[sub] == PORT_ST_RW && sub_is_dirty(blk, sub)) {
                            outside_dirty = 1;
                            break;
                        }
                    }
                    if (!outside_dirty) {
                        __atomic_store_n(&blk->hw_clean[hp], 1u, __ATOMIC_RELEASE);
                        if (wp_end == hp_va) {
                            wp_end = hp_va + PORT_PG_16K;
                        } else {
                            if (wp_end > wp_start) {
                                arm_ro_run_and_verify_locked(wp_start, wp_end);
                            }
                            wp_start = hp_va;
                            wp_end = hp_va + PORT_PG_16K;
                        }
                    }
                }
            }
        }
        if (wp_end > wp_start) {
            arm_ro_run_and_verify_locked(wp_start, wp_end);
        }
    }

    /* Pass 3: collect dirty 4 KiB sub-pages inside [hp_lo, hp_lim), clear dirty_bits & dirty_hw_mask when reset=1. */
    uint64_t got = 0;
    for (uint64_t bva = align_down_u64(hp_lo, PORT_BLOCK_BYTES); bva < hp_lim; bva += PORT_BLOCK_BYTES) {
        uint64_t b_end = (bva + PORT_BLOCK_BYTES < hp_lim) ? (bva + PORT_BLOCK_BYTES) : hp_lim;
        PortL2Table *t2 = g_pt_l1[(bva >> 30) & (PORT_L1_SLOTS - 1u)];
        if (!t2) {
            uint64_t l1_end = (bva & ~((1ULL << 30) - 1ULL)) + (1ULL << 30);
            uint64_t next = (l1_end < hp_lim) ? l1_end : hp_lim;
            bva = next - PORT_BLOCK_BYTES;
            continue;
        }
        PortPageBlock *blk = t2->blocks[(bva >> 21) & (PORT_L2_SLOTS - 1u)];
        if (!blk) continue;
        uint64_t b_start = (bva > hp_lo) ? bva : hp_lo;
        uint32_t hs = (uint32_t)((b_start - bva) >> 14);
        uint32_t he = (uint32_t)((b_end - bva) >> 14);
        uint64_t rm0, rm1;
        block_hp_range_mask(hs, he, &rm0, &rm1);
        uint64_t w[2] = {
            __atomic_load_n(&blk->dirty_hw_mask[0], __ATOMIC_ACQUIRE) & rm0,
            __atomic_load_n(&blk->dirty_hw_mask[1], __ATOMIC_ACQUIRE) & rm1,
        };
        if ((w[0] | w[1]) == 0ULL) continue;
        for (int half = 0; half < 2; ++half) {
            uint64_t bits = w[half];
            while (bits) {
                uint32_t bit = (uint32_t)__builtin_ctzll(bits);
                bits &= bits - 1ULL;
                uint32_t hp = (uint32_t)(half * 64) + bit;
                uint64_t hp_va = bva + ((uint64_t)hp << 14);
                uint32_t unit_idx = hp >> 2;
                if (blk->dmem_off[unit_idx] < 0) continue;
                if (hw_prot_for_16k_locked(blk, hp) != PORT_HW_PROT_RW) continue;

                uint64_t q0 = (hp_va > p_lo) ? hp_va : p_lo;
                uint64_t q1 = (hp_va + PORT_PG_16K < p_hi) ? (hp_va + PORT_PG_16K) : p_hi;
                for (uint64_t sp = q0; sp < q1; sp += PORT_PG_4K) {
                    uint32_t sub = (uint32_t)((sp >> 12) & (PORT_SUBPAGES_PER_BLOCK - 1u));
                    if (blk->state[sub] == PORT_ST_RW && sub_is_dirty(blk, sub)) {
                        if (pages && got < max) {
                            pages[got++] = sp;
                        }
                        if (reset) {
                            sub_clear_dirty(blk, sub);
                        }
                    }
                }
                if (reset) {
                    hw_try_clear_dirty_bit(blk, hp);
                }
            }
        }
    }

    vm_unlock();
    return got;
}

void plat_mem_prewrite(uint64_t addr, uint64_t n) {
    if (n > 0 && addr < PORT_PS5_GUEST_VA_LIMIT) {
        (void)port_ps5_mem_back_range(addr, n, 1);
    }
}

/* PORT_WB_LAZY=0 on PS5: sealing is unsupported so access hook and seal both return 0. */
int plat_mem_seal(uint64_t addr, uint64_t n, int on) {
    (void)addr;
    (void)n;
    (void)on;
    return 0;
}

int plat_mem_access_hook(int (*fn)(uint64_t addr)) {
    (void)fn;
    return 0;
}

void plat_mem_fault_hook(int (*fn)(uint64_t addr)) {
    port_ps5_klog("[" PORT_DATA_SLUG "] milestone: plat_mem_fault_hook\n");
    __atomic_store_n(&g_fault_hook, fn, __ATOMIC_RELEASE);
    install_fault_handlers();
}

/* Windows-only lazy heap and read/write probe hooks: clean no-op stubs on PS5. */
void plat_mem_lazy_commit_hook(void (*fn)(uint64_t addr, uint64_t size, int post)) { (void)fn; }
void plat_mem_lazy(uint64_t base, uint64_t size) { (void)base; (void)size; }
void plat_mem_lazy_chunk(uint64_t bytes) { (void)bytes; }
uint64_t plat_mem_lazy_run(uint64_t a, uint64_t e, int *known) {
    (void)a;
    if (known) {
        *known = 0;
    }
    return e;
}
void plat_mem_lazy_mark(uint64_t a, uint64_t e) { (void)a; (void)e; }
uint64_t plat_mem_lazy_faults(void) { return 0; }
void plat_mem_probe_hooks(int (*fault)(uint64_t addr, int write, uint64_t rip),
                          int (*marked)(uint64_t addr, uint64_t n),
                          void (*release)(uint64_t addr, uint64_t n, uintptr_t caller)) {
    (void)fault;
    (void)marked;
    (void)release;
}
void plat_mem_fault_ret_hook(void (*fn)(uint64_t *rip)) { (void)fn; }
uint32_t plat_mem_lazy_failure(uint64_t *addr) {
    if (addr) {
        *addr = 0;
    }
    return 0;
}

void plat_crash_hook(void (*fn)(const PlatCrash *c)) {
    port_ps5_klog("[" PORT_DATA_SLUG "] milestone: plat_crash_hook\n");
    __atomic_store_n(&g_crash_hook, fn, __ATOMIC_RELEASE);
    install_fault_handlers();
}

const char *plat_crash_dump(void) {
    return NULL;
}

int plat_mem_readable(uint64_t addr, uint64_t n) {
    uint64_t len = n ? n : 1ULL;
    if (addr + len < addr) {
        return 0;
    }
    uint64_t cur = addr;
    uint64_t lim = addr + len;

    while (cur < lim) {
        uint64_t end = lim;
        int st = plat_mem_state(cur, lim, &end);
        if (st == PLAT_PROT_READ || st == PLAT_PROT_RW) {
            if (end <= cur) {
                break;
            }
            cur = end;
            continue;
        }
        if (st == PLAT_MEM_FREE) {
            /* Host allocation / static data outside reserved guest ranges: query kernel protection. */
            void *q_start = NULL;
            void *q_end = NULL;
            uint32_t q_prot = 0;
            if (sceKernelQueryMemoryProtection((void *)(uintptr_t)cur, &q_start, &q_end, &q_prot) != 0) {
                return 0;
            }
            if ((q_prot & PS5_KERNEL_PROT_CPU_READ) == 0u) {
                return 0;
            }
            uint64_t next = (uint64_t)(uintptr_t)q_end;
            if (next <= cur) {
                next = cur + PORT_PG_16K;
            }
            cur = (next < lim) ? next : lim;
            continue;
        }
        return 0;
    }
    return 1;
}

int plat_mem_read(uint64_t addr, void *out, size_t n) {
    if (n == 0) {
        return 1;
    }
    if (!out || !plat_mem_readable(addr, (uint64_t)n)) {
        return 0;
    }
    if (addr < PORT_PS5_GUEST_VA_LIMIT) {
        uint8_t *dst = (uint8_t *)out;
        uint64_t cur = addr;
        uint64_t lim = addr + (uint64_t)n;
        vm_lock();
        PortReservedRange *r = find_range_locked(cur);
        if (r && lim <= r->base + r->size) {
            while (cur < lim) {
                uint64_t u_next = align_down_u64(cur, PORT_UNIT_64K) + PORT_UNIT_64K;
                uint64_t chunk = (u_next < lim ? u_next : lim) - cur;
                PortPageBlock *blk = pt_get_block_locked(cur, 0);
                uint32_t unit_idx = (uint32_t)((cur >> 16) & (PORT_UNITS_PER_BLOCK - 1u));
                if (!blk || blk->dmem_off[unit_idx] < 0) {
                    memset(dst, 0, (size_t)chunk);
                } else {
                    memcpy(dst, (const void *)(uintptr_t)cur, (size_t)chunk);
                }
                dst += chunk;
                cur += chunk;
            }
            vm_unlock();
            return 1;
        }
        vm_unlock();
    }
    memcpy(out, (const void *)(uintptr_t)addr, n);
    return 1;
}

void *plat_aligned_alloc(size_t size, size_t align) {
    void *p = NULL;
    if (align < sizeof(void *)) {
        align = sizeof(void *);
    }
    return (posix_memalign(&p, align, size) == 0) ? p : NULL;
}

void plat_aligned_free(void *p) {
    free(p);
}

void plat_mem_info(float *used_mb, float *total_mb, float *proc_mb) {
    PortPs5Arena arena;
    if (port_mem_query_arena(&arena) && arena.dmem_total_bytes > 0) {
        uint64_t used_b = (arena.dmem_total_bytes >= arena.dmem_free_bytes)
                            ? (arena.dmem_total_bytes - arena.dmem_free_bytes)
                            : 0ULL;
        float tot = (float)((double)arena.dmem_total_bytes / (1024.0 * 1024.0));
        float used = (float)((double)used_b / (1024.0 * 1024.0));
        if (used_mb) *used_mb = used;
        if (total_mb) *total_mb = tot;
        if (proc_mb) *proc_mb = used;
    } else {
        if (used_mb) *used_mb = -1.0f;
        if (total_mb) *total_mb = (float)PORT_PS5_DMEM_TOTAL_MB;
        if (proc_mb) *proc_mb = -1.0f;
    }
}

int plat_mem_avail(uint64_t *avail, uint64_t *swap_free, uint64_t *total, int *has_swap) {
    PortPs5Arena arena;
    if (!port_mem_query_arena(&arena)) {
        return 0;
    }
    const uint64_t floor_bytes = (uint64_t)PORT_PS5_MEM_FLOOR_MB * 1024ULL * 1024ULL;
    const uint64_t usable_free = (arena.dmem_free_bytes > floor_bytes)
                                   ? (arena.dmem_free_bytes - floor_bytes)
                                   : 0ULL;
    if (avail) *avail = usable_free;
    if (swap_free) *swap_free = 0ULL;
    if (total) *total = arena.dmem_total_bytes;
    if (has_swap) *has_swap = PORT_PS5_HAS_SWAP;
    return 1;
}

int plat_mem_trim(void) {
    struct ps5_heap_stats before;
    struct ps5_heap_stats after;
    memset(&before, 0, sizeof(before));
    memset(&after, 0, sizeof(after));
    ps5_heap_stats(&before);
    ps5_heap_trim();
    ps5_heap_stats(&after);
    return (after.mapped_bytes < before.mapped_bytes) ? 1 : 0;
}

void plat_commit_info(double *proc_mb, double *used_mb, double *limit_mb) {
    PortPs5Arena arena;
    if (port_mem_query_arena(&arena) && arena.dmem_total_bytes > 0) {
        uint64_t used_b = (arena.dmem_total_bytes >= arena.dmem_free_bytes)
                            ? (arena.dmem_total_bytes - arena.dmem_free_bytes)
                            : 0ULL;
        double tot = (double)arena.dmem_total_bytes / (1024.0 * 1024.0);
        double used = (double)used_b / (1024.0 * 1024.0);
        if (proc_mb) *proc_mb = used;
        if (used_mb) *used_mb = used;
        if (limit_mb) *limit_mb = tot;
    } else {
        if (proc_mb) *proc_mb = -1.0;
        if (used_mb) *used_mb = -1.0;
        if (limit_mb) *limit_mb = -1.0;
    }
}

void plat_process_memory(uint64_t *resident, uint64_t *private_bytes) {
    PortPs5Arena arena;
    uint64_t used = 0;
    if (port_mem_query_arena(&arena) && arena.dmem_total_bytes >= arena.dmem_free_bytes) {
        used = arena.dmem_total_bytes - arena.dmem_free_bytes;
    }
    if (resident) *resident = used;
    if (private_bytes) *private_bytes = used;
}

void plat_mem_walk(void (*fn)(uint64_t base, uint64_t size, int kind, void *arg), void *arg) {
    (void)fn;
    (void)arg;
}

uint64_t plat_mem_resident(uint64_t base, uint64_t size) {
    (void)base;
    (void)size;
    return 0;
}

#ifdef PLAT_VM_N
void plat_vm_stats(PlatVmStat out[PLAT_VM_N]) {
    if (out) {
        memset(out, 0, PLAT_VM_N * sizeof(*out));
    }
}
#endif

#endif /* __has_include("platform/platform.h") */
