"""Unit tests for scripts/ktgl_ps_prompts.py (DualSense button prompt generator)."""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

from PIL import Image

from scripts.ktgl_ps_prompts import (
    HUD_BG_19_GLYPHS,
    HUD_PACK_61_GLYPHS,
    HUD_PACK_73_FACE_BOXES,
    HUD_PACK_73_SHOULDER_BOXES,
    LAYOUT_MAPS,
    _render_ui_face_button,
    _render_ui_shoulder,
    _render_ui_system_icon,
    append_uncompressed_fdata,
    build_single_uncompressed_fdata,
    decode_bc3_linear,
    deswizzle_nx2,
    encode_bc3_block,
    find_root_rdb_locator,
    patch_bc3_blocks,
    patch_root_rdb,
    swizzle_nx2,
)


def test_nx2_swizzle_roundtrip() -> None:
    bw, bh = 16, 32  # 64x128 texture in 4x4 BC3 blocks (exact multiple of 8 * 2^th = 32 block rows)
    orig = bytes((i * 37 + 13) & 0xFF for i in range(bw * bh * 16))
    swiz = swizzle_nx2(orig, bw, bh, bpp=16, th=2)
    assert bytes(swiz) != orig
    back = deswizzle_nx2(bytes(swiz), bw, bh, bpp=16, th=2)
    assert bytes(back) == orig


def test_bc3_block_roundtrip_and_selective_patch() -> None:
    # 16x16 white/transparent icon
    img = Image.new("RGBA", (16, 16), (255, 255, 255, 0))
    icon = _render_ui_face_button((16, 16), "cross")
    img.paste(icon, (0, 0))

    lin = bytearray(4 * 4 * 16)
    patch_bc3_blocks(lin, img, [(0, 0, 16, 16)])
    dec = decode_bc3_linear(lin, 16, 16)
    # Center of cross cutout should be near-transparent; outer circle rim should be opaque white
    assert dec.getpixel((8, 8))[3] < 40
    assert dec.getpixel((8, 2))[3] > 200
    assert dec.getpixel((8, 2))[0] > 220


def test_dualsense_vector_renders() -> None:
    for sym in ("cross", "circle", "square", "triangle"):
        im = _render_ui_face_button((42, 42), sym)
        assert im.size == (42, 42)
    for lbl, trig, right in (("L1", False, False), ("R1", False, True), ("L2", True, False), ("R2", True, True)):
        im = _render_ui_shoulder((40, 32), lbl, trig, right)
        assert im.size == (40, 32)
    for kind in ("PLUS_RAW", "MINUS_RAW", "PLUS_CIRC", "MINUS_CIRC"):
        im = _render_ui_system_icon((34, 34), kind)
        assert im.size == (34, 34)
    assert set(LAYOUT_MAPS.keys()) == {"ps5", "nintendo"}


def test_append_uncompressed_fdata_and_patch_root_rdb() -> None:
    # Build synthetic 2-entry .fdata
    pdrk = b"PDRK0000" + struct.pack("<Q", 0x10)
    idrk_hdr = bytearray(0x58)
    idrk_hdr[0:8] = b"IDRK0000"
    struct.pack_into("<QQQIIII", idrk_hdr, 8, 0x68, 0x10, 0x20, 0x8, 0x26D64C25, 0xAFBEC60C, 0x00400000)
    orig_fdata = pdrk + bytes(idrk_hdr) + b"\xAA" * 0x10 + b"SECOND_ENTRY_DATA"

    payload = b"GT1G0600" + b"\x55" * 0x40
    new_fdata, new_off, new_entry_sz = append_uncompressed_fdata(orig_fdata, bytes(idrk_hdr), payload)
    # Original entries untouched
    assert new_fdata[: len(orig_fdata)] == orig_fdata
    assert new_off % 16 == 0
    assert new_entry_sz == 0x58 + len(payload)
    # Verify appended IDRK0000 header fields + CRC32
    e_sz, c_sz, u_sz, _, fid, _, fl, crc = struct.unpack_from("<QQQIIIII", new_fdata, new_off + 8)
    assert e_sz == new_entry_sz
    assert c_sz == len(payload)
    assert u_sz == len(payload)
    assert fid == 0x26D64C25
    assert (fl & 0x00400000) == 0
    assert crc == (zlib.crc32(payload) & 0xFFFFFFFF)

    # Synthetic root.rdb with one entry for fid=0x26d64c25
    rdb_hdr = b"_DRK0000" + b"\x00" * 0x18
    rec = bytearray(0x65)
    rec[0:8] = b"IDRK0000"
    struct.pack_into("<QQQIIII", rec, 8, 0x65, 0x0D, 0x20, 0x8, 0x26D64C25, 0xAFBEC60C, 0x00420000)
    loc_off = 0x65 - 0x0D
    rec[loc_off] = 0x01
    rec[loc_off + 1] = 0x04
    struct.pack_into("<IIH", rec, loc_off + 2, 0x10, 0x68, 0x01AB)
    orig_rdb = rdb_hdr + bytes(rec) + b"\x00\x00\x00"

    patched = patch_root_rdb(orig_rdb, {0x26D64C25: (new_off, new_entry_sz, len(payload))})
    _, _, new_u, _, _, _, new_fl = struct.unpack_from("<QQQIIII", patched, 0x20 + 8)
    assert new_u == len(payload)
    assert new_fl == 0x00020000
    got_off, got_sz, got_idx = struct.unpack_from("<IIH", patched, 0x20 + loc_off + 2)
    assert got_off == new_off
    assert got_sz == new_entry_sz
    assert got_idx == 0x01AB

    # Verify 4-tuple rdx_idx redirection + build_single_uncompressed_fdata + radial HUD glyph tables
    single_fdata, s_off, s_sz = build_single_uncompressed_fdata(pdrk, bytes(idrk_hdr), payload)
    assert s_off == 0x10 and s_sz == 0x58 + len(payload)
    assert len(single_fdata) == 0x10 + s_sz

    redirected = patch_root_rdb(orig_rdb, {0x26D64C25: (new_off, new_entry_sz, len(payload), 0x07C2)})
    assert find_root_rdb_locator(redirected, 0x26D64C25) == (new_off, new_entry_sz, 0x07C2)
    assert set(HUD_PACK_73_FACE_BOXES.keys()) == {"A", "B", "X", "Y"}
    assert set(HUD_PACK_73_SHOULDER_BOXES.keys()) == {"R", "ZR"}
    assert len(HUD_PACK_61_GLYPHS) == 32
    assert len(HUD_BG_19_GLYPHS) == 12
