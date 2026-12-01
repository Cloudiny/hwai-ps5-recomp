> 🌐 **Language / Idioma:** **English** | [Español](GOLDEN_RULE.es.md)

# Golden Rule: Switch 1 & Switch 2 → PS5 Universal Playbook

**Scope:** Standard engineering, self-contained AppImage packaging, and autonomous real-hardware validation playbook for all native PlayStation 5 (Fat / Slim / Pro) static recompilation ports of Nintendo Switch 1 and Switch 2 titles.  
**Hardware Proven Across:** *Tears of the Kingdom* (Switch 1 NVN1), *Ocarina of Time* (60/120 Hz + `119.88 Hz`), *Donkey Kong Bananza* (`PPSA99200`, 1080p/1440p + FSR 3.1 FrameGen 2x + 0 shader misses + multi-drive), and *Orbitals* (`SwitchRecomp` UE5 `CODE_BASE=0x40000000`, `FMEM=1 GiB`).

---

## 1. Non-Negotiable Architecture, Legal & Self-Containment Rules

1. **Upstream Immutability:** Never modify upstream PC recompilation repositories. All PS5 platform layers, shims, UI branding overrides, and build tooling live strictly in the PS5 port repository.
2. **Zero Copyrighted Assets in Git or AppImages:** Never commit or bundle game dumps (`exefs/`, `romfs/`, `.xci`, `.nsp`, `.nup`, `.nx`), encryption keys (`prod.keys`, `title.keys`), pre-compiled game shader caches, `eboot.bin`, or copyrighted cover/logo artwork. Ship procedural geometric artwork by default.
3. **100% Self-Contained Tooling (Zero External Script Dependencies & `PYTHONSAFEPATH=1` Trap):**
   - Bundle pure-Python helpers directly inside the port repo (`builder/romfs_index.py`, `builder/nx_unpack.py`, `builder/nup_unpack.py`, `scripts/shader_census.py`, `scripts/pack_shader_cache.py`, `scripts/ps_prompts.py`, `scripts/preflight_audit.py`).
   - AppImage `AppRun` exports `PYTHONSAFEPATH=1`, which breaks implicit sibling imports in external `tools/*.py` scripts (`ModuleNotFoundError: No module named 'romfs_index'`). Always import bundled modules internally, and pop `PYTHONSAFEPATH` + set explicit `PYTHONPATH` whenever spawning optional upstream generators (`recomp/gen.py`, `extract.py`).
4. **Zero `$HOME` Clutter:** Never dump multi-GiB intermediates or caches into `$HOME`. Isolate all temporary build outputs under `<out_dir>/.work` (or `<ENV_PREFIX>_WORK_ROOT`) and transient DDS caches under `$XDG_CACHE_HOME/<slug>-ps5-recomp`.
5. **100% Linux & Parameterized by `port_config.json`:** Drive all slugs, titles, title IDs, INI names, library names, env prefixes, and FMEM limits from `port_config.json` and `scripts/init_new_port.py`. Keep build/runtime tooling pure Linux (`x86_64`).
6. **Never Touch Console Update-Block Settings or Store Secrets:** Keep Orbit Play / ntfy credentials strictly outside Git (`~/.orbit-play-token.json`, `chmod 600`). `<data_root>/saves/` is strictly read-only/protected during every automated FTP deploy.

---

## 2. Core PS5 Hardware & RADV (`NAVI21`) Invariants

1. **Lazy 64 KiB DMEM Demand-Commit + Private-VA Race-Free Zeroing (`ps5/port_mem_ps5.c`):**
   - Reserve virtual ranges via `sceKernelReserveVirtualRange` and commit 64 KiB DMEM units on `SIGSEGV` fault (prior to write-watch hooks, with per-thread repeat-fault guard `< 4`).
   - **CRITICAL:** **Never** map `phys` at shared `unit_addr` and call `memset(unit_addr, 0, 64K)` — concurrent threads write live pointers during the window and `memset` wipes them. Map to a private kernel-chosen temporary VA (`tmp = NULL`), `memset(tmp, 0, 64K)`, `sceKernelMunmap(tmp, 64K)`, and ONLY THEN map into `unit_addr` with exact 16 KiB hardware protections.
   - Always back via `port_ps5_mem_back_import()` before syscalls and inside `vkGetMemoryHostPointerPropertiesEXT` / `vkAllocateMemory`.
2. **UMA Zero-Copy (`<PREFIX>_SHADOW=0`):** PS5 NAVI21 supports `VK_EXT_external_memory_host` (`UMA_ZERO_COPY_OK`). Force `<PREFIX>_SHADOW=0` and `memory = import` in `port.ini` to avoid wasting 2–3 GiB DMEM and crushing 3D gameplay from ~60 FPS to ~9 FPS.
3. **Multi-Drive Storage Discovery (`/data`, `/mnt/ext1`, `/mnt/ext0`, `/mnt/usb0`):**
   - Deployers write `/app0/<slug>_data_root.txt` beside `eboot.bin`. `port_ps5_data_root()` resolves the marker, `<PREFIX>_PS5_DATA_ROOT`, or auto-probes M.2 NVMe (`/mnt/ext1`), extended USB (`/mnt/ext0`), USB (`/mnt/usb0`), and `/data`, setting `<PREFIX>_EXEFS`, `_ROMFS`, `_SHADER_CACHE`, `_PROFILE_DIR`, and `MESA_SHADER_CACHE_DIR`.
4. **2x Frame Generation (AMD FSR 3.1) Over `FIFO` + `119.88 Hz` HDMI:**
   - PS5 WSI only exposes `VK_PRESENT_MODE_FIFO_KHR`. Stage clean patches in `vk_framegen.c` (allow `mode == 2` over `FIFO`), `vk_present.c` (`minImageCount + 1 + (fg_on ? 1 : 0)`), and prefer `119.88 Hz` in `VK_KHR_display` when FrameGen is active (falling back to `30→60 @ 60 Hz`).
5. **Clean Shell Return (No `CE-108255-1`):** Call `sceSystemServiceLoadExec("exit", NULL)` prior to `_exit(0)` on clean exit (`code == 0`), and `sceSystemServiceLoadExec("/app0/eboot.bin", NULL)` on `plat_reexec()`.
6. **Audio `240 ↔ 256` (`libSceAudioOut`) & Disk Holds:** Use a 4096-frame lock-free stereo ring bridging 256-frame PS5 grains (`48 kHz`) with 240-frame pulls and ~60 ms disk-hold buffering.
7. **Per-User PS5 Saves:** Query `sceUserServiceGetInitialUser(&uid)` and isolate saves in `<data_root>/saves/user_<uid_hex>/`.
8. **Safe RADV Config:** `gpl = 0`, `replay_threads = 0`, `async_preempt = 0`, `astc_bc = 1`, `astc_bc1 = 1`, `vk_subgroup_pin = 1`, `subgroup = [64, 32, 32, 64]`.
9. **PS5 FreeBSD ABI Quirks:** `sizeof(wchar_t) == 2` (UTF-16LE), **16 KiB (`16384` B)** hardware pages, `sigsetjmp`/`siglongjmp` (never `__builtin_setjmp`), `uc->uc_mcontext.mc_rip` in signal handlers, `sa.sin_len = sizeof(sa)` on sockets, `lstat() → stat()` fallback in sandbox, and PIE base **`0x400000`** when running `llvm-addr2line`.

---

## 3. Large Engine / UE5 / `SwitchRecomp` Rules

| Rule | Why It Matters on PS5 Fat/Slim |
|---|---|
| **`CODE_BASE = 0x40000000` (`1 GiB`)** | PS5 PIE loads at `0x400000`. Guest `.text > 124 MiB` collides with `AS_BASE = 0x08000000`; relocating `CODE_BASE` leaves `1,020 MiB` clear. |
| **`flexibleMemorySize = 1 GiB` (`1073741824`)** | Large `eboot.bin` `PT_LOAD` segments consume `FMEM`. Setting `kernel.flexibleMemorySize = 1073741824` (verified on FW `13.59`) prevents pre-`main()` loader panics. |
| **`-Oz -fno-unwind-tables` + Table Offload** | Compile `code_*.c` with `-Oz -fno-asynchronous-unwind-tables -fno-unwind-tables` (`-28.1%` footprint) and offload huge static `.bss`/`.rodata` tables to DMEM at startup (`-85+ MiB` FMEM). |
| **FW `13.59` `<= 16 GiB` 3-Window VA Map** | `sceKernelReserveVirtualRange` rejects contiguous reservations `> 16 GiB` (`0x80ff0101`). Reserve `W1 [1,2)G`, `W2 [64,80)G`, `W3 [144,256)G`, avoiding OS/RADV `[2,64)G` and `[80,144)G`. |
| **Indexed Shader Packs (`TKSPACK1` / `NXSPACK1`)** | Pack tens of thousands of loose `.spv`/`.json` files into a sorted binary pack for ~25 s FTP deploy and `< 0.05 ms` `pread()` O(log N) lookups. |
| **`~20 MiB` Smoke Gate** | Always validate a ~20 MiB smoke FSELF (`smoke/ps5_smoke.c`) on any new Title ID to confirm `param.json`, FMEM, VA reservations, and klog in `< 10 s`. |

---

## 4. Autonomous FTP + Orbit Play + ShadowMount+ + 4K BC7 Harness

1. **Deploy Order (`shadowmount` Safe):** Never upload `sce_sys/param.json` before `eboot.bin` exists, or `shadowmount` hits retry limit `(2/2)` and fails with `409 game_failed`. Upload `eboot.bin` → `<slug>_data_root.txt` → `ini`/assets → `param.json` LAST. Use ShadowMount+ HTTP `http://<PS5_IP>:10101/api/v1/scan` (`{"reset_attempts":true}`) to remount without rebooting.
2. **Atomic FTP IPC:** Always upload `exit.flag`, `snap.flag`, and `cmd_input.txt` to a `.tmp` file and `RNFR`/`RNTO` rename atomically (`scripts/ps5_test_harness.py`).
3. **4-Step Orbit Play Protocol (`:34179`):** Always authenticate with persistent `tok["key"]` (`Authorization: Bearer <key>`, `X-Orbit-Play-Client: 1`, empty `b""` POST body) and immediately call `POST /v1/session/end` after `launch` so `409 busy` never occurs.
4. **0-Miss Offline Shaders:** Pre-translate seeds against `docs/ps5_vk_caps.json`, fill runtime variants in dev via TCP `<xlate_bin>` bridge, then delete the TCP trigger and verify `grep -c "translation failed\|translator unavailable" port.log` == **0**.
5. **4K Home Screen Covers (`sce_sys/`):** Ship `icon0.png` (`512×512`) + `pic0.dds` / `pic1.dds` in **`3840×2160` `DX10` `BC7_UNORM` (`8,294,548` B)** generated with clean auto-fit (no brittle manual framing sliders).

---

## 5. Standard New-Port Workflow

```text
1. Preflight Audit:    python3 scripts/preflight_audit.py /path/to/game
2. Bootstrap Repo:     python3 scripts/init_new_port.py --slug <slug> --title "<Title>" --title-id PPSA99XXX --out ../<slug>-ps5-recomp --git-init
3. Phase 0 Smoke:      python3 scripts/build_smoke_ps5.py
4. Offline Shaders:    python3 scripts/prepare_ps5_shaders.py --game-dir <game> --pack
5. Build Port FSELF:   python3 scripts/build_port_ps5.py --game-dir <game> --mode vulkan --storage /mnt/ext1 --out-dir /path/Out-PS5
6. Deploy & Test:      python3 scripts/ps5_test_harness.py --host <PS5_IP> --data-root /mnt/ext1/<slug>-ps5 --exit --shadowmount-remount --launch PPSA99XXX --wake --snap snap.png
7. Pre-Push Gate:      pytest -q + hygiene check + ps5-native-tool self --inspect (valid) + git push
```

---

## 6. Advanced PS5 Optimization Matrix (Ref: `elmonomalvad0/PortWorld-PS5`)

Techniques evaluated from <https://github.com/elmonomalvad0/PortWorld-PS5> (*Mario Kart World* PS5) and benchmarked on real PS5 hardware against *Orbitals* (`SwitchRecomp` UE5). **Always profile on-console before enabling** — each technique has strict applicability boundaries:

| Technique | When to Apply | When NOT to Apply | Template / Reference |
|---|---|---|---|
| **TSC Clock (`sceKernelReadTsc` / calibrated `rdtsc`)** | **Always** for `plat_now_ns()`, `QueryPerformanceCounter()`, and `plat_ns()`. On PS5, `clock_gettime(CLOCK_MONOTONIC)` costs ~20.3 µs/call vs ~11.8 ns for `sceKernelReadTsc()`. | Do **not** replace `clock_gettime(CLOCK_MONOTONIC)` inside `pthread_cond_timedwait` (`pc_wait`) with un-resynced TSC: slight clock drift hurt *Orbitals* 2P gameplay (`-1.0 fps` in `v54b`). | Built into `ps5/port_platform_ps5.c` (`plat_now_ns`). Ref: `PortWorld-PS5/port/runtime/platform/ps5_sync.c`. |
| **Soft Write-Watch (`WW_MARK` byte table in `cpu.h`)** | Titles with heavy CPU-written streaming textures/terrain where `sceKernelMprotect` + `SIGSEGV` faults cost >5 ms/frame (`PortWorld-PS5`: `17 → ~45 fps`). | Engines like UE5 where `nvn_dirty` triggers only `1–3` faults/frame (`0.14–0.28 ms/frame` measured in *Orbitals* `v52`): instrumenting every recompiled store bloats `.text` and slows guest CPU. | Ref: `PortWorld-PS5/port/runtime/cpu/cpu.h` + `ps5_mem.c` (`ps5_write_watch = 1`). |
| **`_umtx_op` 32-bit RW-Lock + Spin (`LK_SPINS=64`)** | Multi-threaded replay or high-contention reader/writer locks (e.g., `PW_REPLAY_PAR` 6-thread recording in `PortWorld-PS5`). | Single-threaded Vulkan replay with low `SRWLOCK` contention (*Orbitals* `v53`: `20.5–21.0 fps`, no gain over `pthread_mutex_t`, slight cutscene jitter). | Built into `ps5/port_platform_ps5.c` (`PlatMutex`/`PlatCond` with waiter count skip). Ref: `PortWorld-PS5/port/runtime/platform/ps5_sync.c`. |
| **Parallel Command Recording (`PW_REPLAY_PAR` + `vk_rec.c`)** | Titles bottlenecked by single-threaded Vulkan replay (`>15 ms` recording large 2,500+ draw submits; `PortWorld-PS5`: `47 → ~57 fps`). | Titles bottlenecked by single-thread guest CPU where GPU time is low (`5.5 ms` in *Orbitals* 2P) and cutting replay time does not move FPS. | Ref: `PortWorld-PS5/port/runtime/gfx/vk/exec/vk_exec_par.c` + `vk_rec.c`. |
| **RADV Direct-Memory / Sparse Patches** | Games with >10 GiB sparse images hitting PS5's ~17k mapping / ~32 GiB mapped caps, or >15 min sessions hitting direct-memory fragmentation (`RADV_PS5_UNIT_BACKING=1`). | Games with `sparse_images = 0` or small static pools without contiguous allocation failures. | Bundled in `ps5/patches/` (see `ps5/patches/README.md`). Ref: `PortWorld-PS5/ps5/patches/`. |
| **Recompiled Code Tiers (`-Os` Base + Top ~16 `-O3`)** | Large C++/UE5 recompilations on PS5 Zen 2 (`32 KiB` L1i, `512 KiB` L2): `-Os` base + top ~16 `-O3 -mavx2` (`608.3 MiB`, `fmem_free=168 MiB`) hit **`20.85 fps`** in *Orbitals* 2P — beating `-O1` (`650.5 MiB`, `19.88 fps`), `-Oz` (`519.5 MiB`, `19.63 fps`), and `-O2` + 49 `-O3` (`649.9 MiB`, `19.35 fps`). Note: smaller titles or tighter FMEM budgets can still test `-O1` (`PortWorld-PS5` `PW_GEN_OPT="-O1"`). | Do **not** blindly promote 40+ chunks to `-O3` with loop rotation, nor default blindly to `-Oz` or `-O2`: `-O1` and `-O2` inflate `.text` by `+42 MiB` and thrash Zen 2 L1i/L2 (`-1.0` to `-1.5 fps`), while `-Oz` sacrifices too much instruction throughput (`-1.2 fps`). | Ref: `PortWorld-PS5/port/tools/build/build.py` (`PW_GEN_OPT="-O1"`) & *Orbitals* `v45/v56/v57/v58`. |
| **SMT-Off / 1 Thread Per Physical Core (`0x1555`)** | Low-thread-count titles (`<= 6` simultaneously active threads) where SMT sibling contention hurts Zen 2 L1i/L1d (*Orbitals* cutscene hit `29.75 fps`, `p95=38.52 ms`). **PS5 CPUID quirk:** `0x8000001e` `EBX[7:0]` returns `15,14,...,3` across `0x1fff` (13 logical CPUs), so raw `EBX & 0xff` sees 13 cores and must group SMT pairs (`allowed & 0x1555` = 7 physical cores). | Do **not** apply globally to high-thread-count UE5 / split-screen titles (`> 7` active threads): *Orbitals* 2P (9+ guest threads + Vulkan replay + audio) regressed **`-1.8 fps`** (`20.76 -> 18.96 fps`) and gained `+1,054` audio underruns when restricted to 7 threads. | Ref: `PortWorld-PS5/port/runtime/platform/ps5.c` (`PW_ONE_PER_CORE`) & *Orbitals* `v60/v61`. |
| **Switch 2 `sysmix` Mode-2 Threshold & 17.0+ Save Clock** | **Always** for Switch 2 (`SwitchRecomp`) titles: (1) signal `sysmix` `data_ev` in `notify_mode == 2` only when **writable** frames `>= notify_frames` (`notify_frames <= cap - 1 - filled`, cuts Wwise wakeups `200 -> 28/s` and lowers output queue peak `24.6 -> 16 ms`); (2) use `0x38`-byte `ContinuousAdjustmentTimePoint` entries with `clock_source_id` at `+0x28` to avoid `01/01/1970` save dates. | Never invert the `notify_mode == 2` check (`filled <= notify_frames`), and always keep the underrun wakeup fallback (`got < SWR_AUDIO_FRAMES`). | Ref: `OrbitalsPCRecomp` PR #44 & PR #46 (`2fff13e5`); integrated in `orbitals-ps5-recomp` (`6a11125`). |
| **Vulkan Integer RT Bitcast (`vkspv_int_outputs`) & `-DNDEBUG`** | **Always** in `SwitchRecomp` / NVN Vulkan ports: (1) rewrite float fragment outputs targeting integer formats (e.g. UE5 `R8UI` lighting channels) via SPIR-V `OpBitcast` to integer `Output` variables so RADV does not leave targets undefined; (2) compile NVN/runtime with `-DNDEBUG` and default `NXRT_VK_VALIDATION=0` to avoid validation layer lookup and debug `assert()` overhead. | Only retype `VKS_CT_FLOAT` outputs when the bound attachment is an integer format (`fmt_int_kind(cf[i]) != 0`). Keep `NXRT_VK_VALIDATION` opt-in via env var for debugging. | Ref: `OrbitalsPCRecomp` #47 (`3608d075`) & #45 (`bb638ec8`); verified on PS5 RADV in `orbitals-ps5-recomp` (`v62_pr47_ndebug`). |
| **Lock-Free Seqlock `mem_query()` (`runtime/mem.c`)** | **Always** in multi-threaded `SwitchRecomp` titles (especially UE5 / split-screen): replace the global exclusive `pm_lock(&g_memlock)` in `mem_query()` with a lock-free seqlock over a fixed-size `MemBlock blk[16384]` array (writers bracket mutations with `g_mem_seq` under `g_memlock`). On PS5 *Orbitals* 2P native 1080p, `g_memlock` contention was **64.9% of all 4 hottest threads**; removing it jumped 2P gameplay **`19.9 -> 30.00 fps` locked (`+50.5%`, `60 FG2X`)**, locked 3D cutscenes at **`30.00 fps` (`max 34.8 ms`)**, and slashed audio underruns **9× (`6,792 -> 516–792`)**. | Never use a dynamically `realloc()`'d `blk` pointer with a lock-free reader (always use a fixed-capacity static `blk[]` array so readers never dereference freed memory). Keep `g_memlock` for writers (`mem_map`/`mem_unmap`/`mem_set_state`/`mem_set_attr`/`mem_heap_set`). | Verified on PS5 in `orbitals-ps5-recomp` (`v65_rip_prof` -> `v66_mem_seqlock`). |
| **AOT Execution Hints (`<Title>.hints` → `swr_interp` Elimination)** | **Always** after a first live PS5 playthrough: pull the runtime-recorded `<Title>.hints` file (indirect-call / vtable targets that fell back to `swr_interp`), check it into `ps5/`, and feed it to `switchrecomp.py` during C codegen (remember to also re-upload the updated `ent_table.bin`!). On PS5 *Orbitals* 2P native 1080p, feeding **28,175** PS5 hints (`+200,199` entries) eliminated `swr_interp` (`13%` of `tid=82`), locked 2P gameplay at **`30.00 / 30.00 / 30.00 fps` (`p95=34.63 ms`, `max=37.33 ms`, zero dips)**, and dropped steady 2P audio underruns to **~0 (`+3` over 15s, exact 48 kHz real-time)**. | Check `fmem_free` headroom before committing huge hint lists (`+28k` hints added `+32 MiB` to `eboot.bin`: `608.3 -> 640.3 MiB`, `fmem_free = 137 MiB` still safe). Always keep `ent_table.bin` in sync with `eboot.bin` entry count. | Verified on PS5 in `orbitals-ps5-recomp` (`v67_aot_hints`). |

---

## 7. Desktop Builder AppImage UX Standard (All Future PS5 Ports)

Every PS5 port built from this template **must** ship a desktop Builder AppImage (`builder/gui.py` + `scripts/make_appimage.py`) with the following mandatory UX architecture — **while customizing the visual design, palette, and emblem to match each game's own HUD / art direction**:

1. **Startup PS5 Connection Modal (`PS5ConnectDialog`):** Opens automatically on launch (with `Continue Offline` + `Connect Now` over `ftpsrv`). Once connected, auto-detects PS5 storage drives (**Internal SSD `/data`**, **M.2 NVMe `/mnt/ext1`**, **USB `/mnt/usb0..2`**) and lets the user choose the install/saves target (`Use selected storage`).
2. **PlayStation-Icon Left Sidebar + Bilingual Toggle (`Español (ES)` / `English (EN)`):**
   - `△` **1. Build & Shaders:** Decrypted game input (`.nsp` / `.nup` / extracted folder; omit `.xci` and `prod.keys` whenever the title uses decrypted dumps), single **Output Folder** (bundle + `ent_table.bin` + pre-translated shader cache before deploying to PS5), and PS5 presets.
   - `□` **2. PS5 Layout & Art:** Custom Cover / Icon / Logo picker (local file or URL) with **automatic exact PS5 sizing (`512×512` `icon0.png` + `4K BC7` `pic0/pic1.dds`, zero manual margin/zoom/pan sliders)** + live monospace **Exact PS5 Folder Structure** tree synced to the selected storage drive.
   - *(Optional `○` Mods tab only if the title actually supports mods; omit otherwise.)*
   - `✕` **3. Deploy to PS5:** Console connection, detected storage picker, granular safe FTP checkboxes (`shader cache`, `.ini`, `romfs` first-install), and strict `saves/` protection.
3. **Persistent Bottom Log Console + Action Bar:** Live build/FTP log + `Verify Kit`, `FTP Upload Only`, `Build PS5`, and `Build + Deploy to PS5`.
4. **Per-Game Visual Theme:** Never reuse another game's colors verbatim — style the QSS palette, glass gradients, borders, and sidebar emblem after the target game's own in-game HUD (e.g., *Orbitals* uses deep cosmic indigo `#091421`→`#0e2236`, ice-blue cerulean `#4ca8ff`/`#76c8ff`, warm ivory `#f4e6d8`, amber `#f3b86c`, and crimson 4-point starburst `#e82c22`).
5. **Zero Copyrighted Assets in AppImage:** `make_appimage.py` must strictly reject `.nsp`/`.xci`/`.nup`/`.keys`/`romfs`/`exefs`/`eboot.bin`/`ent_table.bin` and legacy tokens from other ports.
6. **Self-Contained Upstream & Bundled `tools/nxshader/`:** Vendor the minimal open-source codegen/runtime subset (excluding unused backends like `edenvk/`) into `third_party/upstream/` and bundle it inside the AppImage so builds never break if an upstream PC repo disappears. This template already ships **`tools/nxshader/`** directly in-tree for offline Switch/Switch 2 → SPIR-V shader pre-translation (only the PS5 SDK remains an external download).
7. **All-in-One ShadowMountPlus `.ffpkg` (`tools/ufs2tool/`):** Bundle BSD-2-Clause `SvenGDK/UFS2Tool` (`tools/ufs2tool/UFS2Tool.dll`, ~600 KB) to pack the entire read-only title (`eboot.bin`, `sce_module/`, `sce_sys/`, `exefs/`, `romfs/`, `ent_table.bin`, pre-translated shader pack, and default `.ini` seed) into a single FreeBSD UFS2 image (`<TITLE_ID>.ffpkg`) via `dotnet tools/ufs2tool/UFS2Tool.dll newfs -O 2 -b 65536 -f 65536 -m 0 -S 4096 -i 262144 -D <stage_dir> <TITLE_ID>.ffpkg` followed by `fsck_ufs -nf <TITLE_ID>.ffpkg` verification (do NOT use `makefs` on >4 GiB titles — its cylinder-group layout overflows the CG bitmap and corrupts root inode 2). ShadowMountPlus mounts `.ffpkg` read-only at `/app0`; keep all writable state (`saves/`, `logs/`, `radv-shader-cache/`, `vk/`, user `.ini`) in `/data/<game-id>/` and probe `/app0` first with automatic fallback to `/data/<game-id>/` so both `.ffpkg` and loose-folder installs work identically.
