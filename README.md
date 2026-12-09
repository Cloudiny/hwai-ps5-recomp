# Hyrule Warriors: Age of Imprisonment — Native PS5 Static Recompilation (`PPSA99202`)

Native PlayStation 5 (Fat / Slim, Mesa RADV NAVI21 Vulkan 1.4, `VK_KHR_display`) static recompilation port of *Hyrule Warriors: Age of Imprisonment* (Nintendo Switch 2, Update `196608`), built on top of [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) (GPL-3.0-or-later).

**15-Minute Real PS5 Hardware Gameplay:** https://www.youtube.com/watch?v=C5QcrYLld-0

> **Legal Notice:** This repository and its AppImage releases contain **ZERO** copyrighted game files, Nintendo Switch 2 binaries, encryption keys (`prod.keys`), pre-built `eboot.bin`, pre-translated shaders, or artwork. You must supply your own legally dumped (**decrypted**) copy of the game.

---

## Verified Hardware Status (Real PS5 Fat/Slim · RADV NAVI21)

- **Performance (`1920x1080`, `upscaler = fsr1`):** Runs at **60 FPS** in menus, 1080p VP9 cinematics, and 3D gameplay (with 16 KiB hardware write-watch & zero-copy UMA). In heavy Musou battles with large enemy hordes, framerate can dip to **~35–50 FPS** and recovers cleanly back to **60 FPS**.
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
  - **Arch / CachyOS / SteamOS:** `sudo pacman -S --needed git python python-pyqt6 python-pillow clang lld ninja dotnet-sdk zstd`
  - **Ubuntu / Debian / Mint:** `sudo apt install -y git python3 python3-pyqt6 python3-pil clang lld ninja-build dotnet-sdk-10.0 zstd libzstd-dev`
  - **Fedora:** `sudo dnf install -y git python3 python3-pyqt6 python3-pillow clang lld ninja-build dotnet-sdk-10.0 zstd`
- **Windows 10/11 x64 (Portable Desktop Builder):** Extract `PS5HwaiBuilder-v0.3.0-windows-x64.zip` (or the self-contained offline WSL2 ZIP) and launch `PS5HwaiBuilder.exe`. Builds run inside an isolated private WSL2 distribution (`PS5HwaiBuilder-v2`) without touching any personal WSL2 distros. See [docs/windows-offline-release.md](docs/windows-offline-release.md) for packaging instructions.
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
3. Configure `ps5-kit` using **any** of these 3 methods (the Builder also auto-detects `~/ps5-kit` and bundled Windows offline SDKs automatically):
   - **Desktop Builder GUI:** Click **Browse...** next to **PS5 Homebrew SDK (`ps5-kit`)** on Page 1 (status badge switches to `[Ready]` or `[Bundled]`).
   - **Environment variable:** `export HWAOI_PS5_SDK_SRC=~/ps5-kit`
   - **Git checkout helper:** `python3 scripts/setup_ps5_sdk.py --sdk-src ~/ps5-kit`
4. Click **Verify Kit** on first run — it should report the PS5 SDK, `clang`/`ld.lld`/`ps5-native-tool`, `ninja`, `dotnet`, and vendored `third_party/upstream/` all ready.

#### Disk Space Requirements

Because the decrypted RomFS is ~43 GiB, make sure you have enough free space on your build drive **in addition to your decrypted game dump**:

| Item | Size | Notes |
|---|---|---|
| **Decrypted game dump** (`base/` + `updates/196608/`) | ~43 – 86 GiB | ~43 GiB if base + update are merged; ~86 GiB if kept in separate `base/` + `updates/196608/` folders |
| **Build output folder** (`PS5-Build/`) | **~46 GiB** | Merged `romfs.bin` (~42.9 GiB) + lifted C/objects `.work/` (~2.2 GiB) + offline `shader-cache.pack` (~391 MiB) + `eboot.bin` / `mods/` (~250 MiB) |
| **All-in-One `.ffpkg` image** (`PPSA99202.ffpkg`) | **~45 GiB** *(optional)* | Required **on top of** `PS5-Build/` if you enable `.ffpkg` packing (~95–100 GiB total free space recommended on the same filesystem; once deployed/backed up, `PS5-Build/` can be safely deleted) |
| **PS5 target storage** (`/mnt/ext1` or `/data`) | **~45 GiB** | Plus ~1 GiB in `/data/hwai-ps5/` for Mesa/pipeline caches and per-user saves |

> **Tip:** Keep the output folder and the `.ffpkg` on the same Linux/NTFS filesystem so staging uses hardlinks (~0 extra bytes). If you only use direct FTP deployment (without `.ffpkg`), ~50 GiB of free space on your PC is sufficient.

### 3. Build the Linux AppImage or Windows x64 Builder (From Scratch)

```bash
# 1. Clone the repository (100% self-contained except the PS5 SDK)
git clone https://github.com/Cloudiny/hwai-ps5-recomp.git
cd hwai-ps5-recomp

# 2. Download and verify the open-source PS5 SDK (only external toolchain download)
python3 scripts/setup_ps5_sdk.py

# 3a. Build the Linux Builder AppImage
python3 scripts/make_appimage.py
./out/PS5HwaiBuilder-v0.3.0-linux-x64.AppImage

# 3b. Or cross-package the portable Windows x64 Desktop Builder ZIP (Linux or Windows)
python3 scripts/make_windows_builder.py
# -> out/PS5HwaiBuilder-v0.3.0-windows-x64.zip (+ .sha256)
```

*(You can also download pre-built `PS5HwaiBuilder-v0.3.0-linux-x64.AppImage` and `PS5HwaiBuilder-v0.3.0-windows-x64.zip` archives directly from [GitHub Releases](https://github.com/Cloudiny/hwai-ps5-recomp/releases), or run the GUI directly from source with `python3 -m builder.gui`.)*

### Windows 10/11 Setup & Usage (`PS5HwaiBuilder-v0.3.0-windows-x64.zip`)

The Windows release archive is a **self-contained offline bundle** — it includes the Windows GUI (`PS5HwaiBuilder.exe`), Python 3.14 + PyQt6, `UFS2Tool.dll`, a private Ubuntu 24.04 WSL2 Linux environment (`wsl-rootfs.tar`), and the open-source PS5 Homebrew SDK (`ps5-kit-v1.tar.zst`).

#### Prerequisites (Windows 10 2004+ or Windows 11 64-bit)
1. Enable **WSL2** (one-time setup — no Ubuntu Store app is required):
   - Open **PowerShell as Administrator** and run:
     ```powershell
     wsl --install --no-distribution
     ```
   - Reboot Windows if prompted, then verify `wsl --status` shows Default Version `2`.
2. Make sure hardware virtualization (Intel VT-x / AMD-V) is enabled in BIOS/UEFI and you have **>= 110 GB** of free disk space on your local drive.

#### Step-by-Step Usage
1. Download **`PS5HwaiBuilder-v0.3.0-windows-x64.zip`** (and verify its `.sha256` sidecar with `certutil -hashfile PS5HwaiBuilder-v0.3.0-windows-x64.zip SHA256`).
2. **Extract the entire ZIP archive** to a short local folder without special characters (e.g., `C:\PS5HwaiBuilder\`). Do **not** launch the `.exe` from inside the ZIP preview.
3. Double-click **`PS5HwaiBuilder.exe`**, connect to your PS5 (`ftpsrv` port `2121`) or click **Continue Offline**, select your decrypted game folder + Cover/Logo, and click **Build PS5** / **Build + Deploy to PS5**.
   - On first build or **Verify Kit**, `PS5HwaiBuilder` automatically imports its private isolated WSL2 distribution (`PS5HwaiBuilder-v2` under `%LOCALAPPDATA%\PS5HwaiBuilder\wsl`) and unpacks the bundled `ps5-kit-v1` SDK. **It never touches or modifies any personal Ubuntu, Docker, or Podman WSL distributions.**
   - Compilation, shader pre-translation, 4K BC7 artwork, and `.ffpkg` packing run inside the private WSL2 worker, while FTP deployment runs natively on Windows.

#### Windows Troubleshooting
- **`The offline WSL filesystem is missing. Extract the complete release ZIP.`**: Ensure you downloaded the complete offline release ZIP (containing `project/wsl-rootfs.tar` and `project/ps5-kit-v1.tar.zst`) and extracted all folders together into one directory.
- **WSL2 fails to start (`0x80370102` / virtualization error)**: Enable Intel VT-x / AMD-V in BIOS and run `wsl --update` in an Administrator PowerShell.
- **Packaging from source**: See [`docs/windows-offline-release.md`](docs/windows-offline-release.md).

### 4. Build & Deploy from `PS5HwaiBuilder`

1. **Connect to PS5 (Startup Modal):** Enter your PS5 IP (port `2121`), click **Connect Now**, and pick your target storage (**`/mnt/ext1` M.2 NVMe** recommended for the 43 GiB RomFS; `/data` also works if you have ≥ 55 GiB free). You can also click **Continue Offline** to build locally.
2. **Tab 1 — Build & Shaders:**
   - Select your **decrypted** `196608` game folder (`exefs/` + `romfs/`).
   - Keep **`1920x1080` @ `60 Hz`** (recommended for PS5 Fat/Slim).
   - Keep **Offline Shader Pack (`shader-cache.pack`)** enabled — during Build, the Builder automatically compiles `totk_xlate` + `ps5_shader_prep`, scans all 363 KTGL `_S2G7000` RomFS shader bundles + `161` embedded `exefs/main` shaders (`1,698` NVN2 stages), applies `docs/hwai_shader_variants.tsv`, and pre-translates them offline for PS5 RADV.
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

- **Why is `1920x1080` recommended on PS5 Fat/Slim?**
  The game's NVN2 pools reserve ~5 GiB and 3D scenes allocate ~2.5 GiB more; at `1080p`, ~2.2–2.5 GiB of DMEM remains free and gameplay runs smoothly at 60 FPS (dipping to ~40 FPS in heavy enemy hordes before recovering to 60 FPS).
- **Where are runtime logs stored?**
  At `<storage>/hwai-ps5/logs/totk.log` and `<storage>/hwai-ps5/logs/port_ps5.log` (`/data/hwai-ps5/logs/` in `.ffpkg` mode).

---

## Licensing & Attribution

- The PlayStation 5 platform layer, Zonai overlay UI, Desktop Builder, and packaging scripts are licensed under **GPL-3.0-or-later** ([LICENSE](LICENSE)) with **GPLv3 Section 7(b) Author Attribution** ([NOTICE](NOTICE)): the brief PS5 startup boot toast (`PS5 PORT // GITHUB.COM/CLOUDINY`), in-game Zonai Menu credit (`github.com/Cloudiny`), and Builder repo attribution are designated as *Appropriate Legal Notices* and must be preserved in redistributed or modified builds.
- Vendored upstream components from [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) remain **GPL-3.0-or-later** and `tools/ufs2tool/` remains **BSD-2-Clause**; see [CREDITS.md](CREDITS.md).
