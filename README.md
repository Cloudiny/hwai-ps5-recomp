# `hwai-ps5-recomp` (`PPSA99202`)

[![License: GPL-3.0-or-later](https://img.shields.io/badge/License-GPL--3.0--or--later-blue.svg)](LICENSE)
[![Target: PlayStation 5 (RADV NAVI21)](https://img.shields.io/badge/Target-PS5%20Fat%2FSlim%2FPro%20(RADV%20NAVI21)-00439C.svg)](docs/ps5_vk_caps.json)
[![Phase 0: Smoke FSELF Verified](https://img.shields.io/badge/Phase%200-Smoke%20FSELF%20Verified-22c55e.svg)](docs/FEASIBILITY_AND_PLAN.md)

> **ES:** Port nativo experimental mediante recompilación estática (AArch64→C + Vulkan 1.3/1.4 `RADV NAVI21`) de ***Hyrule Warriors: Age of Imprisonment*** (Nintendo Switch 2, Update `196608`) para **PlayStation 5 (Fat / Slim / Pro)**, construido sobre [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) y `ps5-switch-recomp-template`. **100% libre de archivos con derechos de autor** — debes aportar tu propia copia desencriptada legalmente obtenida.  
> **EN:** Experimental native static recompilation port (AArch64→C + Vulkan 1.3/1.4 `RADV NAVI21`) of ***Hyrule Warriors: Age of Imprisonment*** (Nintendo Switch 2, Update `196608`) for **PlayStation 5 (Fat / Slim / Pro)**, built on [`Alano6678/hwaoi-recomp`](https://github.com/Alano6678/hwaoi-recomp) and `ps5-switch-recomp-template`. **Zero copyrighted assets included** — supply your own legally obtained decrypted dump.

---

## Project Metadata

| Field | Value |
|---|---|
| **Title** | *Hyrule Warriors: Age of Imprisonment* |
| **PS5 Title ID** | `PPSA99202` |
| **Switch 2 Program ID** | `04003F40232DE000` (NCM Update `196608`) |
| **Architecture Scenario** | `monolithic_platform` (Scenario A — `runtime/platform/platform.h`, `Alano6678/hwaoi-recomp`) |
| **Memory & PIE Profile** | `CODE_BASE = 0x40000000`, `flexibleMemorySize = 1 GiB` (`1073741824`), `SHADOW=0` zero-copy UMA, 64 KiB lazy DMEM demand-commit |
| **Remote Storage Roots** | Multi-drive: `/mnt/ext1/hwai-ps5`, `/mnt/ext0/hwai-ps5`, `/mnt/usb0/hwai-ps5`, `/data/hwai-ps5` (+ ShadowMountPlus `.ffpkg`) |
| **License** | **`GPL-3.0-or-later`** ([LICENSE](LICENSE) · [CREDITS.md](CREDITS.md)) |

---

## Documentation

| Topic | Español | English |
|---|---|---|
| **Feasibility & Master Plan** | [docs/FEASIBILITY_AND_PLAN.es.md](docs/FEASIBILITY_AND_PLAN.es.md) | [docs/FEASIBILITY_AND_PLAN.md](docs/FEASIBILITY_AND_PLAN.md) |
| **Golden Rule Playbook** | [docs/GOLDEN_RULE.es.md](docs/GOLDEN_RULE.es.md) | [docs/GOLDEN_RULE.md](docs/GOLDEN_RULE.md) |
| **PS5 SDK Setup** | [docs/PS5_SDK_SETUP.md](docs/PS5_SDK_SETUP.md) | [docs/PS5_SDK_SETUP.md](docs/PS5_SDK_SETUP.md) |
| **PS5 RADV Vulkan Caps** | [docs/ps5_vk_caps.json](docs/ps5_vk_caps.json) | [docs/ps5_vk_caps.json](docs/ps5_vk_caps.json) |

---

## Quickstart (Phase 0)

```bash
# 1. Stage local PS5 SDK
python3 scripts/setup_ps5_sdk.py --sdk-src /path/to/ps5-kit

# 2. Run host unit & hygiene tests
QT_QPA_PLATFORM=offscreen python3 -m pytest -q

# 3. Build & verify Phase 0 PS5 Smoke FSELF (PPSA99202)
python3 scripts/build_smoke_ps5.py

# 4. Run viability preflight audit on your decrypted dump
python3 scripts/preflight_audit.py /path/to/hwai_dump
```

---

## Legal & Hygiene Notice

This repository contains strictly adaptation source code, build tooling, and technical documentation licensed under **`GPL-3.0-or-later`**. **Zero copyrighted game files (`exefs/`, `romfs/`, `.nup`, `.nsp`, `.xci`), encryption keys (`prod.keys`, `title.keys`), pre-compiled game shaders, `eboot.bin` binaries, or copyrighted artwork** are stored in this repository or its releases.
