# hwai-ps5-recomp — Bilingual ES/EN PyQt6 GUI for PS5HwaiBuilder (Zonai Obsidian/Jade/Gold theme).
# SPDX-License-Identifier: GPL-3.0-or-later
"""Desktop GUI (PS5HwaiBuilderWindow) following the universal 3-page PS5 Builder architecture."""

from __future__ import annotations

import argparse
import json
import os
import sys
import tempfile
import urllib.request
from collections.abc import Callable
from pathlib import Path
from typing import Any

from builder import (
    APP_NAME,
    APP_TITLE,
    DATA_SLUG,
    ENV_PREFIX,
    INI_NAME,
    PORT_SLUG,
    PROJECT_ROOT,
    TITLE_ID,
    __version__,
    wsl_backend,
)
from builder.artwork import ArtworkOptions, generate_port_artwork
from builder.bc7_dds import generate_ps5_home_dds
from builder.build_cancel import BuildCancelled, CancelRequest
from builder.bundled_sdk import ARCHIVE as SDK_ARCHIVE, _looks_like_sdk, resolve_bundled_sdk
from builder.cli import (
    collect_readiness,
    default_shaders_dir,
    default_title_dir,
    format_check_report,
    resolve_upstream_root,
    run_build_pipeline,
)
from builder.ffpkg import build_ffpkg
from builder.ftp_deploy import (
    STORAGE_LABELS,
    deploy_ffpkg,
    deploy_full_title,
    discover_ps5_storages,
    normalize_storage_root,
    storage_paths,
)
from builder.game_source import resolve_game_source
from builder.progress_detail import detail_from_message

# Decrypted-only extensions allowed in the Builder GUI (no .xci, no prod.keys)
DECRYPTED_FILE_FILTER = "Decrypted Game (*.nup *.nx *.zip *.7z *.tar *.tar.gz *.tgz *.tar.xz)"
FORBIDDEN_ENCRYPTED_EXTS = (".xci", ".nsp")

# Zonai Obsidian / Sacred Jade / Relic Gold palette (exact match to ps5/hwai_menu_ps5.cpp)
THEME_QSS = """
QMainWindow, QDialog {
    background-color: #0b1110;
    color: #f3ede0;
    font-family: "Inter", "Noto Sans", "Segoe UI", sans-serif;
    font-size: 13px;
}
QWidget#Sidebar {
    background-color: #080d0c;
    border-right: 1px solid #233d35;
}
QFrame#BrandHeader { background: transparent; }
QLabel#BrandTitle {
    color: #f6de92;
    font-family: "Cinzel", "Georgia", "DejaVu Serif", serif;
    font-size: 17px;
    font-weight: 800;
    letter-spacing: 1.1px;
}
QLabel#BrandSub {
    color: #3cd6a0;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 0.7px;
}
QFrame#LangPill {
    background-color: #111a18;
    border: 1px solid #2b473e;
    border-radius: 8px;
}
QPushButton#LangBtn {
    background: transparent;
    color: #9cb0a7;
    border: none;
    border-radius: 6px;
    padding: 6px 10px;
    font-weight: 700;
    font-size: 12px;
}
QPushButton#LangBtn[active="true"] {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1c7859, stop:1 #3cd6a0);
    color: #080d0c;
}
QPushButton#NavCard {
    background-color: transparent;
    border: 1px solid transparent;
    border-radius: 10px;
    text-align: left;
    padding: 11px 12px;
    color: #9cb0a7;
    font-weight: 600;
}
QPushButton#NavCard:hover {
    background-color: #12211d;
    border: 1px solid #2b473e;
    color: #f3ede0;
}
QPushButton#NavCard[active="true"] {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1c5643, stop:1 #123328);
    border: 1px solid #e2be62;
    border-left: 3px solid #3cd6a0;
    color: #f6de92;
}
QFrame#StatusCard {
    background-color: #111a18;
    border: 1px solid #2b473e;
    border-radius: 10px;
}
QLabel#Eyebrow {
    color: #e2be62;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 1.1px;
    text-transform: uppercase;
}
QLabel#PageTitle {
    color: #f6de92;
    font-family: "Cinzel", "Georgia", "DejaVu Serif", serif;
    font-size: 22px;
    font-weight: 800;
}
QLabel#PageDesc {
    color: #9cb0a7;
    font-size: 12px;
}
QFrame#Card {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #13211e, stop:1 #0f1816);
    border: 1px solid #2b473e;
    border-radius: 12px;
}
QFrame#ModalFrame {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #142822, stop:1 #0b1110);
    border: 2px solid #e2be62;
    border-radius: 14px;
}
QLabel#CardTitle {
    color: #f6de92;
    font-size: 15px;
    font-weight: 700;
}
QLabel#CardHint {
    color: #9cb0a7;
    font-size: 12px;
}
QLabel#FieldLabel {
    color: #dbe6df;
    font-size: 12px;
    font-weight: 600;
}
QLineEdit, QComboBox, QSpinBox {
    background-color: #080d0c;
    color: #f3ede0;
    border: 1px solid #2e4c42;
    border-radius: 8px;
    padding: 7px 10px;
    selection-background-color: #249872;
    selection-color: #ffffff;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus {
    border: 1px solid #e2be62;
}
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView {
    background-color: #111a18;
    color: #f3ede0;
    border: 1px solid #e2be62;
    selection-background-color: #1c5643;
    selection-color: #f6de92;
}
QCheckBox {
    color: #dbe6df;
    spacing: 8px;
    font-weight: 500;
}
QCheckBox::indicator {
    width: 17px;
    height: 17px;
    border-radius: 4px;
    border: 1px solid #3c695a;
    background-color: #080d0c;
}
QCheckBox::indicator:checked {
    background-color: #249872;
    border: 1px solid #f6de92;
}
QPushButton {
    background-color: #162622;
    color: #f3ede0;
    border: 1px solid #35594d;
    border-radius: 8px;
    padding: 8px 14px;
    font-weight: 700;
}
QPushButton:hover {
    background-color: #1e3a31;
    border-color: #e2be62;
    color: #f6de92;
}
QPushButton:disabled {
    color: #5f756c;
    background-color: #0f1715;
    border-color: #1e2e29;
}
QPushButton#PrimaryBtn {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #269c75, stop:0.55 #1c7859, stop:1 #145942);
    border: 1px solid #e2be62;
    color: #ffffff;
    font-weight: 800;
    padding: 9px 18px;
}
QPushButton#PrimaryBtn:hover {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #32b88b, stop:0.55 #249872, stop:1 #197053);
    border: 1px solid #f6de92;
}
QProgressBar#BuildProgress {
    background-color: #080d0c;
    border: 1px solid #2b473e;
    border-radius: 8px;
    color: #f6de92;
    text-align: center;
    font-weight: 700;
    font-size: 11.5px;
    min-height: 22px;
    max-height: 22px;
}
QProgressBar#BuildProgress::chunk {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1c7859, stop:0.6 #3cd6a0, stop:1 #e2be62);
    border-radius: 7px;
}
QPlainTextEdit#LogBox {
    background-color: #060a09;
    color: #d6e4dd;
    border: 1px solid #233d35;
    border-radius: 10px;
    font-family: "JetBrains Mono", "Fira Code", "DejaVu Sans Mono", monospace;
    font-size: 11.5px;
    padding: 8px;
}
QPlainTextEdit#TreeBox {
    background-color: #060a09;
    color: #f3ede0;
    border: 1px solid #2b473e;
    border-radius: 10px;
    font-family: "JetBrains Mono", "Fira Code", "DejaVu Sans Mono", monospace;
    font-size: 11.5px;
    padding: 10px;
}
QScrollArea { border: none; background: transparent; }
"""

PORT_STYLESHEET = THEME_QSS

UI_STRINGS: dict[str, dict[str, str]] = {
    "en": {
        "window_title": f"{APP_TITLE} — {APP_NAME} ({TITLE_ID} · v{__version__})",
        "brand_title": "HWAI PS5",
        "brand_sub": f"{TITLE_ID} · ZONAI",
        "nav_1_title": "1. Build & Shaders",
        "nav_1_sub": "Decrypted dump & offline shaders",
        "nav_2_title": "2. PS5 Layout & Art",
        "nav_2_sub": "Folder tree & cover / logo art",
        "nav_3_title": "3. Deploy to PS5",
        "nav_3_sub": "Storage picker & save-safe FTP",
        "status_ready": "Ready to build",
        "btn_connect_sidebar": "Connect to PS5",
        "btn_connected_sidebar": "Connected",
        "btn_reconnect_page": "Reconnect",
        # Modal
        "modal_title": "Connect to your PS5",
        "modal_eyebrow": "PLAYSTATION 5 · FTPSRV",
        "modal_heading": "Connect to your PS5",
        "modal_desc": "Start ftpsrv on your PS5 to detect M.2 NVMe, Internal SSD, or USB storage and deploy directly.",
        "ip_label": "PS5 Local IP",
        "port_label": "FTP Port",
        "storage_detected_label": "Storage detected — choose where to install game and saves:",
        "btn_offline": "Continue Offline",
        "btn_connect_now": "Connect Now",
        "btn_use_storage": "Use selected storage",
        "modal_connecting": "Connecting to PS5 ftpsrv...",
        "modal_connected": "PS5 connected ({n} storage drive(s) detected).",
        "modal_failed": "Connection failed: {err}",
        # Page 1: Build & Shaders
        "p1_eyebrow": "NATIVE RECOMPILATION · PLAYSTATION 5",
        "p1_title": "Build & Offline Shader Pack",
        "p1_desc": "Builds signed eboot.bin (-Os Zen 2 + 16 KiB hardware write-watch + Zonai PS5 HUD), romfs.bin, and offline TKSPACK1 shader cache from your decrypted Update 196608 dump.",
        "card_src_title": "Game Source (Decrypted Only)",
        "card_src_hint": "Pick your extracted exefs + romfs folder OR decrypted .nup / archive (no .xci/.nsp or prod.keys needed).",
        "lbl_game_input": "Decrypted Game (extracted folder / .nup / archive)",
        "ph_game_input": "Select extracted Update 196608 folder (exefs/ + romfs/) or decrypted archive",
        "btn_browse_file": "Archive...",
        "btn_browse_folder": "Folder...",
        "lbl_sdk": "PS5 Homebrew SDK (ps5-kit)",
        "ph_sdk": "Auto-detected (~/ps5-kit or bundled) — or click Browse...",
        "sdk_bundled": "[Bundled]",
        "sdk_ready": "[Ready]",
        "sdk_invalid": "[Missing kit.json / clang]",
        "lbl_output_dir": "Output Bundle Folder (eboot.bin + shader-cache.pack + .ffpkg)",
        "btn_browse": "Browse...",
        "card_preset_title": "PS5 Presets & All-in-One .ffpkg",
        "card_preset_hint": "Recommended: 1080p @ 60 Hz (native 60 FPS on PS5 Fat/Slim 12 GiB DMEM) + ShadowMountPlus .ffpkg.",
        "lbl_res": "Resolution",
        "lbl_fps": "FPS Target",
        "lbl_layout": "Controller Layout",
        "chk_pretranslate": "Include offline shader-cache.pack (TKSPACK1, 0-miss offline boot)",
        "chk_ffpkg": f"Package as All-in-One UFS2 .ffpkg for ShadowMountPlus ({TITLE_ID}.ffpkg — Recommended)",
        # Page 2: Layout & Art
        "p2_eyebrow": "VISUAL IDENTITY & FOLDER LAYOUT",
        "p2_title": "PS5 Layout & Cover Art",
        "p2_desc": "Add your own Cover and Logo images — automatically cropped and converted to exact PS5 specs (512x512 icon0.png + 4K BC7 pic0/pic1.dds).",
        "card_art_title": "Custom PS5 Cover & Logo Art (Required)",
        "card_art_hint": "Auto-sized to exact PS5 dimensions (zero bundled/foreign artwork, no manual sliders).",
        "lbl_cover_url": "Cover / Icon URL (optional PNG/JPG)",
        "btn_fetch_url": "Fetch Image",
        "lbl_cover_file": "Local Cover Image (required — PNG/JPG auto-fitted to 512x512 & 4K BC7)",
        "lbl_logo_file": "Local Logo Overlay (required — transparent PNG)",
        "btn_apply_art": "Apply PS5 Artwork",
        "card_tree_title": "Exact PS5 Folder Structure",
        "card_tree_hint": "Target layout for the selected PS5 storage drive (per-user saves isolated in saves/user_<uid>/).",
        # Page 3: Deploy
        "p3_eyebrow": "SAFE DEPLOYMENT · FTPSRV",
        "p3_title": "Deploy to PS5 (FTP)",
        "p3_desc": "Only writes inside {title_root} and {data_root}. Never touches other titles or saves/user_<uid>/.",
        "card_conn_title": "Console Connection & Storage",
        "card_conn_hint": "Start ftpsrv on your PS5, connect, and choose M.2 NVMe (/mnt/ext1 recommended), Internal SSD, or USB.",
        "lbl_storage": "PS5 Storage Target",
        "btn_connect_page": "Connect to PS5",
        "chk_dry_run": "Dry Run (no network)",
        "chk_force": "Force re-upload (ignore SIZE)",
        "deploy_auto_note": (
            f"Safe deploy uploads {TITLE_ID}.ffpkg (when .ffpkg is checked) or the loose PS5 bundle + {INI_NAME} + "
            "shader-cache.pack + romfs.bin (skipping unchanged files by SIZE). Per-user saves in saves/user_<uid>/ are strictly protected."
        ),
        # Bottom bar
        "btn_verify": "Verify Kit",
        "btn_ftp_only": "FTP Upload Only",
        "btn_cancel": "Cancel",
        "btn_cancelling": "Cancelling...",
        "btn_build": "Build PS5",
        "btn_build_deploy": "Build + Deploy to PS5",
        "log_ready": f"[{DATA_SLUG}] {APP_NAME} v{__version__} ready ({TITLE_ID}). Select your decrypted Update 196608 folder or connect your PS5.",
        "log_cancelling": "[cancel] Cancellation requested; waiting for active step to stop...",
        "log_cancelled": "[cancel] {msg}",
        "log_wsl_verify": f"[WSL2] Checking private {wsl_backend.DISTRO} environment...",
        "cancel_title": "Cancel Active Build",
        "cancel_prompt": "How would you like to stop the current build?",
        "cancel_keep": "Keep Reusable Progress",
        "cancel_discard": "Discard Partial Output",
        "cancel_continue": "Continue Building",
        "err_no_game": "Select a decrypted game folder (exefs/ + romfs/) or decrypted archive first.",
        "err_decrypted_only": "Encrypted .xci / .nsp files and prod.keys are not accepted. Provide a decrypted extracted folder (exefs/ + romfs/) or decrypted archive.",
        "err_no_ip": "Enter your PS5 Local IP first (or enable Dry Run).",
        "err_no_art": "Select a cover image (or fetch one from URL) first.",
        "err_need_cover_logo": "Both Cover and Logo images are required before building. Select both in tab '2. PS5 Layout & Art'.",
    },
    "es": {
        "window_title": f"{APP_TITLE} — {APP_NAME} ({TITLE_ID} · v{__version__})",
        "brand_title": "HWAI PS5",
        "brand_sub": f"{TITLE_ID} · ZONAI",
        "nav_1_title": "1. Build y Shaders",
        "nav_1_sub": "Carpeta desencriptada y shaders",
        "nav_2_title": "2. Layout y Arte PS5",
        "nav_2_sub": "Estructura y portada / logo",
        "nav_3_title": "3. Deploy a PS5",
        "nav_3_sub": "Selector de disco y FTP seguro",
        "status_ready": "Listo para compilar",
        "btn_connect_sidebar": "Conectar a PS5",
        "btn_connected_sidebar": "Conectado",
        "btn_reconnect_page": "Reconectar",
        # Modal
        "modal_title": "Conectar a tu PS5",
        "modal_eyebrow": "PLAYSTATION 5 · FTPSRV",
        "modal_heading": "Conectar a tu PS5",
        "modal_desc": "Inicia ftpsrv en tu PS5 para detectar M.2 NVMe, SSD Interno o USB e instalar directamente.",
        "ip_label": "IP Local de PS5",
        "port_label": "Puerto FTP",
        "storage_detected_label": "Almacenamiento detectado — elige dónde instalar juego y partidas:",
        "btn_offline": "Seguir sin conexión",
        "btn_connect_now": "Conectar ahora",
        "btn_use_storage": "Usar disco seleccionado",
        "modal_connecting": "Conectando con ftpsrv en PS5...",
        "modal_connected": "PS5 conectado ({n} unidad(es) detectada(s)).",
        "modal_failed": "Error al conectar: {err}",
        # Page 1: Build & Shaders
        "p1_eyebrow": "RECOMPILACIÓN NATIVA · PLAYSTATION 5",
        "p1_title": "Compilar y Empaquetar Shaders",
        "p1_desc": "Genera eboot.bin firmado (-Os Zen 2 + write-watch 16 KiB + HUD Zonai PS5), romfs.bin y caché offline TKSPACK1 desde tu volcado desencriptado Update 196608.",
        "card_src_title": "Origen del Juego (Solo Desencriptado)",
        "card_src_hint": "Elige tu carpeta ya extraída (exefs + romfs) O archivo .nup / comprimido desencriptado (sin .xci/.nsp ni prod.keys).",
        "lbl_game_input": "Juego desencriptado (carpeta extraída / .nup / comprimido)",
        "ph_game_input": "Selecciona carpeta Update 196608 (exefs/ + romfs/) o archivo desencriptado",
        "btn_browse_file": "Archivo...",
        "btn_browse_folder": "Carpeta...",
        "lbl_sdk": "SDK Homebrew PS5 (ps5-kit)",
        "ph_sdk": "Autodetectado (~/ps5-kit o incluido) — o pulsa Explorar...",
        "sdk_bundled": "[Incluido]",
        "sdk_ready": "[Listo]",
        "sdk_invalid": "[Falta kit.json / clang]",
        "lbl_output_dir": "Carpeta de Salida (eboot.bin + shader-cache.pack + .ffpkg)",
        "btn_browse": "Explorar...",
        "card_preset_title": "Ajustes PS5 y .ffpkg Todo-en-Uno",
        "card_preset_hint": "Recomendado: 1080p @ 60 Hz (60 FPS nativos en PS5 Fat/Slim 12 GiB DMEM) + .ffpkg ShadowMountPlus.",
        "lbl_res": "Resolución",
        "lbl_fps": "Límite de FPS",
        "lbl_layout": "Botones / Control",
        "chk_pretranslate": "Incluir shader-cache.pack offline (TKSPACK1, arranque 0-miss)",
        "chk_ffpkg": f"Empaquetar como .ffpkg UFS2 Todo-en-Uno para ShadowMountPlus ({TITLE_ID}.ffpkg — Recomendado)",
        # Page 2: Layout & Art
        "p2_eyebrow": "IDENTIDAD VISUAL Y ESTRUCTURA",
        "p2_title": "Layout PS5 y Arte de Portada",
        "p2_desc": "Agrega tu propia Portada y Logo — se recortan y convierten automáticamente a medidas exactas de PS5 (icon0.png 512x512 + pic0/pic1.dds 4K BC7).",
        "card_art_title": "Arte Personalizado PS5 (Portada y Logo Obligatorios)",
        "card_art_hint": "Ajuste automático a medidas exactas de PS5 (cero arte incluido/ajeno, sin controles manuales).",
        "lbl_cover_url": "URL de Portada / Ícono (PNG/JPG opcional)",
        "btn_fetch_url": "Descargar",
        "lbl_cover_file": "Portada Local (obligatoria — PNG/JPG autoajustada a 512x512 y 4K BC7)",
        "lbl_logo_file": "Logo Local (obligatorio — PNG transparente)",
        "btn_apply_art": "Aplicar Arte PS5",
        "card_tree_title": "Estructura Exacta de Carpetas en PS5",
        "card_tree_hint": "Distribución en el disco PS5 elegido (partidas aisladas por usuario en saves/user_<uid>/).",
        # Page 3: Deploy
        "p3_eyebrow": "DESPLIEGUE SEGURO · FTPSRV",
        "p3_title": "Desplegar en PS5 (FTP)",
        "p3_desc": "Solo escribe dentro de {title_root} y {data_root}. Nunca toca otros títulos ni saves/user_<uid>/.",
        "card_conn_title": "Conexión con Consola y Almacenamiento",
        "card_conn_hint": "Inicia ftpsrv en tu PS5, conecta y elige M.2 NVMe (/mnt/ext1 recomendado), SSD Interno o USB.",
        "lbl_storage": "Disco Destino PS5",
        "btn_connect_page": "Conectar a PS5",
        "chk_dry_run": "Simulación (sin red)",
        "chk_force": "Forzar re-subida (ignorar SIZE)",
        "deploy_auto_note": (
            f"El despliegue seguro sube {TITLE_ID}.ffpkg (si .ffpkg está activo) o el paquete PS5 + {INI_NAME} + "
            "shader-cache.pack + romfs.bin (omitiendo archivos iguales por SIZE). Las partidas por usuario en saves/user_<uid>/ están protegidas."
        ),
        # Bottom bar
        "btn_verify": "Verificar Kit",
        "btn_ftp_only": "Solo Subir FTP",
        "btn_cancel": "Cancelar",
        "btn_cancelling": "Cancelando...",
        "btn_build": "Compilar PS5",
        "btn_build_deploy": "Compilar + Subir a PS5",
        "log_ready": f"[{DATA_SLUG}] {APP_NAME} v{__version__} listo ({TITLE_ID}). Elige tu carpeta desencriptada Update 196608 o conecta tu PS5.",
        "log_cancelling": "[cancel] Cancelación solicitada; esperando a que termine el paso actual...",
        "log_cancelled": "[cancel] {msg}",
        "log_wsl_verify": f"[WSL2] Verificando entorno privado {wsl_backend.DISTRO}...",
        "cancel_title": "Cancelar Compilación Activa",
        "cancel_prompt": "¿Cómo deseas detener la compilación actual?",
        "cancel_keep": "Conservar Progreso Reutilizable",
        "cancel_discard": "Descartar Salida Parcial",
        "cancel_continue": "Seguir Compilando",
        "err_no_game": "Selecciona primero una carpeta desencriptada (exefs/ + romfs/) o archivo desencriptado.",
        "err_decrypted_only": "No se permiten archivos encriptados (.xci / .nsp) ni prod.keys. Usa una carpeta desencriptada (exefs/ + romfs/) o archivo desencriptado.",
        "err_no_ip": "Ingresa primero la IP local de tu PS5 (o activa Simulación).",
        "err_no_art": "Selecciona primero una imagen de portada (o descárgala desde URL).",
        "err_need_cover_logo": "Se requieren tanto la Portada como el Logo antes de compilar. Selecciónalos en '2. Layout y Arte PS5'.",
    },
}


def validate_decrypted_input(path_text: str) -> str | None:
    """Return error key ('err_no_game' or 'err_decrypted_only') if invalid, else None."""
    txt = path_text.strip()
    if not txt:
        return "err_no_game"
    p = Path(txt).expanduser()
    if p.suffix.lower() in FORBIDDEN_ENCRYPTED_EXTS:
        return "err_decrypted_only"
    if not p.exists():
        return "err_no_game"
    return None


def _prefs_path() -> Path:
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = Path(xdg) if xdg else (Path.home() / ".config")
    return base / APP_NAME / "prefs.json"


def _load_saved_lang(default: str = "en") -> str:
    try:
        data = json.loads(_prefs_path().read_text(encoding="utf-8"))
        val = str(data.get("lang", "")).strip().lower()
        if val in UI_STRINGS:
            return val
    except Exception:
        pass
    return default


def _save_lang(lang: str) -> None:
    if lang not in UI_STRINGS:
        return
    try:
        p = _prefs_path()
        p.parent.mkdir(parents=True, exist_ok=True)
        data: dict[str, Any] = {}
        if p.is_file():
            try:
                data = json.loads(p.read_text(encoding="utf-8"))
            except Exception:
                data = {}
        data["lang"] = lang
        p.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    except Exception:
        pass


def _build_qt_classes() -> Any:
    from PyQt6.QtCore import QPointF, QRectF, QSize, Qt, QThread, pyqtSignal  # noqa: PLC0415
    from PyQt6.QtGui import QColor, QIcon, QLinearGradient, QPainter, QPainterPath, QPen, QPixmap  # noqa: PLC0415
    from PyQt6.QtWidgets import (  # noqa: PLC0415
        QCheckBox,
        QComboBox,
        QDialog,
        QFileDialog,
        QFrame,
        QGridLayout,
        QHBoxLayout,
        QLabel,
        QLineEdit,
        QMainWindow,
        QMessageBox,
        QPlainTextEdit,
        QProgressBar,
        QPushButton,
        QScrollArea,
        QSpinBox,
        QStackedWidget,
        QVBoxLayout,
        QWidget,
    )

    class ZonaiCrestLogo(QWidget):
        """Zonai concentric gold seal + glowing sacred jade diamond (matches PS5 in-game HUD)."""

        def __init__(self, parent: QWidget | None = None) -> None:
            super().__init__(parent)
            self.setFixedSize(46, 46)

        def paintEvent(self, event: Any) -> None:  # noqa: N802
            del event
            painter = QPainter(self)
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            painter.setPen(QPen(QColor("#e2be62"), 2.0))
            painter.setBrush(QColor("#111a18"))
            painter.drawEllipse(QRectF(4, 4, 38, 38))
            painter.setPen(QPen(QColor("#9e8444"), 1.2))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawEllipse(QRectF(9, 9, 28, 28))
            grad = QLinearGradient(QPointF(15, 11), QPointF(31, 35))
            grad.setColorAt(0.0, QColor("#3cd6a0"))
            grad.setColorAt(1.0, QColor("#1c6e53"))
            diamond = QPainterPath()
            for idx, (px, py) in enumerate(((23, 11), (33, 23), (23, 35), (13, 23))):
                if idx == 0:
                    diamond.moveTo(px, py)
                else:
                    diamond.lineTo(px, py)
            diamond.closeSubpath()
            painter.setPen(QPen(QColor("#f6de92"), 1.6))
            painter.setBrush(grad)
            painter.drawPath(diamond)
            painter.end()

    def make_ps_icon(shape: str, size: int = 18) -> QIcon:
        px = QPixmap(size, size)
        px.fill(Qt.GlobalColor.transparent)
        painter = QPainter(px)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setPen(QPen(QColor(226, 190, 98, 90), 1.0))
        painter.setBrush(QColor("#0b1110"))
        painter.drawEllipse(QRectF(1.0, 1.0, size - 2.0, size - 2.0))
        c = size / 2.0
        r = size * 0.26
        if shape == "triangle":
            painter.setPen(QPen(QColor("#3cd6a0"), 1.9))
            tri = QPainterPath()
            tri.moveTo(c, c - r * 1.1)
            tri.lineTo(c + r * 1.05, c + r * 0.85)
            tri.lineTo(c - r * 1.05, c + r * 0.85)
            tri.closeSubpath()
            painter.drawPath(tri)
        elif shape == "square":
            painter.setPen(QPen(QColor("#e882b8"), 1.9))
            painter.drawRoundedRect(QRectF(c - r, c - r, r * 2.0, r * 2.0), 1.4, 1.4)
        elif shape == "circle":
            painter.setPen(QPen(QColor("#f66c60"), 1.9))
            painter.drawEllipse(QRectF(c - r, c - r, r * 2.0, r * 2.0))
        elif shape == "cross":
            painter.setPen(QPen(QColor("#70b4fc"), 2.0, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
            painter.drawLine(QPointF(c - r, c - r), QPointF(c + r, c + r))
            painter.drawLine(QPointF(c + r, c - r), QPointF(c - r, c + r))
        painter.end()
        return QIcon(px)

    class TaskWorker(QThread):
        progress = pyqtSignal(int, str)
        finished_ok = pyqtSignal(object)
        cancelled = pyqtSignal(str)
        failed = pyqtSignal(str)

        def __init__(self, fn: Callable[[Callable[[int, str], None]], Any]) -> None:
            super().__init__()
            self._fn = fn

        def emit_progress(self, pct: int, msg: str) -> None:
            self.progress.emit(pct, msg)

        def run(self) -> None:
            try:
                res = self._fn(self.emit_progress)
                self.finished_ok.emit(res)
            except BuildCancelled as exc:
                self.cancelled.emit(str(exc))
            except Exception as exc:  # noqa: BLE001
                self.failed.emit(str(exc))

    class PS5ConnectDialog(QDialog):
        """Startup PS5 ftpsrv connection & storage-detection modal."""

        def __init__(self, parent: QWidget | None, *, lang: str, host: str, port: int) -> None:
            super().__init__(parent)
            self._lang = lang
            self._worker: TaskWorker | None = None
            self.selected_host = host
            self.selected_port = port
            self.selected_storage = "/mnt/ext1"
            self.detected_drives: list[str] = []
            self.connected = False

            t = UI_STRINGS[lang]
            self.setWindowTitle(t["modal_title"])
            self.setStyleSheet(THEME_QSS)
            self.setModal(True)
            self.setMinimumWidth(520)

            outer = QVBoxLayout(self)
            outer.setContentsMargins(14, 14, 14, 14)
            frame = QFrame()
            frame.setObjectName("ModalFrame")
            lay = QVBoxLayout(frame)
            lay.setContentsMargins(22, 20, 22, 20)
            lay.setSpacing(12)

            ey = QLabel(t["modal_eyebrow"])
            ey.setObjectName("Eyebrow")
            hd = QLabel(t["modal_heading"])
            hd.setObjectName("PageTitle")
            ds = QLabel(t["modal_desc"])
            ds.setObjectName("PageDesc")
            ds.setWordWrap(True)
            lay.addWidget(ey)
            lay.addWidget(hd)
            lay.addWidget(ds)

            grid = QGridLayout()
            grid.setHorizontalSpacing(12)
            grid.setVerticalSpacing(6)
            lbl_ip = QLabel(t["ip_label"])
            lbl_ip.setObjectName("FieldLabel")
            self.ip_edit = QLineEdit(host)
            self.ip_edit.setPlaceholderText("192.168.1.50")
            self.ip_edit.setMinimumHeight(36)
            lbl_pt = QLabel(t["port_label"])
            lbl_pt.setObjectName("FieldLabel")
            self.port_spin = QSpinBox()
            self.port_spin.setRange(1, 65535)
            self.port_spin.setValue(port)
            self.port_spin.setMinimumHeight(36)
            self.port_spin.setMinimumWidth(110)
            grid.addWidget(lbl_ip, 0, 0)
            grid.addWidget(lbl_pt, 0, 1)
            grid.addWidget(self.ip_edit, 1, 0)
            grid.addWidget(self.port_spin, 1, 1)
            grid.setColumnStretch(0, 3)
            grid.setColumnStretch(1, 1)
            lay.addLayout(grid)

            self.lbl_status = QLabel("")
            self.lbl_status.setObjectName("CardHint")
            self.lbl_status.setWordWrap(True)
            lay.addWidget(self.lbl_status)

            self.lbl_storage = QLabel(t["storage_detected_label"])
            self.lbl_storage.setObjectName("FieldLabel")
            self.lbl_storage.hide()
            self.cmb_storage = QComboBox()
            self.cmb_storage.setMinimumHeight(36)
            self.cmb_storage.hide()
            lay.addWidget(self.lbl_storage)
            lay.addWidget(self.cmb_storage)

            btn_row = QHBoxLayout()
            self.btn_offline = QPushButton(t["btn_offline"])
            self.btn_primary = QPushButton(t["btn_connect_now"])
            self.btn_primary.setObjectName("PrimaryBtn")
            self.btn_offline.clicked.connect(self.reject)
            self.btn_primary.clicked.connect(self._on_primary_click)
            btn_row.addWidget(self.btn_offline)
            btn_row.addStretch(1)
            btn_row.addWidget(self.btn_primary)
            lay.addLayout(btn_row)
            outer.addWidget(frame)

        def _on_primary_click(self) -> None:
            t = UI_STRINGS[self._lang]
            if self.connected and self.cmb_storage.count() > 0:
                self.selected_storage = str(self.cmb_storage.currentData() or "/mnt/ext1")
                self.selected_host = self.ip_edit.text().strip()
                self.selected_port = int(self.port_spin.value())
                self.accept()
                return
            host = self.ip_edit.text().strip()
            if not host:
                self.lbl_status.setText(t["err_no_ip"])
                return
            port = int(self.port_spin.value())
            self.btn_primary.setEnabled(False)
            self.lbl_status.setText(t["modal_connecting"])

            def _probe(_emit: Callable[[int, str], None]) -> list[str]:
                found = discover_ps5_storages(host, port)
                return [item[0] if isinstance(item, tuple) else str(item) for item in found]

            self._worker = TaskWorker(_probe)
            self._worker.finished_ok.connect(self._on_connected)
            self._worker.failed.connect(self._on_failed)
            self._worker.start()

        def _on_connected(self, roots: list[str]) -> None:
            t = UI_STRINGS[self._lang]
            self.btn_primary.setEnabled(True)
            self.connected = True
            self.detected_drives = roots or ["/mnt/ext1", "/data"]
            self.cmb_storage.clear()
            for root in self.detected_drives:
                lbl_es, lbl_en = STORAGE_LABELS.get(root, (root, root))
                self.cmb_storage.addItem(lbl_es if self._lang == "es" else lbl_en, root)
            self.lbl_status.setText(t["modal_connected"].format(n=len(self.detected_drives)))
            self.lbl_storage.show()
            self.cmb_storage.show()
            self.btn_primary.setText(t["btn_use_storage"])

        def _on_failed(self, err: str) -> None:
            t = UI_STRINGS[self._lang]
            self.btn_primary.setEnabled(True)
            self.lbl_status.setText(t["modal_failed"].format(err=err))

    class PS5HwaiBuilderWindow(QMainWindow):
        """Universal 3-page Zonai Builder GUI for PPSA99202 (Decrypted Only)."""

        def __init__(self, *, lang: str | None = None, show_connect_modal: bool = True) -> None:
            super().__init__()
            resolved_lang = lang if (lang in UI_STRINGS) else _load_saved_lang("en")
            self._lang = resolved_lang
            self._worker: TaskWorker | None = None
            self._cancel_req: CancelRequest | None = None
            self._gui_set_sdk_env = False
            self._task_result_pending = False
            self._ps5_connected = False
            self._storage_root = "/mnt/ext1"
            self._nav_buttons: list[QPushButton] = []

            self.setStyleSheet(THEME_QSS)
            self.resize(1120, 760)
            self._build_ui()
            self._apply_lang()
            self._select_page(0)
            self._refresh_tree()
            self._log(UI_STRINGS[self._lang]["log_ready"])

            if show_connect_modal:
                from PyQt6.QtCore import QTimer  # noqa: PLC0415

                QTimer.singleShot(150, self._open_connect_modal)

        def _build_ui(self) -> None:
            central = QWidget()
            self.setCentralWidget(central)
            root_lay = QHBoxLayout(central)
            root_lay.setContentsMargins(0, 0, 0, 0)
            root_lay.setSpacing(0)

            # ---- Left Sidebar ----
            sidebar = QWidget()
            sidebar.setObjectName("Sidebar")
            sidebar.setFixedWidth(246)
            sb_lay = QVBoxLayout(sidebar)
            sb_lay.setContentsMargins(14, 16, 14, 14)
            sb_lay.setSpacing(12)

            brand = QFrame()
            brand.setObjectName("BrandHeader")
            b_lay = QHBoxLayout(brand)
            b_lay.setContentsMargins(2, 2, 2, 2)
            b_lay.setSpacing(10)
            b_lay.addWidget(ZonaiCrestLogo())
            bt_col = QVBoxLayout()
            bt_col.setSpacing(1)
            self.lbl_brand_title = QLabel()
            self.lbl_brand_title.setObjectName("BrandTitle")
            self.lbl_brand_sub = QLabel()
            self.lbl_brand_sub.setObjectName("BrandSub")
            bt_col.addWidget(self.lbl_brand_title)
            bt_col.addWidget(self.lbl_brand_sub)
            b_lay.addLayout(bt_col)
            b_lay.addStretch(1)
            sb_lay.addWidget(brand)

            lang_pill = QFrame()
            lang_pill.setObjectName("LangPill")
            lp_lay = QHBoxLayout(lang_pill)
            lp_lay.setContentsMargins(3, 3, 3, 3)
            lp_lay.setSpacing(3)
            self.btn_lang_es = QPushButton("Español (ES)")
            self.btn_lang_es.setObjectName("LangBtn")
            self.btn_lang_en = QPushButton("English (EN)")
            self.btn_lang_en.setObjectName("LangBtn")
            self.btn_lang_es.clicked.connect(lambda: self._set_lang("es"))
            self.btn_lang_en.clicked.connect(lambda: self._set_lang("en"))
            lp_lay.addWidget(self.btn_lang_es)
            lp_lay.addWidget(self.btn_lang_en)
            sb_lay.addWidget(lang_pill)

            for idx, shape in enumerate(("triangle", "square", "cross")):
                btn = QPushButton()
                btn.setObjectName("NavCard")
                btn.setIcon(make_ps_icon(shape, 20))
                btn.setIconSize(QSize(20, 20))
                btn.clicked.connect(lambda _checked=False, i=idx: self._select_page(i))
                sb_lay.addWidget(btn)
                self._nav_buttons.append(btn)

            sb_lay.addStretch(1)

            status_card = QFrame()
            status_card.setObjectName("StatusCard")
            sc_lay = QVBoxLayout(status_card)
            sc_lay.setContentsMargins(12, 10, 12, 10)
            sc_lay.setSpacing(6)
            self.lbl_sidebar_status = QLabel()
            self.lbl_sidebar_status.setObjectName("CardHint")
            self.lbl_sidebar_status.setWordWrap(True)
            self.btn_connect_sb = QPushButton()
            self.btn_connect_sb.clicked.connect(self._open_connect_modal)
            sc_lay.addWidget(self.lbl_sidebar_status)
            sc_lay.addWidget(self.btn_connect_sb)
            sb_lay.addWidget(status_card)

            root_lay.addWidget(sidebar)

            # ---- Right Workspace (Pages + Progress + Log + Action Bar) ----
            right = QWidget()
            r_lay = QVBoxLayout(right)
            r_lay.setContentsMargins(18, 16, 18, 14)
            r_lay.setSpacing(10)

            self.stack = QStackedWidget()
            self.stack.addWidget(self._build_page_1())
            self.stack.addWidget(self._build_page_2())
            self.stack.addWidget(self._build_page_3())
            r_lay.addWidget(self.stack, 1)

            self.progress_bar = QProgressBar()
            self.progress_bar.setObjectName("BuildProgress")
            self.progress_bar.setRange(0, 100)
            self.progress_bar.setValue(0)
            self.progress_bar.hide()
            r_lay.addWidget(self.progress_bar)

            self.detail_label = QLabel()
            self.detail_label.setObjectName("CardHint")
            self.detail_label.hide()
            r_lay.addWidget(self.detail_label)

            self.detail_bar = QProgressBar()
            self.detail_bar.setObjectName("BuildProgress")
            self.detail_bar.setFixedHeight(16)
            self.detail_bar.setRange(0, 100)
            self.detail_bar.setValue(0)
            self.detail_bar.hide()
            r_lay.addWidget(self.detail_bar)

            self.log_box = QPlainTextEdit()
            self.log_box.setObjectName("LogBox")
            self.log_box.setReadOnly(True)
            self.log_box.setFixedHeight(126)
            r_lay.addWidget(self.log_box)

            act_row = QHBoxLayout()
            act_row.setSpacing(10)
            self.btn_verify = QPushButton()
            self.btn_verify.setIcon(make_ps_icon("square"))
            self.btn_ftp_only = QPushButton()
            self.btn_ftp_only.setIcon(make_ps_icon("circle"))
            self.btn_cancel = QPushButton()
            self.btn_cancel.setEnabled(False)
            self.btn_build = QPushButton()
            self.btn_build.setIcon(make_ps_icon("triangle"))
            self.btn_build_deploy = QPushButton()
            self.btn_build_deploy.setObjectName("PrimaryBtn")
            self.btn_build_deploy.setIcon(make_ps_icon("cross"))

            self.btn_verify.clicked.connect(self._on_verify)
            self.btn_ftp_only.clicked.connect(self._on_deploy_only)
            self.btn_cancel.clicked.connect(self._on_cancel)
            self.btn_build.clicked.connect(lambda: self._on_build(deploy_after=False))
            self.btn_build_deploy.clicked.connect(lambda: self._on_build(deploy_after=True))

            for b in (self.btn_verify, self.btn_ftp_only, self.btn_build, self.btn_build_deploy):
                b.setIconSize(QSize(18, 18))
            act_row.addWidget(self.btn_verify)
            act_row.addWidget(self.btn_ftp_only)
            act_row.addWidget(self.btn_cancel)
            act_row.addStretch(1)
            act_row.addWidget(self.btn_build)
            act_row.addWidget(self.btn_build_deploy)
            r_lay.addLayout(act_row)

            root_lay.addWidget(right, 1)

        def _wrap_scroll(self, inner: QWidget) -> QScrollArea:
            sa = QScrollArea()
            sa.setWidgetResizable(True)
            sa.setWidget(inner)
            return sa

        def _build_page_1(self) -> QWidget:
            page = QWidget()
            lay = QVBoxLayout(page)
            lay.setContentsMargins(0, 0, 4, 0)
            lay.setSpacing(12)

            self.p1_eyebrow = QLabel()
            self.p1_eyebrow.setObjectName("Eyebrow")
            self.p1_title = QLabel()
            self.p1_title.setObjectName("PageTitle")
            self.p1_desc = QLabel()
            self.p1_desc.setObjectName("PageDesc")
            self.p1_desc.setWordWrap(True)
            lay.addWidget(self.p1_eyebrow)
            lay.addWidget(self.p1_title)
            lay.addWidget(self.p1_desc)

            # Card 1: Decrypted Game Source (NO prod.keys, NO .xci)
            c1 = QFrame()
            c1.setObjectName("Card")
            c1_lay = QVBoxLayout(c1)
            c1_lay.setContentsMargins(16, 14, 16, 14)
            c1_lay.setSpacing(8)
            self.c1_title = QLabel()
            self.c1_title.setObjectName("CardTitle")
            self.c1_hint = QLabel()
            self.c1_hint.setObjectName("CardHint")
            self.c1_hint.setWordWrap(True)
            self.lbl_game_input = QLabel()
            self.lbl_game_input.setObjectName("FieldLabel")
            row_game = QHBoxLayout()
            self.game_edit = QLineEdit()
            self.btn_browse_folder = QPushButton()
            self.btn_browse_file = QPushButton()
            self.btn_browse_folder.clicked.connect(self._browse_game_folder)
            self.btn_browse_file.clicked.connect(self._browse_game_file)
            row_game.addWidget(self.game_edit, 1)
            row_game.addWidget(self.btn_browse_folder)
            row_game.addWidget(self.btn_browse_file)

            sdk_hdr = QHBoxLayout()
            self.lbl_sdk = QLabel()
            self.lbl_sdk.setObjectName("FieldLabel")
            self.lbl_sdk_status = QLabel()
            self.lbl_sdk_status.setObjectName("CardHint")
            sdk_hdr.addWidget(self.lbl_sdk)
            sdk_hdr.addStretch(1)
            sdk_hdr.addWidget(self.lbl_sdk_status)
            row_sdk = QHBoxLayout()
            self.sdk_edit = QLineEdit(self._detect_initial_sdk())
            self.sdk_edit.textChanged.connect(lambda _t: self._sync_sdk_env())
            self.btn_browse_sdk = QPushButton()
            self.btn_browse_sdk.clicked.connect(self._browse_sdk)
            row_sdk.addWidget(self.sdk_edit, 1)
            row_sdk.addWidget(self.btn_browse_sdk)

            self.lbl_output_dir = QLabel()
            self.lbl_output_dir.setObjectName("FieldLabel")
            row_out = QHBoxLayout()
            self.out_edit = QLineEdit(str(default_title_dir()))
            self.btn_browse_out = QPushButton()
            self.btn_browse_out.clicked.connect(self._browse_out_dir)
            row_out.addWidget(self.out_edit, 1)
            row_out.addWidget(self.btn_browse_out)

            c1_lay.addWidget(self.c1_title)
            c1_lay.addWidget(self.c1_hint)
            c1_lay.addWidget(self.lbl_game_input)
            c1_lay.addLayout(row_game)
            c1_lay.addLayout(sdk_hdr)
            c1_lay.addLayout(row_sdk)
            c1_lay.addWidget(self.lbl_output_dir)
            c1_lay.addLayout(row_out)
            lay.addWidget(c1)

            # Card 2: PS5 Presets & All-in-One .ffpkg
            c2 = QFrame()
            c2.setObjectName("Card")
            c2_lay = QVBoxLayout(c2)
            c2_lay.setContentsMargins(16, 14, 16, 14)
            c2_lay.setSpacing(10)
            self.c2_title = QLabel()
            self.c2_title.setObjectName("CardTitle")
            self.c2_hint = QLabel()
            self.c2_hint.setObjectName("CardHint")
            self.c2_hint.setWordWrap(True)

            grid = QGridLayout()
            grid.setSpacing(8)
            self.lbl_res = QLabel()
            self.lbl_res.setObjectName("FieldLabel")
            self.res_combo = QComboBox()
            for r in ("1920x1080", "1280x720", "2560x1440"):
                self.res_combo.addItem(r, r)

            self.lbl_fps = QLabel()
            self.lbl_fps.setObjectName("FieldLabel")
            self.fps_combo = QComboBox()
            self.fps_combo.addItem("60 FPS (Native)", 60)
            self.fps_combo.addItem("30 FPS", 30)

            self.lbl_layout = QLabel()
            self.lbl_layout.setObjectName("FieldLabel")
            self.layout_combo = QComboBox()
            self.layout_combo.addItem("Positional 1:1 Diamond (△ Top / □ Left / ✕ Bottom / ○ Right)", "nintendo")
            self.layout_combo.addItem("PS5 Western (✕ Confirm / ○ Cancel)", "western")

            grid.addWidget(self.lbl_res, 0, 0)
            grid.addWidget(self.lbl_fps, 0, 1)
            grid.addWidget(self.lbl_layout, 0, 2)
            grid.addWidget(self.res_combo, 1, 0)
            grid.addWidget(self.fps_combo, 1, 1)
            grid.addWidget(self.layout_combo, 1, 2)

            self.chk_pretranslate = QCheckBox()
            self.chk_pretranslate.setChecked(True)
            self.chk_ffpkg = QCheckBox()
            self.chk_ffpkg.setChecked(True)
            self.chk_ffpkg.toggled.connect(lambda _v: self._refresh_tree())

            c2_lay.addWidget(self.c2_title)
            c2_lay.addWidget(self.c2_hint)
            c2_lay.addLayout(grid)
            c2_lay.addWidget(self.chk_pretranslate)
            c2_lay.addWidget(self.chk_ffpkg)
            lay.addWidget(c2)
            lay.addStretch(1)
            return self._wrap_scroll(page)

        def _build_page_2(self) -> QWidget:
            page = QWidget()
            lay = QVBoxLayout(page)
            lay.setContentsMargins(0, 0, 4, 0)
            lay.setSpacing(12)

            self.p2_eyebrow = QLabel()
            self.p2_eyebrow.setObjectName("Eyebrow")
            self.p2_title = QLabel()
            self.p2_title.setObjectName("PageTitle")
            self.p2_desc = QLabel()
            self.p2_desc.setObjectName("PageDesc")
            self.p2_desc.setWordWrap(True)
            lay.addWidget(self.p2_eyebrow)
            lay.addWidget(self.p2_title)
            lay.addWidget(self.p2_desc)

            c_art = QFrame()
            c_art.setObjectName("Card")
            a_lay = QVBoxLayout(c_art)
            a_lay.setContentsMargins(16, 14, 16, 14)
            a_lay.setSpacing(8)
            self.c_art_title = QLabel()
            self.c_art_title.setObjectName("CardTitle")
            self.c_art_hint = QLabel()
            self.c_art_hint.setObjectName("CardHint")
            self.c_art_hint.setWordWrap(True)

            self.lbl_cover_url = QLabel()
            self.lbl_cover_url.setObjectName("FieldLabel")
            row_url = QHBoxLayout()
            self.url_edit = QLineEdit()
            self.url_edit.setPlaceholderText("https://.../cover.png")
            self.btn_fetch_url = QPushButton()
            self.btn_fetch_url.clicked.connect(self._on_fetch_art_url)
            row_url.addWidget(self.url_edit, 1)
            row_url.addWidget(self.btn_fetch_url)

            self.lbl_cover_file = QLabel()
            self.lbl_cover_file.setObjectName("FieldLabel")
            row_cov = QHBoxLayout()
            self.cover_edit = QLineEdit()
            self.btn_browse_cover = QPushButton()
            self.btn_browse_cover.clicked.connect(self._browse_cover)
            row_cov.addWidget(self.cover_edit, 1)
            row_cov.addWidget(self.btn_browse_cover)

            self.lbl_logo_file = QLabel()
            self.lbl_logo_file.setObjectName("FieldLabel")
            row_logo = QHBoxLayout()
            self.logo_edit = QLineEdit()
            self.btn_browse_logo = QPushButton()
            self.btn_browse_logo.clicked.connect(self._browse_logo)
            row_logo.addWidget(self.logo_edit, 1)
            row_logo.addWidget(self.btn_browse_logo)

            self.btn_apply_art = QPushButton()
            self.btn_apply_art.clicked.connect(self._on_apply_artwork)

            a_lay.addWidget(self.c_art_title)
            a_lay.addWidget(self.c_art_hint)
            a_lay.addWidget(self.lbl_cover_url)
            a_lay.addLayout(row_url)
            a_lay.addWidget(self.lbl_cover_file)
            a_lay.addLayout(row_cov)
            a_lay.addWidget(self.lbl_logo_file)
            a_lay.addLayout(row_logo)
            a_lay.addWidget(self.btn_apply_art, 0, Qt.AlignmentFlag.AlignLeft)
            lay.addWidget(c_art)

            c_tree = QFrame()
            c_tree.setObjectName("Card")
            t_lay = QVBoxLayout(c_tree)
            t_lay.setContentsMargins(16, 14, 16, 14)
            t_lay.setSpacing(6)
            self.c_tree_title = QLabel()
            self.c_tree_title.setObjectName("CardTitle")
            self.c_tree_hint = QLabel()
            self.c_tree_hint.setObjectName("CardHint")
            self.tree_box = QPlainTextEdit()
            self.tree_box.setObjectName("TreeBox")
            self.tree_box.setReadOnly(True)
            self.tree_box.setMinimumHeight(185)
            t_lay.addWidget(self.c_tree_title)
            t_lay.addWidget(self.c_tree_hint)
            t_lay.addWidget(self.tree_box)
            lay.addWidget(c_tree)
            lay.addStretch(1)
            return self._wrap_scroll(page)

        def _build_page_3(self) -> QWidget:
            page = QWidget()
            lay = QVBoxLayout(page)
            lay.setContentsMargins(0, 0, 4, 0)
            lay.setSpacing(12)

            self.p3_eyebrow = QLabel()
            self.p3_eyebrow.setObjectName("Eyebrow")
            self.p3_title = QLabel()
            self.p3_title.setObjectName("PageTitle")
            self.p3_desc = QLabel()
            self.p3_desc.setObjectName("PageDesc")
            self.p3_desc.setWordWrap(True)
            lay.addWidget(self.p3_eyebrow)
            lay.addWidget(self.p3_title)
            lay.addWidget(self.p3_desc)

            c_conn = QFrame()
            c_conn.setObjectName("Card")
            c_lay = QVBoxLayout(c_conn)
            c_lay.setContentsMargins(16, 14, 16, 14)
            c_lay.setSpacing(10)
            self.c_conn_title = QLabel()
            self.c_conn_title.setObjectName("CardTitle")
            self.c_conn_hint = QLabel()
            self.c_conn_hint.setObjectName("CardHint")
            self.c_conn_hint.setWordWrap(True)

            grid = QGridLayout()
            grid.setSpacing(8)
            self.lbl_ip_p3 = QLabel()
            self.lbl_ip_p3.setObjectName("FieldLabel")
            self.ip_edit = QLineEdit()
            self.ip_edit.setPlaceholderText("192.168.1.50")
            self.lbl_port_p3 = QLabel()
            self.lbl_port_p3.setObjectName("FieldLabel")
            self.port_spin = QSpinBox()
            self.port_spin.setRange(1, 65535)
            self.port_spin.setValue(2121)
            self.lbl_storage_p3 = QLabel()
            self.lbl_storage_p3.setObjectName("FieldLabel")
            self.storage_combo = QComboBox()
            for root in ("/mnt/ext1", "/data", "/mnt/ext0", "/mnt/usb0"):
                lbl_es, lbl_en = STORAGE_LABELS.get(root, (root, root))
                self.storage_combo.addItem(lbl_es if self._lang == "es" else lbl_en, root)
            self.storage_combo.currentIndexChanged.connect(self._on_storage_changed)
            self.btn_connect_p3 = QPushButton()
            self.btn_connect_p3.clicked.connect(self._open_connect_modal)

            grid.addWidget(self.lbl_ip_p3, 0, 0)
            grid.addWidget(self.lbl_port_p3, 0, 1)
            grid.addWidget(self.ip_edit, 1, 0)
            grid.addWidget(self.port_spin, 1, 1)
            grid.addWidget(self.lbl_storage_p3, 2, 0)
            grid.addWidget(self.storage_combo, 3, 0)
            grid.addWidget(self.btn_connect_p3, 3, 1)
            grid.setColumnStretch(0, 3)
            grid.setColumnStretch(1, 1)

            opt_row = QHBoxLayout()
            self.chk_dry_run = QCheckBox()
            self.chk_force = QCheckBox()
            opt_row.addWidget(self.chk_dry_run)
            opt_row.addWidget(self.chk_force)
            opt_row.addStretch(1)

            self.lbl_deploy_note = QLabel()
            self.lbl_deploy_note.setObjectName("CardHint")
            self.lbl_deploy_note.setWordWrap(True)

            c_lay.addWidget(self.c_conn_title)
            c_lay.addWidget(self.c_conn_hint)
            c_lay.addLayout(grid)
            c_lay.addLayout(opt_row)
            c_lay.addWidget(self.lbl_deploy_note)
            lay.addWidget(c_conn)
            lay.addStretch(1)
            return self._wrap_scroll(page)

        def _set_lang(self, lang: str) -> None:
            if lang not in UI_STRINGS:
                return
            self._lang = lang
            _save_lang(lang)
            self._apply_lang()
            self._refresh_tree()

        def _apply_lang(self) -> None:
            t = UI_STRINGS[self._lang]
            self.setWindowTitle(t["window_title"])
            self.lbl_brand_title.setText(t["brand_title"])
            self.lbl_brand_sub.setText(t["brand_sub"])

            for btn, active in ((self.btn_lang_es, self._lang == "es"), (self.btn_lang_en, self._lang == "en")):
                btn.setProperty("active", "true" if active else "false")
                btn.style().unpolish(btn)
                btn.style().polish(btn)

            nav_texts = (
                f"{t['nav_1_title']}\n{t['nav_1_sub']}",
                f"{t['nav_2_title']}\n{t['nav_2_sub']}",
                f"{t['nav_3_title']}\n{t['nav_3_sub']}",
            )
            for btn, txt in zip(self._nav_buttons, nav_texts, strict=True):
                btn.setText(txt)

            if self._ps5_connected:
                ip = self.ip_edit.text().strip()
                self.lbl_sidebar_status.setText(f"● PS5: {ip}\n{self._storage_root}")
                self.lbl_sidebar_status.setStyleSheet("color: #3cd6a0; font-weight: 700;")
                self.btn_connect_sb.setText(f"✓ {t['btn_connected_sidebar']}")
            else:
                self.lbl_sidebar_status.setText(t["status_ready"])
                self.lbl_sidebar_status.setStyleSheet("")
                self.btn_connect_sb.setText(t["btn_connect_sidebar"])

            # Page 1
            self.p1_eyebrow.setText(t["p1_eyebrow"])
            self.p1_title.setText(t["p1_title"])
            self.p1_desc.setText(t["p1_desc"])
            self.c1_title.setText(t["card_src_title"])
            self.c1_hint.setText(t["card_src_hint"])
            self.lbl_game_input.setText(t["lbl_game_input"])
            self.game_edit.setPlaceholderText(t["ph_game_input"])
            self.btn_browse_folder.setText(t["btn_browse_folder"])
            self.btn_browse_file.setText(t["btn_browse_file"])
            self.lbl_sdk.setText(t["lbl_sdk"])
            self.sdk_edit.setPlaceholderText(t["ph_sdk"])
            self.btn_browse_sdk.setText(t["btn_browse"])
            self._sync_sdk_env()
            self.lbl_output_dir.setText(t["lbl_output_dir"])
            self.btn_browse_out.setText(t["btn_browse"])
            self.c2_title.setText(t["card_preset_title"])
            self.c2_hint.setText(t["card_preset_hint"])
            self.lbl_res.setText(t["lbl_res"])
            self.lbl_fps.setText(t["lbl_fps"])
            self.lbl_layout.setText(t["lbl_layout"])
            self.chk_pretranslate.setText(t["chk_pretranslate"])
            self.chk_ffpkg.setText(t["chk_ffpkg"])

            # Page 2
            self.p2_eyebrow.setText(t["p2_eyebrow"])
            self.p2_title.setText(t["p2_title"])
            self.p2_desc.setText(t["p2_desc"])
            self.c_art_title.setText(t["card_art_title"])
            self.c_art_hint.setText(t["card_art_hint"])
            self.lbl_cover_url.setText(t["lbl_cover_url"])
            self.btn_fetch_url.setText(t["btn_fetch_url"])
            self.lbl_cover_file.setText(t["lbl_cover_file"])
            self.btn_browse_cover.setText(t["btn_browse"])
            self.lbl_logo_file.setText(t["lbl_logo_file"])
            self.btn_browse_logo.setText(t["btn_browse"])
            self.btn_apply_art.setText(t["btn_apply_art"])
            self.c_tree_title.setText(t["card_tree_title"])
            self.c_tree_hint.setText(t["card_tree_hint"])

            # Page 3
            title_root, data_root = storage_paths(self._storage_root)
            self.p3_eyebrow.setText(t["p3_eyebrow"])
            self.p3_title.setText(t["p3_title"])
            self.p3_desc.setText(t["p3_desc"].format(title_root=title_root, data_root=data_root))
            self.c_conn_title.setText(t["card_conn_title"])
            self.c_conn_hint.setText(t["card_conn_hint"])
            self.lbl_ip_p3.setText(t["ip_label"])
            self.lbl_port_p3.setText(t["port_label"])
            self.lbl_storage_p3.setText(t["lbl_storage"])
            self.btn_connect_p3.setText(t["btn_reconnect_page"] if self._ps5_connected else t["btn_connect_page"])
            self.chk_dry_run.setText(t["chk_dry_run"])
            self.chk_force.setText(t["chk_force"])
            self.lbl_deploy_note.setText(t["deploy_auto_note"])

            cur_idx = self.storage_combo.currentIndex()
            for i in range(self.storage_combo.count()):
                root = str(self.storage_combo.itemData(i))
                lbl_es, lbl_en = STORAGE_LABELS.get(root, (root, root))
                self.storage_combo.setItemText(i, lbl_es if self._lang == "es" else lbl_en)
            if cur_idx >= 0:
                self.storage_combo.setCurrentIndex(cur_idx)

            # Bottom bar
            self.btn_verify.setText(t["btn_verify"])
            self.btn_ftp_only.setText(t["btn_ftp_only"])
            if self._cancel_req is not None and self._cancel_req.requested():
                self.btn_cancel.setText(t["btn_cancelling"])
            else:
                self.btn_cancel.setText(t["btn_cancel"])
            self.btn_build.setText(t["btn_build"])
            self.btn_build_deploy.setText(t["btn_build_deploy"])

        def _select_page(self, idx: int) -> None:
            self.stack.setCurrentIndex(idx)
            for i, btn in enumerate(self._nav_buttons):
                btn.setProperty("active", "true" if i == idx else "false")
                btn.style().unpolish(btn)
                btn.style().polish(btn)

        def _on_storage_changed(self, _idx: int) -> None:
            self._storage_root = normalize_storage_root(str(self.storage_combo.currentData() or "/mnt/ext1"))
            self._apply_lang()
            self._refresh_tree()

        def _refresh_tree(self) -> None:
            title_root, data_root = storage_paths(self._storage_root)
            if self.chk_ffpkg.isChecked():
                tree = (
                    f"{self._storage_root}/homebrew/{TITLE_ID}.ffpkg   [ShadowMountPlus UFS2 -> /app0 read-only]\n"
                    f"  ├── eboot.bin\n"
                    f"  ├── {INI_NAME}                       (default offline seed)\n"
                    f"  ├── romfs-index.bin\n"
                    f"  ├── sce_module/libc.prx\n"
                    f"  ├── sce_sys/{{param.json, icon0.png, pic0.dds, pic1.dds}}\n"
                    f"  ├── game/exefs/{{main, main.npdm, rtld, sdk, subsdk0}}\n"
                    f"  ├── game/romfs/romfs.bin             (packed 42.87 GiB RomFS)\n"
                    f"  └── shader-cache/shader-cache.pack   (TKSPACK1 offline shaders)\n\n"
                    f"/data/{DATA_SLUG}/                       [Writable PS5 user data]\n"
                    f"  ├── {INI_NAME}                       (in-game Zonai menu settings)\n"
                    f"  ├── saves/user_<ps5_uid>/            (isolated per PS5 user profile!)\n"
                    f"  ├── pipeline-cache.bin\n"
                    f"  ├── mesa-cache/\n"
                    f"  └── logs/"
                )
            else:
                tree = (
                    f"{title_root}/\n"
                    f"  ├── eboot.bin\n"
                    f"  ├── sce_module/libc.prx\n"
                    f"  └── sce_sys/{{param.json, icon0.png, pic0.dds, pic1.dds}}\n\n"
                    f"{data_root}/\n"
                    f"  ├── {INI_NAME}\n"
                    f"  ├── romfs-index.bin\n"
                    f"  ├── game/exefs/{{main, main.npdm, rtld, sdk, subsdk0}}\n"
                    f"  ├── game/romfs/romfs.bin\n"
                    f"  ├── shader-cache/shader-cache.pack\n"
                    f"  ├── saves/user_<ps5_uid>/            (isolated per PS5 user profile!)\n"
                    f"  └── logs/"
                )
            self.tree_box.setPlainText(tree)

        def _open_connect_modal(self) -> None:
            dlg = PS5ConnectDialog(
                self,
                lang=self._lang,
                host=self.ip_edit.text().strip(),
                port=int(self.port_spin.value()),
            )
            if dlg.exec() == QDialog.DialogCode.Accepted and dlg.connected:
                self._ps5_connected = True
                self.ip_edit.setText(dlg.selected_host)
                self.port_spin.setValue(dlg.selected_port)
                self._storage_root = normalize_storage_root(dlg.selected_storage)
                idx = self.storage_combo.findData(self._storage_root)
                if idx >= 0:
                    self.storage_combo.setCurrentIndex(idx)
                self._apply_lang()
                self._refresh_tree()
                self._log(f"[ps5] Connected to {dlg.selected_host}:{dlg.selected_port} (storage={self._storage_root})")

        def _detect_initial_sdk(self) -> str:
            bundled = resolve_bundled_sdk()
            if bundled is not None:
                return str(bundled)
            env_src = os.environ.get(f"{ENV_PREFIX}_PS5_SDK_SRC", "").strip()
            if env_src:
                return env_src
            home_kit = Path.home() / "ps5-kit"
            if _looks_like_sdk(home_kit):
                return str(home_kit)
            return ""

        def _is_sdk_bundled(self, sdk_path: Path | None) -> bool:
            if sdk_path is not None:
                try:
                    resolved = sdk_path.resolve()
                    for base in (PROJECT_ROOT, PROJECT_ROOT.parent):
                        if resolved.is_relative_to(base.resolve()):
                            return True
                    app_root = os.environ.get(f"{ENV_PREFIX}_APPIMAGE_ROOT", "").strip()
                    if app_root and resolved.is_relative_to(Path(app_root).expanduser().resolve()):
                        return True
                except OSError:
                    pass
            return (PROJECT_ROOT / SDK_ARCHIVE).is_file() or (PROJECT_ROOT.parent / SDK_ARCHIVE).is_file()

        def _selected_sdk(self) -> Path | None:
            txt = self.sdk_edit.text().strip()
            return Path(txt).expanduser() if txt else None

        def _sync_sdk_env(self) -> None:
            t = UI_STRINGS[self._lang]
            txt = self.sdk_edit.text().strip()
            if txt:
                resolved = str(Path(txt).expanduser())
                os.environ[f"{ENV_PREFIX}_PS5_SDK_SRC"] = resolved
                os.environ["PS5_SDK_SRC"] = resolved
                self._gui_set_sdk_env = True
            elif self._gui_set_sdk_env:
                os.environ.pop(f"{ENV_PREFIX}_PS5_SDK_SRC", None)
                os.environ.pop("PS5_SDK_SRC", None)
                self._gui_set_sdk_env = False
            sdk_path = self._selected_sdk()
            if self._is_sdk_bundled(sdk_path) and (sdk_path is None or _looks_like_sdk(sdk_path)):
                self.lbl_sdk_status.setText(t["sdk_bundled"])
                self.lbl_sdk_status.setStyleSheet("color: #d8b566; font-weight: 700;")
            elif sdk_path is not None and _looks_like_sdk(sdk_path):
                self.lbl_sdk_status.setText(t["sdk_ready"])
                self.lbl_sdk_status.setStyleSheet("color: #3cd6a0; font-weight: 700;")
            elif sdk_path is not None:
                self.lbl_sdk_status.setText(t["sdk_invalid"])
                self.lbl_sdk_status.setStyleSheet("color: #e67e22; font-weight: 600;")
            else:
                self.lbl_sdk_status.setText("")
                self.lbl_sdk_status.setStyleSheet("")

        def _browse_sdk(self) -> None:
            start_dir = self.sdk_edit.text().strip() or str(Path.home())
            d = QFileDialog.getExistingDirectory(self, UI_STRINGS[self._lang]["lbl_sdk"], start_dir)
            if d:
                self.sdk_edit.setText(d)
                self._sync_sdk_env()

        def _browse_game_folder(self) -> None:
            d = QFileDialog.getExistingDirectory(self, UI_STRINGS[self._lang]["lbl_game_input"])
            if d:
                self.game_edit.setText(d)

        def _browse_game_file(self) -> None:
            f, _ = QFileDialog.getOpenFileName(
                self, UI_STRINGS[self._lang]["lbl_game_input"], "", DECRYPTED_FILE_FILTER
            )
            if f:
                self.game_edit.setText(f)

        def _browse_out_dir(self) -> None:
            d = QFileDialog.getExistingDirectory(self, UI_STRINGS[self._lang]["lbl_output_dir"])
            if d:
                self.out_edit.setText(d)

        def _browse_cover(self) -> None:
            f, _ = QFileDialog.getOpenFileName(
                self, UI_STRINGS[self._lang]["lbl_cover_file"], "", "Images (*.png *.jpg *.jpeg *.webp)"
            )
            if f:
                self.cover_edit.setText(f)

        def _browse_logo(self) -> None:
            f, _ = QFileDialog.getOpenFileName(
                self, UI_STRINGS[self._lang]["lbl_logo_file"], "", "PNG Images (*.png)"
            )
            if f:
                self.logo_edit.setText(f)

        def _log(self, msg: str) -> None:
            self.log_box.appendPlainText(msg)

        def _is_busy(self) -> bool:
            return self._task_result_pending or (self._worker is not None and self._worker.isRunning())

        def closeEvent(self, event: Any) -> None:  # noqa: N802
            if self._is_busy():
                event.ignore()
                return
            super().closeEvent(event)

        def _set_busy(self, busy: bool, label: str = "") -> None:
            t = UI_STRINGS[self._lang]
            self._task_result_pending = busy
            for b in (
                self.btn_verify,
                self.btn_ftp_only,
                self.btn_build,
                self.btn_build_deploy,
                self.btn_apply_art,
                self.btn_connect_sb,
                self.btn_lang_es,
                self.btn_lang_en,
            ):
                b.setEnabled(not busy)
            self.stack.setEnabled(not busy)
            if busy:
                self._cancel_req = CancelRequest()
                self.btn_cancel.setText(t["btn_cancel"])
                self.btn_cancel.setEnabled(True)
                self.progress_bar.setValue(0)
                self.progress_bar.setFormat(f"%p% · {label}" if label else "%p%")
                self.progress_bar.show()
            else:
                self._cancel_req = None
                self.btn_cancel.setText(t["btn_cancel"])
                self.btn_cancel.setEnabled(False)
                self.progress_bar.hide()
                self.detail_label.clear()
                self.detail_label.hide()
                self.detail_bar.setRange(0, 100)
                self.detail_bar.setValue(0)
                self.detail_bar.setTextVisible(True)
                self.detail_bar.setFormat("%p%")
                self.detail_bar.hide()

        def _on_progress(self, pct: int, msg: str) -> None:
            self.progress_bar.setValue(max(0, min(100, pct)))
            detail = detail_from_message(msg)
            if detail is not None:
                done, total, description = detail
                self.detail_label.setText(description)
                self.detail_label.show()
                if total == 0:
                    self.detail_bar.setRange(0, 0)
                    self.detail_bar.setTextVisible(False)
                else:
                    scale = 1
                    while total // scale > 2_000_000_000:
                        scale *= 1024
                    scaled_total = max(1, total // scale)
                    scaled_done = min(scaled_total, max(0, done // scale))
                    self.detail_bar.setRange(0, scaled_total)
                    self.detail_bar.setValue(scaled_done)
                    self.detail_bar.setTextVisible(True)
                    self.detail_bar.setFormat(
                        f"{100.0 * done / total:.1f}% ({done}/{total})"
                        if scale == 1
                        else f"{100.0 * done / total:.1f}%"
                    )
                self.detail_bar.show()
            if msg:
                self._log(msg)

        def _on_cancel(self) -> None:
            if self._cancel_req is None or self._cancel_req.requested():
                return
            t = UI_STRINGS[self._lang]
            mode = "keep"
            if sys.platform == "win32":
                box = QMessageBox(self)
                box.setWindowTitle(t["cancel_title"])
                box.setText(t["cancel_prompt"])
                btn_keep = box.addButton(t["cancel_keep"], QMessageBox.ButtonRole.AcceptRole)
                btn_discard = box.addButton(t["cancel_discard"], QMessageBox.ButtonRole.DestructiveRole)
                box.addButton(t["cancel_continue"], QMessageBox.ButtonRole.RejectRole)
                box.exec()
                clicked = box.clickedButton()
                if clicked is btn_discard:
                    mode = "discard"
                elif clicked is not btn_keep:
                    return
            if self._cancel_req.request(mode):
                self.btn_cancel.setEnabled(False)
                self.btn_cancel.setText(t["btn_cancelling"])
                self._log(t["log_cancelling"])

        def _on_build_cancelled(self, msg: str) -> None:
            self._set_busy(False)
            self._log(UI_STRINGS[self._lang]["log_cancelled"].format(msg=msg))

        def _on_fetch_art_url(self) -> None:
            url = self.url_edit.text().strip()
            if not url.startswith(("http://", "https://")):
                self._log(f"[warn] {UI_STRINGS[self._lang]['err_no_art']}")
                return
            try:
                out_dir = Path(tempfile.gettempdir()) / f"{DATA_SLUG}_art_dl"
                out_dir.mkdir(parents=True, exist_ok=True)
                ext = ".png" if url.lower().endswith(".png") else ".jpg"
                dst = out_dir / f"cover{ext}"
                req = urllib.request.Request(url, headers={"User-Agent": f"{APP_NAME}/{__version__}"})
                with urllib.request.urlopen(req, timeout=20) as resp:  # noqa: S310
                    dst.write_bytes(resp.read())
                self.cover_edit.setText(str(dst))
                self._log(f"[art] Downloaded cover image -> {dst}")
            except Exception as exc:  # noqa: BLE001
                self._log(f"[err] Fetch failed: {exc}")

        def _on_apply_artwork(self) -> None:
            cover_txt = self.cover_edit.text().strip()
            logo_txt = self.logo_edit.text().strip()
            if not cover_txt or not Path(cover_txt).is_file():
                QMessageBox.warning(self, TITLE_ID, UI_STRINGS[self._lang]["err_no_art"])
                return
            title_dir = Path(self.out_edit.text().strip() or str(default_title_dir()))
            logo_path = Path(logo_txt) if logo_txt and Path(logo_txt).is_file() else None
            if sys.platform == "win32":
                if self._is_busy():
                    return
                self._set_busy(True, label="Artwork (WSL2)...")

                def _do_artwork(emit: Callable[[int, str], None]) -> Path:
                    return wsl_backend.generate_artwork(
                        title_dir,
                        Path(cover_txt),
                        logo_path,
                        progress_cb=emit,
                    )

                self._worker = TaskWorker(_do_artwork)
                self._worker.progress.connect(self._on_progress)
                self._worker.finished_ok.connect(self._on_artwork_done)
                self._worker.cancelled.connect(self._on_build_cancelled)
                self._worker.failed.connect(self._on_task_failed)
                self._worker.start()
                return
            sce_sys = title_dir / "sce_sys"
            opts = ArtworkOptions(
                cover_image=Path(cover_txt),
                logo_image=logo_path,
            )
            try:
                generate_port_artwork(sce_sys, options=opts)
                generate_ps5_home_dds(sce_sys, options=opts)
                self._log(f"[ok] Applied 512x512 icon0.png + 4K BC7 pic0/pic1.dds -> {sce_sys}")
            except Exception as exc:  # noqa: BLE001
                self._log(f"[err] Artwork failed: {exc}")

        def _on_artwork_done(self, sce_sys: Any) -> None:
            self._set_busy(False)
            self._log(f"[ok] Applied 512x512 icon0.png + 4K BC7 pic0/pic1.dds -> {sce_sys}")

        def _on_verify(self) -> None:
            if self._is_busy():
                return
            self._sync_sdk_env()
            if sys.platform == "win32":
                title_dir = Path(self.out_edit.text().strip() or str(default_title_dir()))
                shaders_dir = title_dir / "shader-cache"
                sdk_dir = self._selected_sdk()
                self._set_busy(True, label="Verify Kit (WSL2)...")
                self._log(UI_STRINGS[self._lang]["log_wsl_verify"])

                def _do_verify(emit: Callable[[int, str], None]) -> dict[str, Any]:
                    return wsl_backend.collect_readiness(
                        title_dir,
                        shaders_dir,
                        sdk_dir=sdk_dir,
                        progress_cb=emit,
                    )

                self._worker = TaskWorker(_do_verify)
                self._worker.progress.connect(self._on_progress)
                self._worker.finished_ok.connect(self._on_verify_done)
                self._worker.cancelled.connect(self._on_build_cancelled)
                self._worker.failed.connect(self._on_task_failed)
                self._worker.start()
                return
            report, _ = format_check_report(collect_readiness(), lang=self._lang)
            self._log(report)

        def _on_verify_done(self, report: Any) -> None:
            self._set_busy(False)
            text, _ = format_check_report(report, lang=self._lang)
            self._log(text)

        def _on_deploy_only(self) -> None:
            if self._is_busy():
                return
            host = self.ip_edit.text().strip()
            port = int(self.port_spin.value())
            dry_run = self.chk_dry_run.isChecked()
            force_upload = self.chk_force.isChecked()
            storage_root = self._storage_root
            if not dry_run and not host:
                self._select_page(2)
                QMessageBox.warning(self, TITLE_ID, UI_STRINGS[self._lang]["err_no_ip"])
                return
            title_dir = Path(self.out_edit.text().strip() or str(default_title_dir()))
            use_ffpkg = self.chk_ffpkg.isChecked()
            self._set_busy(True, label="FTP Deploy...")
            cancel_req = self._cancel_req

            def _do_deploy(emit: Callable[[int, str], None]) -> Any:
                if cancel_req is not None and cancel_req.requested():
                    raise BuildCancelled("FTP deployment cancelled.")
                if use_ffpkg:
                    ffpkg_path = title_dir.parent / f"{TITLE_ID}.ffpkg"
                    return deploy_ffpkg(
                        host,
                        port,
                        ffpkg_path,
                        storage_root=storage_root,
                        dry_run=dry_run,
                        progress_cb=lambda m: emit(50, m),
                    )
                shaders_cand = (
                    (title_dir / "shader-cache")
                    if (title_dir / "shader-cache" / "shader-cache.pack").is_file()
                    else default_shaders_dir()
                )
                return deploy_full_title(
                    host,
                    port,
                    title_dir,
                    storage_root=storage_root,
                    shader_cache_dir=shaders_cand,
                    force=force_upload,
                    dry_run=dry_run,
                    progress_cb=lambda m: emit(50, m),
                )

            self._worker = TaskWorker(_do_deploy)
            self._worker.progress.connect(self._on_progress)
            self._worker.finished_ok.connect(self._on_deploy_done)
            self._worker.cancelled.connect(self._on_build_cancelled)
            self._worker.failed.connect(self._on_task_failed)
            self._worker.start()

        def _on_deploy_done(self, res: Any) -> None:
            self._set_busy(False)
            self._log(
                f"[ok] FTP deploy complete: {len(res.uploaded)} uploaded, {len(res.skipped)} skipped "
                "(saves/user_<uid>/ protected)."
            )

        def _on_build(self, *, deploy_after: bool) -> None:
            if self._is_busy():
                return
            self._sync_sdk_env()
            err_key = validate_decrypted_input(self.game_edit.text())
            if err_key is not None:
                self._select_page(0)
                QMessageBox.warning(self, TITLE_ID, UI_STRINGS[self._lang][err_key])
                return
            cover_txt = self.cover_edit.text().strip()
            logo_txt = self.logo_edit.text().strip()
            if not (cover_txt and Path(cover_txt).is_file() and logo_txt and Path(logo_txt).is_file()):
                self._select_page(1)
                self._log(f"[warn] {UI_STRINGS[self._lang]['err_need_cover_logo']}")
                QMessageBox.warning(self, TITLE_ID, UI_STRINGS[self._lang]["err_need_cover_logo"])
                return
            host = self.ip_edit.text().strip()
            port = int(self.port_spin.value())
            dry_run = self.chk_dry_run.isChecked()
            force_upload = self.chk_force.isChecked()
            storage_root = self._storage_root
            if deploy_after and not dry_run and not host:
                self._select_page(2)
                QMessageBox.warning(self, TITLE_ID, UI_STRINGS[self._lang]["err_no_ip"])
                return

            game_source = Path(self.game_edit.text().strip()).expanduser()
            title_dir = Path(self.out_edit.text().strip() or str(default_title_dir()))
            sdk_dir = self._selected_sdk()
            res = str(self.res_combo.currentData() or "1920x1080")
            hz = int(self.fps_combo.currentData() or 60)
            layout = str(self.layout_combo.currentData() or "nintendo")
            use_ffpkg = self.chk_ffpkg.isChecked()
            include_shaders = self.chk_pretranslate.isChecked()
            artwork_opts = ArtworkOptions(cover_image=Path(cover_txt), logo_image=Path(logo_txt))
            self._set_busy(True, label="PS5 Build...")
            cancel_req = self._cancel_req

            def _check_cancel(msg: str = "Build cancelled.") -> None:
                if cancel_req is not None and cancel_req.requested():
                    raise BuildCancelled(msg)

            def _do_build(emit: Callable[[int, str], None]) -> Any:
                _check_cancel("Cancelled before build started.")
                ffpkg_out: Path | None = None
                built_target: Path = title_dir / "eboot.bin"
                resolved_shaders_dir: Path | None = None
                effective_game = game_source

                if sys.platform == "win32":
                    emit(5, f"[WSL2] Starting {TITLE_ID} build ({res} @ {hz}Hz, storage={storage_root})...")
                    shaders_target = (
                        (title_dir / "shader-cache")
                        if title_dir.resolve() != default_title_dir().resolve()
                        else default_shaders_dir()
                    )
                    built_target = wsl_backend.run_full_build(
                        game_dir=game_source,
                        title_dir=title_dir,
                        sdk_dir=sdk_dir,
                        res=res,
                        hz=hz,
                        frame_gen="off",
                        storage_root=storage_root,
                        include_prompts=True,
                        prompts_layout=layout,
                        include_shaders=include_shaders,
                        shaders_dir=shaders_target,
                        cover_image=Path(cover_txt),
                        logo_image=Path(logo_txt),
                        pack_ffpkg=use_ffpkg,
                        progress_cb=lambda pct, m: emit(min(88 if deploy_after else 98, pct), m),
                        cancel_request=cancel_req,
                    )
                    if use_ffpkg:
                        ffpkg_out = built_target
                    resolved_shaders_dir = shaders_target if include_shaders else None
                else:
                    emit(10, f"[build] Building {TITLE_ID} ({res} @ {hz}Hz, storage={storage_root})...")
                    built_target = run_build_pipeline(
                        game_dir=game_source,
                        title_dir=title_dir,
                        res=res,
                        hz=hz,
                        frame_gen="off",
                        storage_root=storage_root,
                        include_prompts=True,
                        prompts_layout=layout,
                        include_shaders=include_shaders,
                        artwork_options=artwork_opts,
                        keys_path=None,
                        log_cb=lambda m: emit(50, m),
                    )
                    _check_cancel("Build cancelled before .ffpkg packaging.")
                    if effective_game.is_file() or not (effective_game / "exefs").is_dir():
                        effective_game = resolve_game_source(
                            effective_game,
                            work_dir=title_dir.parent / "extracted-dumps",
                            upstream_root=resolve_upstream_root(),
                            keys_path=None,
                            log_cb=lambda m: emit(65, m),
                        )
                    if include_shaders:
                        if (title_dir / "shader-cache" / "shader-cache.pack").is_file():
                            resolved_shaders_dir = title_dir / "shader-cache"
                        else:
                            resolved_shaders_dir = default_shaders_dir()
                    if use_ffpkg:
                        emit(72, f"[ffpkg] Packing All-in-One UFS2 {TITLE_ID}.ffpkg...")
                        romfs_idx = next(
                            (
                                p
                                for p in (
                                    title_dir / "romfs-index.bin",
                                    title_dir / ".work" / "build" / PORT_SLUG / "romfs-index.bin",
                                    PROJECT_ROOT / "build" / PORT_SLUG / "romfs-index.bin",
                                )
                                if p.is_file()
                            ),
                            None,
                        )
                        ffpkg_out = build_ffpkg(
                            title_dir,
                            game_dir=effective_game,
                            romfs_index=romfs_idx,
                            shader_cache_dir=resolved_shaders_dir,
                            progress_cb=lambda m: emit(84, m),
                        )

                if cancel_req is not None and not cancel_req.finish_build():
                    raise BuildCancelled("Build cancelled before FTP deployment.")

                if deploy_after:
                    emit(90, f"[ftp] Deploying to PS5 ({storage_root})...")
                    if use_ffpkg and ffpkg_out is not None:
                        deploy_ffpkg(
                            host,
                            port,
                            ffpkg_out,
                            storage_root=storage_root,
                            dry_run=dry_run,
                            progress_cb=lambda m: emit(95, m),
                        )
                    else:
                        deploy_full_title(
                            host,
                            port,
                            title_dir,
                            storage_root=storage_root,
                            shader_cache_dir=resolved_shaders_dir,
                            game_dir=effective_game,
                            force=force_upload,
                            dry_run=dry_run,
                            progress_cb=lambda m: emit(95, m),
                        )
                emit(100, "[ok] Pipeline complete!")
                return ffpkg_out or built_target

            self._worker = TaskWorker(_do_build)
            self._worker.progress.connect(self._on_progress)
            self._worker.finished_ok.connect(self._on_build_done)
            self._worker.cancelled.connect(self._on_build_cancelled)
            self._worker.failed.connect(self._on_task_failed)
            self._worker.start()

        def _on_build_done(self, _res: Any) -> None:
            self.progress_bar.setValue(100)
            self._set_busy(False)
            self._log("[ok] PS5 build pipeline finished cleanly!")

        def _on_task_failed(self, err: str) -> None:
            self._set_busy(False)
            self._log(f"[err] {err}")

    return PS5HwaiBuilderWindow


def launch_gui(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=f"{APP_TITLE} — {APP_NAME}")
    parser.add_argument("--lang", choices=("es", "en"), default=None)
    parser.add_argument("--no-modal", action="store_true", help="Skip startup PS5 FTP modal")
    args, qt_args = parser.parse_known_args(argv)

    from PyQt6.QtWidgets import QApplication  # noqa: PLC0415

    app = QApplication([sys.argv[0], *qt_args])
    win_cls = _build_qt_classes()
    win = win_cls(lang=args.lang, show_connect_modal=not args.no_modal)
    win.show()
    return int(app.exec())


main = launch_gui


if __name__ == "__main__":
    raise SystemExit(launch_gui())
