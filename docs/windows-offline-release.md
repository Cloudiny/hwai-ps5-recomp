# Windows Desktop Builder & Offline WSL2 Release Guide (`PS5HwaiBuilder`)

This guide explains how to package a portable Windows x64 Desktop Builder (`.zip` + `.sha256`) from scratch for **Hyrule Warriors: Age of Imprisonment** (`hwai-ps5-recomp`, `PPSA99202`).

All branding (`APP_NAME`, `APP_TITLE`, `PORT_SLUG`, `__version__`, `github_repo`) is loaded automatically from `port_config.json` and `builder/__init__.py`.

---

## Option A — Standard Windows x64 ZIP (can be built on Linux or Windows)

Builds a self-contained portable Windows GUI archive (`PS5HwaiBuilder-v0.3.0-windows-x64.zip` + `.sha256`) containing CPython 3.14 embeddable, PyQt6, Pillow, a branded `distlib` GUI `.exe`, and the clean project source (no game files, keys, or Ubuntu rootfs).

1. Install packaging dependencies in a clean Python 3.10+ environment:
   ```bash
   python3 -m venv /tmp/winbuilder-venv
   /tmp/winbuilder-venv/bin/pip install lief==0.17.6 pillow
   ```
2. Run the packager from the repository root:
   ```bash
   /tmp/winbuilder-venv/bin/python scripts/make_windows_builder.py
   ```
3. Outputs:
   - `out/PS5HwaiBuilder-v0.3.0-windows-x64.zip`
   - `out/PS5HwaiBuilder-v0.3.0-windows-x64.zip.sha256`

*(Running on Windows also writes full Win32 `VS_VERSION_INFO` metadata into `PS5HwaiBuilder.exe`.)*

---

## Option B — Self-Contained Windows Offline ZIP with Private WSL2 + `ps5-kit-v1` (Windows x64 host)

Builds an all-in-one Windows archive that embeds a clean Ubuntu 24.04 WSL2 rootfs (with `gcc`/`g++`, `clang`/`lld`, `ninja-build`, `.NET 10 SDK`, `glslang-tools`, `spirv-tools`, `zstd`, `backports_zstd`, and pinned Khronos Vulkan Headers `v1.4.321`) plus the verified open-source `ps5-kit-v1.tar.zst` SDK.

### Step 1 — Prepare the private WSL2 factory image (Windows x64 with WSL2 + Python 3.13+)

```powershell
py scripts/prepare_private_wsl_image.py --out Z:\ps5-wsl-image --work Z:\ps5-wsl-factory
```

- Creates an isolated factory distro `PS5HwaiBuilder-Factory-v1` from the official Ubuntu 24.04 WSL image (verified against Ubuntu's `SHA256SUMS`).
- Never touches, modifies, or exports personal Ubuntu, Docker, or Podman distributions.
- Exports `wsl-rootfs.tar`, `wsl-rootfs.tar.sha256`, and `wsl-rootfs-packages.txt` into `--out`.

### Step 2 — Package the Windows Offline ZIP

```powershell
python scripts/make_windows_builder.py `
  --rootfs Z:\ps5-wsl-image\wsl-rootfs.tar `
  --rootfs-sha256 Z:\ps5-wsl-image\wsl-rootfs.tar.sha256 `
  --package-manifest Z:\ps5-wsl-image\wsl-rootfs-packages.txt `
  --sdk-archive Z:\downloads\ps5-kit-v1.tar.zst `
  --out Z:\releases\PS5HwaiBuilder-v0.3.0-windows-x64-offline.zip
```

*(If `--sdk-archive` is omitted, `make_windows_builder.py` downloads `ps5-kit-v1.tar.zst` from `Cloudiny/hwai-ps5-recomp`'s `ps5-kit-v1` release and verifies its SHA-256 automatically.)*

---

## Redistribution & Release Checklist

- Verify `ps5-kit-v1.tar.zst` matches SHA-256 `57f1c2a98b915eae28435387452bb91979a6b14847ffc9cc42a94903a4596081` and is hosted under `Cloudiny/hwai-ps5-recomp`'s own `ps5-kit-v1` release tag (`--latest=false`).
- Preserve `RUNTIME-NOTICES.txt`, `distlib-LICENSE.txt`, `LICENSE`, and `wsl-rootfs-packages.txt`.
- Never bundle copyrighted game dumps, `prod.keys`, `eboot.bin`, or generated shaders.
- Upload the `.zip` and `.zip.sha256` to both GitHub and Gitea releases.
