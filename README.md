# Hyrule Warriors: Age of Imprisonment — Native PS5 Static Recompilation (`PPSA99202`)

Native PlayStation 5 (Fat / Slim, Mesa RADV NAVI21 Vulkan 1.4, `VK_KHR_display`) static recompilation port of *Hyrule Warriors: Age of Imprisonment* (Nintendo Switch 2, Update `196608`), built on top of [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) (GPL-3.0-or-later).

**15-Minute Real PS5 Hardware Gameplay:** https://www.youtube.com/watch?v=C5QcrYLld-0

> **Legal Notice:** This repository and its AppImage releases contain **ZERO** copyrighted game files, Nintendo Switch 2 binaries, encryption keys (`prod.keys`), pre-built `eboot.bin`, pre-translated shaders, or artwork. You must supply your own legally dumped (**decrypted**) copy of the game.

---

## Quick Start — Desktop Builder (Windows 10/11 & Linux)

- **Windows 10 / 11:** Download and launch **[`PS5RecompHub` (`Cloudiny/ps5-recomp-windows`)](https://github.com/Cloudiny/ps5-recomp-windows/releases)** (one universal offline WSL2 + `ps5-kit-v1` hub for all Cloudiny PS5 ports), select **`PPSA99202` — Hyrule Warriors: Age of Imprisonment**, and click **Launch →**.
- **Linux (`x86_64`):** Download **`PS5HwaiBuilder-v0.3.5-linux-x64.AppImage`** from [Releases](https://github.com/Cloudiny/hwai-ps5-recomp/releases) (or launch it through [`PS5RecompHub`](https://github.com/Cloudiny/ps5-recomp-windows/releases)).

> **ES:** En **Windows 10/11**, usa el hub universal **[`PS5RecompHub`](https://github.com/Cloudiny/ps5-recomp-windows/releases)**, elige **`PPSA99202`** y haz clic en **Launch →** (descarga y verifica por SHA-256 el `.AppImage` de este repositorio automáticamente). En **Linux**, ejecuta directamente el `.AppImage` de [Releases](https://github.com/Cloudiny/hwai-ps5-recomp/releases) o ábrelo desde el mismo hub.

---

## Verified Hardware Status (Real PS5 Fat/Slim · RADV NAVI21)

- **Performance (`1440p Native` & `1440p → 4K FSR 1`, `upscaler = fsr`, Frame Gen OFF):** Runs at **60 FPS** in menus, 1080p VP9 cinematics, and standard/mid combat (**`57.7 FPS` mean / `58.7–60.2 FPS` normal–mid combat, `0 FATALs`**) thanks to the dedicated async FIFO `vk_submit_thread`, lock-free `fast_slots[]` texture slot-token mirror, `samp_gen` & `feedback_scan` optimizations, 16 KiB hardware write-watch, and zero-copy UMA. Brief dips only occur on extreme 2,200+ draw peaks.
- **PS5 Stability Hardening:** Includes **677** Switch 2 ARMv8.1 LSE spin-wait / spinlock `rt_spin_gate` patches across `main`, `subsdk0`, and `sdk` (eliminating cooperative scheduling deadlocks), unified PS5 DMEM VRAM pressure eviction, automatic `ps5_heap_trim()` reclamation, and background Zstd NVN command-copy packing (~8× compression).
- **Native PlayStation DualSense Button Prompts (`mods/`):** Non-destructive RomFS overlay generated locally from your own RomFS — replaces `A/B/X/Y/L/R/ZL/ZR/+/-` across UI menus, tutorials, and 44 combat combo diamond glyphs with crisp **`✕ ○ □ △ L1 R1 L2 R2 Options Touchpad`** icons.
- **Offline `shader-cache.pack` (`TKSPACK1`):** Automatically generated during Build! Scans all **363 KTGL `_S2G7000` RomFS shader bundles** (`1,537` stages) **+ `161` embedded `exefs/main` shaders** (`1,698` unique NVN2 stages), lowers Ampere → Maxwell, applies the metadata-only **`docs/hwai_shader_variants.tsv`** table (**463** verified non-default texture/attribute/compute variants, zero copyrighted bytecode), and pre-translates them on your PC using exact PS5 RADV Vulkan capabilities.
- **Zero-Copy UMA Import (`SHADOW=0`):** ~1.0–2.5 GiB DMEM free and ~140–310 MiB FMEM free during extended 3D gameplay.
- **Per-User PS5 Saves:** Each PS5 user profile automatically saves to its own isolated folder (`saves/user_<uid>/`).
- **Custom Zonai PS5 UI:** `L3 + R3` FPS & DMEM/FMEM Telemetry HUD + `Touchpad + Options` PS5-only settings menu (zero PC options).
- **DualSense:** 1P + 2P local co-op hot-plug, rumble, SixAxis gyro, 48 kHz 5.1 surround audio (`libSceAudioOut` + `hwopus`).
- **Standalone Build (Zero External Third-Party Repos):** Everything required to compile is vendored in-tree — **only the open-source PS5 SDK** (`third_party/ps5-sdk`) is fetched externally.

---

> [!TIP]
> ### 💙 Enjoying the port?
>
> If you've gotten some enjoyment out of this project, voluntary tips are always appreciated. Every bit helps support ongoing open-source PS5 homebrew and porting work — thank you!
>
> [![Buy Me a Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/Cloudiny)

---

## Quick Start

### 1. Prerequisites (Linux x86-64 or Windows 10/11 x64 with WSL2)

- **Linux x86-64 host packages:**
  - **Arch / CachyOS / SteamOS:** `sudo pacman -S --needed git python python-pillow python-numpy python-lz4 python-zstandard clang lld ninja dotnet-sdk zstd`
  - **Ubuntu / Debian / Mint:** `sudo apt install -y git python3 python3-pil python3-numpy python3-lz4 python3-zstandard clang lld ninja-build dotnet-sdk-10.0 zstd libzstd-dev`
  - **Fedora:** `sudo dnf install -y git python3 python3-pillow python3-numpy python3-lz4 python3-zstandard clang lld ninja-build dotnet-sdk-10.0 zstd`
- **Windows 10/11 x64:** Use **[`PS5RecompHub` (`Cloudiny/ps5-recomp-windows`)](https://github.com/Cloudiny/ps5-recomp-windows/releases)** (universal offline WSL2 runner with `PS5RecompHub-v2` + `ps5-kit-v1` — never touches personal WSL2 distros). It automatically downloads & SHA-256-verifies this port's `.AppImage`.
- **Your legal decrypted Switch 2 dump** of *Hyrule Warriors: Age of Imprisonment* (**Update `196608`**, ~43 GiB folder containing `exefs/` with `main`, `main.npdm`, `rtld`, `sdk`, `subsdk0` and `romfs/`). Encrypted `.xci` / `.nsp` files and `prod.keys` are **not** accepted.
- **Cover + Logo images** (any local PNG/JPG) for the PS5 Home Screen icon (`512×512`) and 4K `BC7` background.
- **Jailbroken PS5** with **ShadowMountPlus** (`.ffpkg` or loose folder mount) and **ftpsrv** on port `2121`.

### 2. Install & Configure the PS5 Homebrew SDK (`ps5-kit`)

This port compiles exclusively with the open-source PS5 Homebrew SDK (`ps5-kit-v1`, assembled from [`ps5-payload-dev/sdk`](https://github.com/ps5-payload-dev/sdk), `pacbrew-repo`, [`mihawk-99/PS5_PayloadSDK`](https://github.com/mihawk-99/PS5_PayloadSDK), `PS5_Vulkan`, `PS5_Mesa`, and LLVM/Clang). **No proprietary Sony SDK is required or supported.**

1. Download and verify `ps5-kit-v1.tar.zst` from this repository's `ps5-kit-v1` release and extract it directly into `~/ps5-kit` (**do not** pass `--strip-components=1` — the archive has `kit/`, `tools/`, and `ref/` at its root):
   ```bash
   mkdir -p ~/ps5-kit
   curl -fLO https://github.com/Cloudiny/hwai-ps5-recomp/releases/download/ps5-kit-v1/ps5-kit-v1.tar.zst
   curl -fLO https://github.com/Cloudiny/hwai-ps5-recomp/releases/download/ps5-kit-v1/ps5-kit-v1.tar.zst.sha256
   sha256sum -c ps5-kit-v1.tar.zst.sha256
   tar --zstd -xf ps5-kit-v1.tar.zst -C ~/ps5-kit
   ls ~/ps5-kit
   ```
2. Verify the extracted tree contains:
   ```text
   ~/ps5-kit/
   ├── kit/
   │   ├── kit.json
   │   ├── lib/libvulkan_radeon.ps5.a
   │   └── sdk/target/lib/libps5platform.a
   └── tools/bin/{clang, ld.lld, llvm-nm, ps5-native-tool}
   ```
3. Configure `ps5-kit` using **either** of these methods (or let **[`PS5RecompHub`](https://github.com/Cloudiny/ps5-recomp-windows/releases)** manage it automatically):
   - **Environment variable:** `export HWAOI_PS5_SDK_SRC=~/ps5-kit`
   - **Git checkout helper:** `python3 scripts/setup_ps5_sdk.py --sdk-src ~/ps5-kit`
4. Verify the environment via `python3 -m builder.cli --check` (or directly inside `PS5RecompHub`).

#### Disk Space Requirements

Because the decrypted RomFS is ~43 GiB, make sure you have enough free space on your build drive **in addition to your decrypted game dump**:

| Item | Size | Notes |
|---|---|---|
| **Decrypted game dump** (`base/` + `updates/196608/`) | ~43 – 86 GiB | ~43 GiB if base + update are merged; ~86 GiB if kept in separate `base/` + `updates/196608/` folders |
| **Build output folder** (`PS5-Build/`) | **~56 GiB** | Merged `romfs.bin` (~42.9 GiB) + lifted C/objects `.work/` (~2.2 GiB) + full offline `shader-cache.pack` (~10.5 GiB) + `eboot.bin` / `mods/` (~250 MiB) |
| **All-in-One `.ffpkg` image** (`PPSA99202.ffpkg`) | **~45 GiB** *(optional)* | Required **on top of** `PS5-Build/` if you enable `.ffpkg` packing (~95–100 GiB total free space recommended on the same filesystem; once deployed/backed up, `PS5-Build/` can be safely deleted) |
| **PS5 target storage** (`/mnt/ext1` or `/data`) | **~45 GiB** | Plus ~1 GiB in `/data/hwai-ps5/` for Mesa/pipeline caches and per-user saves |

> **Tip:** Keep the output folder and the `.ffpkg` on the same Linux/NTFS filesystem so staging uses hardlinks (~0 extra bytes). If you only use direct FTP deployment (without `.ffpkg`), ~50 GiB of free space on your PC is sufficient.

### 3. Build the Linux AppImage (From Scratch)

```bash
# 1. Clone the repository (100% self-contained except the PS5 SDK)
git clone https://github.com/Cloudiny/hwai-ps5-recomp.git
cd hwai-ps5-recomp

# 2. Download and verify the open-source PS5 SDK (only external toolchain download)
python3 scripts/setup_ps5_sdk.py

# 3. Build the Headless Linux AppImage (used by PS5RecompHub)
python3 scripts/make_appimage.py
# Or run the headless CLI directly from source:
python3 -m builder.cli --help
```

*(This port is headless (`has_gui: false`) and uses **[`PS5RecompHub`](https://github.com/Cloudiny/ps5-recomp-windows/releases)** for the UI on both Windows 10/11 and Linux — `PS5RecompHub` automatically downloads and runs `PS5HwaiBuilder-v0.3.5-linux-x64.AppImage` from [GitHub Releases](https://github.com/Cloudiny/hwai-ps5-recomp/releases).)*

### Windows 10/11 Setup & Usage (via Universal `PS5RecompHub`)

1. Enable **WSL2** (one-time setup — no Ubuntu Store app is required):
   - Open **PowerShell as Administrator** and run:
     ```powershell
     wsl --install --no-distribution
     ```
   - Reboot Windows if prompted, then verify `wsl --status` shows Default Version `2` (and ensure hardware virtualization VT-x / AMD-V is enabled in BIOS/UEFI).
2. Download and extract **[`PS5RecompHub` (`Cloudiny/ps5-recomp-windows`)](https://github.com/Cloudiny/ps5-recomp-windows/releases)** to a short local folder (e.g., `C:\PS5RecompHub\`).
3. Launch **`PS5RecompHub.exe`**, select **`PPSA99202` — Hyrule Warriors: Age of Imprisonment**, and click **Launch →**.
   - `PS5RecompHub` automatically downloads and SHA-256-verifies this repository's `.AppImage`, runs compilation, shader pre-translation, 4K BC7 artwork, and `.ffpkg` packing inside its shared private `PS5RecompHub-v2` WSL2 distro (never touching personal WSL distros), and runs FTP deployment natively on Windows.

### 4. Build & Deploy from `PS5HwaiBuilder`

1. **Connect to PS5 (Startup Modal):** Enter your PS5 IP (port `2121`), click **Connect Now**, and pick your target storage (**`/mnt/ext1` M.2 NVMe** recommended for the 43 GiB RomFS; `/data` also works if you have ≥ 55 GiB free). You can also click **Continue Offline** to build locally.
2. **Tab 1 — Build & Shaders:**
   - Select your **decrypted** `196608` game folder (`exefs/` + `romfs/`).
   - Choose **`2560x1440` @ `60 Hz`** (native 1440p) or **`--res 2560x1440 --window-size 3840x2160`** with `upscaler = fsr` for **`1440p → 4K` FSR 1 (`EASU + RCAS`) @ 60 FPS** (Frame Gen OFF).
   - Keep **Offline Shader Pack (`shader-cache.pack`)** enabled — during Build, the Builder automatically compiles `totk_xlate` + `ps5_shader_prep`, scans all 6,086 KTGL `_S2G7000` RomFS shader bundles (`root.rdb` + `system.rdb`) + `161` embedded `exefs/main` shaders (`101,386` NVN2 stages), applies `docs/hwai_shader_variants.tsv`, and pre-translates them offline for PS5 RADV.
   - Check **All-in-One UFS2 `.ffpkg` (ShadowMountPlus)** (recommended) or leave unchecked for direct loose-folder FTP deployment.
3. **Tab 2 — PS5 Layout & Art (Mandatory):**
   - Pick your **Cover** and **Logo** images (both are required before Build starts; automatically sized to `512×512` `icon0.png` and `4K BC7` `pic0.dds` / `pic1.dds`).
4. **Build + Deploy (`✕`):**
   - All buttons and inputs lock automatically while the pipeline runs.
   - Builds & signs `eboot.bin`, generates PlayStation DualSense button prompts (`mods/`), translates the complete offline `shader-cache.pack`, packs `PPSA99202.ffpkg` (verified with `fsck_ufs -nf`), and uploads everything to your PS5 over save-safe FTP (never touches `saves/user_<uid>/`).
5. **Launch on PS5:** Mount `PPSA99202` in **ShadowMountPlus** and launch from the PS5 Home Screen.

---

## Per-User PS5 Saves

Every PS5 user profile automatically gets its own isolated save directory via `sceUserServiceGetInitialUser()` before `main()` starts:

- **`.ffpkg` install:** `/data/hwai-ps5/saves/user_<uid_hex>/`
- **FTP install:** `<storage>/hwai-ps5/saves/user_<uid_hex>/`

Multiple users on the same PS5 never overwrite each other's progress.

---

## In-Game PS5 Controls & Shortcuts

| DualSense Combo | Action |
|---|---|
| **`L3 + R3`** | Cycle custom Zonai FPS & Telemetry HUD: **Off → Compact Pill → Detailed Graph + DMEM/FMEM Card** |
| **`Touchpad + Options`** | Open / Close custom **PS5 Zonai Settings Menu** (Resolution, FPS Cap, FSR Sharpness, SMAA, HDR10, DualSense Rumble, SixAxis Gyro, Language, Save Settings, Exit to PS5 Home) |
| **`L1 / R1`** *(in menu)* | Switch menu tabs |
| **`Circle`** *(in menu)* | Close menu |

---

## Testing Status & Contributing Shader Variants (`.tsv`)

> [!IMPORTANT]
> **More campaign testing is still needed!** Early chapters and extended 20+ minute battles have been validated on real PS5 hardware with zero hangs/OOMs, but later chapters, bosses, and special attacks still need community playthrough testing (and may trigger additional non-default shader variants not yet listed in `docs/hwai_shader_variants.tsv`).

If you test further into the campaign using the optional live PC shader bridge (`scripts/xlate_tcp_bridge.py`), your PS5 automatically saves metadata for any newly encountered shader variants under `<storage>/hwai-ps5/shader-cache/in/*.in`. You can convert them into **100% legal metadata-only rows** (hashes + texture/attribute types, **zero game bytecode**) and submit a Pull Request or GitHub Issue with the updated `.tsv` for future releases:

```bash
# Merge captured <storage>/hwai-ps5/shader-cache/in/*.in files into docs/hwai_shader_variants.tsv
python3 scripts/merge_shader_variants.py --in-dir /path/to/ps5-shader-cache-in/

# Or merge from shader-answers.bin (local file or PS5 FTP)
python3 scripts/merge_shader_variants.py --file /path/to/shader-answers.bin
```

Every shared `.tsv` contribution directly improves offline shader coverage and eliminates first-time hitches for everyone in future releases!

---

## Troubleshooting

- **What resolution is recommended on PS5 Fat/Slim?**
  **`2560x1440` native** or **`1440p → 4K` via built-in FSR 1** (`window_size = 3840x2160`, `output_res = 2560x1440`, `scene_res = 2560x1440`, **`upscaler = fsr`**, `sharpness = 80`, `frame_gen = off`, `fps_limit = 60`). Note: `upscaler` must be `fsr` (not `fsr1`) to engage `vk_fsr.c`. With the async FIFO `vk_submit_thread` and lock-free texture descriptor cache, combat averages **`57.7 FPS`** (`58.7–60.2 FPS` in normal/mid fights) with `0 FATALs`.
- **Where are runtime logs stored?**
  At `<storage>/hwai-ps5/logs/totk.log` and `<storage>/hwai-ps5/logs/port_ps5.log` (`/data/hwai-ps5/logs/` in `.ffpkg` mode).

---

## Licensing & Attribution

- The PlayStation 5 platform layer, Zonai overlay UI, Desktop Builder, and packaging scripts are licensed under **GPL-3.0-or-later** ([LICENSE](LICENSE)) with **GPLv3 Section 7(b) Author Attribution** ([NOTICE](NOTICE)): the brief PS5 startup boot toast (`PS5 PORT // GITHUB.COM/CLOUDINY`), in-game Zonai Menu credit (`github.com/Cloudiny`), and Builder repo attribution are designated as *Appropriate Legal Notices* and must be preserved in redistributed or modified builds.
- Vendored upstream components from [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) remain **GPL-3.0-or-later** and `tools/ufs2tool/` remains **BSD-2-Clause**; see [CREDITS.md](CREDITS.md).
