# Hyrule Warriors: Age of Imprisonment — Native PS5 Static Recompilation (`PPSA99202`)

Native PlayStation 5 (Fat / Slim, RADV NAVI21 Vulkan 1.4) static recompilation port of *Hyrule Warriors: Age of Imprisonment* (Nintendo Switch 2, Update `196608`), built on top of [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) (GPL-3.0-or-later).

> **Legal Notice / Aviso Legal:** This repository and its AppImage releases contain **zero** copyrighted game files, Nintendo Switch 2 binaries, encryption keys (`prod.keys`), pre-built `eboot.bin`, pre-translated shaders, or artwork from other projects. You must supply your own legally dumped copy of the game.

---

## Verified Hardware Status (PS5 Fat/Slim · FW 13.59 · RADV NAVI21)

- **Native 60 FPS** in UI, 1080p VP9 cinematics, and 3D forest gameplay (`1920x1080`, `GPU ~3.6 ms`, `Replay ~6.6 ms`, 16 KiB hardware write-watch).
- **Zero-Copy UMA Import (`SHADOW=0`)** across all NVN2 pools (`~2,548 MiB` DMEM free in 3D, `146–310 MiB` FMEM free).
- **100% Offline Boot (`TKSPACK1`)** via `shader-cache.pack` (0 misses, `1.60 s` to first frame).
- **Per-User PS5 Saves:** Each PS5 user profile automatically saves to its own isolated folder (`saves/user_<uid>/`).
- **Custom Zonai PS5 UI:** `L3 + R3` FPS & DMEM/FMEM HUD + `Touchpad + Options` PS5-only settings menu (zero PC-only options).
- **DualSense:** 1P + 2P local co-op hot-plug, haptic rumble, SixAxis gyro, 48 kHz 5.1 surround audio (`libSceAudioOut` + `hwopus`).

---

## Quick Start (English)

### Prerequisites

1. **Your legal Switch 2 dump** of *Hyrule Warriors: Age of Imprisonment* **Update `196608`** (standalone ~43 GiB folder containing `exefs/` with `main`, `main.npdm`, `rtld`, `sdk`, `subsdk0` and `romfs/`).
2. **Jailbroken PS5** with:
   - **ShadowMountPlus** (for `.ffpkg` or loose `/mnt/ext1/homebrew/PPSA99202` mounting), and/or
   - **ftpsrv** running on port `2121` (for direct FTP deployment).
3. **Linux x86-64 PC** with `PyQt6` (GUI) and `.NET 10` runtime (`dotnet`, only needed to pack `.ffpkg` UFS2 images).

### Option A — All-in-One `.ffpkg` for ShadowMountPlus (Recommended)

1. Launch the Zonai Builder GUI:
   ```bash
   ./PS5HwaiBuilder-v0.1.0-linux-x64.AppImage
   # or from source:
   python3 -m builder.gui
   ```
2. In **1. Game Source**, select your extracted `196608` folder (containing `exefs/` and `romfs/`).
3. In **2. Display**, keep **`1920x1080` @ `60 Hz`** (recommended for PS5 Fat/Slim 12 GiB DMEM).
4. Click **Build PS5 Bundle** — builds and signs `out/PPSA99202/eboot.bin` (~191 MiB).
5. Click **Build .ffpkg (ShadowMount+)** — stages `/app0` (read-only `eboot.bin`, `sce_sys/`, `hwaoi.ini`, `game/exefs/`, packed `game/romfs/romfs.bin`, `romfs-index.bin`, and `shader-cache.pack`), packs `out/PPSA99202.ffpkg` with `UFS2Tool.dll`, and verifies it clean via `fsck_ufs -nf`.
6. Copy `PPSA99202.ffpkg` to your PS5 storage (`/mnt/ext1`, `/mnt/usb0`, or `/data`), mount it with **ShadowMountPlus**, and launch from the PS5 Home Screen.
   - All writable data (per-user saves, logs, `hwaoi.ini` overrides, pipeline cache) is automatically stored in **`/data/hwai-ps5/`**.

### Option B — Direct Save-Safe FTP Deployment

1. Start `ftpsrv` on your PS5 and click **Connect & Scan Drives** in `PS5HwaiBuilder`.
2. Choose your target drive (**`/mnt/ext1` M.2 NVMe** is strongly recommended for the 43 GiB game data; `/data` also works if you have >= 50 GiB free).
3. Click **Build PS5 Bundle**, then **Deploy to PS5 (FTP)**.
   - Uploads `eboot.bin`, `sce_module/libc.prx`, and `sce_sys/` (with `param.json` strictly last) to `<storage>/homebrew/PPSA99202/`.
   - Uploads `game/`, `hwaoi.ini`, and `shader-cache/` to `<storage>/hwai-ps5/`.
   - **Never modifies or deletes `<storage>/hwai-ps5/saves/`.**
4. Mount `PPSA99202` in ShadowMountPlus / Itemzflow and launch.

### Per-User PS5 Saves

Every PS5 user profile automatically gets its own save directory resolved via `sceUserServiceGetInitialUser()` before `main()` starts:

- **`.ffpkg` install:** `/data/hwai-ps5/saves/user_<uid_hex>/`
- **FTP install:** `<storage>/hwai-ps5/saves/user_<uid_hex>/`

Multiple users on the same PS5 never overwrite each other's progress. To back up a save, copy the `user_<uid_hex>/` folder over FTP.

### In-Game PS5 Controls & Shortcuts

| DualSense Combo | Action |
|---|---|
| **`L3 + R3`** | Cycle custom Zonai FPS & Telemetry HUD: **Off → Compact Pill → Detailed Graph + DMEM/FMEM Card** |
| **`Touchpad + Options`** | Open / Close custom **PS5 Zonai Settings Menu** (Resolution, FPS Cap, FSR Sharpness, SMAA, HDR10, DualSense Rumble, SixAxis Gyro, Language, Save `hwaoi.ini`, Exit to PS5 Home) |
| **`L1 / R1`** *(in menu)* | Switch menu tabs |
| **`Circle`** *(in menu)* | Close menu |

---

## Guía Rápida (Español)

### Requisitos Previos

1. **Tu volcado legal de Switch 2** de *Hyrule Warriors: Age of Imprisonment* **Update `196608`** (carpeta independiente de ~43 GiB que contiene `exefs/` con `main`, `main.npdm`, `rtld`, `sdk`, `subsdk0` y `romfs/`).
2. **PS5 con jailbreak** con **ShadowMountPlus** y/o **ftpsrv** (`:2121`).
3. **PC Linux x86-64** con `PyQt6` (interfaz gráfica) y runtime `.NET 10` (`dotnet`, solo necesario para empaquetar `.ffpkg`).

### Opción A — Archivo único `.ffpkg` para ShadowMountPlus (Recomendado)

1. Abre el constructor gráfico Zonai:
   ```bash
   ./PS5HwaiBuilder-v0.1.0-linux-x64.AppImage
   # o desde código fuente:
   python3 -m builder.gui
   ```
2. En **1. Origen del Juego**, selecciona tu carpeta `196608` (con `exefs/` y `romfs/`).
3. En **2. Pantalla**, deja **`1920x1080` @ `60 Hz`** (recomendado para los 12 GiB de DMEM de PS5 Fat/Slim).
4. Pulsa **Compilar Paquete PS5** — genera y firma `out/PPSA99202/eboot.bin` (~191 MiB).
5. Pulsa **Empaquetar .ffpkg (ShadowMount+)** — genera la imagen UFS2 `out/PPSA99202.ffpkg` lista para `/app0` y verificada automáticamente con `fsck_ufs -nf`.
6. Copia `PPSA99202.ffpkg` a tu PS5 (`/mnt/ext1`, `/mnt/usb0` o `/data`), móntalo con **ShadowMountPlus** y ejecútalo desde el menú principal de PS5.
   - Todos los datos editables (partidas por usuario, logs, `hwaoi.ini`, caché de pipelines) se guardan automáticamente en **`/data/hwai-ps5/`**.

### Opción B — Despliegue Directo por FTP (Protegiendo Partidas)

1. Inicia `ftpsrv` en tu PS5 y pulsa **Conectar y Escanear Discos** en `PS5HwaiBuilder`.
2. Elige tu unidad (**`/mnt/ext1` M.2 NVMe** recomendado para los 43 GiB del juego).
3. Pulsa **Compilar Paquete PS5** y luego **Desplegar en PS5 (FTP)**.
   - Jamás borra ni sobreescribe `<storage>/hwai-ps5/saves/`.
4. Monta `PPSA99202` en ShadowMountPlus / Itemzflow y juega.

### Partidas Independientes por Usuario de PS5

Cada perfil de usuario en la PS5 tiene su propia carpeta aislada (resuelta con `sceUserServiceGetInitialUser()` antes de `main()`):

- **Instalación `.ffpkg`:** `/data/hwai-ps5/saves/user_<uid_hex>/`
- **Instalación FTP:** `<storage>/hwai-ps5/saves/user_<uid_hex>/`

Así, varios usuarios en la misma PS5 pueden jugar sin pisarse jamás sus partidas.

### Atajos en Juego (DualSense)

- **`L3 + R3`:** Alterna el medidor Zonai de FPS (Apagado → Pill compacto → Tarjeta detallada con gráfica de frametime + DMEM/FMEM).
- **`Touchpad + Options`:** Abre el menú PS5 exclusivo con temática Zonai (sin opciones de PC) para ajustar resolución, límite de FPS, nitidez FSR, SMAA, HDR10, vibración DualSense, giroscopio SixAxis, idioma y guardar `hwaoi.ini`.

---

## Troubleshooting / Preguntas Frecuentes

- **¿Por qué se recomienda `1920x1080` en PS5 Fat/Slim?**
  Los pools NVN2 del juego ocupan ~5 GiB y la escena 3D carga ~2.5 GiB adicionales; en `1080p` sobran ~2.5 GiB de DMEM libre y el juego corre a 60 FPS estables.
- **¿Cómo personalizo el ícono y fondo en el menú de PS5?**
  Usa la pestaña **PS5 Cover & Logo / Portada y Logo PS5** en `PS5HwaiBuilder`: selecciona cualquier PNG/JPG local y el constructor genera automáticamente `icon0.png` y `pic0.dds`/`pic1.dds` en 4K `BC7_UNORM`.
- **¿Dónde veo los logs si algo falla?**
  En `<storage>/hwai-ps5/logs/totk.log` y `<storage>/hwai-ps5/logs/port_ps5.log` (`/data/hwai-ps5/logs/` en modo `.ffpkg`).

---

## License

GPL-3.0-or-later (matching upstream `hwaoi-recomp`). `tools/ufs2tool/` is BSD-2-Clause.
