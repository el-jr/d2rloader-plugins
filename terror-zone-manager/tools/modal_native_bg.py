#!/usr/bin/env python3
"""
Builds the razor-sharp 1:1 (1848x1060) native-textured modal background for Terror Zone Manager
directly from authentic Blizzard D2R HD textures in tools/ref_textures/:
  - border_braid.png (Screenshot #4): Carved grey-stone diamond-braid outer border (45-deg mitered)
  - header_stone.jpg (Screenshot #2): Weathered grey-stone Inventory header + gothic corner scrolls + gold bottom rule
  - dark_rock.png    (Screenshot #3): Pitch-black craggy volcanic stone body (sampled strictly outside the dagger)
"""

from __future__ import annotations

import math
import random
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter

TOOLS_DIR = Path(__file__).resolve().parent
REF_DIR = TOOLS_DIR / "ref_textures"


def _radial_feather(w: int, h: int, border: int = 12) -> Image.Image:
    """Smooth cosine-feathered rectangular mask so overlapping real rock patches blend invisibly."""
    m = Image.new("L", (w, h), 255)
    px = m.load()
    for y in range(h):
        dy = min(y, h - 1 - y)
        fy = 1.0 if dy >= border else 0.5 * (1.0 - math.cos(math.pi * (dy + 0.5) / border))
        for x in range(w):
            dx = min(x, w - 1 - x)
            fx = 1.0 if dx >= border else 0.5 * (1.0 - math.cos(math.pi * (dx + 0.5) / border))
            px[x, y] = int(round(255.0 * fx * fy))
    return m


def _extract_clean_dark_rock_patches() -> list[Image.Image]:
    """Extract clean, dagger-free crisp rock regions from dark_rock.png (146x282)."""
    src = Image.open(REF_DIR / "dark_rock.png").convert("RGB")
    # Strict interior boxes 100% outside the diagonal dagger and outer 12px frame
    boxes = [
        (14, 16, 132, 72),   # Top clean rock slab (118x56)
        (14, 222, 132, 266), # Bottom clean rock slab (118x44)
        (14, 72, 42, 178),   # Left-mid clean rock strip (28x106)
        (106, 114, 132, 222),# Right-mid clean rock strip (26x108)
        (14, 180, 58, 266),  # Lower-left clean rock corner (44x86)
        (88, 16, 132, 92),   # Upper-right clean rock corner (44x76)
    ]
    patches: list[Image.Image] = []
    for b in boxes:
        crop = src.crop(b)
        patches.append(crop)
    return patches


def build_dark_rock_body(w: int, h: int, seed: int = 31337) -> Image.Image:
    """Synthesize a crisp, 1:1-pixel, non-repeating pitch-black craggy D2R basalt stone surface
    directly from the real Blizzard dark_rock.png patches (zero upscaling blur)."""
    rng = random.Random(seed)
    patches = _extract_clean_dark_rock_patches()

    # Base pitch-black volcanic rock fill matching median dark_rock RGB (~11, 11, 12)
    canvas = Image.new("RGB", (w, h), (11, 11, 12))

    # Build a diverse bank of crisp 1:1 rotated/flipped sub-patches with feathered edges
    bank: list[tuple[Image.Image, Image.Image]] = []
    for p in patches:
        for rot in (0, 90, 180, 270):
            rp = p.rotate(rot, expand=True) if rot else p
            for flip in (False, True):
                fp = rp.transpose(Image.FLIP_LEFT_RIGHT) if flip else rp
                # Keep native 1:1 sharpness! Only tiny brightness jitter (+/- 6%)
                fp = ImageEnhance.Brightness(fp).enhance(rng.uniform(0.94, 1.06))
                feather = min(14, fp.width // 4, fp.height // 4)
                bank.append((fp, _radial_feather(fp.width, fp.height, border=max(6, feather))))

    # Two dense stratified jittered passes to cover 100% of canvas with zero seams and zero repetition
    for step_x, step_y in [(56, 52), (42, 40)]:
        for gy in range(-40, h + 40, step_y):
            for gx in range(-40, w + 40, step_x):
                patch, mask = rng.choice(bank)
                px = gx + rng.randint(-18, 18) - patch.width // 2
                py = gy + rng.randint(-18, 18) - patch.height // 2
                canvas.paste(patch, (px, py), mask)

    # Subtle crispness boost (keeps rocky crevices sharp like the original Screenshot #3)
    canvas = ImageEnhance.Contrast(canvas).enhance(1.08)
    canvas = canvas.filter(ImageFilter.UnsharpMask(radius=1.0, percent=45, threshold=2))

    # Soft inner edge vignette so the dark rock sits recessed behind the carved stone border
    out = canvas.convert("RGBA")
    vig = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    vd = ImageDraw.Draw(vig)
    for i in range(28):
        a = int(120 * ((1.0 - i / 28.0) ** 1.8))
        vd.rectangle((i, i, w - 1 - i, h - 1 - i), outline=(0, 0, 0, a))
    return Image.alpha_composite(out, vig)


def build_inventory_header_bar(w: int, h: int = 84) -> Image.Image:
    """Build a razor-sharp, text-free weathered grey-stone Inventory header bar (Screenshot #2)
    with Blizzard's genuine carved corner scrollwork and thin antique-gold bottom rule."""
    src = Image.open(REF_DIR / "header_stone.jpg").convert("RGB")
    # header_stone.jpg is 752x89:
    #   y=14..80 is the weathered grey stone slab + antique-gold bottom rule (66px tall -> gentle 1.27x to 84px)
    #   x=18..92 is the left carved gothic scrollwork
    #   x=92..268 is clean weathered grey stone (176px)
    #   x=468..650 is clean weathered grey stone (182px)
    #   x=650..704 is the right carved gothic scrollwork (just left of the native X button)
    y0, y1 = 14, 80
    left_scroll = src.crop((18, y0, 96, y1))
    stone_a = src.crop((96, y0, 268, y1))
    stone_b = src.crop((468, y0, 650, y1))
    right_scroll = src.crop((648, y0, 706, y1))

    # Scale vertically to target height h using high-quality LANCZOS + subtle unsharp mask
    scale = h / float(y1 - y0)
    def _rs(im: Image.Image) -> Image.Image:
        nw = max(1, int(round(im.width * scale)))
        return im.resize((nw, h), Image.Resampling.LANCZOS)

    ls = _rs(left_scroll)
    sa = _rs(stone_a)
    sb = _rs(stone_b)
    rs = _rs(right_scroll)

    bar = Image.new("RGB", (w, h), (58, 58, 60))

    # Seamless feathered stone tiling across the middle (alternating stone_a, stone_b, flipped stone_a, flipped stone_b)
    tiles = [
        sa,
        sb,
        sa.transpose(Image.FLIP_LEFT_RIGHT),
        sb.transpose(Image.FLIP_LEFT_RIGHT),
    ]
    overlap = 24
    x = 0
    idx = 0
    while x < w:
        tile = tiles[idx % len(tiles)]
        if x == 0:
            bar.paste(tile, (0, 0))
            x += tile.width - overlap
        else:
            # Horizontal cosine feather on left edge of tile for invisible join
            mask = Image.new("L", (tile.width, h), 255)
            mpx = mask.load()
            for mx in range(overlap):
                v = int(round(255.0 * 0.5 * (1.0 - math.cos(math.pi * (mx + 0.5) / overlap))))
                for my in range(h):
                    mpx[mx, my] = v
            bar.paste(tile, (x, 0), mask)
            x += tile.width - overlap
        idx += 1

    # Paste genuine carved gothic corner scrolls on left and right edges (feathered inward)
    def _paste_edge_scroll(scroll: Image.Image, at_x: int, fade_left: bool) -> None:
        m = Image.new("L", scroll.size, 255)
        mpx = m.load()
        fw = 20
        for mx in range(fw):
            v = int(round(255.0 * 0.5 * (1.0 - math.cos(math.pi * (mx + 0.5) / fw))))
            cx = mx if fade_left else (scroll.width - 1 - mx)
            for my in range(scroll.height):
                mpx[cx, my] = v
        bar.paste(scroll, (at_x, 0), m)

    _paste_edge_scroll(ls, 0, fade_left=False)
    _paste_edge_scroll(rs, w - rs.width, fade_left=True)

    # Restore crisp stone detail after subtle 1.27x vertical resize
    bar = bar.filter(ImageFilter.UnsharpMask(radius=1.1, percent=65, threshold=2))

    # Crisp dark bevel groove right below the gold bottom rail
    out = bar.convert("RGBA")
    d = ImageDraw.Draw(out)
    d.line([(0, 0), (w - 1, 0)], fill=(22, 22, 24, 240), width=2)
    d.line([(0, h - 2), (w - 1, h - 2)], fill=(12, 11, 12, 255), width=2)
    return out


def build_braid_border_strip(length: int, thickness: int = 40) -> Image.Image:
    """Tile Blizzard's real carved grey-stone diamond-braid border (Screenshot #4) seamlessly
    to `length` x `thickness` using its exact 78px repeating motif (4-period = 312px span)."""
    src = Image.open(REF_DIR / "border_braid.png").convert("RGB")
    # border_braid.png is 526x46:
    #   y=0..40 is the full outer grey-stone bevel + diamond-and-loop Celtic braid + inner bevel
    #   x=62..374 is exactly 4 repeating braid periods (312px = 4 * 78px)
    unit = src.crop((62, 0, 62 + 312, 40))
    if thickness != 40:
        uw = max(1, int(round(unit.width * (thickness / 40.0))))
        unit = unit.resize((uw, thickness), Image.Resampling.LANCZOS)

    strip = Image.new("RGB", (length, thickness), (64, 64, 66))
    overlap = 14
    step = unit.width - overlap
    # Wait: preserve exact phase alignment! Tiling at exact `unit.width` keeps the diamond braid 100% locked
    x = 0
    while x < length:
        strip.paste(unit, (x, 0))
        # Feather 8px seam across exact period boundary
        if x > 0:
            blend_src = unit.crop((0, 0, 8, thickness))
            m = Image.new("L", (8, thickness), 0)
            mpx = m.load()
            for mx in range(8):
                v = int(round(255.0 * (mx + 0.5) / 8.0))
                for my in range(thickness):
                    mpx[mx, my] = v
            strip.paste(blend_src, (x, 0), m)
        x += unit.width

    strip = strip.filter(ImageFilter.UnsharpMask(radius=0.9, percent=40, threshold=2))
    return strip.convert("RGBA")


def make_native_modal_bg(frame_w: int = 1818, frame_h: int = 1030, shadow: int = 15, border: int = 40) -> Image.Image:
    """Compose the full 1848x1060 native-textured D2R modal background:
      - Outer 40px carved grey-stone diamond-braid border (Screenshot #4), 45-deg mitered at all 4 corners
      - Top header bar (y=40..124): weathered grey-stone Inventory header (Screenshot #2)
      - Main body (y=124..990): pitch-black craggy volcanic stone (Screenshot #3)
      - 15px soft RGBA outer drop shadow (NO black screen dimmer!)
    """
    panel = Image.new("RGBA", (frame_w, frame_h), (0, 0, 0, 255))

    inner_w = frame_w - border * 2
    header_h = 84
    body_h = frame_h - border * 2 - header_h

    # 1. Main body: pitch-black craggy stone (Screenshot #3)
    body = build_dark_rock_body(inner_w, body_h, seed=31337)
    panel.paste(body, (border, border + header_h))

    # 2. Top header bar: weathered grey-stone Inventory header (Screenshot #2)
    header = build_inventory_header_bar(inner_w, header_h)
    panel.paste(header, (border, border))

    # 3. Carved grey-stone diamond-braid border on all 4 sides with crisp 45-degree mitered corners
    top_strip = build_braid_border_strip(frame_w, border)
    bot_strip = top_strip.transpose(Image.FLIP_TOP_BOTTOM)
    left_strip = build_braid_border_strip(frame_h, border).rotate(90, expand=True)
    right_strip = left_strip.transpose(Image.FLIP_LEFT_RIGHT)

    # Paste top & bottom full width
    panel.paste(top_strip, (0, 0))
    panel.paste(bot_strip, (0, frame_h - border))

    # Build 45-degree mitered mask for left & right strips so all 4 corners meet cleanly on the diagonal
    side_mask = Image.new("L", (border, frame_h), 255)
    spx = side_mask.load()
    for y in range(border):
        for x in range(border):
            if x > y:
                spx[x, y] = 0
            if x > y:
                spx[x, frame_h - 1 - y] = 0
    panel.paste(left_strip, (0, 0), side_mask)

    right_mask = side_mask.transpose(Image.FLIP_LEFT_RIGHT)
    panel.paste(right_strip, (frame_w - border, 0), right_mask)

    # Subtle 1px dark miter crease & outer crisp iron outline
    d = ImageDraw.Draw(panel)
    d.rectangle((0, 0, frame_w - 1, frame_h - 1), outline=(14, 14, 16, 255), width=2)
    d.rectangle((border - 1, border - 1, frame_w - border, frame_h - border), outline=(18, 17, 18, 240), width=1)

    # 4. Soft 15px RGBA outer drop shadow
    total_w = frame_w + shadow * 2
    total_h = frame_h + shadow * 2
    canvas = Image.new("RGBA", (total_w, total_h), (0, 0, 0, 0))
    sh = Image.new("RGBA", (total_w, total_h), (0, 0, 0, 0))
    ImageDraw.Draw(sh).rectangle(
        (shadow, shadow, shadow + frame_w - 1, shadow + frame_h - 1),
        fill=(0, 0, 0, 225),
    )
    sh = sh.filter(ImageFilter.GaussianBlur(radius=9))
    canvas = Image.alpha_composite(canvas, sh)
    canvas.paste(panel, (shadow, shadow), panel)
    return canvas


if __name__ == "__main__":
    out = make_native_modal_bg()
    out_path = TOOLS_DIR.parent / "build" / "preview_native_modal_bg.png"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out.save(out_path)
    print(f"Saved {out_path} ({out.size})")
