> 🌐 **Idioma / Language:** **Español** | [English](FEASIBILITY_AND_PLAN.md)

# Viabilidad y Plan Maestro: *Hyrule Warriors: Age of Imprisonment* → PlayStation 5 (`PPSA99202`)

> **Veredicto técnico: SÍ ES VIABLE (ALTA VIABILIDAD — Escenario A `monolithic_platform`, idéntico a `dkb-ps5-recomp`)**  
> **Estado actual:** **Fase 0 completada y verificada** — repositorio `hwai-ps5-recomp` (`PPSA99202`) inicializado desde `ps5-switch-recomp-template`, SDK PS5 enlazado, suite de pruebas pasando (`23/23`), y binario FSELF de prueba Fase 0 (`out/PPSA99202/eboot.bin`, `18.19 MiB`) compilado, firmado y validado (`integrity: valid`).

---

## 1. Evidencia empírica del juego (Switch 2)

El análisis directo del dump desencriptado de *Hyrule Warriors: Age of Imprisonment* (`Update 196608`) arrojó métricas extraordinariamente favorables para una recompilación estática nativa en PlayStation 5:

| Parámetro | Valor medido empíricamente | Impacto en PS5 |
|---|---|---|
| **Title / Program ID** | `04003F40232DE000` (NCM Update `196608`) | 64-bit **AArch64** (`flags: 0x27`, espacio de direcciones Switch 2 de 39 bits). 100% compatible con lifter estático AArch64→C. |
| **Motor y SDK** | **Koei Tecmo `KTGL For Ounce`** · `NintendoSDK_NVN-20_5_15-Release` · `NintendoSDK_movie-20_5_15-Release` | Motor C++ propietario muy compacto (NO es UE5). |
| **Tamaño total NSO0 `.text`** | **`38.90 MiB`** (`main` 30.48 MiB + `sdk` 7.71 MiB + `subsdk0` 0.69 MiB + `rtld` 0.01 MiB; total segmentos `58.55 MiB`) | **`142,393` funciones / `362` chunks**. Mucho más pequeño que *Orbitals* (`640 MiB` `eboot.bin`); entra cómodamente en PS5 `FMEM = 1 GiB` con `CODE_BASE = 0x40000000`. |
| **API Gráfica / Shaders** | **Switch 2 NVN2 (Ampere)** + hooks de FSR en motor | Bajada Ampere→SPIR-V vía `nvn2_lower.cpp` + `hwaoi_xlate` (parcheado con `StorageImageReadWithoutFormat` y F16 texel fetch). |
| **Video y Audio** | `NintendoSDK_movie` (**VP9 / WebM**) + **`hwopus` (Opus)** + `audout`/`audren` | Mismos códecs ya resueltos en `ps5-sdk`: `libavcodec.a` (VP9) en `port_video_ps5.c` y `opus_*.o` + `libSceAudioOut` (`240↔256` @ 48 kHz). |
| **Coincidencia con Upstream** | `rtld`, `sdk` y `subsdk0` coinciden byte-a-byte con los SHA-256 de `config/games/hwaoi-update-196608.json` | El perfil objetivo `196608` coincide exactamente con el dump analizado (pendiente verificar `main` y `main.npdm` al terminar la extracción del paquete de actualización). |

---

## 2. Base Upstream Open-Source Verificada (`Alano6678/hwaoi-recomp`)

A diferencia de un port desde cero, ya existe un proyecto open-source activo bajo **`GPL-3.0-or-later`**:

- **Repositorio upstream (solo lectura, nunca modificar — Regla de Oro #1):** [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) (`v0.1.0-alpha.7`, commit `c6c96e6`).
- **Linaje técnico:** Fork directo de **`Lucas-blip-png/dkb-pc-recomp`** (commit `42fcd9d78b4b44c2831b68ba21e5807d74a96f45`) — exactamente la misma arquitectura **`Scenario A (runtime/platform/platform.h)`** que `dkb-ps5-recomp` y `ps5-switch-recomp-template`.
- **Contribuciones ya integradas en upstream:**
  - **LibertyPrime27 (PRs #9–#11):** batching GPU de `QUADS` indirectos en combate, iluminación por buffer-textures, carga asíncrona de shaders, soporte de Updates/DLC (`aoc.c`) y controles 2P.
  - **fgabe (PR #15):** soporte Linux x86-64, compatibilidad `libopus` moderno y cola de audio.
  - **PrimeWalkerVN (PR #20):** corrección del grabador de comandos en GPUs AMD.
  - **ripps818 (PRs #22–#26):** resolución/canvas, SMAA, HDR10 y mejoras Linux.

### Advertencia honesta de madurez upstream
`Alano6678/hwaoi-recomp` está en **desarrollo temprano (`v0.1.0-alpha.7`)**: arranca, reproduce las dos cinemáticas iniciales (`3,561` y `7,068` frames), renderiza exploración exterior 3D y combate inicial (~57–60 FPS en PC), pero **aún no tiene una partida completa verificada de principio a fin** y los modos distintos a 60 FPS presentan errores de velocidad de juego. Heredaremos sus mejoras a medida que avance el upstream manteniendo cero ediciones en dicho repositorio.

---

## 3. Auditoría de Compatibilidad PS5 (`RADV NAVI21`, DMEM/FMEM y `platform.h`)

### 3.1 Extensiones Vulkan y GPU PS5 (`libvulkan_radeon.ps5.a`)
- **4 de 4 extensiones obligatorias presentes en PS5 RADV (`Vulkan 1.4.354`, 221 extensiones):**
  - `VK_KHR_swapchain` ✅
  - `VK_KHR_push_descriptor` ✅
  - `VK_EXT_depth_clip_control` ✅
  - `VK_EXT_external_memory_host` ✅ (`UMA_ZERO_COPY_OK`, alineación `16 KiB`)
- **Feature crítica de HWAoI:** `shaderStorageImageReadWithoutFormat` (requerida por shaders de cómputo en `hang-20`/`hang-21`) está soportada nativamente en RADV RDNA 2 (`NAVI21`).
- **Configuración segura RADV (Regla de Oro):** `TOTK_GPL=0`, `TOTK_SHADOW=0`, `TOTK_VRAM_HEADROOM=0`, `TOTK_REPLAY_THREADS=0`, `astc_bc=1`, `vk_subgroup_pin=1`, `subgroup=[64, 32, 32, 64]`.

### 3.2 Presupuesto de Memoria PS5 (`12,016 MiB` DMEM + `1,024 MiB` FMEM)
Aunque en Windows PC se recomiendan 32 GiB de RAM (porque el heap lógico de `~9.2 GiB` se duplica en VRAM/espejos), **PS5 Fat/Slim sí puede ejecutarlo** aplicando estrictamente las Reglas de Oro:
1. **Commit bajo demanda real de 64 KiB en DMEM (`port_mem_ps5.c`):** solo respalda páginas físicas realmente tocadas por el juego (igual que la propia Switch 2, que solo dispone de ~9 GiB útiles para juegos), con puesta a cero libre de carreras en VA temporal privada.
2. **UMA Zero-Copy (`TOTK_SHADOW=0` + `memory = import`):** elimina la duplicación de `2–4 GiB` de buffers shadow y copias CPU `memcpy`.
3. **Sin reservas especulativas VMA (`TOTK_VRAM_HEADROOM=0`) y compresión sin pérdidas de fuentes de shaders (`HWAOI_SOURCE_COMPRESS=1`, ahorra ~166 MiB).**
4. **Resolución objetivo inicial: 1080p nativo @ 60 Hz.** Arriba de 1080p el pool de texturas de `hwaoi-recomp` crece agresivamente (`1440p ≈ 5.3 GiB`, `4K ≈ 7.2 GiB`), por lo que el preset predeterminado de PS5 debe ser **1080p** (con opción de escalado interno 720p/900p → 1080p vía FSR1).
5. **BLOQUEADOR PREVENTIVO DETECTADO — División VA `<= 16 GiB` en FW `13.59`:**
   - `hwaoi-recomp/runtime/memory.c` solicita `ALIAS_SIZE = 64 GiB` en una sola llamada a `plat_mem_reserve()`.
   - En PS5 FW `13.59`, `sceKernelReserveVirtualRange()` rechaza reservas contiguas `> 16 GiB` (`0x80ff0101`).
   - **Solución concreta (Fase 1):** actualizar `plat_mem_reserve()` en `ps5/port_mem_ps5.c` para dividir automáticamente cualquier reserva `> 16 GiB` en segmentos contiguos de `<= 16 GiB` (con rollback atómico si falla un segmento), evitando ventanas ocupadas por OS/RADV.

### 3.3 Delta exacto de `runtime/platform/platform.h` (`hwaoi-recomp` vs plantilla PS5)
La auditoría `diff -u` confirmó que `ps5/port_*.c` ya cubre el **99%** del contrato. Solo faltan **4 funciones ligeras**:
1. `void plat_mem_free(void *p, size_t n);` → liberar bloque `plat_mem_alloc` en `port_mem_ps5.c`.
2. `int plat_fs_space(const char *path, uint64_t *total, uint64_t *available);` → `statvfs()` en `port_platform_ps5.c`.
3. `void plat_commit_in(const uint64_t *base, const uint64_t *size, int n, uint64_t *in);` → contabilidad DMEM / ceros.
4. `void plat_trim_working_set(void);` → no-op en PS5.

### 3.4 Diferencias clave respecto a `dkb-ps5-recomp`
- **Presentación:** `hwaoi-recomp` usa `runtime/gfx_present.c` (todavía sin `vk_framegen.c` / FSR 3.1 FI upstream). En Fase 2–3 nos enfocamos en **1080p / 60 FPS nativo**; si las batallas densas caen por debajo de 60 FPS, evaluaremos backportar FrameGen 2× sobre `FIFO` + `119.88 Hz` en Fase 5.
- **Variables de entorno e INI:** `hwaoi-recomp` lee `hwaoi.ini` y variables `TOTK_*` / `HWAOI_*` (`HWAOI_ALLOW_EXPERIMENTAL_BOOT=1`, `HWAOI_SOURCE_COMPRESS=1`, `TOTK_SHADOW=0`, `TOTK_GPL=0`, `TOTK_VRAM_HEADROOM=0`).
- **Almacenamiento (~40–45 GiB RomFS):** Requiere soporte completo multi-disco (`/mnt/ext1` M.2 NVMe, `/mnt/ext0`, `/mnt/usb0`, `/data`) y empaquetado opcional **ShadowMountPlus `.ffpkg`** vía `tools/ufs2tool/UFS2Tool.dll` (seguro para >4 GiB).

---

## 4. Plan Maestro por Fases (Regla de Oro)

| Fase | Objetivo | Entregables y Criterio de Aceptación |
|---|---|---|
| **Fase 0** ✅ | Bootstrap, Auditoría y Smoke FSELF (`PPSA99202`) | `hwai-ps5-recomp` creado desde plantilla, SDK PS5 enlazado, `pytest -q` (`23/23`), `out/PPSA99202/eboot.bin` firmado (`integrity: valid`). **COMPLETADA.** |
| **Fase 1** | Adaptación `ps5/` + Arranque Headless | Implementar las 4 funciones faltantes de `platform.h`, split `<= 16 GiB` en `plat_mem_reserve()`, mapeo de env vars `HWAOI_*`/`TOTK_*`, adaptar `scripts/build_runtime_ps5.py` y `build_port_ps5.py` al listado real de `hwaoi-recomp/tools/build_game.py` (`gsv.c`, `chat.c`, `aoc.c`, `audout.c`, `hwopus.c`, `vk_quad.c`, `vk_temporal.c`, `vk_vertex_cache.c`, `nvn_reclaim.c`, `nvn_program_source.c`, `gfx_present.c`, excluyendo `*_win.*`/`vk_ffx_fetch_win.c`). Generar C de `Update 196608` y compilar `eboot.bin` headless hasta `nnMain` en PS5. |
| **Fase 2** | Traductor `hwaoi_xlate` Offline + Primer Frame 3D | Compilar `hwaoi_xlate` en Linux (`.NET 10`) con parches de HWAoI bloqueado a `docs/ps5_vk_caps.json`, pre-traducir shaders offline a `TKSPACK1`, activar puente TCP temporal para variantes en vivo, obtener cinemáticas iniciales (VP9 via `libavcodec.a`) + UI + primera escena 3D en TV PS5 (`1920×1080 @ 60 Hz`) con `0` shader misses offline y `SHADOW=0`. |
| **Fase 3** | Controles DualSense, Audio 48 kHz, Saves por Usuario y Combate | Verificar DualSense 1P/2P (`libScePad` + vibración + giroscopio), prompts PlayStation, `libSceAudioOut` + `hwopus`, aislamiento de saves `/data/hwai-ps5/saves/user_<uid>/`, estabilidad de DMEM (`floor_ok=1`, `fmem_free >= 100 MiB`) en combate denso. |
| **Fase 4** | Optimización Zen 2 / RADV & Opciones de Rendimiento | Perfilar RIP/DMEM/FMEM en combate real en PS5: tiers `-Os` + hot chunks `-O3`, evaluar `HWAOI_POOL_BACKPRESSURE=1`, `HWAOI_REPLAY_ASYNC=1`, `vk_quad` batching, y opcionalmente FrameGen 2× sobre FIFO si aporta fluidez real sin artefactos. |
| **Fase 5** | Builder GUI/CLI AppImage, `.ffpkg` y Cierre de Higiene | Tema visual propio inspirado en el HUD de *Age of Imprisonment* (oro Zonai / obsidiana / verde esmeralda), modal de conexión PS5 + detector de discos, arte 4K `DX10 BC7_UNORM` auto-fit, empaquetado ShadowMountPlus `.ffpkg` (`UFS2Tool`), vendoring limpio en `third_party/upstream/`, `pytest -q` 100% PASS y cero activos con copyright en Git/AppImage. |

---

## 5. Checklist de Higiene Legal y Seguridad (Obligatorio)

- **Cero** dumps del juego (`exefs/`, `romfs/`, `.nup`, `.nsp`, `.xci`), claves (`prod.keys`, `title.keys`), `eboot.bin`, shaders pre-compilados ni portadas con copyright en Git o AppImage.
- **Cero** rutas personales hardcodeadas en archivos rastreados por Git.
- Repositorio upstream `hwaoi-recomp` estrictamente inmutable.
- Despliegues FTP siempre *save-safe* (nunca sobreescribir `<data_root>/saves/`) y `param.json` subido estrictamente al final para compatibilidad con ShadowMountPlus.
