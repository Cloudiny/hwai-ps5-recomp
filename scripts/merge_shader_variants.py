#!/usr/bin/env python3
# hwai-ps5-recomp — Merge legal metadata-only shader answer variants from PS5 shader-answers.bin.
# SPDX-License-Identifier: GPL-3.0-or-later
"""Decode TOTKSANS records from shader-answers.bin (local or via PS5 FTP) and merge unique
legal metadata-only rows (code_hash + stage + tex/img/attr/fout types, zero game bytecode)
into docs/hwai_shader_variants.tsv for offline PC pre-translation.
"""

from __future__ import annotations

import argparse
import ftplib
import hashlib
import io
import json
import struct
import sys
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_TSV = PROJECT_ROOT / "docs" / "hwai_shader_variants.tsv"
HEADER_LINE = (
    "# Hyrule Warriors: Age of Imprisonment — Legal Metadata-Only Shader Answer Variants (MIT / Zero Game Bytecode)"
)

STAGE_NAMES = {0: "vs", 1: "tcs", 2: "tes", 3: "gs", 4: "fs", 5: "cs"}
TEX_NAMES = {
    1: "1d",
    2: "1darray",
    3: "buffer",
    4: "2d",
    5: "2darray",
    6: "2dms",
    7: "2dmsarray",
    8: "3d",
    9: "cube",
    10: "cubearray",
}
TYP_NAMES = {0: "float", 1: "sint", 2: "uint"}


def _answers_to_json(
    tex_type: bytes, img_type: bytes, img_fmt: bytes, attr_type: bytes, frag_out: bytes
) -> str | None:
    deps: dict[str, dict[str, object]] = {}
    tex_map = {str(i): TEX_NAMES[t] for i, t in enumerate(tex_type) if t in TEX_NAMES}
    if tex_map:
        deps["tex"] = tex_map
    img_map = {
        str(i): {"type": TEX_NAMES[t], "fmt": int(img_fmt[i])}
        for i, t in enumerate(img_type)
        if t in TEX_NAMES
    }
    if img_map:
        deps["img"] = img_map
    attr_map = {str(i): TYP_NAMES[t] for i, t in enumerate(attr_type) if t in TYP_NAMES and t != 0}
    if attr_map:
        deps["attr"] = attr_map
    fout_map = {str(i): TYP_NAMES[t] for i, t in enumerate(frag_out) if t in TYP_NAMES and t != 0}
    if fout_map:
        deps["fout"] = fout_map
    if not deps:
        return None
    return json.dumps(deps, sort_keys=True, separators=(",", ":"))


def decode_in_bytes(data: bytes) -> tuple[str, str, str] | None:
    """Decode a single TKSI .in file (from <cache>/in/*.in) into (code_hash, stage, canonical_json)."""
    if len(data) < 24 or data[:4] != b"TKSI":
        return None
    _magic, _version, stage_id, length, c1_len, ans_sz = struct.unpack_from("<IIIIII", data, 0)
    stage = STAGE_NAMES.get(stage_id)
    if stage is None or stage_id == 3 or ans_sz < 136:
        return None
    ctl_off = 24 + ans_sz
    code_off = ctl_off + 0x880
    c1_off = code_off + length
    if c1_off + c1_len > len(data):
        return None
    ans = data[24 : 24 + ans_sz]
    ctl = data[ctl_off:code_off]
    code = data[code_off:c1_off]
    c1 = data[c1_off : c1_off + c1_len]
    deps_json = _answers_to_json(ans[0:32], ans[32:64], ans[64:96], ans[96:128], ans[128:136])
    if deps_json is None:
        return None
    code_hash = hashlib.sha256(
        struct.pack("<I", stage_id) + ctl + struct.pack("<Q", length) + code + struct.pack("<I", c1_len) + c1
    ).hexdigest()
    return (code_hash, stage, deps_json)


def decode_in_dir(in_dir: Path) -> list[tuple[str, str, str]]:
    """Decode all TKSI *.in files in a local directory."""
    rows: list[tuple[str, str, str]] = []
    for p in sorted(in_dir.glob("*.in")):
        rec = decode_in_bytes(p.read_bytes())
        if rec is not None:
            rows.append(rec)
    return rows


def decode_answers_bin(data: bytes) -> list[tuple[str, str, str]]:
    """Return list of (code_hash_hex, stage_name, canonical_json) from TOTKSANS bytes."""
    if len(data) < 16 or data[:8] != b"TOTKSANS":
        raise ValueError("Invalid shader-answers.bin header (expected TOTKSANS)")
    version, rec_size = struct.unpack_from("<II", data, 8)
    if version not in (1, 2) or rec_size < 204:
        raise ValueError(f"Unsupported TOTKSANS version={version} rec_size={rec_size}")

    rows: list[tuple[str, str, str]] = []
    pos = 16
    while pos + rec_size <= len(data):
        rec = data[pos : pos + rec_size]
        pos += rec_size
        stage_id = struct.unpack_from("<I", rec, 0)[0]
        stage = STAGE_NAMES.get(stage_id)
        if stage is None:
            continue
        code_hash = rec[4:36].hex()
        deps_json = _answers_to_json(rec[68:100], rec[100:132], rec[132:164], rec[164:196], rec[196:204])
        if deps_json is None:
            continue
        rows.append((code_hash, stage, deps_json))
    return rows


def fetch_answers_via_ftp(host: str, port: int, remote_path: str) -> bytes:
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=15)
    ftp.login("anonymous", "")
    buf = io.BytesIO()
    ftp.retrbinary(f"RETR {remote_path}", buf.write)
    ftp.quit()
    return buf.getvalue()


def merge_into_tsv(tsv_path: Path, new_rows: list[tuple[str, str, str]]) -> tuple[int, int]:
    existing: set[tuple[str, str, str]] = set()
    if tsv_path.is_file():
        for ln in tsv_path.read_text(encoding="utf-8").splitlines():
            if not ln.startswith("V\t"):
                continue
            parts = ln.split("\t")
            if len(parts) >= 4:
                try:
                    norm = json.dumps(json.loads(parts[3]), sort_keys=True, separators=(",", ":"))
                except Exception:
                    norm = parts[3]
                existing.add((parts[1].lower(), parts[2].lower(), norm))

    before = len(existing)
    for ch, st, dj in new_rows:
        existing.add((ch.lower(), st.lower(), dj))
    added = len(existing) - before

    sorted_rows = sorted(existing, key=lambda r: (r[0], r[1], r[2]))
    lines = [HEADER_LINE] + [f"V\t{ch}\t{st}\t{dj}" for ch, st, dj in sorted_rows]
    tsv_path.parent.mkdir(parents=True, exist_ok=True)
    tsv_path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return len(existing), added


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Merge shader-answers.bin or shader-cache/in/*.in variants into docs/hwai_shader_variants.tsv"
    )
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--file", type=Path, help="Local shader-answers.bin path")
    src.add_argument("--in-dir", type=Path, help="Local directory of TKSI *.in files (from <cache>/in/)")
    src.add_argument("--ftp-host", type=str, help="PS5 FTP IP address to fetch /data/hwai-ps5/shader-answers.bin")
    ap.add_argument("--ftp-port", type=int, default=2121)
    ap.add_argument("--remote-path", type=str, default="/data/hwai-ps5/shader-answers.bin")
    ap.add_argument("--tsv", type=Path, default=DEFAULT_TSV)
    args = ap.parse_args(argv)

    if args.in_dir is not None:
        rows = decode_in_dir(args.in_dir)
    else:
        raw = args.file.read_bytes() if args.file else fetch_answers_via_ftp(args.ftp_host, args.ftp_port, args.remote_path)
        rows = decode_answers_bin(raw)
    total, added = merge_into_tsv(args.tsv, rows)
    print(f"[ok] Decoded {len(rows)} records -> {args.tsv} now has {total} unique variants (+{added} new)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
