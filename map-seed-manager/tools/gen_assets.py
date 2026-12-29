#!/usr/bin/env python3
"""
Generates 1:1 native Blizzard UI Kit HD + low-end SpA1 sprites for Map Seed Manager
using the user's selected native Blizzard assets:
  - modal-tall-bg: 1818x846 (+15px shadow = 1848x876) diamond-braid modal with:
      * frontend_portraitframe.png 9-sliced inside the frame (sculpted dark-iron corner brackets)
      * tab_main_2.png 9-sliced for StatusWell (Current Seed text only)
      * partygroupborder_1slot.png 9-sliced around ListWell (clean thin hammered gold border)
      * 5 widened stat_grid_2x2_empty.png carved recessed stone 2-cell rows (Title | Seed ID)
  - input-box:     1374x64 x4 clickable 3-sliced native Chronicle text input box
  - btn-action:    268x58  x4 sleek dark-stone gothic button (Prev/Next Char, Save Seed, Favs/Recent)
  - btn-row-gold:  182x54  x4 native frontend_gameselectbutton (gold-lifted for Use)
  - btn-row-slate: 182x54  x4 native frontend_gameselectbutton (clean obsidian/iron for Edit & Del)
  - arrow-prev / arrow-next: 56x56 x4 native gold diamond arrows with blue gem
"""

from __future__ import annotations

import os
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageEnhance

ROOT = Path(__file__).resolve().parent.parent
UI_LIB = Path(os.environ.get("D2R_UI_REF_LIBRARY", str(ROOT.parent / "ui_ref_library")))
sys.path.insert(0, str(UI_LIB))

import d2r_ui_kit as kit  # noqa: E402

OUT_HEADER = ROOT / "src" / "embedded_ui_kit.h"
PREVIEW_PNG = ROOT / "build" / "seed_modal_preview.png"


def make_duro_hand_button(pointing_left: bool, w: int = 172, h: int = 74) -> Image.Image:
    """Build a 4-state clickable gauntlet hand arrow from Blizzard's panel/duroicon.png (236x268).
    Rotates the left gauntlet -90° (fingers pointing left) for Prev Char,
    and the right gauntlet +90° (fingers pointing right) for Next Char."""
    src = kit.load_native("panel/duroicon")
    half = src.width // 2
    # Left half rotated -90° -> points LEFT right-side up; Right half rotated +90° -> points RIGHT right-side up
    raw = src.crop((0, 0, half, src.height)) if pointing_left else src.crop((half, 0, src.width, src.height))
    bbox = raw.getbbox()
    if bbox:
        raw = raw.crop(bbox)
    hand = raw.rotate(-90 if pointing_left else 90, expand=True)

    # Fit cleanly inside w x h (~50% larger than 106x42 -> ~158x62)
    max_w, max_h = w - 12, h - 10
    s = min(max_w / float(hand.width), max_h / float(hand.height))
    hand = hand.resize((max(1, int(round(hand.width * s))), max(1, int(round(hand.height * s)))), Image.Resampling.LANCZOS)

    base = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    base.paste(hand, ((w - hand.width) // 2, (h - hand.height) // 2), hand)

    f0 = ImageEnhance.Contrast(ImageEnhance.Brightness(base).enhance(1.48)).enhance(1.12)
    f1_raw = ImageEnhance.Brightness(f0).enhance(0.74)
    f1 = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    f1.paste(f1_raw.crop((0, 0, w, h - 2)), (0, 2))
    f2 = ImageEnhance.Brightness(ImageEnhance.Color(base).enhance(0.25)).enhance(0.55)
    f3 = ImageEnhance.Contrast(ImageEnhance.Brightness(f0).enhance(1.32)).enhance(1.12)

    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, fr in enumerate((f0, f1, f2, f3)):
        strip.paste(fr, (i * w, 0))
    return strip


def make_buttonmain_action(w: int = 268, h: int = 74) -> Image.Image:
    """Build a crisp 4-state button from Blizzard's frontend_buttonmain.png (521x183)
    keeping both vertical gold-diamond end posts 100% undistorted (used for Save Seed)."""
    src = kit.load_native("frontend/hd/final/frontend_buttonmain")
    scaled_w = max(1, int(round(src.width * (h / float(src.height)))))
    scaled = src.resize((scaled_w, h), Image.Resampling.LANCZOS)
    cap = max(24, int(round(scaled_w * 0.16)))
    mid_w = max(1, w - cap * 2)
    left_cap = scaled.crop((0, 0, cap, h))
    right_cap = scaled.crop((scaled_w - cap, 0, scaled_w, h))
    center = scaled.crop((cap, 0, scaled_w - cap, h)).resize((mid_w, h), Image.Resampling.LANCZOS)
    base = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    base.paste(left_cap, (0, 0), left_cap)
    base.paste(center, (cap, 0), center)
    base.paste(right_cap, (cap + mid_w, 0), right_cap)

    f0 = base
    f1_raw = ImageEnhance.Brightness(base).enhance(0.76)
    f1 = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    f1.paste(f1_raw.crop((0, 0, w, h - 2)), (0, 2))
    f2 = ImageEnhance.Brightness(ImageEnhance.Color(base).enhance(0.20)).enhance(0.55)
    f3 = ImageEnhance.Contrast(ImageEnhance.Brightness(base).enhance(1.22)).enhance(1.06)

    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, fr in enumerate((f0, f1, f2, f3)):
        strip.paste(fr, (i * w, 0))
    return strip


def make_gameselect_row_button(w: int = 182, h: int = 54, warm_gold: bool = False) -> Image.Image:
    """Build a crisp 4-state button from Blizzard's frontend_gameselectbutton.png (665x163)
    without distorting the sculpted side skulls or sapphire tips."""
    src = kit.load_native("frontend/hd/frontend_gameselectbutton")
    # Scale proportionally to target height h first (665x163 -> 220x54)
    scaled_w = max(w, int(round(src.width * (h / float(src.height)))))
    scaled = src.resize((scaled_w, h), Image.Resampling.LANCZOS)
    # Remove excess width cleanly from the straight obsidian center so skulls & tips stay 1:1
    if scaled_w > w:
        cap = int(round(scaled_w * 0.27))  # preserves both pointed skull/sapphire ends completely
        mid_w = max(1, w - cap * 2)
        left_cap = scaled.crop((0, 0, cap, h))
        right_cap = scaled.crop((scaled_w - cap, 0, scaled_w, h))
        center_src = scaled.crop((cap, 0, scaled_w - cap, h))
        center = center_src.resize((mid_w, h), Image.Resampling.LANCZOS)
        base = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        base.paste(left_cap, (0, 0), left_cap)
        base.paste(center, (cap, 0), center)
        base.paste(right_cap, (cap + mid_w, 0), right_cap)
    else:
        base = scaled

    if warm_gold:
        base = ImageEnhance.Brightness(base).enhance(1.12)
        base = ImageEnhance.Color(base).enhance(1.18)

    f0 = base
    f1_raw = ImageEnhance.Brightness(base).enhance(0.76)
    f1 = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    f1.paste(f1_raw.crop((0, 0, w, h - 2)), (0, 2))
    f2 = ImageEnhance.Brightness(ImageEnhance.Color(base).enhance(0.20)).enhance(0.55)
    f3 = ImageEnhance.Contrast(ImageEnhance.Brightness(base).enhance(1.25)).enhance(1.06)

    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, fr in enumerate((f0, f1, f2, f3)):
        strip.paste(fr, (i * w, 0))
    return strip


def make_carved_seed_row(left_w: int = 772, right_w: int = 282, h: int = 66) -> Image.Image:
    """Build a single widened 2-cell carved Blizzard stone row from stat_grid_2x2_empty.png
    (Title column | vertical carved divider | Seed Hex ID column)."""
    src = kit.load_curated("inputs_controls/stat_grid_2x2_empty.png")
    # Top row in 382x138 is y=0..72 (includes top bevel + recessed stone + bottom bevel bar)
    row_src = src.crop((0, 0, src.width, 72))
    # Split into left cell (0..215), center vertical divider (215..227), right cell (227..382)
    left_src = row_src.crop((0, 0, 215, 72))
    div_src = row_src.crop((215, 0, 227, 72))
    right_src = row_src.crop((227, 0, 382, 72))

    # 9-slice each cell cleanly so the outer stone bevel stays crisp while the dark stone interior widens
    left_cell = kit.nine_slice(left_src, left_w, h, l=14, t=12, r=8, b=12, mode="tile")
    div_bar = div_src.resize((12, h), Image.Resampling.LANCZOS)
    right_cell = kit.nine_slice(right_src, right_w, h, l=8, t=12, r=14, b=12, mode="tile")

    total_w = left_w + 12 + right_w
    out = Image.new("RGBA", (total_w, h), (0, 0, 0, 255))
    out.paste(left_cell, (0, 0), left_cell)
    out.paste(div_bar, (left_w, 0), div_bar)
    out.paste(right_cell, (left_w + 12, 0), right_cell)
    return out


def make_clickable_input_strip(w: int, h: int = 64) -> Image.Image:
    base = kit.build_input_box(w, h)
    f0 = base
    f1 = ImageEnhance.Brightness(base).enhance(0.95)
    f2 = ImageEnhance.Brightness(base).enhance(0.65)
    f3 = ImageEnhance.Brightness(base).enhance(1.16)
    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, fr in enumerate((f0, f1, f2, f3)):
        strip.paste(fr, (i * w, 0))
    return strip


def make_arrow_strip(pointing_left: bool, w: int = 54, h: int = 70) -> Image.Image:
    """Build a 4-frame (0=normal, 1=hovered, 2=pressed, 3=disabled) skull-chevron page arrow
    using BOTH native halves of lobby/lobby_arrowleft.png & lobby_arrowright.png:
    left half = active/bright, right half = slightly dimmer (used for disabled/no-more-pages)."""
    src = kit.load_native("lobby/lobby_arrowleft" if pointing_left else "lobby/lobby_arrowright")
    half = src.width // 2
    raw_bright = src.crop((0, 0, half, src.height))
    raw_dim = src.crop((half, 0, src.width, src.height))

    def _fit(im: Image.Image) -> Image.Image:
        out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        s = min(w / float(im.width), h / float(im.height))
        rs = im.resize((max(1, int(round(im.width * s))), max(1, int(round(im.height * s)))), Image.Resampling.LANCZOS)
        out.paste(rs, ((w - rs.width) // 2, (h - rs.height) // 2), rs)
        return out

    f_norm = _fit(raw_bright)
    f_hov = ImageEnhance.Brightness(f_norm).enhance(1.22)
    f_press_raw = ImageEnhance.Brightness(f_norm).enhance(0.78)
    f_press = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    f_press.paste(f_press_raw.crop((0, 0, w, h - 2)), (0, 2))
    f_dis = _fit(raw_dim)

    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, fr in enumerate((f_norm, f_hov, f_press, f_dis)):
        strip.paste(fr, (i * w, 0))
    return strip


def make_spa1_pair(img: Image.Image, frame_count: int = 1) -> tuple[bytes, bytes]:
    hi = kit.pack_spa1(img, frame_count)
    lw = max(frame_count, (img.width // 2 // frame_count) * frame_count)
    lh = max(1, img.height // 2)
    lo = kit.pack_spa1(img.resize((lw, lh), Image.Resampling.LANCZOS), frame_count)
    return hi, lo


def format_cpp_array(name: str, data: bytes) -> str:
    lines = [f"inline constexpr unsigned char {name}[] = {{"]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i : i + 16])
        lines.append(f"\t{chunk},")
    lines.append("};")
    return "\n".join(lines)


def main() -> None:
    (ROOT / "build").mkdir(parents=True, exist_ok=True)

    print("Building Map Seed Manager v3.6.7 native Blizzard assets...")
    # 1. Base diamond-braid modal (1818x776 + 15px shadow = 1848x806, tight balanced bottom margin!)
    modal_bg = kit.build_modal_panel(1818, 776, header_h=84, border=40, body_style="obsidian", shadow=15)

    # 2. Composite frontend_portraitframe.png inside the modal body (below header gold rule, inside braid border)
    pframe_src = kit.load_native("frontend/hd/final/frontend_portraitframe")
    pframe = kit.nine_slice(pframe_src, 1738, 612, l=36, t=36, r=36, b=36, mode="stretch")
    modal_bg.alpha_composite(pframe, (15 + 40, 15 + 124))

    # 3. Composite StatusWell (Current Seed text box) using panel/loot_filter/tab_main_2 (x=256..1562, 1306x64)
    tab_src = kit.load_native("panel/loot_filter/tab_main_2")
    status_well = kit.nine_slice(tab_src, 1306, 64, l=24, t=18, r=24, b=18, mode="stretch")
    modal_bg.alpha_composite(status_well, (15 + 256, 15 + 138))
    btn_prev_char = make_duro_hand_button(pointing_left=True, w=172, h=74)
    btn_next_char = make_duro_hand_button(pointing_left=False, w=172, h=74)

    # 4. Composite ListWell outer border (x=102..1716 -> 62px inside obsidian channels for skull arrows!)
    pg_src = kit.load_native("panel/party/partygroupborder_1slot")
    list_border = kit.nine_slice(pg_src, 1614, 422, l=14, t=14, r=14, b=14, mode="stretch")
    well_fill = Image.new("RGBA", (1602, 410), (6, 7, 10, 140))
    modal_bg.alpha_composite(well_fill, (15 + 108, 15 + 302))
    modal_bg.alpha_composite(list_border, (15 + 102, 15 + 296))

    # 5. Composite 5 widened carved stone 2-cell rows inside ListWell (x=118..1130 = 1012px wide)
    carved_row = make_carved_seed_row(left_w=726, right_w=274, h=66)  # total = 1012px
    for i in range(5):
        ry = 307 + i * 82
        modal_bg.alpha_composite(carved_row, (15 + 118, 15 + ry))

    # 6. Interactive widget sprites
    input_box = make_clickable_input_strip(1374, 64)
    btn_action = make_buttonmain_action(268, 74)
    btn_row_gold = make_gameselect_row_button(182, 54, warm_gold=True)
    btn_row_slate = make_gameselect_row_button(182, 54, warm_gold=False)
    arrow_prev = make_arrow_strip(pointing_left=True, w=54, h=70)
    arrow_next = make_arrow_strip(pointing_left=False, w=54, h=70)

    # 7. Render full composite visual preview
    prev = Image.new("RGBA", (1920, 960), (14, 16, 22, 255))
    ox = (1920 - modal_bg.width) // 2
    oy = 20
    prev.paste(modal_bg, (ox, oy), modal_bg)

    cx, cy = ox + 15, oy + 15
    prev.alpha_composite(btn_prev_char.crop((0, 0, 172, 74)), (cx + 68, cy + 133))
    prev.alpha_composite(btn_next_char.crop((0, 0, 172, 74)), (cx + 1578, cy + 133))
    prev.alpha_composite(input_box.crop((0, 0, 1374, 64)), (cx + 76, cy + 218))
    prev.alpha_composite(btn_action.crop((0, 0, 268, 74)), (cx + 1474, cy + 213))

    for i in range(5):
        ry = 313 + i * 82
        prev.alpha_composite(btn_row_gold.crop((0, 0, 182, 54)), (cx + 1142, cy + ry))
        prev.alpha_composite(btn_row_slate.crop((0, 0, 182, 54)), (cx + 1332, cy + ry))
        prev.alpha_composite(btn_row_slate.crop((0, 0, 182, 54)), (cx + 1522, cy + ry))

    # Left & Right skull chevron page arrows INSIDE the modal window (in the 62px obsidian margins)
    prev.alpha_composite(arrow_prev.crop((0, 0, 54, 70)), (cx + 44, cy + 472))
    prev.alpha_composite(arrow_next.crop((54 * 3, 0, 54 * 4, 70)), (cx + 1720, cy + 472))

    # Dual native ModalButtons underneath modal (Favs / Recent + Close)
    close_btn = kit.load_native("panel/modals/modalbutton")
    prev.alpha_composite(close_btn, (cx + 351, cy + 796))
    prev.alpha_composite(close_btn, (cx + 957, cy + 796))

    prev.save(PREVIEW_PNG)
    print(f"Saved visual preview: {PREVIEW_PNG} ({prev.size})")

    assets = [
        ("kModalBg", modal_bg, 1),
        ("kInputBox", input_box, 4),
        ("kBtnAction", btn_action, 4),
        ("kBtnPrevChar", btn_prev_char, 4),
        ("kBtnNextChar", btn_next_char, 4),
        ("kBtnRowGold", btn_row_gold, 4),
        ("kBtnRowSlate", btn_row_slate, 4),
        ("kArrowPrev", arrow_prev, 4),
        ("kArrowNext", arrow_next, 4),
    ]
    parts = [
        "#pragma once",
        "// Auto-generated by tools/gen_assets.py using d2r_ui_kit.py — do not edit by hand.",
        "namespace UiKitSprites {",
        "",
    ]
    for sym, img, fc in assets:
        hi, lo = make_spa1_pair(img, fc)
        parts.append(format_cpp_array(f"{sym}Hi", hi))
        parts.append(format_cpp_array(f"{sym}Lo", lo))
        parts.append("")
    parts.append("} // namespace UiKitSprites\n")
    OUT_HEADER.write_text("\n".join(parts), encoding="utf-8")
    print(f"Wrote {OUT_HEADER} ({OUT_HEADER.stat().st_size / 1024 / 1024:.2f} MB)")


if __name__ == "__main__":
    main()
