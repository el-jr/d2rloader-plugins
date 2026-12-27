#!/usr/bin/env python3
"""Generates genuine D2R HD sprites for Terror Zone Manager (via art_gen.py),
writes data/d2rloader/compiler/table-schemas.json, packs + verifies
build/d2rl-terror-zone-manager.mpq, and saves visual preview PNGs in build/."""

from __future__ import annotations

import json
import struct
import sys
import zlib
from pathlib import Path
from PIL import Image, ImageDraw

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from art_gen import (  # noqa: E402
    find_serif_font,
    make_modal_bg,
    make_slot_button_strip,
    make_status_well,
    make_tab_button_strip,
    make_tz_button_strip,
)
from modal_native_bg import make_native_modal_bg  # noqa: E402

ROOT = TOOLS_DIR.parent
MPQ_SRC = ROOT / "mpq_src"
BUILD = ROOT / "build"
SPRITE_REL = Path("data/hd/global/ui/d2rloader/terror-zone-manager")


# ---------------------------------------------------------------------------
# D2R "SpA1" v31 Sprite Writer
# ---------------------------------------------------------------------------
def write_sprite(img: Image.Image, path: Path, frame_count: int = 1) -> None:
    rgba = img.convert("RGBA")
    total_w, h = rgba.size
    assert total_w % frame_count == 0, f"Width {total_w} not divisible by {frame_count}"
    frame_w = total_w // frame_count
    header = struct.pack(
        "<4sHHIIII16s",
        b"SpA1",
        31,
        frame_w,
        total_w,
        h,
        0,
        frame_count,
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
# Pure-Python MPQ v1 Packer + Round-Trip Verifier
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


def verify_sprite_header(raw: bytes, label: str, expected_frames: int, expected_size: tuple[int, int]) -> None:
    assert len(raw) >= 40, f"{label}: truncated sprite ({len(raw)} bytes)"
    magic, ver, fw, tw, h, unk, fc, _ = struct.unpack("<4sHHIIII16s", raw[:40])
    assert magic == b"SpA1", f"{label}: bad magic {magic!r}"
    assert ver == 31, f"{label}: bad version {ver}"
    assert unk == 0, f"{label}: unexpected unk {unk}"
    assert fc == expected_frames, f"{label}: expected {expected_frames} frames, got {fc}"
    assert tw == fw * fc, f"{label}: totalWidth {tw} != frameWidth {fw} * {fc}"
    assert len(raw) == 40 + tw * h * 4, f"{label}: payload mismatch ({len(raw)} vs {40 + tw * h * 4})"
    assert (tw, h) == expected_size, f"{label}: expected {expected_size}, got {(tw, h)}"


def verify_mpq(
    mpq_path: Path,
    src_dir: Path,
    expected_sprites: dict[str, tuple[tuple[int, int], int]],
) -> None:
    entries = read_mpq_entries(mpq_path)
    src_files = sorted(p.relative_to(src_dir).as_posix() for p in src_dir.rglob("*") if p.is_file())
    assert sorted(entries.keys()) == src_files, "MPQ listfile does not match mpq_src!"

    for rel, data in entries.items():
        assert data == (src_dir / rel).read_bytes(), f"Round-trip mismatch for {rel}"

    schema_path = "data/d2rloader/compiler/table-schemas.json"
    assert schema_path in entries, f"Missing {schema_path}"
    schema = json.loads(entries[schema_path].decode("utf-8"))
    assert schema.get("tables") == [], f"Unexpected table-schemas.json: {schema}"

    for spr_name, (size, frames) in expected_sprites.items():
        hd_path = f"{SPRITE_REL.as_posix()}/{spr_name}.sprite"
        lo_path = f"{SPRITE_REL.as_posix()}/{spr_name}.lowend.sprite"
        assert hd_path in entries, f"Missing HD sprite: {hd_path}"
        assert lo_path in entries, f"Missing lowend sprite: {lo_path}"
        verify_sprite_header(entries[hd_path], hd_path, frames, expected_size=size)
        lw = max(frames, (size[0] // 2 // frames) * frames)
        lh = max(1, size[1] // 2)
        verify_sprite_header(entries[lo_path], lo_path, frames, expected_size=(lw, lh))


# ---------------------------------------------------------------------------
# Visual Preview Builders (for QA & User Review)
# ---------------------------------------------------------------------------
def save_tz_buttons_preview(btn_synced: Image.Image, btn_desynced: Image.Image, out_path: Path) -> None:
    """Saves a crisp 2x-scaled comparison sheet of synced & desynced TZ buttons (all 4 states)."""
    scale = 2
    fw, fh = 86 * scale, 86 * scale
    pad_x, pad_y = 20, 48
    gap_x, gap_y = 16, 46
    w = pad_x * 2 + fw * 4 + gap_x * 3
    h = pad_y + fh * 2 + gap_y + 24

    canvas = Image.new("RGBA", (w, h), (16, 15, 19, 255))
    draw = ImageDraw.Draw(canvas)
    f_lbl = find_serif_font(18)

    labels = ["NORMAL", "HOVERED", "PRESSED", "DISABLED"]
    for i, lbl in enumerate(labels):
        x = pad_x + i * (fw + gap_x)
        draw.text((x + fw // 2, 16), lbl, fill=(214, 188, 134, 255), font=f_lbl, anchor="mm")

    for row_idx, (strip, row_lbl) in enumerate([(btn_synced, "tz-btn-synced"), (btn_desynced, "tz-btn-desynced")]):
        y = pad_y + row_idx * (fh + gap_y)
        draw.text((pad_x, y - 14), row_lbl, fill=(182, 174, 162, 255), font=f_lbl, anchor="lm")
        for i in range(4):
            fr = strip.crop((i * 86, 0, (i + 1) * 86, 86)).resize((fw, fh), Image.Resampling.NEAREST)
            x = pad_x + i * (fw + gap_x)
            canvas.alpha_composite(fr, (x, y))

    canvas.save(out_path)


def save_modal_composite_preview(
    modal_bg: Image.Image,
    status_well: Image.Image,
    tab_norm: Image.Image,
    tab_act: Image.Image,
    slot_norm: Image.Image,
    slot_act: Image.Image,
    out_path: Path,
) -> None:
    """Composites all modal sprites at their exact D2R Content coordinates (scaled 0.65x)
    so the full Terror Zone Manager modal can be inspected visually."""
    scale = 1.515
    cw, ch = int(round(modal_bg.width * scale)), int(round(modal_bg.height * scale))
    canvas = Image.new("RGBA", (cw + 40, ch + 40), (10, 9, 12, 255))
    bg_up = modal_bg.resize((cw, ch), Image.Resampling.LANCZOS)
    canvas.alpha_composite(bg_up, (20, 20))

    # Content origin inside canvas (10px shadow * 1.515 = 15px)
    ox, oy = 20 + 15, 20 + 15
    draw = ImageDraw.Draw(canvas)

    # Title in carved top banner
    f_title = find_serif_font(42)
    draw.text((ox + 909, oy + 72), "TERROR ZONE MANAGER", fill=(224, 194, 128, 255), font=f_title, anchor="mm")

    # Recessed status-well
    canvas.alpha_composite(status_well, (ox + 88, oy + 112))
    f_stat = find_serif_font(27)
    f_tz = find_serif_font(30)
    draw.text((ox + 114, oy + 138), "CLOCK: DESYNCED (+2h 30m)", fill=(196, 138, 252, 255), font=f_stat, anchor="lm")
    draw.text((ox + 740, oy + 138), "Clock: Dec 24, 2026  19:00:00", fill=(238, 232, 224, 255), font=f_stat, anchor="lm")
    draw.text((ox + 114, oy + 184), "Active TZ: Chaos Sanctuary  (29m 45s left)", fill=(230, 198, 126, 255), font=f_tz, anchor="lm")

    # Tabs & Nav row
    f_btn = find_serif_font(24)
    tab_items = [
        (88, tab_act, 0, "CALENDAR"),
        (342, tab_norm, 0, "FIND ZONE"),
        (706, tab_norm, 0, "< PREV DAY"),
        (960, tab_norm, 1, "TODAY"),
        (1214, tab_norm, 0, "NEXT DAY >"),
        (1490, tab_act, 0, "PM (12-23) >"),
    ]
    for bx, strip, fr_idx, lbl in tab_items:
        fr = strip.crop((fr_idx * 240, 0, (fr_idx + 1) * 240, 50))
        canvas.alpha_composite(fr, (ox + bx, oy + 228))
        draw.text((ox + bx + 120, oy + 253), lbl, fill=(236, 224, 198, 255), font=f_btn, anchor="mm")

    # Subheader
    draw.text(
        (ox + 909, oy + 305),
        "Thursday, Dec 24, 2026   |   PM (12:00 - 23:30)   —   Click any slot to set TZ clock",
        fill=(224, 194, 128, 255),
        font=find_serif_font(25),
        anchor="mm",
    )

    # 2x12 Slot Grid (showing normal, hovered, and active rows)
    sample_zones = [
        "12:00  Blood Moor & Den of Evil",
        "12:30  Cold Plains & The Cave",
        "13:00  Burial Grounds, Crypt & Mausoleum",
        "13:30  Stony Field",
        "14:00  Dark Wood & Underground Passage",
        "14:30  Black Marsh & The Hole",
        "15:00  The Forgotten Tower",
        "15:30  Jail & Barracks",
        "16:00  Cathedral & Catacombs",
        "16:30  The Pit",
        "17:00  Tristram",
        "17:30  Moo Moo Farm",
        "18:00  Sewers (Act II)",
        "18:30  Rocky Waste & Stony Tomb",
        "19:00  Chaos Sanctuary  [ACTIVE]",
        "19:30  Dry Hills & Halls of the Dead",
        "20:00  Lost City, Valley of Snakes & Claw Viper",
        "20:30  Arcane Sanctuary",
        "21:00  Tal Rasha's Tombs",
        "21:30  Flayer Jungle & Flayer Dungeon",
        "22:00  Kurast Bazaar & Ruined Temple",
        "22:30  Travincal",
        "23:00  Durance of Hate",
        "23:30  Worldstone Keep & Throne of Destruction",
    ]
    f_row = find_serif_font(22)
    for i, label in enumerate(sample_zones):
        col = i // 12
        row = i % 12
        rx = 88 if col == 0 else 940
        ry = 334 + row * 50
        if i == 14:
            fr = slot_act.crop((0, 0, 790, 44))
            txt_col = (248, 236, 210, 255)
        elif i == 11:
            fr = slot_norm.crop((790, 0, 1580, 44))  # hovered preview
            txt_col = (246, 224, 172, 255)
        else:
            fr = slot_norm.crop((0, 0, 790, 44))
            txt_col = (232, 228, 222, 255)
        canvas.alpha_composite(fr, (ox + rx, oy + ry))
        draw.text((ox + rx + 20, oy + ry + 22), f"[{label[:5]}]  {label[7:]}", fill=txt_col, font=f_row, anchor="lm")

    # Footer
    draw.text(
        (ox + 909, oy + 967),
        "TZ clock set to Chaos Sanctuary (19:00). OS clock and .d2s saves are untouched.",
        fill=(136, 178, 238, 255),
        font=find_serif_font(23),
        anchor="mm",
    )

    # Save crisp 0.65x overview PNG (~1228x716)
    preview = canvas.resize((int(canvas.width * 0.65), int(canvas.height * 0.65)), Image.Resampling.LANCZOS)
    preview.save(out_path)


def write_json(path: Path, obj) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj, indent="\t", ensure_ascii=False) + "\n", encoding="utf-8")


def make_sleek_row_strip(active: bool, w: int = 790, h: int = 44) -> Image.Image:
    """Clean, borderless native-D2R list row (4 frames: normal, hovered, pressed, disabled).
    Eliminates repetitive heavy boxes: normal rows are subtle whisper-tinted strips with a faint
    divider; hover gives a warm D2R antique-gold wash; active TZ gets a sleek royal amethyst bar."""
    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for fi, st in enumerate(["normal", "hovered", "pressed", "disabled"]):
        img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        if active:
            if st == "normal":
                bg = (96, 36, 148, 124)
                bar = (196, 128, 255, 248)
                line = (178, 122, 232, 140)
            elif st == "hovered":
                bg = (122, 48, 184, 156)
                bar = (232, 184, 255, 255)
                line = (218, 174, 118, 185)
            elif st == "pressed":
                bg = (74, 26, 116, 168)
                bar = (170, 108, 224, 230)
                line = (140, 92, 188, 150)
            else:
                bg = (52, 32, 68, 85)
                bar = (110, 88, 128, 140)
                line = (90, 76, 104, 80)
            d.rectangle((0, 1, w - 1, h - 2), fill=bg)
            d.rectangle((0, 1, 4, h - 2), fill=bar)
            d.line([(0, 1), (w - 1, 1)], fill=line, width=1)
            d.line([(0, h - 2), (w - 1, h - 2)], fill=line, width=1)
        else:
            if st == "normal":
                d.rectangle((0, 0, w - 1, h - 1), fill=(255, 255, 255, 4))
                d.line([(12, h - 1), (w - 13, h - 1)], fill=(156, 138, 108, 34), width=1)
            elif st == "hovered":
                d.rectangle((0, 1, w - 1, h - 2), fill=(192, 156, 92, 46))
                d.rectangle((0, 1, 3, h - 2), fill=(224, 188, 118, 215))
                d.line([(0, 1), (w - 1, 1)], fill=(208, 174, 112, 120), width=1)
                d.line([(0, h - 2), (w - 1, h - 2)], fill=(208, 174, 112, 120), width=1)
            elif st == "pressed":
                d.rectangle((0, 1, w - 1, h - 2), fill=(118, 62, 168, 72))
                d.rectangle((0, 1, 3, h - 2), fill=(186, 130, 240, 220))
            else:
                d.rectangle((0, 0, w - 1, h - 1), fill=(0, 0, 0, 0))
        strip.paste(img, (fi * w, 0))
    return strip


def main() -> None:
    BUILD.mkdir(parents=True, exist_ok=True)
    out_dir = MPQ_SRC / SPRITE_REL
    if out_dir.exists():
        for old in out_dir.glob("*.sprite"):
            old.unlink()
    out_dir.mkdir(parents=True, exist_ok=True)

    # 1. D2RLoader compiler table schema (prevents [BIN REJECTED] log warning)
    write_json(
        MPQ_SRC / "data/d2rloader/compiler/table-schemas.json",
        {"format": 1, "plugin": "terror-zone-manager", "tables": []},
    )

    # 2. Generate crisp custom sprites (modal frame, wells & dividers use Blizzard's native D2R assets!)
    print("Generating 2.5D PBR TZ bar buttons (synced & desynced)...")
    btn_synced = make_tz_button_strip(desynced=False, seed=500)
    btn_desynced = make_tz_button_strip(desynced=True, seed=500)
    write_sprite_pair(btn_synced, out_dir / "tz-btn-synced", frame_count=4)
    write_sprite_pair(btn_desynced, out_dir / "tz-btn-desynced", frame_count=4)

    print("Generating native Blizzard-textured modal-bg (1848x1060, 1:1 HD)...")
    modal_bg = make_native_modal_bg(1818, 1030, shadow=15, border=40)
    write_sprite_pair(modal_bg, out_dir / "modal-bg", frame_count=1)

    print("Generating sleek borderless list-row strips (790x44 x4) & read-only rows (790x44 x1)...")
    slot_norm = make_sleek_row_strip(active=False, w=790, h=44)
    slot_act = make_sleek_row_strip(active=True, w=790, h=44)
    write_sprite_pair(slot_norm, out_dir / "slot-btn", frame_count=4)
    write_sprite_pair(slot_act, out_dir / "slot-btn-active", frame_count=4)
    write_sprite_pair(slot_norm.crop((0, 0, 790, 44)), out_dir / "slot-ro", frame_count=1)
    write_sprite_pair(slot_act.crop((0, 0, 790, 44)), out_dir / "slot-ro-active", frame_count=1)

    print("Generating gothic tab/nav buttons (tab-btn & tab-btn-active, 300x50 x4)...")
    tab_norm = make_tab_button_strip(active=False, w=300, h=50, seed=2400)
    tab_act = make_tab_button_strip(active=True, w=300, h=50, seed=2400)
    write_sprite_pair(tab_norm, out_dir / "tab-btn", frame_count=4)
    write_sprite_pair(tab_act, out_dir / "tab-btn-active", frame_count=4)

    # 3. Save TZ button preview in build/
    save_tz_buttons_preview(btn_synced, btn_desynced, BUILD / "preview_tz_buttons.png")

    # 4. Pack and verify MPQ v1 archive
    expected_sprites = {
        "tz-btn-synced":   ((86 * 4, 86), 4),
        "tz-btn-desynced": ((86 * 4, 86), 4),
        "modal-bg":        ((1848, 1060), 1),
        "slot-btn":        ((790 * 4, 44), 4),
        "slot-btn-active": ((790 * 4, 44), 4),
        "slot-ro":         ((790, 44), 1),
        "slot-ro-active":  ((790, 44), 1),
        "tab-btn":         ((300 * 4, 50), 4),
        "tab-btn-active":  ((300 * 4, 50), 4),
    }

    out_mpq = BUILD / "d2rl-terror-zone-manager.mpq"
    pack_mpq_v1(MPQ_SRC, out_mpq)
    verify_mpq(out_mpq, MPQ_SRC, expected_sprites)
    file_count = sum(1 for p in MPQ_SRC.rglob("*") if p.is_file())
    print(f"Packed and verified {out_mpq} ({out_mpq.stat().st_size:,} bytes, {file_count} files)")


if __name__ == "__main__":
    main()
