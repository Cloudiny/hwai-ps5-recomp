> 🌐 **Idioma / Language:** **Español** | [English](GOLDEN_RULE.md)

# Regla de Oro: Switch 1 y Switch 2 → PS5 (Playbook Universal)

**Ámbito:** Guía estándar de ingeniería, empaquetado AppImage y validación autónoma en hardware real para cualquier port nativo de Nintendo Switch 1 / Switch 2 a PlayStation 5 (Fat / Slim / Pro) basado en PS5 Homebrew SDK + Vulkan RADV NAVI21.  
**Validado en consola real:** *Tears of the Kingdom* (Switch 1 NVN1), *Ocarina of Time* (60/120 Hz + `119.88 Hz`), *Donkey Kong Bananza* (`PPSA99200`, 1080p/1440p + FSR 3.1 FrameGen 2x + 0 shader misses + multi-disco), y *Orbitals* (`SwitchRecomp` UE5 `CODE_BASE=0x40000000`, `FMEM=1 GiB`).

---

## 1. Arquitectura No Negociable, Higiene Legal y Autocontención

1. **Upstream 100% Inmutable:** Nunca modificar el repositorio PC upstream. Toda capa PS5, shims SDL/Vulkan, overrides de UI y scripts viven estrictamente en este repositorio (`ps5/`, `builder/`, `scripts/`).
2. **Cero Archivos con Derechos de Autor en Git o AppImage:** Nunca commitear ni empaquetar volcados (`exefs/`, `romfs/`, `.xci`, `.nsp`, `.nup`, `.nx`), claves (`prod.keys`, `title.keys`), cachés de shaders del juego (`*.spv`, `*.pack`), `eboot.bin` ni portadas/logos con copyright (`icon0.png`, `pic0.png`, `pic1.png`). Solo arte geométrico procedural por defecto.
3. **100% Autocontenido (Cero Dependencias a Scripts Externos + Trampa `PYTHONSAFEPATH=1`):**
   - El builder y el empaquetado deben incluir en este repo sus propias herramientas en Python puro (`builder/romfs_index.py`, `builder/nx_unpack.py`, `builder/nup_unpack.py`, `scripts/shader_census.py`, `scripts/pack_shader_cache.py`, `scripts/ps_prompts.py`, `scripts/preflight_audit.py`).
   - En AppImage, `AppRun` exporta `PYTHONSAFEPATH=1`: cualquier llamada externa que dependa de imports implícitos desde el directorio padre fallará con `ModuleNotFoundError`. Siempre importar módulos propios desde `builder/` / `scripts/`, y al invocar generadores upstream opcionales (`recomp/gen.py`, `extract.py`) limpiar `PYTHONSAFEPATH` y fijar `PYTHONPATH` explícito.
4. **Cero Ensuciamiento de `$HOME`:** Jamás escribir gigabytes temporales o cachés dentro de `$HOME` (que debe permanecer limpia solo para proyectos). Aislamiento estricto en `<out_dir>/.work` o `<ENV_PREFIX>_WORK_ROOT` (y caché DDS en `$XDG_CACHE_HOME/<slug>-ps5-recomp`).
5. **100% Linux y Parametrizado por `port_config.json`:** Todo nombre (`slug`, `title`, `title_id`, `data_slug`, `ini_name`, `runtime_lib`, `xlate_bin`, `env_prefix`, `flexible_memory_bytes`) sale de `port_config.json` y `scripts/init_new_port.py`.
6. **Nunca Tocar `NP Environment` ni Secretos:** Tokens de Orbit Play / ntfy estrictamente fuera del repo (`~/.orbit-play-token.json`, `chmod 600`). `/data/<data_slug>/saves/` es **intocable**.

---

## 2. Reglas Críticas de Hardware PS5 y Vulkan RADV (`NAVI21`)

1. **Demand-Commit 64 KiB + Zeroing en VA Temporal Privada (`ps5/port_mem_ps5.c`):**
   - Reservar VA virtual con `sceKernelReserveVirtualRange` y respaldar unidades de `64 KiB` bajo demanda en fallo `SIGSEGV`.
   - **CRÍTICO:** **Nunca** mapear `phys` en la VA compartida `unit_addr` y luego hacer `memset(unit_addr, 0, 64K)`: otro hilo concurrente puede escribir punteros reales durante la ventana y perderlos silenciosamente. Siempre mapear primero en una VA temporal privada (`tmp = NULL`), `memset(tmp, 0, 64K)`, `sceKernelMunmap(tmp, 64K)`, y **solo después** mapear en `unit_addr` con protección exacta de páginas `16 KiB`.
   - Respaldar con `port_ps5_mem_back_import()` antes de syscalls y dentro de `vkGetMemoryHostPointerPropertiesEXT` / `vkAllocateMemory`.
2. **UMA Zero-Copy (`<PREFIX>_SHADOW=0`):** Por defecto muchos runtimes de PC activan shadow pools (`~2–3 GiB` de RAM extra y copias CPU masivas → ~9 FPS). Fijar `<PREFIX>_SHADOW=0` y `memory = import` en `port.ini` tras probar `UMA_ZERO_COPY_OK`.
3. **Almacenamiento Multi-Unidad (`/data`, `/mnt/ext1`, `/mnt/ext0`, `/mnt/usb0`):**
   - Los volcados de Switch 2 superan fácilmente `8–15 GiB`. El deployer escribe `/app0/<slug>_data_root.txt` junto a `eboot.bin` y `port_ps5_data_root()` autodetecta `/mnt/ext1` (M.2 NVMe que sobrevive formateos), `/mnt/ext0`, `/mnt/usb0` y `/data`, exportando dinámicamente `<PREFIX>_EXEFS`, `_ROMFS`, `_SHADER_CACHE`, `_PROFILE_DIR` y `MESA_SHADER_CACHE_DIR`.
4. **Frame Generation 2x (AMD FSR 3.1) sobre `FIFO` + HDMI `119.88 Hz`:**
   - `wsi_common_videoout` en PS5 solo expone `VK_PRESENT_MODE_FIFO_KHR`. Parchear `vk_framegen.c` en staging para permitir `mode == 2` sobre `FIFO`, asignar `minImageCount + 1 + (fg_on ? 1 : 0)` imágenes swapchain en `vk_present.c`, y preferir `119.88 Hz` en `VK_KHR_display` cuando FSR 3.1 esté activo (o `30→60 @ 60 Hz` cuando la TV solo soporta `60 Hz`).
5. **Salida Limpia sin `CE-108255-1` y Re-Ejecución:** Llamar `sceSystemServiceLoadExec("exit", NULL)` antes de `_exit(0)` en salidas limpias (`code == 0`), y `sceSystemServiceLoadExec("/app0/eboot.bin", NULL)` en `plat_reexec()`.
6. **Audio `240 ↔ 256` (`libSceAudioOut`) y Holds:** Ring lock-free de `4096` frames adaptando granos de `256` muestras (`48 kHz`) a callbacks de `240` muestras (y holds de disco `~60 ms` para streaming estilo N64/Switch 1 sin underruns).
7. **Saves por Usuario PS5:** Consultar `sceUserServiceGetInitialUser(&uid)` y aislar partidas en `<data_root>/saves/user_<uid_hex>/`.
8. **RADV Seguro:** `gpl = 0`, `replay_threads = 0`, `async_preempt = 0`, `astc_bc = 1`, `astc_bc1 = 1`, `vk_subgroup_pin = 1`, `subgroup = [64, 32, 32, 64]`.
9. **ABI y FreeBSD PS5:** `sizeof(wchar_t) == 2` (UTF-16LE), páginas hardware de **`16 KiB` (`16384` B)**, usar `sigsetjmp`/`siglongjmp` (no `__builtin_setjmp`), `uc->uc_mcontext.mc_rip` en señales, `sa.sin_len = sizeof(sa)` en sockets, `lstat() → stat()` en sandbox y PIE load base **`0x400000`** para simbolizar RIPs con `llvm-addr2line`.

---

## 3. Reglas Específicas para Motores Grandes (Switch 2 / UE5 / `SwitchRecomp`)

| Regla | Por Qué Importa en PS5 Fat/Slim |
|---|---|
| **`CODE_BASE = 0x40000000` (`1 GiB`)** | El binario PIE de PS5 carga en `0x400000`. Si el `.text` recompilado excede `124 MiB` (ej. UE5 `118 MiB`), choca con `AS_BASE = 0x08000000`. Mover `CODE_BASE` a `0x40000000` deja `1,020 MiB` libres. |
| **`flexibleMemorySize = 1 GiB` (`1073741824`)** | En FW `13.59`, `PT_LOAD` (`eboot.bin` `.text+.rodata+.data+.bss+.rela.dyn`) consume `FMEM`. Elevar `kernel.flexibleMemorySize` a `1073741824` en `param.json` evita panics silenciosos antes de `main()`. |
| **`-Oz -fno-unwind-tables` + Offload de Tablas** | Compilar `code_*.c` con `-Oz -fno-asynchronous-unwind-tables -fno-unwind-tables` (`-28.1%` tamaño) y mover tablas enormes `.bss`/`.rodata` (`ENT_ADDR`/`ENT_FN`) a carga dinámica en DMEM ahorra `85+ MiB` de FMEM. |
| **Reserva VA `<= 16 GiB` (Mapa FW `13.59` en 3 Ventanas)** | `sceKernelReserveVirtualRange` rechaza reservas contiguas `> 16 GiB` (`0x80ff0101`). En runtime identity-mapped dividir en `W1 [1,2)G`, `W2 [64,80)G` (heap Switch 2) y `W3 [144,256)G`, evitando zonas OS/RADV `[2,64)G` y `[80,144)G`. |
| **Packs Indexados (`TKSPACK1` / `NXSPACK1`)** | Subir 45,000 archivos sueltos por FTP tarda >15 min. Empaquetar siempre caches de shaders en un contenedor binario indexado (`pread()` O(log N)). |
| **Compuerta Smoke de `~20 MiB`** | Para cualquier `TITLE_ID` nuevo o juego pesado, validar primero un binario smoke (`smoke/ps5_smoke.c` o stub mínimo de runtime) para confirmar FMEM, VA y logs en `< 10 s`. |

---

## 4. Arnés Autónomo FTP + Orbit Play + ShadowMount+ + Arte 4K BC7

1. **Despliegue Diferencial, Save-Safe y Orden `shadowmount`:**
   - **Nunca** subir `sce_sys/param.json` antes de `eboot.bin`: `shadowmount` agota reintentos `(2/2)` y devuelve `409 game_failed`.
   - Subir `eboot.bin` → `<slug>_data_root.txt` → `ini` / `shaders` / `romfs` → y al final `sce_sys/param.json`.
   - Para resetear reintentos `(2/2)` o remontar sin reiniciar la consola: HTTP **`http://<PS5_IP>:10101/api/v1`** (`POST /scan {"reset_attempts":true}`, `POST /games/mount`).
2. **IPC Atómico por FTP:** Toda escritura de `exit.flag`, `snap.flag` o `cmd_input.txt` debe subirse como `.<archivo>.tmp` y renombrarse atómicamente con `RNFR`/`RNTO` (`scripts/ps5_test_harness.py` ya lo garantiza).
3. **Protocolo Orbit Play (`:34179`, 4 Pasos):** Usar siempre `tok["key"]` (trust key persistente, nunca el token efímero) con cabeceras `X-Orbit-Play-Client: 1` y `Authorization: Bearer <key>`, cuerpo vacío `b""`, e inmediatamente llamar `POST /v1/session/end` tras `launch` para evitar `409 busy`.
4. **Caché de Shaders 0-Miss Offline:** Pre-traducir semillas en PC con `docs/ps5_vk_caps.json` → `shader-cache.pack`; completar variantes dinámicas en dev vía bridge TCP (`<data_root>/<xlate_bin>`); validar con el bridge borrado que `grep -c "translation failed\|translator unavailable" port.log` sea **0**.
5. **Portada 4K en Menú PS5 (`sce_sys/`):**
   - Formato exacto aceptado por ShellUI: `icon0.png` (`512×512`) + `pic0.dds` y `pic1.dds` en **`3840×2160` `DX10` `BC7_UNORM` (`8,294,548` bytes)** generados automáticamente por `builder/bc7_dds.py`.
   - Auto-encuadre limpio en Builder CLI/GUI (sin sliders frágiles de `Fit Mode` / `Zoom` / `Scale`).

---

## 5. Flujo de Trabajo Estándar Para Todo Port Nuevo

```text
1. Preflight Audit:    python3 scripts/preflight_audit.py /ruta/al/juego
2. Inicializar Port:   python3 scripts/init_new_port.py --slug <slug> --title "<Título>" --title-id PPSA99XXX --out ../<slug>-ps5-recomp --git-init
3. Compilar Smoke:     python3 scripts/build_smoke_ps5.py   (verificar FMEM, caps RADV, UMA_ZERO_COPY_OK)
4. Shaders Offline:    python3 scripts/prepare_ps5_shaders.py --game-dir <juego> --pack
5. Compilar & Probar:  python3 scripts/build_port_ps5.py --game-dir <juego> --mode vulkan --storage /mnt/ext1 --out-dir /ruta/Out-PS5
6. Despliegue/Tests:   python3 scripts/ps5_test_harness.py --host <PS5_IP> --data-root /mnt/ext1/<slug>-ps5 --exit --shadowmount-remount --launch PPSA99XXX --wake --snap snap.png
7. Gate Pre-Push:      pytest -q + grep cero secretos/copyright + ps5-native-tool self --inspect (valid) + git push
```

---

## 6. Matriz de Optimizaciones Avanzadas PS5 (Ref: `elmonomalvad0/PortWorld-PS5`)

Técnicas analizadas de <https://github.com/elmonomalvad0/PortWorld-PS5> (*Mario Kart World* PS5) y validadas en consola real contra *Orbitals* (`SwitchRecomp` UE5). **Perfilar siempre en PS5 antes de activarlas** — cada una tiene condiciones claras de aplicación:

| Técnica | Cuándo Aplicar | Cuándo NO Aplicar | Template / Referencia |
|---|---|---|---|
| **Reloj TSC (`sceKernelReadTsc` / `rdtsc` calibrado)** | **Siempre** para `plat_now_ns()`, `QueryPerformanceCounter()` y `plat_ns()`. En PS5 `clock_gettime(CLOCK_MONOTONIC)` cuesta ~20.3 µs por llamada frente a ~11.8 ns en `sceKernelReadTsc()`. | **No** reemplazar `clock_gettime(CLOCK_MONOTONIC)` dentro de `pthread_cond_timedwait` (`pc_wait`) por TSC sin resincronización: un leve drift empeoró gameplay 2P en *Orbitals* (`-1.0 fps` en `v54b`). | Integrado en `ps5/port_platform_ps5.c` (`plat_now_ns`). Ref: `PortWorld-PS5/port/runtime/platform/ps5_sync.c`. |
| **Soft Write-Watch (`WW_MARK` por tabla de bytes en `cpu.h`)** | Juegos con streaming continuo de terreno/texturas escritas por CPU donde `sceKernelMprotect` + `SIGSEGV` supera >5 ms/frame (`PortWorld-PS5`: `17 → ~45 fps`). | Motores tipo UE5 donde `nvn_dirty` solo dispara `1–3` faults/frame (`0.14–0.28 ms/frame` medidos en *Orbitals* `v52`): instrumentar cada store recompilado infla `.text` y frena el CPU guest. | Ref: `PortWorld-PS5/port/runtime/cpu/cpu.h` + `ps5_mem.c` (`ps5_write_watch = 1`). |
| **RW-Lock `_umtx_op` 32-bit + Spin (`LK_SPINS=64`)** | Replay multi-hilo o alta contención de múltiples lectores/escritores concurrentes (ej. `PW_REPLAY_PAR` a 6 hilos en `PortWorld-PS5`). | Replay Vulkan single-thread con baja contención en `SRWLOCK` (*Orbitals* `v53`: `20.5–21.0 fps`, sin mejora frente a `pthread_mutex_t` y leve jitter en cinemática). | Integrado en `ps5/port_platform_ps5.c` (`PlatMutex`/`PlatCond` con contador de waiters). Ref: `PortWorld-PS5/port/runtime/platform/ps5_sync.c`. |
| **Grabación Paralela de Command Buffers (`PW_REPLAY_PAR` + `vk_rec.c`)** | Títulos limitados por `vk_replay` en un solo hilo (`>15 ms` grabando submits grandes de 2,500+ draws; `PortWorld-PS5`: `47 → ~57 fps`). | Títulos limitados por CPU guest single-thread donde la GPU va holgada (`5.5 ms` en *Orbitals* 2P) y acortar el replay no sube los FPS. | Ref: `PortWorld-PS5/port/runtime/gfx/vk/exec/vk_exec_par.c` + `vk_rec.c`. |
| **Parches RADV de Memoria Directa / Sparse** | Juegos con >10 GiB de texturas sparse que agotan los ~17k mapeos / ~32 GiB mapeados de PS5, o sesiones >15 min con fragmentación de memoria directa (`RADV_PS5_UNIT_BACKING=1`). | Juegos con `sparse_images = 0` o pools pequeños/estáticos sin fallos de asignación contigua. | Incluidos en `ps5/patches/` (ver `ps5/patches/README.md`). Ref: `PortWorld-PS5/ps5/patches/`. |
| **Niveles de Optimización (`-Os` base + Top ~16 `-O3`)** | Recompilaciones grandes C++/UE5 en PS5 Zen 2 (`32 KiB` L1i, `512 KiB` L2): base **`-Os`** + top ~16 `-O3 -mavx2` (`608.3 MiB`, `fmem_free=168 MiB`) logró **`20.85 fps`** en *Orbitals* 2P — superando a `-O1` (`650.5 MiB`, `19.88 fps`), `-Oz` (`519.5 MiB`, `19.63 fps`) y `-O2` + 49 `-O3` (`649.9 MiB`, `19.35 fps`). En títulos más pequeños puede probarse `-O1` (`PortWorld-PS5` `PW_GEN_OPT="-O1"`). | **No** promover 40+ chunks a `-O3` con *loop rotation* ni usar `-Oz`/`-O2` por defecto: `-O1` y `-O2` inflan `.text` `+42 MiB` y saturan L1i/L2 de Zen 2 (`-1.0` a `-1.5 fps`), mientras `-Oz` sacrifica demasiada velocidad (`-1.2 fps`). | Ref: `PortWorld-PS5/port/tools/build/build.py` (`PW_GEN_OPT="-O1"`) y *Orbitals* `v45/v56/v57/v58`. |
| **SMT-Off / 1 Hilo por Núcleo Físico (`0x1555`)** | Juegos con pocos hilos activos (`<= 6` hilos simultáneos) donde la contención SMT afecta L1i/L1d de Zen 2 (cinemática de *Orbitals* subió a `29.75 fps`, `p95=38.52 ms`). **Detalle CPUID PS5:** `0x8000001e` `EBX[7:0]` devuelve `15,14,...,3` sobre `0x1fff` (13 hilos lógicos), por lo que `EBX & 0xff` cree ver 13 núcleos y debe agruparse por pares SMT (`allowed & 0x1555` = 7 núcleos físicos). | **No** aplicar globalmente en juegos UE5 / split-screen con `> 7` hilos activos simultáneos: en *Orbitals* 2P (9+ hilos guest + replay Vulkan + audio) restringir a 7 hilos empeoró **`-1.8 fps`** (`20.76 -> 18.96 fps`) y sumó `+1,054` underruns de audio. | Ref: `PortWorld-PS5/port/runtime/platform/ps5.c` (`PW_ONE_PER_CORE`) y *Orbitals* `v60/v61`. |
| **Umbral `sysmix` Modo 2 y Reloj de Saves 17.0+ (Switch 2)** | **Siempre** en títulos Switch 2 (`SwitchRecomp`): (1) señalar `data_ev` en `notify_mode == 2` solo cuando los frames **libres** sean `>= notify_frames` (`notify_frames <= cap - 1 - filled`; reduce wakeups de Wwise de `200 → 28/s` y baja el pico de cola de `24.6 → 16 ms`); (2) usar entradas `ContinuousAdjustmentTimePoint` de `0x38` bytes con `clock_source_id` en `+0x28` para evitar fechas `01/01/1970` en los saves. | Nunca invertir la condición de modo 2 (`filled <= notify_frames`), y mantener siempre el despertar inmediato ante underrun (`got < SWR_AUDIO_FRAMES`). | Ref: `OrbitalsPCRecomp` PR #44 y PR #46 (`2fff13e5`); integrado en `orbitals-ps5-recomp` (`6a11125`). |
| **Bitcast a Render Targets Enteros (`vkspv_int_outputs`) y `-DNDEBUG`** | **Siempre** en ports NVN Vulkan (`SwitchRecomp`): (1) reescribir salidas float de fragment shaders que escriben a targets enteros (ej. `R8UI` en lighting channels de UE5) con `OpBitcast` en SPIR-V para evitar comportamiento indefinido en RADV; (2) compilar NVN/runtime con `-DNDEBUG` y `NXRT_VK_VALIDATION=0` por defecto para evitar overhead de capas de validación y `assert()`. | Solo convertir salidas `VKS_CT_FLOAT` cuando el attachment activo sea entero (`fmt_int_kind(cf[i]) != 0`). Dejar `NXRT_VK_VALIDATION` opt-in por variable de entorno para depuración. | Ref: `OrbitalsPCRecomp` #47 (`3608d075`) y #45 (`bb638ec8`); validado en PS5 RADV (`v62_pr47_ndebug`). |
| **Seqlock Lock-Free en `mem_query()` (`runtime/mem.c`)** | **Siempre** en juegos multi-hilo de `SwitchRecomp` (en especial UE5 / split-screen): reemplazar el mutex global exclusivo `pm_lock(&g_memlock)` de `mem_query()` por un **seqlock lock-free** sobre un arreglo estático fijo `MemBlock blk[16384]` (los escritores envuelven sus cambios con `g_mem_seq` bajo `g_memlock`). En *Orbitals* PS5 2P 1080p nativo, la contención en `g_memlock` consumía **64.9% de los 4 hilos más calientes**; al quitarla, gameplay 2P saltó de **`19.9 → 30.00 fps` clavados (`+50.5%`, `60 FG2X`)**, cinemática 3D quedó fija en **`30.00 fps` (`max 34.8 ms`)** y los underruns de audio bajaron **9× (`6,792 → 516–792`)**. | Nunca usar `blk` con `realloc()` dinámico junto a lectores lock-free (usar siempre arreglo estático de capacidad fija para evitar dereferencias a memoria liberada). Mantener `g_memlock` en escritores (`mem_map`/`mem_unmap`/`mem_set_state`/`mem_set_attr`/`mem_heap_set`). | Validado en PS5 en `orbitals-ps5-recomp` (`v65_rip_prof` → `v66_mem_seqlock`). |
| **Hints AOT de Ejecución (`<Title>.hints` → Eliminar `swr_interp`)** | **Siempre** tras una primera sesión real en PS5: extraer `<Title>.hints` generado por el runtime (destinos de llamadas indirectas/vtable que caen a `swr_interp`), guardarlo en `ps5/` y pasarlo a `switchrecomp.py` al generar C (¡recordar subir también el nuevo `ent_table.bin`!). En *Orbitals* PS5 2P 1080p nativo, inyectar **28,175 hints** (`+200,199` entries) eliminó `swr_interp` (`13%` de `tid=82`), clavó 2P en **`30.00 / 30.00 / 30.00 fps` (`p95=34.63 ms`, `max=37.33 ms`, cero caídas)** y bajó los underruns en 2P estable a **~0 (`+3` en 15s, 48 kHz exactos)**. | Verificar el margen de `fmem_free` (`+28k` hints sumaron `+32 MiB` a `eboot.bin`: `608.3 → 640.3 MiB`, `fmem_free = 137 MiB` aún holgado). Mantener siempre `ent_table.bin` sincronizado con el conteo de entradas de `eboot.bin`. | Validado en PS5 en `orbitals-ps5-recomp` (`v67_aot_hints`). |

---

## 7. Estándar UX del Builder AppImage (Todos los Futuros Ports PS5)

Todo port de PS5 creado a partir de este template **debe** incluir un Builder AppImage de escritorio (`builder/gui.py` + `scripts/make_appimage.py`) con estas características obligatorias — **adaptando siempre el diseño visual, paleta de colores y emblema a la estética/HUD propio de cada juego**:

1. **Modal inicial de conexión a PS5 (`PS5ConnectDialog`):** Se abre automáticamente al iniciar (con `Seguir sin conexión` + `Conectar ahora` vía `ftpsrv`). Al conectar, detecta los almacenamientos disponibles (**SSD Interno `/data`**, **M.2 NVMe `/mnt/ext1`**, **USB `/mnt/usb0..2`**) y permite elegir el disco destino (`Usar disco seleccionado`).
2. **Sidebar izquierdo con botones de PlayStation + selector de idioma (`Español (ES)` / `English (EN)`):**
   - `△` **1. Build y Shaders:** Origen del juego (`.nsp` / `.nup` desencriptado o carpeta extraída; omitir `.xci` y `prod.keys` cuando el juego se use desencriptado), **Carpeta de Salida** única (bundle + `ent_table.bin` + pre-traducción de caché de shaders antes de subir al PS5) y presets PS5.
   - `□` **2. Layout y Arte PS5:** Selector de Cover / Icono / Logo (archivo local o URL) con **ajuste automático a medidas exactas de PS5 (`icon0.png` `512×512` + `pic0/pic1.dds` `4K BC7`, sin sliders de márgenes ni zoom)** + vista en árbol de la **Estructura Exacta en PS5** sincronizada con el disco seleccionado.
   - *(Pestaña `○` de Mods solo si el título usa mods; omitir si no aplica.)*
   - `✕` **3. Deploy a PS5:** Conexión a consola, selector de disco detectado, checkboxes seguros (`caché de shaders`, `.ini`, `romfs` solo primera instalación) y protección estricta de `saves/`.
3. **Consola de log fija + barra inferior de acciones:** Log en vivo + `Verificar Kit`, `Solo Subir FTP`, `Compilar PS5` y `Compilar + Subir a PS5`.
4. **Identidad visual propia por juego:** Nunca reciclar los colores de otro juego — diseñar la paleta QSS, gradientes, bordes y emblema según el HUD del propio título (ej. *Orbitals* usa cristal índigo cósmico `#091421`→`#0e2236`, cerúleo `#4ca8ff`/`#76c8ff`, marfil `#f4e6d8`, ámbar `#f3b86c` y estrella carmesí de 4 puntas `#e82c22`).
5. **Cero contenido con copyright en el AppImage:** `make_appimage.py` debe rechazar estrictamente `.nsp`/`.xci`/`.nup`/`.keys`/`romfs`/`exefs`/`eboot.bin`/`ent_table.bin` y tokens heredados de otros ports.
6. **Upstream Autocontenido y `tools/nxshader/` Incluido:** Embeber el subset mínimo open-source de codegen/runtime (sin backends sin uso como `edenvk/`) en `third_party/upstream/` y dentro del AppImage para no depender de repos externos que puedan desaparecer. Este template ya incluye directamente **`tools/nxshader/`** para pre-traducción offline de shaders Switch/Switch 2 → SPIR-V (solo el PS5 SDK queda como descarga externa).
7. **Empaquetado All-in-One `.ffpkg` para ShadowMountPlus (`tools/ufs2tool/`):** Incluir `SvenGDK/UFS2Tool` (BSD-2-Clause, `tools/ufs2tool/UFS2Tool.dll`, ~600 KB) para empaquetar todo el título de solo lectura (`eboot.bin`, `sce_module/`, `sce_sys/`, `exefs/`, `romfs/`, `ent_table.bin`, pack de shaders pre-traducidos y plantilla `.ini`) en una sola imagen UFS2 (`<TITLE_ID>.ffpkg`) mediante `dotnet tools/ufs2tool/UFS2Tool.dll newfs -O 2 -b 65536 -f 65536 -m 0 -S 4096 -i 262144 -D <stage_dir> <TITLE_ID>.ffpkg` seguido de verificación obligatoria con `fsck_ufs -nf <TITLE_ID>.ffpkg` (NO usar `makefs` en títulos >4 GiB porque su layout de cylinder groups corrompe el inodo raíz 2). ShadowMountPlus monta el `.ffpkg` en solo lectura en `/app0`; todos los datos escribibles (`saves/`, `logs/`, `radv-shader-cache/`, `vk/`, `.ini` del usuario) se mantienen en `/data/<game-id>/`, sondeando `/app0` primero con fallback automático a `/data/<game-id>/` para mantener compatibilidad total con carpetas sueltas.
