#!/usr/bin/env python3
"""Generates native-blended D2R Charm Bag UI layouts, strings, sprites (via art_gen.py),
and packs + verifies d2rl-charm-bag.mpq."""

import json
import struct
import sys
import zlib
from pathlib import Path
from PIL import Image

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from art_gen import (  # noqa: E402
    make_button_mold,
    make_charmbag_button,
    make_charmbag_controller_bg,
    make_charmbag_interior,
)

ROOT = TOOLS_DIR.parent
MPQ_SRC = ROOT / "mpq_src"
BUILD = ROOT / "build"

VERIFIED_NATIVE_SPRITES = {
    "$LeftSideSprite",
    "$LeftHingeSprite",
    "PANEL\\Character_Sheet\\Character_Background",
    "PANEL\\Inventory\\Background",
    "PANEL\\closebtn_4x",
    "PANEL\\gemsocket",
    "lobby\\final\\chatgem",
}


# ---------------------------------------------------------------------------
# D2R "SpA1" v31 Sprite writer
# ---------------------------------------------------------------------------
def write_sprite(img: Image.Image, path: Path, frame_count: int = 1) -> None:
    rgba = img.convert("RGBA")
    total_w, h = rgba.size
    assert total_w % frame_count == 0, f"Sprite width {total_w} not divisible by frame_count {frame_count}"
    frame_w = total_w // frame_count
    header = struct.pack(
        "<4sHHIIII16s",
        b"SpA1",
        31,           # version
        frame_w,      # frameWidth
        total_w,      # totalWidth
        h,            # height
        0,            # unk
        frame_count,  # frameCount
        b"\x00" * 16,
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as f:
        f.write(header)
        f.write(rgba.tobytes("raw", "RGBA"))


def write_sprite_pair(img: Image.Image, base_path: Path, frame_count: int = 1) -> None:
    write_sprite(img, base_path.with_suffix(".sprite"), frame_count)
    lw = max(frame_count, (img.width // 2 // frame_count) * frame_count)
    lh = max(1, img.height // 2)
    low = img.resize((lw, lh), Image.Resampling.LANCZOS)
    write_sprite(low, base_path.with_suffix(".lowend.sprite"), frame_count)


# ---------------------------------------------------------------------------
# Pure-Python MPQ v1 Packer + Verifier
# ---------------------------------------------------------------------------
def build_crypt_table() -> list[int]:
    seed = 0x00100001
    table = [0] * 0x500
    for i in range(0x100):
        idx = i
        for _ in range(5):
            seed = (seed * 125 + 3) % 0x2AAAAB
            t1 = (seed & 0xFFFF) << 16
            seed = (seed * 125 + 3) % 0x2AAAAB
            t2 = seed & 0xFFFF
            table[idx] = t1 | t2
            idx += 0x100
    return table


CRYPT = build_crypt_table()


def mpq_hash(s: str, hash_type: int) -> int:
    seed1 = 0x7FED7FED
    seed2 = 0xEEEEEEEE
    for ch in s.upper().encode("ascii"):
        seed1 = (CRYPT[(hash_type << 8) + ch] ^ (seed1 + seed2)) & 0xFFFFFFFF
        seed2 = (ch + seed1 + seed2 + (seed2 << 5) + 3) & 0xFFFFFFFF
    return seed1


def encrypt_block(data: bytes, key: int) -> bytes:
    seed = 0xEEEEEEEE
    n = len(data) // 4
    vals = list(struct.unpack(f"<{n}I", data[: n * 4]))
    for i in range(n):
        seed = (seed + CRYPT[0x400 + (key & 0xFF)]) & 0xFFFFFFFF
        ch = vals[i]
        vals[i] = (ch ^ (key + seed)) & 0xFFFFFFFF
        key = (((~key << 0x15) + 0x11111111) | (key >> 0x0B)) & 0xFFFFFFFF
        seed = (ch + seed + (seed << 5) + 3) & 0xFFFFFFFF
    return struct.pack(f"<{n}I", *vals) + data[n * 4 :]


def decrypt_block(data: bytes, key: int) -> bytes:
    seed = 0xEEEEEEEE
    n = len(data) // 4
    vals = list(struct.unpack(f"<{n}I", data[: n * 4]))
    for i in range(n):
        seed = (seed + CRYPT[0x400 + (key & 0xFF)]) & 0xFFFFFFFF
        ch = (vals[i] ^ (key + seed)) & 0xFFFFFFFF
        key = (((~key << 0x15) + 0x11111111) | (key >> 0x0B)) & 0xFFFFFFFF
        seed = (ch + seed + (seed << 5) + 3) & 0xFFFFFFFF
        vals[i] = ch
    return struct.pack(f"<{n}I", *vals) + data[n * 4 :]


def pack_mpq_v1(src_dir: Path, out_mpq: Path) -> None:
    sector_shift = 3
    sector_size = 512 << sector_shift
    rel_files = sorted(p.relative_to(src_dir).as_posix() for p in src_dir.rglob("*") if p.is_file())
    entries = [(rel, (src_dir / rel).read_bytes()) for rel in rel_files]
    entries.append(("(listfile)", ("\r\n".join(rel_files) + "\r\n").encode("utf-8")))

    ht_cnt = 64
    while ht_cnt < len(entries) * 2:
        ht_cnt *= 2

    ht = [[0xFFFFFFFF, 0xFFFFFFFF, 0xFFFF, 0xFFFF, 0xFFFFFFFF] for _ in range(ht_cnt)]
    bt = []
    file_blobs = bytearray()
    cur_offset = 32

    for block_idx, (name, raw) in enumerate(entries):
        fsize = len(raw)
        if fsize == 0:
            blob, flags = b"", 0x80000000
        else:
            num_sectors = (fsize + sector_size - 1) // sector_size
            sec_blobs = []
            for i in range(num_sectors):
                chunk = raw[i * sector_size : (i + 1) * sector_size]
                comp = b"\x02" + zlib.compress(chunk, level=6)
                sec_blobs.append(comp if len(comp) < len(chunk) else chunk)
            table_bytes = (num_sectors + 1) * 4
            offs = [table_bytes]
            for sb in sec_blobs:
                offs.append(offs[-1] + len(sb))
            blob = struct.pack(f"<{len(offs)}I", *offs) + b"".join(sec_blobs)
            flags = 0x80000200

        bt.append((cur_offset, len(blob), fsize, flags))
        file_blobs.extend(blob)
        cur_offset += len(blob)

        slot = mpq_hash(name, 0) & (ht_cnt - 1)
        ha, hb = mpq_hash(name, 1), mpq_hash(name, 2)
        while ht[slot][4] != 0xFFFFFFFF:
            slot = (slot + 1) & (ht_cnt - 1)
        ht[slot] = [ha, hb, 0, 0, block_idx]

    ht_offset = cur_offset
    ht_enc = encrypt_block(b"".join(struct.pack("<IIHHI", *r) for r in ht), mpq_hash("(hash table)", 3))
    bt_offset = ht_offset + len(ht_enc)
    bt_enc = encrypt_block(b"".join(struct.pack("<IIII", *r) for r in bt), mpq_hash("(block table)", 3))
    archive_size = bt_offset + len(bt_enc)

    header = struct.pack(
        "<4sIIHHIIII", b"MPQ\x1a", 32, archive_size, 0, sector_shift, ht_offset, bt_offset, ht_cnt, len(bt)
    )
    out_mpq.parent.mkdir(parents=True, exist_ok=True)
    with open(out_mpq, "wb") as f:
        f.write(header)
        f.write(file_blobs)
        f.write(ht_enc)
        f.write(bt_enc)


def read_mpq_entries(mpq_path: Path) -> dict[str, bytes]:
    with open(mpq_path, "rb") as f:
        hdr = f.read(32)
        magic, hdr_size, arch_size, fmt_ver, blk_shift, ht_off, bt_off, ht_cnt, bt_cnt = struct.unpack(
            "<4sIIHHIIII", hdr
        )
        assert magic == b"MPQ\x1a" and hdr_size == 32 and fmt_ver == 0
        assert arch_size == mpq_path.stat().st_size
        sector_size = 512 << blk_shift
        f.seek(ht_off)
        ht_raw = decrypt_block(f.read(ht_cnt * 16), mpq_hash("(hash table)", 3))
        f.seek(bt_off)
        bt_raw = decrypt_block(f.read(bt_cnt * 16), mpq_hash("(block table)", 3))
        ht = [struct.unpack("<IIHHI", ht_raw[i * 16 : (i + 1) * 16]) for i in range(ht_cnt)]
        bt = [struct.unpack("<IIII", bt_raw[i * 16 : (i + 1) * 16]) for i in range(bt_cnt)]

        def read_entry(name: str) -> bytes:
            idx = mpq_hash(name, 0) & (ht_cnt - 1)
            na, nb = mpq_hash(name, 1), mpq_hash(name, 2)
            for _ in range(ht_cnt):
                ha, hb, _, _, bi = ht[idx]
                assert bi != 0xFFFFFFFF, f"Missing {name}"
                if ha == na and hb == nb:
                    off, csize, fsize, flags = bt[bi]
                    f.seek(off)
                    raw = f.read(csize)
                    if fsize == 0:
                        return b""
                    n_sec = (fsize + sector_size - 1) // sector_size
                    offs = struct.unpack(f"<{n_sec + 1}I", raw[: (n_sec + 1) * 4])
                    out = bytearray()
                    for i in range(n_sec):
                        sec = raw[offs[i] : offs[i + 1]]
                        exp = min(sector_size, fsize - len(out))
                        if (flags & 0x200) and len(sec) < exp:
                            assert sec[0] == 0x02
                            sec = zlib.decompress(sec[1:])
                        out.extend(sec)
                    return bytes(out[:fsize])
                idx = (idx + 1) & (ht_cnt - 1)
            raise AssertionError(f"Not found: {name}")

        lf = read_entry("(listfile)").decode("utf-8").splitlines()
        assert bt_cnt == len(lf) + 1
        return {fn: read_entry(fn) for fn in lf}


def verify_sprite_header(raw: bytes, label: str, expected_frames: int, expected_size: tuple[int, int] | None = None) -> None:
    assert len(raw) >= 40, f"{label}: truncated sprite ({len(raw)} bytes)"
    magic, ver, fw, tw, h, unk, fc, _ = struct.unpack("<4sHHIIII16s", raw[:40])
    assert magic == b"SpA1", f"{label}: bad magic {magic!r}"
    assert ver == 31, f"{label}: bad version {ver}"
    assert unk == 0, f"{label}: unexpected unk {unk}"
    assert fc == expected_frames, f"{label}: expected {expected_frames} frames, got {fc}"
    assert tw == fw * fc, f"{label}: totalWidth {tw} != frameWidth {fw} * {fc}"
    assert len(raw) == 40 + tw * h * 4, f"{label}: payload mismatch ({len(raw)} vs {40 + tw * h * 4})"
    if expected_size is not None:
        assert (tw, h) == expected_size, f"{label}: expected {expected_size}, got {(tw, h)}"


def walk_widgets(node: dict):
    yield node
    for child in node.get("children", []):
        yield from walk_widgets(child)


def verify_mpq(
    mpq_path: Path,
    src_dir: Path,
    expected_sprites: dict[str, tuple[tuple[int, int], int]],
) -> None:
    entries = read_mpq_entries(mpq_path)
    src_files = sorted(p.relative_to(src_dir).as_posix() for p in src_dir.rglob("*") if p.is_file())
    assert sorted(entries.keys()) == src_files, "MPQ listfile does not match mpq_src!"

    for rel, data in entries.items():
        expected = (src_dir / rel).read_bytes()
        assert data == expected, f"Round-trip mismatch for {rel}"

    # Verify strings.json keys
    strings_raw = json.loads(entries["data/local/lng/strings/d2rloader/charm-bag/strings.json"].decode("utf-8"))
    plugin_string_keys = {entry["Key"] for entry in strings_raw}

    # Verify all custom sprite pairs & SpA1 headers
    for spr_name, (size, frames) in expected_sprites.items():
        hd_path = f"data/hd/global/ui/d2rloader/charm-bag/{spr_name}.sprite"
        lo_path = f"data/hd/global/ui/d2rloader/charm-bag/{spr_name}.lowend.sprite"
        assert hd_path in entries, f"Missing HD sprite: {hd_path}"
        assert lo_path in entries, f"Missing lowend sprite: {lo_path}"
        verify_sprite_header(entries[hd_path], hd_path, frames, expected_size=size)
        lw = max(frames, (size[0] // 2 // frames) * frames)
        lh = max(1, size[1] // 2)
        verify_sprite_header(entries[lo_path], lo_path, frames, expected_size=(lw, lh))

    # Verify every layout JSON: strict JSON, namespaced strings, and valid sprite paths
    layout_paths = [p for p in entries if p.startswith("data/global/ui/layouts/") and p.endswith(".json")]
    assert len(layout_paths) == 3, f"Expected 3 layout JSONs, found {layout_paths}"
    for lp in layout_paths:
        layout = json.loads(entries[lp].decode("utf-8"))
        for w in walk_widgets(layout):
            fields = w.get("fields", {})
            for text_field in ("text", "tooltipString"):
                if text_field in fields:
                    val = fields[text_field]
                    assert isinstance(val, str) and (
                        val.startswith("@charm-bag:") or val.startswith("@d2r:")
                    ), f"{lp} widget {w.get('name')} has non-namespaced {text_field}: {val!r}"
                    if val.startswith("@charm-bag:"):
                        key = val.split(":", 1)[1]
                        assert key in plugin_string_keys, f"{lp} references missing string key {val!r}"
            for spr_field in ("filename", "gemSocketFilename"):
                if spr_field in fields:
                    ref = fields[spr_field]
                    if ref in VERIFIED_NATIVE_SPRITES:
                        continue
                    assert ref.startswith("d2rloader/charm-bag/"), f"{lp} references unverified sprite path: {ref!r}"
                    hd = f"data/hd/global/ui/{ref}.sprite"
                    lo = f"data/hd/global/ui/{ref}.lowend.sprite"
                    assert hd in entries and lo in entries, f"{lp} references missing MPQ sprite pair for {ref!r}"


def write_json(path: Path, obj) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj, indent="\t", ensure_ascii=False) + "\n", encoding="utf-8")


def main() -> None:
    if MPQ_SRC.exists():
        for p in sorted(MPQ_SRC.rglob("*"), reverse=True):
            if p.is_file():
                p.unlink()
            elif p.is_dir():
                p.rmdir()

    # 1. Compiler schema & localized strings
    write_json(
        MPQ_SRC / "data/d2rloader/compiler/table-schemas.json",
        {"format": 1, "plugin": "charm-bag", "tables": []},
    )

    write_json(
        MPQ_SRC / "data/local/lng/strings/d2rloader/charm-bag/strings.json",
        [
            {"Key": "d2r:Charmdes", "enUS": "Keep in Charm Bag to Gain Bonus"},
            {"Key": "d2r:ItemExpcharmdesc", "enUS": "Keep in charm bag to gain bonus"},
            {"Key": "CharmBagPanelTitle", "enUS": "Charm Bag"},
            {"Key": "CharmBagButtonTooltip", "enUS": "Charm Bag"},
        ],
    )

    # 2. Desktop panel: layers Blizzard's native Character_Background (frame 0) +
    #    seamless charmbag_interior cover + native LeftSide/LeftHinge/Title/CloseButton.
    write_json(
        MPQ_SRC / "data/global/ui/layouts/charm-bag/CharmBagPanelhd.json",
        {
            "type": "Panel",
            "name": "charm-bag/CharmBagPanel",
            "fields": {"priority": 10, "rect": "$LeftPanelRect", "anchor": "$LeftPanelAnchor"},
            "children": [
                {
                    "type": "ClickCatcherWidget",
                    "name": "charm-bag/LeftClickCatcher",
                    "fields": {"rect": {"x": -236, "y": -205, "width": 740, "height": 2160}},
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/LeftBorderImage",
                    "fields": {"rect": "$LeftSideRectImbuePanel", "filename": "$LeftSideSprite"},
                },
                {
                    "type": "ClickCatcherWidget",
                    "name": "charm-bag/PanelClickCatcher",
                    "fields": {"rect": "$PanelClickCatcherRect"},
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/Background",
                    "fields": {
                        "rect": {"x": 0, "y": 0, "width": 1162, "height": 1507},
                        "filename": "PANEL\\Inventory\\Background",
                        "frame": 0,
                    },
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/InteriorOverlay",
                    "fields": {
                        "rect": {"x": 64, "y": 144, "width": 1034, "height": 1304},
                        "filename": "d2rloader/charm-bag/charmbag_interior",
                    },
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/LeftHinge",
                    "fields": {"rect": "$LeftHingeRect", "filename": "$LeftHingeSprite"},
                },
                {
                    "type": "TextBoxWidget",
                    "name": "charm-bag/Title",
                    "fields": {
                        "rect": "$InGamePanelTitleRect",
                        "style": "$StyleTitleBlock",
                        "text": "@charm-bag:CharmBagPanelTitle",
                    },
                },
                {
                    "type": "ButtonWidget",
                    "name": "charm-bag/CloseButton",
                    "fields": {
                        "rect": {"x": 1075, "y": 9},
                        "filename": "PANEL\\closebtn_4x",
                        "hoveredFrame": 3,
                        "tooltipString": "@d2r:strClose",
                        "sound": "cursor_close_window_hd",
                        "onClickMessage": "PanelManager:ClosePanel:charm-bag/CharmBagPanel",
                    },
                },
                {
                    "type": "ButtonWidget",
                    "name": "charm-bag/ChatGemOff",
                    "fields": {
                        "rect": {"x": 530, "y": 608, "scale": 0.79},
                        "filename": "lobby\\final\\chatgem",
                        "normalFrame": 0,
                        "hoveredFrame": 0,
                        "pressedFrame": 0,
                        "sound": "cursor_menu_select_hd",
                    },
                },
                {
                    "type": "ButtonWidget",
                    "name": "charm-bag/ChatGemOn",
                    "fields": {
                        "rect": {"x": -9999, "y": -9999, "scale": 0.79},
                        "filename": "lobby\\final\\chatgem",
                        "normalFrame": 1,
                        "hoveredFrame": 1,
                        "pressedFrame": 1,
                        "sound": "cursor_menu_select_hd",
                    },
                },
                {
                    "type": "InventoryGridWidget",
                    "name": "charm-bag/InventoryGrid",
                    "fields": {
                        "rect": {"x": 91, "y": 1035},
                        "cellCount": {"x": 10, "y": 4},
                        "cellSize": "$ItemCellSize",
                        "gemSocketFilename": "PANEL\\gemsocket",
                    },
                },
            ],
        },
    )

    # 3. Stock PlayerInventory left-edge toggle arrow (1:1 pixel-identical mirror of Character Sheet's Advanced Stats button)
    write_json(
        MPQ_SRC / "data/global/ui/layouts/charm-bag/InventoryButtonhd.json",
        {
            "type": "ImageWidget",
            "name": "charm-bag/InventoryButton",
            "fields": {
                "rect": {"x": 2, "y": 664, "width": 60, "height": 164},
                "filename": "d2rloader/charm-bag/button_mold",
            },
            "children": [
                {
                    "type": "ButtonWidget",
                    "name": "charm-bag/ToggleButton",
                    "fields": {
                        "rect": {"x": 2, "y": 47},
                        "filename": "d2rloader/charm-bag/charmbag_button",
                        "normalFrame": 0,
                        "pressedFrame": 1,
                        "disabledFrame": 2,
                        "hoveredFrame": 3,
                        "sound": "cursor_menu_select_hd",
                        "onClickMessage": "PanelManager:TogglePanel:charm-bag/CharmBagPanel",
                        "pressLabelOffset": {"x": 0, "y": 2},
                        "tooltipString": "@charm-bag:CharmBagButtonTooltip",
                    },
                }
            ],
        },
    )

    # 4. Controller panel layout
    write_json(
        MPQ_SRC / "data/global/ui/layouts/controller/charm-bag/CharmBagControllerPanelhd.json",
        {
            "type": "Panel",
            "name": "charm-bag/CharmBagControllerPanel",
            "fields": {"priority": 10, "rect": "$ConsoleLeftPanelRect", "anchor": "$LeftPanelAnchor"},
            "children": [
                {
                    "type": "ClickCatcherWidget",
                    "name": "charm-bag/PanelClickCatcher",
                    "fields": {"rect": {"x": 0, "y": 0, "width": 0, "height": 0}, "fitToParent": True},
                },
                {
                    "type": "ButtonWidget",
                    "name": "charm-bag/ControllerChatGemBtn",
                    "fields": {
                        "rect": {"x": 592, "y": 480, "scale": 0.96},
                        "filename": "lobby\\final\\chatgem",
                        "focusIndicatorFilename": "d2rloader/charm-bag/empty_focus",
                        "normalFrame": 0,
                        "hoveredFrame": 0,
                        "pressedFrame": 0,
                        "sound": "cursor_menu_select_hd",
                        "navigation": {"down": {"name": "charm-bag/InventoryGrid"}},
                    },
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/Background",
                    "fields": {
                        "rect": {"x": -22, "y": -22, "width": 1349, "height": 1453},
                        "filename": "d2rloader/charm-bag/charmbag_controller_bg",
                    },
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/ControllerChatGemOff",
                    "fields": {
                        "rect": {"x": 602, "y": 488, "scale": 0.79},
                        "filename": "lobby\\final\\chatgem",
                        "frame": 0,
                    },
                },
                {
                    "type": "ImageWidget",
                    "name": "charm-bag/ControllerChatGemOn",
                    "fields": {
                        "rect": {"x": 602, "y": 488, "scale": 0.79},
                        "filename": "lobby\\final\\chatgem",
                        "frame": 1,
                    },
                },
                {
                    "type": "InventoryGridWidget",
                    "name": "charm-bag/InventoryGrid",
                    "fields": {
                        "rect": {"x": 163, "y": 893},
                        "cellCount": {"x": 10, "y": 4},
                        "cellSize": "$ItemCellSize",
                        "gemSocketFilename": "PANEL\\gemsocket",
                        "navigation": {
                            "up": {"name": "charm-bag/ControllerChatGemBtn"},
                            "right": {"panelBoundary": True},
                        },
                    },
                },
                {
                    "type": "TextBoxWidget",
                    "name": "charm-bag/HoldHint",
                    "fields": {
                        "rect": {"x": 0, "y": 1500, "width": 750, "height": 103},
                        "style": {
                            "fontColor": "$FontColorLightGray",
                            "pointSize": "$MediumFontSize",
                            "spacing": {"leading": 1.2, "kerning": 0.95},
                            "alignment": {"h": "right", "v": "center"},
                            "dropShadow": "$DefaultDropShadow",
                        },
                    },
                },
            ],
        },
    )

    # 5. Generate sprites via tools/art_gen.py + native mirrored AdvancedStats button/housing
    spr_dir = MPQ_SRC / "data/hd/global/ui/d2rloader/charm-bag"
    interior = make_charmbag_interior(seed=101)
    ctrl_bg = make_charmbag_controller_bg(seed=202)

    # 1:1 mirrored native Character Sheet AdvancedStats filigree housing (60x164) with feathered top/bottom edges
    ref_dir = Path(__file__).resolve().parent / "ref_textures"
    mold = Image.open(ref_dir / "advancedstats_housing.png").convert("RGBA").transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    mpx = mold.load()
    feather = 6
    for y in range(feather):
        alpha_scale = (y + 1) / float(feather + 1)
        for x in range(mold.width):
            r, g, b, a = mpx[x, y]
            mpx[x, y] = (r, g, b, int(round(a * alpha_scale)))
            by = mold.height - 1 - y
            r2, g2, b2, a2 = mpx[x, by]
            mpx[x, by] = (r2, g2, b2, int(round(a2 * alpha_scale)))

    # 1:1 mirrored native AdvancedStatsButton (200x68, 4 frames of 50x68 flipped horizontally per frame)
    raw_btn = Image.open(ref_dir / "advancedstatsbutton.png").convert("RGBA")
    fw = raw_btn.width // 4
    btn = Image.new("RGBA", raw_btn.size, (0, 0, 0, 0))
    for i in range(4):
        fr = raw_btn.crop((i * fw, 0, (i + 1) * fw, raw_btn.height)).transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        btn.paste(fr, (i * fw, 0))

    expected_sprites = {
        "charmbag_interior": ((1034, 1304), 1),
        "charmbag_controller_bg": ((1349, 1453), 1),
        "button_mold": ((60, 164), 1),
        "charmbag_button": ((200, 68), 4),
        "empty_focus": ((128, 128), 1),
    }

    BUILD.mkdir(parents=True, exist_ok=True)
    interior.resize((517, 652), Image.Resampling.LANCZOS).save(BUILD / "preview_interior.png")
    ctrl_bg.resize((652, 704), Image.Resampling.LANCZOS).save(BUILD / "preview_controller.png")
    mold.save(BUILD / "preview_mold.png")
    btn.save(BUILD / "preview_button.png")

    write_sprite_pair(interior, spr_dir / "charmbag_interior", frame_count=1)
    write_sprite_pair(ctrl_bg, spr_dir / "charmbag_controller_bg", frame_count=1)
    write_sprite_pair(mold, spr_dir / "button_mold", frame_count=1)
    write_sprite_pair(btn, spr_dir / "charmbag_button", frame_count=4)
    # Crisp 4x supersampled gothic tarnished antique-gold focus ring for ControllerChatGemBtn
    import math, random
    ss = 512
    ring_ss = Image.new("RGBA", (ss, ss), (0, 0, 0, 0))
    px = ring_ss.load()
    cx = cy = (ss - 1) / 2.0
    r_mid = ss / 2.0 - 15.0
    rng = random.Random(77)
    # Precompute smooth angular patina/grime variation
    harmonics = [(rng.uniform(0, math.tau), rng.uniform(0.06, 0.14), k) for k in (3, 7, 13, 23, 37)]
    for y in range(ss):
        dy = y - cy
        for x in range(ss):
            dx = x - cx
            dist = math.hypot(dx, dy)
            d = abs(dist - r_mid)
            if d > 11.0:
                continue
            ang = math.atan2(dy, dx)
            # Subtle top-left gothic key light + tarnished patina variation
            light = 0.88 + 0.20 * math.cos(ang + 2.35)
            grime = 1.0 + sum(amp * math.sin(k * ang + ph) for ph, amp, k in harmonics)
            if d <= 5.0:
                # Forged antique gold core (matches outer plaque trim)
                bevel = 1.0 - 0.18 * (d / 5.0) ** 2
                v = light * grime * bevel
                r_c = int(min(255, max(0, 198 * v)))
                g_c = int(min(255, max(0, 156 * v)))
                b_c = int(min(255, max(0, 78 * v)))
                px[x, y] = (r_c, g_c, b_c, 255)
            else:
                # Dark oxidized bronze-iron rim for gothic contrast
                t = (d - 5.0) / 6.0
                a = int(230 * max(0.0, 1.0 - t))
                px[x, y] = (28, 21, 12, a)
    ring_img = ring_ss.resize((128, 128), Image.Resampling.LANCZOS)
    write_sprite_pair(ring_img, spr_dir / "empty_focus", frame_count=1)

    # 6. Pack and verify MPQ v1 archive (entries, SpA1 pairs, JSON layouts, namespaced strings)
    out_mpq = BUILD / "d2rl-charm-bag.mpq"
    pack_mpq_v1(MPQ_SRC, out_mpq)
    verify_mpq(out_mpq, MPQ_SRC, expected_sprites)
    file_count = sum(1 for p in MPQ_SRC.rglob("*") if p.is_file())
    print(f"Packed and verified {out_mpq} ({out_mpq.stat().st_size:,} bytes, {file_count} files)")


if __name__ == "__main__":
    main()
