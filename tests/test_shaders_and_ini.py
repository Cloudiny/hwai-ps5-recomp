# ps5-switch-recomp-template — Tests for RomFS index, shaders, PYTHONSAFEPATH fix, INI, and preflight.
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for self-contained shader tools, romfs_index, INI generator, and preflight audit."""

from __future__ import annotations

import json
import os
import struct
from pathlib import Path

from builder import DATA_SLUG, INI_NAME, XLATE_BIN_NAME, romfs_index
from scripts import gen_ps5_ini, pack_shader_cache, preflight_audit, prepare_ps5_shaders, shader_census


def test_romfs_index_roundtrip_and_loose_image(tmp_path: Path) -> None:
    (tmp_path / "a").mkdir()
    (tmp_path / "a" / "hello.txt").write_bytes(b"world")
    manifest = {
        "status": "pass",
        "romfs_size": 5,
        "romfs_sha256": "0" * 64,
        "files": [{"path": "a/hello.txt", "offset": 0, "size": 5}],
    }
    blob = romfs_index.build_index(manifest)
    assert blob[:8] == romfs_index.MAGIC
    loose = romfs_index.LooseImage({"loose": str(tmp_path), "files": manifest["files"]})
    assert list(loose.at.values())[0]["path"] == "a/hello.txt"
    loose.seek(0)
    assert loose.read(5) == b"world"


def test_prepare_ps5_shaders_clears_pythonsafepath(tmp_path: Path, monkeypatch: object) -> None:
    monkeypatch.setenv("PYTHONSAFEPATH", "1")  # type: ignore[attr-defined]
    monkeypatch.setenv("PYTHONPATH", "/existing/path")  # type: ignore[attr-defined]
    tool_dir = tmp_path / "tools"
    env = prepare_ps5_shaders._upstream_python_env(tool_dir)
    assert "PYTHONSAFEPATH" not in env
    assert env["PYTHONPATH"].startswith(str(tool_dir) + os.pathsep)


def test_shader_census_and_pack_shader_cache_roundtrip(tmp_path: Path) -> None:
    # Build synthetic shader directory and test binary packing
    cache_dir = tmp_path / "shader-cache"
    cache_dir.mkdir()
    spv_hash = "0123456789abcdef" * 4
    (cache_dir / f"{spv_hash}.spv").write_bytes(b"\x03\x02\x23\x07\x00\x00\x01\x00")
    (cache_dir / f"{spv_hash}.res.json").write_text('{"bindings": []}', encoding="utf-8")

    pack_path = cache_dir / pack_shader_cache.PACK
    entries_total, packed_new, skipped_empty, _ = pack_shader_cache.pack(cache_dir)
    assert entries_total == 2 and packed_new == 2 and skipped_empty == 0
    raw = pack_path.read_bytes()
    assert raw[:8] == pack_shader_cache.MAGIC
    entries = struct.unpack_from("<I", raw, 8)[0]
    assert entries == 2

    # Confirm shader_census scan on empty indexed RomFS writes a valid empty seed-nvn2.bin
    empty_romfs = tmp_path / "empty_romfs"
    empty_romfs.mkdir()
    (empty_romfs / "index.json").write_text(
        json.dumps({"status": "pass", "loose": str(empty_romfs), "files": []}),
        encoding="utf-8",
    )
    seed_out = tmp_path / "seed_out"
    seed = shader_census.scan_romfs_to_seed(empty_romfs, seed_out)
    assert seed.is_file()
    assert seed.read_bytes()[:8] == b"DKBN2SD1"


def test_gen_ps5_ini_fsr3_and_storage(tmp_path: Path) -> None:
    caps = json.loads((Path(__file__).resolve().parent.parent / "docs" / "ps5_vk_caps.json").read_text())
    text = gen_ps5_ini.generate_ps5_ini(
        caps=caps,
        res="2560x1440",
        hz=120,
        frame_gen="fsr3",
        xlate_id="a" * 64,
        storage_root="/mnt/ext1",
    )
    assert "frame_gen = 2x" in text
    assert "frame_gen_by = fsr3" in text
    assert "fps_limit = 60" in text
    assert f"shader_cache = /mnt/ext1/{DATA_SLUG}/shader-cache" in text
    assert "memory = import" in text
    assert f"xlate_id = {'a' * 64}" in text
    assert "pad_layout = nintendo" in text
    assert "xlate =" not in text
    assert "listen://" not in text
    assert XLATE_BIN_NAME and INI_NAME


def test_ps5_xlate_bridge_accept_is_nonblocking_and_bounded() -> None:
    src = (Path(__file__).resolve().parent.parent / "ps5" / "port_platform_ps5.c").read_text(encoding="utf-8")
    assert "#include <poll.h>" in src
    assert "xlate_set_nonblock(lfd, 1)" in src
    assert "xlate_poll_fd(lfd, POLLIN" in src
    assert "xlate_set_nonblock(s, 0)" in src
    assert "XLATE_RETRY_COOLDOWN_NS" in src


def test_preflight_audit_detects_nvn2_and_scenario(tmp_path: Path) -> None:
    game = tmp_path / "sample_switch2"
    exefs = game / "exefs"
    romfs = game / "romfs"
    exefs.mkdir(parents=True)
    romfs.mkdir(parents=True)
    # Build minimal valid NSO0 header (text size 10 MiB, ro size 1 MiB, data size 1 MiB)
    nso = bytearray(0x40)
    nso[0:4] = b"NSO0"
    struct.pack_into("<I", nso, 0x18, 10 * 1024 * 1024)
    struct.pack_into("<I", nso, 0x28, 1024 * 1024)
    struct.pack_into("<I", nso, 0x38, 1024 * 1024)
    (exefs / "main").write_bytes(bytes(nso) + b"\x00" * 1024)
    (exefs / "sdk").write_bytes(b"NSO0" + b"\x00" * 60 + b"sdk_nnSdk\x00nin_ounce\x00nvn2\x00")
    (exefs / "rtld").write_bytes(b"NSO0" + b"\x00" * 60)
    npdm = bytearray(0x80)
    npdm[0:4] = b"META"
    npdm[0x0C] = 0x01  # 64-bit
    (exefs / "main.npdm").write_bytes(bytes(npdm))
    (romfs / "Data" / "Shader").mkdir(parents=True)
    (romfs / "Data" / "Shader" / "test.shader_archive").write_bytes(b"SARC")

    report = preflight_audit.audit_source(game, work_dir=tmp_path / "work")
    assert report["verdict"] == "HIGH_VIABILITY"
    assert report["exefs"]["markers"]["nvn2_switch2"] is True
    assert "Scenario A" in report["recommended_scenario"]


def test_resolve_shader_workers_caps_by_env_and_mem() -> None:
    gib = 1 << 30
    # 12 cores + plenty of RAM -> 6 workers (CPU cap)
    assert prepare_ps5_shaders._resolve_shader_workers(cpu=12, mem_available_bytes=32 * gib, env_override="") == 6
    # 12 cores + WSL2 ~6.9 GiB -> 3 workers (1.8 GiB/worker cap)
    assert prepare_ps5_shaders._resolve_shader_workers(cpu=12, mem_available_bytes=int(6.9 * gib), env_override="") == 3
    # Very low RAM -> floor at 1
    assert prepare_ps5_shaders._resolve_shader_workers(cpu=12, mem_available_bytes=int(1.2 * gib), env_override="") == 1
    # PS5_SHADER_WORKERS caps below RAM/CPU
    assert prepare_ps5_shaders._resolve_shader_workers(cpu=12, mem_available_bytes=32 * gib, env_override="2") == 2
    # RAM still caps even if PS5_SHADER_WORKERS is higher
    assert prepare_ps5_shaders._resolve_shader_workers(cpu=12, mem_available_bytes=int(3.9 * gib), env_override="6") == 2
    # Invalid override ignored gracefully
    assert prepare_ps5_shaders._resolve_shader_workers(cpu=12, mem_available_bytes=32 * gib, env_override="bad") == 6


def test_prepare_offline_retries_single_worker_on_sigkill(tmp_path: Path, monkeypatch: object) -> None:
    import subprocess

    romfs = tmp_path / "romfs"
    romfs.mkdir()
    (romfs / "romfs.bin").write_bytes(b"\x00" * 16)
    (romfs / "index.json").write_text(json.dumps({"status": "pass", "files": []}), encoding="utf-8")

    xlate_dir = tmp_path / "xlate"
    xlate_dir.mkdir()
    xlate_bin = xlate_dir / XLATE_BIN_NAME
    xlate_bin.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    xlate_bin.chmod(0o755)
    (xlate_dir / f"{XLATE_BIN_NAME}.id").write_text("a" * 64 + "\n", encoding="ascii")

    prep_bin = xlate_dir / "ps5_shader_prep"
    prep_bin.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    prep_bin.chmod(0o755)

    out_dir = tmp_path / "shader-cache"
    seed_dir = tmp_path / "shaders-nvn2"
    seed_dir.mkdir()
    (seed_dir / "seed-nvn2.bin").write_bytes(b"DKBN2SD1" + struct.pack("<I", 0) + b"\x00" * 16)

    monkeypatch.setattr(prepare_ps5_shaders, "_ensure_ps5_shader_prep", lambda *a, **kw: prep_bin)  # type: ignore[attr-defined]
    monkeypatch.setattr(prepare_ps5_shaders, "_resolve_shader_workers", lambda *a, **kw: 4)  # type: ignore[attr-defined]
    monkeypatch.setattr(  # type: ignore[attr-defined]
        prepare_ps5_shaders,
        "pack_ps5_shader_cache",
        lambda **kw: {"status": "ok"},
    )
    monkeypatch.setattr(prepare_ps5_shaders, "PROJECT_ROOT", tmp_path)  # type: ignore[attr-defined]

    calls: list[list[str]] = []

    def fake_run(cmd: list[str], env: dict[str, str] | None = None, check: bool = False) -> subprocess.CompletedProcess[str]:
        calls.append(list(cmd))
        rc = -9 if len(calls) == 1 else 0
        return subprocess.CompletedProcess(cmd, rc)

    monkeypatch.setattr(prepare_ps5_shaders.subprocess, "run", fake_run)  # type: ignore[attr-defined]

    caps = {"title_id": "PPSA99202", "vk_caps": {"float64": 1, "sbuf_align": 0, "subgroup": [64, 32, 32, 64], "gather_bits": 8}}
    res = prepare_ps5_shaders.prepare_offline_ps5_shader_cache(
        romfs_dir=romfs,
        out_dir=out_dir,
        caps=caps,
        xlate_dir=xlate_dir,
    )
    assert res == {"status": "ok"}
    assert len(calls) == 2
    assert calls[0][2:4] == ["4", "4"]
    assert calls[1][2:4] == ["1", "1"]


def test_prepare_offline_fails_fast_when_shader_prep_missing(tmp_path: Path, monkeypatch: object) -> None:
    import pytest

    romfs = tmp_path / "romfs"
    romfs.mkdir()
    (romfs / "romfs.bin").write_bytes(b"\x00" * 16)
    (romfs / "index.json").write_text(json.dumps({"status": "pass", "files": []}), encoding="utf-8")

    xlate_dir = tmp_path / "xlate"
    xlate_dir.mkdir()
    xlate_bin = xlate_dir / XLATE_BIN_NAME
    xlate_bin.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    xlate_bin.chmod(0o755)
    (xlate_dir / f"{XLATE_BIN_NAME}.id").write_text("a" * 64 + "\n", encoding="ascii")

    seed_dir = tmp_path / "shaders-nvn2"
    seed_dir.mkdir()
    (seed_dir / "seed-nvn2.bin").write_bytes(b"DKBN2SD1" + struct.pack("<I", 10) + b"\x00" * 16)

    monkeypatch.setattr(prepare_ps5_shaders, "_ensure_ps5_shader_prep", lambda *a, **kw: None)  # type: ignore[attr-defined]
    monkeypatch.setattr(prepare_ps5_shaders, "PROJECT_ROOT", tmp_path)  # type: ignore[attr-defined]

    caps = {"title_id": "PPSA99202", "vk_caps": {"float64": 1, "sbuf_align": 0, "subgroup": [64, 32, 32, 64], "gather_bits": 8}}
    with pytest.raises(RuntimeError, match="ps5_shader_prep helper binary is missing"):
        prepare_ps5_shaders.prepare_offline_ps5_shader_cache(
            romfs_dir=romfs,
            out_dir=tmp_path / "shader-cache",
            caps=caps,
            xlate_dir=xlate_dir,
        )


def test_ensure_ps5_shader_prep_uses_bundled_default_xlate_dir(tmp_path: Path, monkeypatch: object) -> None:
    bundled_dir = tmp_path / "bundled_xlate"
    bundled_dir.mkdir()
    bundled_prep = bundled_dir / "ps5_shader_prep"
    bundled_prep.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    bundled_prep.chmod(0o755)

    monkeypatch.setattr(prepare_ps5_shaders, "DEFAULT_XLATE_DIR", bundled_dir)  # type: ignore[attr-defined]
    monkeypatch.setattr(prepare_ps5_shaders, "PROJECT_ROOT", tmp_path)  # type: ignore[attr-defined]

    resolved = prepare_ps5_shaders._ensure_ps5_shader_prep(tmp_path / "other_xlate", lambda _: None)
    assert resolved == bundled_prep
