# hwai-ps5-recomp — Unit tests for Windows Builder, WSL2 backend, cancel/progress, bundled SDK, and GUI v0.3.0.
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify Rule 15 & Rule 16 compliance across Linux and Windows Desktop Builders."""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path
from unittest import mock

import pytest

PROJECT_ROOT = Path(__file__).resolve().parent.parent
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from builder import APP_NAME, ENV_PREFIX, GITHUB_REPO, PORT_SLUG, TITLE_ID, __version__  # noqa: E402
from builder import bundled_sdk, ffpkg, ftp_deploy, wsl_backend, wsl_supervisor  # noqa: E402
from builder.build_cancel import CANCELLED_PREFIX, BuildCancelled, CancelRequest  # noqa: E402
from builder.progress_detail import detail_from_message, make_nup_progress  # noqa: E402
from scripts import make_windows_builder, prepare_private_wsl_image, setup_ps5_sdk  # noqa: E402


def test_cancel_request_atomic_bind_and_finish_window(tmp_path: Path) -> None:
    req = CancelRequest()
    assert not req.requested()
    with pytest.raises(ValueError):
        req.request("invalid")

    cancel_file = tmp_path / "cancel"
    req.bind(cancel_file)
    assert req.request("discard") is True
    assert req.request("keep") is False  # first mode wins
    assert req.requested() is True
    assert req.mode() == "discard"
    assert cancel_file.read_text(encoding="ascii") == "discard"
    assert req.finish_build() is False

    req2 = CancelRequest()
    assert req2.finish_build() is True
    assert req2.request("keep") is False  # window closed


def test_progress_detail_parsing_and_nup_throttling() -> None:
    assert detail_from_message("[detail] 50/100 Unpacking assets") == (50, 100, "Unpacking assets")
    assert detail_from_message("[detail] 150/100 Clamped") == (100, 100, "Clamped")
    assert detail_from_message("[detail] 0/0 Working") == (0, 0, "Working")
    assert detail_from_message("[12/51] CC 'main_0002.c'") == (12, 51, "Cross-compilation: [12/51] CC 'main_0002.c'")
    assert detail_from_message("emitted 200/362 chunks, 138s") == (200, 362, "C code generation: emitted 200/362 chunks, 138s")
    assert detail_from_message("[shaders] 1,200/1,698 processed") == (1200, 1698, "Shader translation: [shaders] 1,200/1,698 processed")
    assert detail_from_message("[3/7] Compiling runtime") == (0, 0, "Stage 3/7: Compiling runtime")
    assert detail_from_message("Adding files to image... 67%") == (67, 100, "FFPKG: Adding files to image... 67%")
    assert detail_from_message("[ffpkg] Verifying UFS2") == (0, 0, "Verifying UFS2 filesystem integrity")
    assert detail_from_message("ordinary log line") is None

    lines: list[str] = []
    t = [0.0]
    cb = make_nup_progress(lines.append, clock=lambda: t[0])
    cb(1024, 4096)
    t[0] = 0.2
    cb(2048, 4096)  # throttled (< 1s)
    t[0] = 1.5
    cb(4096, 4096)  # final always emitted
    assert len(lines) == 2
    assert "[detail] 4096/4096 NUP extraction & verification:" in lines[-1]


def test_bundled_sdk_default_url_points_to_hwai_repo(monkeypatch: pytest.MonkeyPatch) -> None:
    for key in (f"{ENV_PREFIX}_PS5_KIT_URL", f"{ENV_PREFIX}_PS5_SDK_URL", "PS5_SDK_URL"):
        monkeypatch.delenv(key, raising=False)
    url = bundled_sdk.default_sdk_url()
    assert GITHUB_REPO == "Cloudiny/hwai-ps5-recomp"
    assert url == "https://github.com/Cloudiny/hwai-ps5-recomp/releases/download/ps5-kit-v1/ps5-kit-v1.tar.zst"
    assert setup_ps5_sdk.DEFAULT_SDK_URL == url


def test_bundled_sdk_resolves_extracted_directory(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    sdk = tmp_path / "third_party" / "ps5-sdk"
    (sdk / "kit").mkdir(parents=True)
    (sdk / "tools" / "bin").mkdir(parents=True)
    (sdk / "kit" / "kit.json").write_text("{}", encoding="utf-8")
    (sdk / "tools" / "bin" / "clang").write_text("#!/bin/sh\n", encoding="utf-8")
    for key in (f"{ENV_PREFIX}_PS5_SDK_SRC", "PS5_SDK_SRC", "PS5_KIT_DIR", f"{ENV_PREFIX}_APPIMAGE_ROOT"):
        monkeypatch.delenv(key, raising=False)
    assert bundled_sdk.resolve_bundled_sdk(project_root=tmp_path) == sdk
    assert bundled_sdk.installed_sdk(project_root=tmp_path) == sdk


def test_ffpkg_rejects_broken_symlink_fast(tmp_path: Path) -> None:
    src = tmp_path / "src"
    dst = tmp_path / "dst"
    src.mkdir()
    dangling = src / "broken.bin"
    dangling.symlink_to(tmp_path / "does-not-exist.bin")
    with pytest.raises(FileNotFoundError, match="Unresolvable symbolic link"):
        ffpkg._link_or_copy_tree(src, dst)


def test_ftp_always_upload_and_staged_paths() -> None:
    assert ftp_deploy._always_upload(f"/mnt/ext1/homebrew/{TITLE_ID}/eboot.bin") is True
    assert ftp_deploy._always_upload(f"/mnt/ext1/homebrew/{TITLE_ID}/sce_sys/pic0.dds") is True
    assert ftp_deploy._always_upload(f"/mnt/ext1/hwai-ps5/game/romfs/romfs.bin") is True
    assert ftp_deploy._always_upload(f"/mnt/ext1/hwai-ps5/shader-cache/shader-cache.pack") is True
    assert ftp_deploy.should_skip_by_size(f"/mnt/ext1/homebrew/{TITLE_ID}/sce_sys/pic0.dds", 16_000_000, 16_000_000) is False
    assert ftp_deploy.should_skip_by_size("/mnt/ext1/hwai-ps5/game/romfs/data.bin", 1_000_000, 1_000_000) is True


def test_wsl_backend_rejects_foreign_distro_unc_paths() -> None:
    wsl_backend.validate_host_path(r"C:\Games\HWAI")
    wsl_backend.validate_host_path(rf"\\wsl$\{wsl_backend.DISTRO}\home\hwai\out")
    wsl_backend.validate_host_path(rf"\\wsl.localhost\{wsl_backend.DISTRO}\home\hwai\out")
    with pytest.raises(ValueError, match="foreign WSL distribution"):
        wsl_backend.validate_host_path(r"\\wsl$\Ubuntu\home\user\file")
    with pytest.raises(ValueError, match="foreign WSL distribution"):
        wsl_backend.validate_host_path(r"\\wsl.localhost\Debian\tmp\x")


def test_wsl_backend_decode_utf16_and_live_progress() -> None:
    raw = "PS5HwaiBuilder-v2\r\n".encode("utf-16-le")
    assert wsl_backend.decode_wsl(raw) == "PS5HwaiBuilder-v2"
    pct, _ = wsl_backend._live_progress("emitted 181/362 chunks, 50s", 16)
    assert 16 <= pct <= 25
    pct2, _ = wsl_backend._live_progress("[25/50] CC 'main_0001.c'", 26)
    assert 26 <= pct2 <= 44
    pct3, _ = wsl_backend._live_progress("[shaders] 800/1,600 processed", 60)
    assert 65 <= pct3 <= 87


def test_wsl_supervisor_ownership_and_clean_discard_unlinks_marker(tmp_path: Path) -> None:
    root = tmp_path / "out"
    title = root / TITLE_ID
    shader = root / "shader-cache"
    root.mkdir()
    preexisting_ffpkg = root / f"{TITLE_ID}.ffpkg"
    preexisting_ffpkg.write_bytes(b"VALID_PREVIOUS_FFPKG")

    ws = wsl_supervisor.prepare_workspace(title, shader)
    marker = root / wsl_supervisor.MARKER
    assert marker.is_file()
    state = json.loads(marker.read_text(encoding="utf-8"))
    assert state["magic"] == wsl_supervisor.MAGIC
    assert f"{TITLE_ID}.ffpkg" not in state["owned"]

    # Simulate partial build output
    (title / ".work").mkdir(parents=True)
    (title / "eboot.bin").write_bytes(b"partial")
    shader.mkdir(parents=True)
    (shader / "partial.spv").write_bytes(b"spv")

    errors = wsl_supervisor.cleanup(ws, shader, "discard")
    assert errors == []
    assert not title.exists()
    assert not shader.exists()
    assert not marker.exists()  # Rule 16.2: marker unlinked after clean discard!
    assert preexisting_ffpkg.read_bytes() == b"VALID_PREVIOUS_FFPKG"


def test_windows_builder_packaging_cli_and_lockfile() -> None:
    lock_lines = [
        ln.strip()
        for ln in make_windows_builder.LOCK.read_text(encoding="utf-8").splitlines()
        if ln.strip() and not ln.strip().startswith("#")
    ]
    assert len(lock_lines) == 6
    for ln in lock_lines:
        digest, url = ln.split()
        assert len(digest) == 64
        assert url.startswith("https://")

    # Optional all-or-none check for offline rootfs arguments (Rule 16.4)
    with pytest.raises(SystemExit):
        make_windows_builder.main(["--rootfs", "/tmp/only-rootfs.tar"])

    res = make_windows_builder.version_resource(0x0409, {})
    assert APP_NAME.encode("utf-16-le") in res
    assert __version__.encode("utf-16-le") in res

    setup_sh = prepare_private_wsl_image.build_factory_setup()
    assert "dotnet-sdk-10.0" in setup_sh
    assert "ninja-build" in setup_sh
    assert "clang" in setup_sh
    assert wsl_backend.MARKER in setup_sh
    assert wsl_backend.MARKER_PATH in setup_sh


def test_gui_v030_sdk_picker_detail_bar_cancel_and_main_alias(tmp_path: Path) -> None:
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    from PyQt6.QtWidgets import QApplication  # noqa: PLC0415

    from builder import gui  # noqa: E402

    assert gui.main is gui.launch_gui

    app = QApplication.instance() or QApplication([])
    win_cls = gui._build_qt_classes()
    win = win_cls(lang="en", show_connect_modal=False)
    try:
        assert hasattr(win, "sdk_edit")
        assert hasattr(win, "btn_browse_sdk")
        assert hasattr(win, "detail_label")
        assert hasattr(win, "detail_bar")
        assert hasattr(win, "btn_cancel")
        assert win.btn_cancel.isEnabled() is False

        # Live detail progress bar responds to measured log messages
        win._set_busy(True, label="Testing")
        assert win.btn_cancel.isEnabled() is True
        win._on_progress(30, "[12/51] CC 'main_0002.c'")
        assert win.detail_bar.maximum() == 51
        assert win.detail_bar.value() == 12
        assert "Cross-compilation" in win.detail_label.text()

        # Indeterminate phase uses total=0 without fabricating a percentage
        win._on_progress(40, "[3/7] Compiling")
        assert win.detail_bar.minimum() == 0
        assert win.detail_bar.maximum() == 0

        # Cancel sets request and disables button
        win._on_cancel()
        assert win._cancel_req is not None and win._cancel_req.requested()
        assert win.btn_cancel.isEnabled() is False

        win._set_busy(False)
        assert win.btn_cancel.isEnabled() is False
        assert win._cancel_req is None

        # Verify Kit unpacks tuple cleanly on Linux
        with mock.patch("builder.gui.collect_readiness", return_value={"ok": True}), mock.patch(
            "builder.gui.format_check_report", return_value=("ALL CHECKS OK", 0)
        ):
            win._on_verify()
        assert "ALL CHECKS OK" in win.log_box.toPlainText()
    finally:
        win.close()
        app.processEvents()
