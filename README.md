# Hyrule Warriors: Age of Imprisonment — Native PS5 Static Recompilation (`PPSA99202`)

Native PlayStation 5 (Fat / Slim, Mesa RADV NAVI21 Vulkan 1.4, `VK_KHR_display`) static recompilation port of *Hyrule Warriors: Age of Imprisonment* (Nintendo Switch 2, Update `196608`), built on top of [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) (GPL-3.0-or-later).

**15-Minute Real PS5 Hardware Gameplay:** https://www.youtube.com/watch?v=C5QcrYLld-0

> **Legal Notice / Aviso Legal:** This repository and its AppImage releases contain **ZERO** copyrighted game files, Nintendo Switch 2 binaries, encryption keys (`prod.keys`), pre-built `eboot.bin`, pre-translated shaders, or artwork. You must supply your own legally dumped (**decrypted**) copy of the game.

---

## Verified Hardware Status (Real PS5 Fat/Slim · RADV NAVI21)

- **Performance (`1920x1080`):** Runs at **60 FPS** in menus, 1080p VP9 cinematics, and 3D gameplay (with 16 KiB hardware write-watch & zero-copy UMA). In heavy areas with large enemy hordes, framerate can dip to **~40 FPS** and recovers cleanly back to **60 FPS**.
- **Native PlayStation DualSense Button Prompts:** Non-destructive RomFS overlay (`mods/`) generated locally from your own RomFS — replaces `A/B/X/Y/L/R/ZL/ZR/+/-` across UI menus, tutorials, and all 44 combat combo diamond glyphs with crisp **`✕ ○ □ △ L1 R1 L2 R2 Options Touchpad`** icons.
- **100% Offline `shader-cache.pack` (`TKSPACK1`):** Automatically generated during Build! Scans all **363 KTGL `_S2G7000` shader bundles** (`1,537` unique NVN2 VS/PS stages) from your RomFS, lowers Ampere → Maxwell, and pre-translates every shader on your PC using exact PS5 RADV Vulkan capabilities before deploying to PS5 — **zero live shader compilation or PC bridge required**.
- **Zero-Copy UMA Import (`SHADOW=0`):** ~2.2–2.5 GiB DMEM free and ~144–310 MiB FMEM free during 3D gameplay.
- **Per-User PS5 Saves:** Each PS5 user profile automatically saves to its own isolated folder (`saves/user_<uid>/`).
- **Custom Zonai PS5 UI:** `L3 + R3` FPS & DMEM/FMEM Telemetry HUD + `Touchpad + Options` PS5-only settings menu (zero PC options).
- **DualSense:** 1P + 2P local co-op hot-plug, rumble, SixAxis gyro, 48 kHz 5.1 surround audio (`libSceAudioOut` + `hwopus`).
- **Standalone Build (Zero External Third-Party Repos):** Everything required to compile is vendored in-tree — **only the open-source PS5 SDK** (`third_party/ps5-sdk`) is fetched externally.

---

## Quick Start (English)

### 1. Prerequisites (Linux x86-64 PC)

- **System packages:** `git`, `python3` (3.11+), `python3-pyqt6`, `python3-pil` (Pillow), `clang`, `clang++`, `ninja-build`, `dotnet-sdk-10.0` (needed for `totk_xlate` shader translation and `.ffpkg` UFS2 packing), and `zstd`.
- **Your legal decrypted Switch 2 dump** of *Hyrule Warriors: Age of Imprisonment* (**Update `196608`**, ~43 GiB folder containing `exefs/` with `main`, `main.npdm`, `rtld`, `sdk`, `subsdk0` and `romfs/`). Encrypted `.xci` / `.nsp` files and `prod.keys` are **not** accepted.
- **Cover + Logo images** (any local PNG/JPG) for the PS5 Home Screen icon (`512×512`) and 4K `BC7` background.
- **Jailbroken PS5** with **ShadowMountPlus** (`.ffpkg` or loose folder mount) and **ftpsrv** on port `2121`.

### 2. Clone, Setup PS5 SDK & Build the AppImage (From Scratch)

```bash
# 1. Clone the repository (100% self-contained except the PS5 SDK)
git clone https://github.com/Cloudiny/hwai-ps5-recomp.git
cd hwai-ps5-recomp

# 2. Download and verify the open-source PS5 SDK (only external toolchain download)
python3 scripts/setup_ps5_sdk.py

# 3. Build the Linux Builder AppImage
python3 scripts/make_appimage.py

# 4. Launch the Builder GUI (defaults to English; remembers your language choice)
./out/PS5HwaiBuilder-v0.2.0-linux-x64.AppImage
```

*(You can also download the pre-built `PS5HwaiBuilder-v0.2.0-linux-x64.AppImage` directly from [GitHub Releases](https://github.com/Cloudiny/hwai-ps5-recomp/releases), or run the GUI directly from source with `python3 -m builder.gui`.)*

### 3. Build & Deploy from `PS5HwaiBuilder`

1. **Connect to PS5 (Startup Modal):** Enter your PS5 IP (port `2121`), click **Connect Now**, and pick your target storage (**`/mnt/ext1` M.2 NVMe** recommended for the 43 GiB RomFS; `/data` also works if you have ≥ 55 GiB free). You can also click **Continue Offline** to build locally.
2. **Tab 1 — Build & Shaders:**
   - Select your **decrypted** `196608` game folder (`exefs/` + `romfs/`).
   - Keep **`1920x1080` @ `60 Hz`** (recommended for PS5 Fat/Slim).
   - Keep **Offline Shader Pack (`shader-cache.pack`)** enabled — during Build, the Builder automatically compiles `totk_xlate` + `ps5_shader_prep`, scans all 363 KTGL `_S2G7000` shader bundles from your RomFS, and pre-translates all **1,537 NVN2 shaders** offline for PS5 RADV.
   - Check **All-in-One UFS2 `.ffpkg` (ShadowMountPlus)** (recommended) or leave unchecked for direct loose-folder FTP deployment.
3. **Tab 2 — PS5 Layout & Art (Mandatory):**
   - Pick your **Cover** and **Logo** images (both are required before Build starts; automatically sized to `512×512` `icon0.png` and `4K BC7` `pic0.dds` / `pic1.dds`).
4. **Build + Deploy (`✕`):**
   - All buttons and inputs lock automatically while the pipeline runs.
   - Builds & signs `eboot.bin`, generates PlayStation DualSense button prompts (`mods/`), translates the complete offline `shader-cache.pack`, packs `PPSA99202.ffpkg` (verified with `fsck_ufs -nf`), and uploads everything to your PS5 over save-safe FTP (never touches `saves/user_<uid>/`).
5. **Launch on PS5:** Mount `PPSA99202` in **ShadowMountPlus** and launch from the PS5 Home Screen.

### Per-User PS5 Saves

Every PS5 user profile automatically gets its own isolated save directory via `sceUserServiceGetInitialUser()` before `main()` starts:

- **`.ffpkg` install:** `/data/hwai-ps5/saves/user_<uid_hex>/`
- **FTP install:** `<storage>/hwai-ps5/saves/user_<uid_hex>/`

### In-Game PS5 Controls & Shortcuts

| DualSense Combo | Action |
|---|---|
| **`L3 + R3`** | Cycle custom Zonai FPS & Telemetry HUD: **Off → Compact Pill → Detailed Graph + DMEM/FMEM Card** |
| **`Touchpad + Options`** | Open / Close custom **PS5 Zonai Settings Menu** (Resolution, FPS Cap, FSR Sharpness, SMAA, HDR10, DualSense Rumble, SixAxis Gyro, Language, Save Settings, Exit to PS5 Home) |
| **`L1 / R1`** *(in menu)* | Switch menu tabs |
| **`Circle`** *(in menu)* | Close menu |

---

## Guía Rápida (Español)

### 1. Requisitos Previos (PC Linux x86-64)

- **Paquetes del sistema:** `git`, `python3` (3.11+), `python3-pyqt6`, `python3-pil`, `clang`, `clang++`, `ninja-build`, `dotnet-sdk-10.0` (para traducir shaders con `totk_xlate` y empacar `.ffpkg` UFS2) y `zstd`.
- **Tu volcado legal desencriptado de Switch 2** de *Hyrule Warriors: Age of Imprisonment* (**Update `196608`**, carpeta de ~43 GiB con `exefs/` y `romfs/`). No se aceptan `.xci`/`.nsp` encriptados ni `prod.keys`.
- **Imágenes de Cover y Logo** (PNG/JPG locales) para el menú principal de PS5.
- **PS5 con jailbreak** con **ShadowMountPlus** y **ftpsrv** (`:2121`).

### 2. Clonar, Instalar PS5 SDK y Crear la AppImage desde Cero

```bash
git clone https://github.com/Cloudiny/hwai-ps5-recomp.git
cd hwai-ps5-recomp

# Descarga y verifica el PS5 SDK open-source (única dependencia externa)
python3 scripts/setup_ps5_sdk.py

# Genera la AppImage de Linux
python3 scripts/make_appimage.py

# Ejecuta el constructor gráfico
./out/PS5HwaiBuilder-v0.2.0-linux-x64.AppImage
```

### 3. Qué hace el Builder automáticamente al pulsar Build + Deploy

1. Compila y firma `eboot.bin` (`PPSA99202`).
2. Genera el arte de PS5 (`icon0.png` 512×512 + `pic0/pic1.dds` 4K BC7) a partir de tu Cover y Logo.
3. Genera el overlay no destructivo de **botones de PlayStation DualSense** (`✕ ○ □ △ L1 R1 L2 R2 Options Touchpad`) en `mods/` desde tu propio RomFS.
4. Genera automáticamente el **`shader-cache.pack` 100% offline** escaneando los 363 paquetes KTGL `_S2G7000` (`1,537` shaders NVN2 traducidos en tu PC con las capacidades exactas de PS5 RADV, sin necesitar puente TCP ni compilación en vivo en la consola).
5. Empaca `PPSA99202.ffpkg` (verificado con `fsck_ufs -nf`) o sube todo por FTP protegiendo siempre `saves/user_<uid>/`.

### Rendimiento Verificado en PS5

- **60 FPS** en menús, cinemáticas VP9 1080p y gameplay 3D (`1920x1080`).
- En zonas densas con muchos enemigos puede bajar a **~40 FPS** y vuelve a recuperarse a **60 FPS**.

---

## License

GPL-3.0-or-later (matching upstream `Alano6678/hwaoi-recomp`). `tools/ufs2tool/` is BSD-2-Clause.
