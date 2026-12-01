> 🌐 **Language / Idioma:** **English** | [Español](FEASIBILITY_AND_PLAN.es.md)

# Feasibility & Master Plan: *Hyrule Warriors: Age of Imprisonment* → PlayStation 5 (`PPSA99202`)

> **Technical Verdict: VIABLE (HIGH VIABILITY — Scenario A `monolithic_platform`, identical to `dkb-ps5-recomp`)**  
> **Current Status:** **Phase 0 Completed & Verified** — `hwai-ps5-recomp` (`PPSA99202`) bootstrapped from `ps5-switch-recomp-template`, PS5 SDK staged & verified, host test suite passing (`23/23`), and Phase 0 signed PS5 smoke FSELF (`out/PPSA99202/eboot.bin`, `18.19 MiB`) validated (`integrity: valid`).

---

## 1. Empirical Game Binary Audit (Switch 2)

Direct inspection of the decrypted *Hyrule Warriors: Age of Imprisonment* (`Update 196608`) dump confirms strong compatibility with static AArch64→C recompilation on PS5:

| Metric | Empirical Measurement | PS5 Impact |
|---|---|---|
| **Title / Program ID** | `04003F40232DE000` (NCM Update `196608`) | 64-bit **AArch64** (`flags: 0x27`, 39-bit Switch 2 address space). Fully compatible with static AArch64→C lifter. |
| **Engine & SDK** | **Koei Tecmo `KTGL For Ounce`** · `NintendoSDK_NVN-20_5_15-Release` · `NintendoSDK_movie-20_5_15-Release` | Compact proprietary C++ engine (not UE5). |
| **Total NSO0 `.text`** | **`38.90 MiB`** (`main` 30.48 MiB + `sdk` 7.71 MiB + `subsdk0` 0.69 MiB + `rtld` 0.01 MiB; total segments `58.55 MiB`) | **`142,393` functions / `362` chunks**. Significantly smaller than *Orbitals* (`640 MiB` `eboot.bin`); fits comfortably within PS5 `FMEM = 1 GiB` at `CODE_BASE = 0x40000000`. |
| **Graphics API / Shaders** | **Switch 2 NVN2 (Ampere)** + in-engine FSR hooks | Ampere→SPIR-V lowering via `nvn2_lower.cpp` + patched `hwaoi_xlate` (`StorageImageReadWithoutFormat` + F16 scalar texel fetch). |
| **Video & Audio** | `NintendoSDK_movie` (**VP9 / WebM**) + **`hwopus` (Opus)** + `audout`/`audren` | Already solved in `ps5-sdk`: `libavcodec.a` (VP9) via `port_video_ps5.c` and `opus_*.o` + `libSceAudioOut` (`240↔256` @ 48 kHz). |
| **Upstream Hash Match** | `rtld`, `sdk`, and `subsdk0` match `config/games/hwaoi-update-196608.json` SHA-256 byte-for-byte | Exact match to pinned `196608` profile (`main` & `main.npdm` verified once update archive extraction completes). |

---

## 2. Verified Open-Source Upstream Base (`Alano6678/hwaoi-recomp`)

An active **`GPL-3.0-or-later`** static recompilation base already exists:

- **Upstream Repository (read-only, never modified — Golden Rule #1):** [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) (`v0.1.0-alpha.7`, commit `c6c96e6`).
- **Architecture Lineage:** Direct fork of **`Lucas-blip-png/dkb-pc-recomp`** (`42fcd9d78b4b44c2831b68ba21e5807d74a96f45`) — the exact same **`Scenario A (runtime/platform/platform.h)`** architecture as `dkb-ps5-recomp` and `ps5-switch-recomp-template`.
- **Merged Community Contributions:**
  - **LibertyPrime27 (#9–#11):** GPU-batched indirect `QUADS` conversion for combat, buffer-texture local lighting, async shader loading, update/DLC mounts (`aoc.c`), and 2P controls.
  - **fgabe (#15):** Linux x86-64 build scripts, modern `libopus` sizing fix, and audio queue fixes.
  - **PrimeWalkerVN (#20):** AMD GPU command recorder compatibility fix.
  - **ripps818 (#22–#26):** Canvas/resolution scaling, SMAA, HDR10, and Linux improvements.

### Honest Upstream Maturity Caveat
`Alano6678/hwaoi-recomp` is in **early development (`v0.1.0-alpha.7`)**: it boots, plays both opening movies (`3,561` & `7,068` frames), renders outdoor 3D scenes and initial combat (~57–60 FPS on PC), but **full end-to-end playthrough coverage is not yet verified upstream** and non-60 FPS modes still have gameplay-speed discrepancies.

---

## 3. PS5 Hardware Compatibility Audit (`RADV NAVI21`, DMEM/FMEM & `platform.h`)

### 3.1 Vulkan Extensions & PS5 RADV (`libvulkan_radeon.ps5.a`)
- **4/4 required device extensions verified on PS5 RADV (`Vulkan 1.4.354`, 221 extensions):**
  - `VK_KHR_swapchain` ✅
  - `VK_KHR_push_descriptor` ✅
  - `VK_EXT_depth_clip_control` ✅
  - `VK_EXT_external_memory_host` ✅ (`UMA_ZERO_COPY_OK`, `16 KiB` alignment)
- **HWAoI-specific compute feature:** `shaderStorageImageReadWithoutFormat` is natively supported on AMD RDNA 2 (`NAVI21`) RADV.
- **Safe RADV Defaults (Golden Rule):** `TOTK_GPL=0`, `TOTK_SHADOW=0`, `TOTK_VRAM_HEADROOM=0`, `TOTK_REPLAY_THREADS=0`, `astc_bc=1`, `vk_subgroup_pin=1`, `subgroup=[64, 32, 32, 64]`.

### 3.2 PS5 Memory Budget (`12,016 MiB` DMEM + `1,024 MiB` FMEM)
While Windows PC builds recommend 32 GiB RAM due to discrete-GPU mirroring on top of the `~9.2 GiB` guest heap, **PS5 Fat/Slim (`12,016 MiB` DMEM) can run it cleanly** via:
1. **True Lazy 64 KiB DMEM Demand-Commit (`port_mem_ps5.c`):** backs only touched guest pages on demand with race-free private-VA zeroing (matching Switch 2's own ~9 GiB app RAM footprint).
2. **Zero-Copy UMA (`TOTK_SHADOW=0` + `memory = import`):** eliminates `2–4 GiB` of shadow buffers and CPU `memcpy` bandwidth.
3. **Disable VMA Spare-Block Hoarding (`TOTK_VRAM_HEADROOM=0`) + Lossless Program-Source Compression (`HWAOI_SOURCE_COMPRESS=1`, saves ~166 MiB).**
4. **Target 1080p Native @ 60 Hz First:** Above 1080p, `hwaoi-recomp`'s texture pool scales aggressively (`1440p ≈ 5.3 GiB`, `4K ≈ 7.2 GiB`); keep PS5 default at **1080p** (optional 720p/900p → 1080p FSR1 upscaling).
5. **PREVENTIVE BLOCKER CAUGHT — FW `13.59` `<= 16 GiB` VA Split:**
   - `hwaoi-recomp/runtime/memory.c` calls `plat_mem_reserve()` with `ALIAS_SIZE = 64 GiB`.
   - PS5 FW `13.59` `sceKernelReserveVirtualRange()` rejects contiguous reservations `> 16 GiB` (`0x80ff0101`).
   - **Fix (Phase 1):** update `plat_mem_reserve()` in `ps5/port_mem_ps5.c` to reserve contiguous `<= 16 GiB` slices with atomic rollback on failure.

### 3.3 Exact `runtime/platform/platform.h` Delta (Only 4 Functions)
1. `void plat_mem_free(void *p, size_t n);`
2. `int plat_fs_space(const char *path, uint64_t *total, uint64_t *available);` (`statvfs()`)
3. `void plat_commit_in(const uint64_t *base, const uint64_t *size, int n, uint64_t *in);`
4. `void plat_trim_working_set(void);` (no-op on PS5)

### 3.4 Key Deltas vs `dkb-ps5-recomp`
- **Presentation:** `hwaoi-recomp` uses `runtime/gfx_present.c` (no upstream `vk_framegen.c` yet). Target native 1080p/60 first; evaluate optional FIFO 2× FrameGen backport in Phase 4 if crowded combat dips below 60 FPS.
- **Storage (~40–45 GiB RomFS):** Full multi-drive discovery (`/mnt/ext1` M.2 NVMe, `/mnt/ext0`, `/mnt/usb0`, `/data`) + optional ShadowMountPlus `.ffpkg` via bundled `tools/ufs2tool/UFS2Tool.dll` (>4 GiB safe).

---

## 4. Phased Implementation Plan (Golden Rule)

| Phase | Goal | Deliverables & Gate |
|---|---|---|
| **Phase 0** ✅ | Bootstrap, Audit & Smoke FSELF (`PPSA99202`) | `hwai-ps5-recomp` initialized, PS5 SDK staged, `pytest -q` (`23/23`), signed `out/PPSA99202/eboot.bin` (`integrity: valid`). **COMPLETE.** |
| **Phase 1** | `ps5/` Adapter Delta & Headless `nnMain` | Add 4 `platform.h` functions + `<= 16 GiB` VA split in `port_mem_ps5.c`, wire `HWAOI_*`/`TOTK_*` env defaults, align `build_runtime_ps5.py`/`build_port_ps5.py` with `hwaoi-recomp/tools/build_game.py` source list, lift `Update 196608`, boot headless to `nnMain` on PS5. |
| **Phase 2** | Offline `hwaoi_xlate` & First 3D Frame | Build Linux `.NET 10` `hwaoi_xlate` locked to `docs/ps5_vk_caps.json`, pack offline `TKSPACK1` shaders, use dev TCP bridge for runtime variants, verify opening VP9 movies (`libavcodec.a`) + UI + outdoor 3D scene at `1920×1080 @ 60 Hz` with `0` offline shader misses and `SHADOW=0`. |
| **Phase 3** | DualSense 1P/2P, Audio 48 kHz, Per-User Saves & Combat | DualSense (`libScePad` + rumble + gyro), PlayStation button prompts, `libSceAudioOut` + `hwopus`, per-user saves (`/data/hwai-ps5/saves/user_<uid>/`), verify DMEM (`floor_ok=1`) & FMEM (`>= 100 MiB` free) during dense combat. |
| **Phase 4** | Zen 2 / RADV Performance Tuning | Console profiling: `-Os` + hot `-O3` tiers, evaluate `HWAOI_POOL_BACKPRESSURE=1`, `HWAOI_REPLAY_ASYNC=1`, `vk_quad` batching, and optional FIFO FrameGen 2× if needed. |
| **Phase 5** | Branded Builder AppImage, `.ffpkg` & Release Hygiene | Custom *Age of Imprisonment* HUD theme (Zonai gold / obsidian / emerald), PS5 FTP startup modal + drive detector, auto-fit 4K `DX10 BC7_UNORM` covers, ShadowMountPlus `.ffpkg` (`UFS2Tool`), self-contained `third_party/upstream/` vendoring, `pytest -q` 100% PASS, zero copyrighted assets or personal paths. |
