#!/usr/bin/env python3
"""
Generate native-blended D2R HD + low-end SpA1 sprites for d2rl-stash-dropdown:
  1. AdvDropdownBg (538x960): Real Blizzard D2R Advanced Stats window (518x940 + 10px drop shadow)
     with header text & stat rows cleanly painted over using genuine Blizzard stone,
     and the static gold thumb replaced with clean track pixels so the real cropped
     Blizzard gold thumb glides smoothly inside the exact native channel.
  2. ScrollThm (19x25): Real Blizzard ornate gold/bronze thumb cropped directly from Advanced Stats.
  3. ModalBg (928x408): Locked-in native D2R rename modal built from terror-zone-manager's
     genuine Blizzard textures (border_braid.png + header_stone.jpg + dark_rock.png).

Outputs C++ byte arrays to ../src/embedded_sprites.h so the plugin stays a
single self-contained DLL with zero external MPQ dependencies.
"""

from __future__ import annotations

import math
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
TZ_TOOLS = ROOT.parent / "terror-zone-manager" / "tools"
REF_DIR = TZ_TOOLS / "ref_textures"
LOCAL_REF = ROOT / "tools" / "ref_textures" / "advanced_stats_ref.jpg"
CHAR_INPUT_REF = ROOT / "tools" / "ref_textures" / "char_input_ref.png"
OUT_HEADER = ROOT / "src" / "embedded_sprites.h"
PREVIEW_DIR = ROOT / "build"

sys.path.insert(0, str(TZ_TOOLS))
import modal_native_bg as tz_bg  # type: ignore


def pack_spa1(img: Image.Image, frame_count: int = 1) -> bytes:
    rgba = img.convert("RGBA")
    total_w, h = rgba.size
    assert total_w % frame_count == 0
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
    return header + rgba.tobytes("raw", "RGBA")


def make_spa1_pair(img: Image.Image, frame_count: int = 1) -> tuple[bytes, bytes]:
    hd = pack_spa1(img, frame_count)
    lw = max(frame_count, (img.width // 2 // frame_count) * frame_count)
    lh = max(1, img.height // 2)
    low = img.resize((lw, lh), Image.Resampling.LANCZOS)
    return hd, pack_spa1(low, frame_count)


def color_match_rgb(src: Image.Image, target_mean: tuple[float, float, float]) -> Image.Image:
    rgb = src.convert("RGB")
    px = rgb.load()
    w, h = rgb.size
    sr = sg = sb = 0
    n = 0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            r, g, b = px[x, y]
            sr += r
            sg += g
            sb += b
            n += 1
    mr = max(1.0, sr / n)
    mg = max(1.0, sg / n)
    mb = max(1.0, sb / n)
    kr = target_mean[0] / mr
    kg = target_mean[1] / mg
    kb = target_mean[2] / mb
    out = Image.new("RGB", (w, h))
    opx = out.load()
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            opx[x, y] = (
                min(255, max(0, int(r * kr))),
                min(255, max(0, int(g * kg))),
                min(255, max(0, int(b * kb))),
            )
    return out


def make_feathered_mask(w: int, h: int, feather: int) -> Image.Image:
    mask = Image.new("L", (w, h), 255)
    px = mask.load()
    for y in range(h):
        wy = 1.0
        if y < feather:
            wy = 0.5 - 0.5 * math.cos(math.pi * y / feather)
        elif y >= h - feather:
            wy = 0.5 - 0.5 * math.cos(math.pi * (h - 1 - y) / feather)
        for x in range(w):
            wx = 1.0
            if x < feather:
                wx = 0.5 - 0.5 * math.cos(math.pi * x / feather)
            elif x >= w - feather:
                wx = 0.5 - 0.5 * math.cos(math.pi * (w - 1 - x) / feather)
            px[x, y] = int(255 * wx * wy)
    return mask


def synthesize_from_patches(
    patches: list[Image.Image],
    out_w: int,
    out_h: int,
    seed: int = 12345,
    step_frac: float = 0.45,
) -> Image.Image:
    """
    Seamlessly fill (out_w, out_h) by stamping cosine-feathered, randomly
    flipped patches extracted from the exact same reference texture.
    """
    import random
    rng = random.Random(seed)
    pw, ph = patches[0].size
    feather = max(4, min(pw, ph) // 3)
    mask_l = make_feathered_mask(pw, ph, feather=feather)

    # Pre-build flipped variants
    variants: list[Image.Image] = []
    for p in patches:
        variants.append(p)
        variants.append(p.transpose(Image.Transpose.FLIP_LEFT_RIGHT))
        variants.append(p.transpose(Image.Transpose.FLIP_TOP_BOTTOM))
        variants.append(p.transpose(Image.Transpose.FLIP_LEFT_RIGHT).transpose(Image.Transpose.FLIP_TOP_BOTTOM))

    # Accumulate weighted RGB float buffers for completely seamless blending
    acc_r = [0.0] * (out_w * out_h)
    acc_g = [0.0] * (out_w * out_h)
    acc_b = [0.0] * (out_w * out_h)
    acc_w = [0.0] * (out_w * out_h)

    mpx = mask_l.load()
    step_x = max(6, int(pw * step_frac))
    step_y = max(6, int(ph * step_frac))

    for ty in range(-ph // 2, out_h + step_y, step_y):
        for tx in range(-pw // 2, out_w + step_x, step_x):
            ox = tx + rng.randint(-step_x // 4, step_x // 4)
            oy = ty + rng.randint(-step_y // 4, step_y // 4)
            v = rng.choice(variants)
            vpx = v.load()
            y0 = max(0, oy)
            y1 = min(out_h, oy + ph)
            x0 = max(0, ox)
            x1 = min(out_w, ox + pw)
            for y in range(y0, y1):
                py = y - oy
                row_off = y * out_w
                for x in range(x0, x1):
                    px_ = x - ox
                    w_val = mpx[px_, py] / 255.0
                    if w_val <= 0.0:
                        continue
                    r, g, b = vpx[px_, py]
                    idx = row_off + x
                    acc_r[idx] += r * w_val
                    acc_g[idx] += g * w_val
                    acc_b[idx] += b * w_val
                    acc_w[idx] += w_val

    out = Image.new("RGB", (out_w, out_h))
    opx = out.load()
    for y in range(out_h):
        row_off = y * out_w
        for x in range(out_w):
            idx = row_off + x
            w_val = acc_w[idx]
            if w_val > 1e-6:
                opx[x, y] = (
                    min(255, max(0, int(acc_r[idx] / w_val + 0.5))),
                    min(255, max(0, int(acc_g[idx] / w_val + 0.5))),
                    min(255, max(0, int(acc_b[idx] / w_val + 0.5))),
                )
            else:
                opx[x, y] = (26, 25, 28)
    return out


def build_advanced_stats_dropdown(target_w: int = 460, target_h: int = 634) -> tuple[Image.Image, Image.Image]:
    """
    Build a 10-row Blizzard D2R Advanced Stats window (460x634 + 10px soft shadow = 480x654)
    by 9-slicing the real Blizzard borders, header corner scrolls, and scrollbar channel at
    1:1 native sharpness, plus the real cropped Blizzard gold scrollbar thumb.
    """
    ref = Image.open(LOCAL_REF).convert("RGB")
    rw, rh = ref.size
    assert (rw, rh) == (518, 940), f"Unexpected ref size: {rw}x{rh}"

    # 1. Extract the real Blizzard gold/bronze scrollbar thumb (19x25)
    thumb = ref.crop((477, 69, 496, 94)).convert("RGBA")

    # Clean static gold thumb on ref first so scrollbar channel slices are spotless
    cleaned_ref = ref.copy()
    cleaned_ref.paste(ref.crop((477, 100, 496, 125)), (477, 69))
    # Clean top-right close button red sliver
    tl_c = cleaned_ref.crop((0, 0, 18, 12)).transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    cleaned_ref.paste(tl_c, (rw - 18, 0))

    out = Image.new("RGB", (target_w, target_h), (24, 23, 27))

    # 2. Fill interior with seamless stone synthesized directly from advanced_stats_ref.jpg
    bot_h = 14
    int_patches = [
        ref.crop((80, 74, 150, 114)),
        ref.crop((150, 74, 220, 114)),
        ref.crop((220, 74, 290, 114)),
        ref.crop((290, 74, 360, 114)),
        ref.crop((360, 74, 430, 114)),
    ]
    int_stone = synthesize_from_patches(int_patches, target_w - 40, target_h - 62 - bot_h + 4, seed=42421, step_frac=0.42)
    out.paste(int_stone, (20, 60))

    # 3. Header bar (top 62px): real left/right carved gothic scrolls + seamlessly blended header stone middle
    hdr_h = 62
    hdr_side_w = 68
    out.paste(cleaned_ref.crop((0, 0, hdr_side_w, hdr_h)), (0, 0))
    out.paste(cleaned_ref.crop((rw - hdr_side_w, 0, rw, hdr_h)), (target_w - hdr_side_w, 0))

    # Build a full-height (y=0..62) seamless header middle from the clean stone flanking the original title
    # preserving vertical shading & horizontal carved molding lines (never flip vertically!).
    hdr_mid_w = target_w - hdr_side_w * 2
    strip_l = cleaned_ref.crop((68, 0, 114, hdr_h))
    strip_r = cleaned_ref.crop((404, 0, 450, hdr_h))
    strip_l_flip = strip_l.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    strip_r_flip = strip_r.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    hdr_tiles = [strip_l, strip_r, strip_l_flip, strip_r_flip]
    tile_w = strip_l.width  # 46px
    overlap = 20
    step = tile_w - overlap

    # Synthesize seamless horizontal strip (hdr_mid_w + 36 wide) with cosine cross-fade
    synth_w = hdr_mid_w + 36
    acc_r = [0.0] * (synth_w * hdr_h)
    acc_g = [0.0] * (synth_w * hdr_h)
    acc_b = [0.0] * (synth_w * hdr_h)
    acc_w = [0.0] * (synth_w * hdr_h)

    t_idx = 0
    for tx in range(-overlap // 2, synth_w, step):
        tile = hdr_tiles[t_idx % len(hdr_tiles)]
        t_idx += 1
        tpx = tile.load()
        for lx in range(tile_w):
            gx = tx + lx
            if gx < 0 or gx >= synth_w:
                continue
            wx = 1.0
            if lx < overlap:
                wx = 0.5 - 0.5 * math.cos(math.pi * lx / overlap)
            elif lx >= tile_w - overlap:
                wx = 0.5 - 0.5 * math.cos(math.pi * (tile_w - 1 - lx) / overlap)
            if wx <= 0.0:
                continue
            for y in range(hdr_h):
                r, g, b = tpx[lx, y]
                idx = y * synth_w + gx
                acc_r[idx] += r * wx
                acc_g[idx] += g * wx
                acc_b[idx] += b * wx
                acc_w[idx] += wx

    hdr_stone = Image.new("RGB", (synth_w, hdr_h))
    hpx = hdr_stone.load()
    for y in range(hdr_h):
        for x in range(synth_w):
            idx = y * synth_w + x
            w_val = acc_w[idx]
            if w_val > 1e-6:
                hpx[x, y] = (
                    min(255, max(0, int(acc_r[idx] / w_val + 0.5))),
                    min(255, max(0, int(acc_g[idx] / w_val + 0.5))),
                    min(255, max(0, int(acc_b[idx] / w_val + 0.5))),
                )

    # Wide horizontal cosine feather (18px) so the middle blends invisibly into both carved corner scrolls
    hdr_mask = Image.new("L", (synth_w, hdr_h), 255)
    mpx = hdr_mask.load()
    fx_feather = 18
    for x in range(synth_w):
        wx = 1.0
        if x < fx_feather:
            wx = 0.5 - 0.5 * math.cos(math.pi * x / fx_feather)
        elif x >= synth_w - fx_feather:
            wx = 0.5 - 0.5 * math.cos(math.pi * (synth_w - 1 - x) / fx_feather)
        val = int(255 * wx)
        for y in range(hdr_h):
            mpx[x, y] = val

    out.paste(hdr_stone, (hdr_side_w - 18, 0), hdr_mask)

    # 4. Left outer border (x=0..22, y=62..target_h-bot_h) tiled vertically from real ref
    left_w = 22
    left_mid_tile = cleaned_ref.crop((0, 140, left_w, 860))
    y = hdr_h
    while y < target_h - bot_h:
        ch = min(left_mid_tile.height, (target_h - bot_h) - y)
        out.paste(left_mid_tile.crop((0, 0, left_w, ch)), (0, y))
        y += ch

    # 5. Right outer border + REAL scrollbar channel (x=470..518 = 48px wide!)
    right_w = 48
    right_x = target_w - right_w
    top_cap_h = 44
    bot_cap_h = 56
    out.paste(cleaned_ref.crop((rw - right_w, 62, rw, 62 + top_cap_h)), (right_x, hdr_h))
    out.paste(cleaned_ref.crop((rw - right_w, rh - bot_cap_h, rw, rh)), (right_x, target_h - bot_cap_h))

    right_mid_tile = cleaned_ref.crop((rw - right_w, 120, rw, 850))
    y = hdr_h + top_cap_h
    while y < target_h - bot_cap_h:
        ch = min(right_mid_tile.height, (target_h - bot_cap_h) - y)
        out.paste(right_mid_tile.crop((0, 0, right_w, ch)), (right_x, y))
        y += ch

    # 6. Bottom border + bottom-left corner filigree (y=926..940 = 14px tall, zero stat text)
    out.paste(cleaned_ref.crop((0, rh - 24, 34, rh)), (0, target_h - 24))
    bot_mid_tile = cleaned_ref.crop((60, rh - bot_h, 450, rh))
    x = 34
    while x < target_w - right_w:
        cw = min(bot_mid_tile.width, (target_w - right_w) - x)
        out.paste(bot_mid_tile.crop((0, 0, cw, bot_h)), (x, target_h - bot_h))
        x += cw

    # 7. Add 10px soft RGBA outer drop shadow
    shadow = 10
    canvas_w, canvas_h = target_w + shadow * 2, target_h + shadow * 2
    canvas = Image.new("RGBA", (canvas_w, canvas_h), (0, 0, 0, 0))
    sh_layer = Image.new("RGBA", (canvas_w, canvas_h), (0, 0, 0, 0))
    ImageDraw.Draw(sh_layer).rectangle(
        [shadow + 1, shadow + 2, shadow + target_w - 1, shadow + target_h],
        fill=(0, 0, 0, 220),
    )
    sh_layer = sh_layer.filter(ImageFilter.GaussianBlur(radius=shadow * 0.55))
    canvas.alpha_composite(sh_layer)
    canvas.paste(out.convert("RGBA"), (shadow, shadow))

    return canvas, thumb


def make_rename_modal_bg(frame_w: int = 820, frame_h: int = 422, shadow: int = 14, border: int = 24) -> Image.Image:
    """Native D2R rename modal (820x422 + 14px shadow = 848x450)."""
    canvas_w = frame_w + shadow * 2
    canvas_h = frame_h + shadow * 2
    canvas = Image.new("RGBA", (canvas_w, canvas_h), (0, 0, 0, 0))

    shadow_layer = Image.new("RGBA", (canvas_w, canvas_h), (0, 0, 0, 0))
    ImageDraw.Draw(shadow_layer).rectangle(
        [shadow + 2, shadow + 3, shadow + frame_w - 2, shadow + frame_h - 1],
        fill=(0, 0, 0, 215),
    )
    shadow_layer = shadow_layer.filter(ImageFilter.GaussianBlur(radius=shadow * 0.55))
    canvas.alpha_composite(shadow_layer)

    inner_w = frame_w - border * 2
    inner_h = frame_h - border * 2
    header_h = 72

    # Fill the entire interior with dark rock first so there can never be a transparent seam below the header
    body_raw = tz_bg.build_dark_rock_body(inner_w, inner_h, seed=77123).convert("RGB")
    body_dark = ImageEnhance.Brightness(body_raw).enhance(0.62)
    bpx = body_dark.load()
    for y in range(inner_h):
        for x in range(inner_w):
            r, g, b = bpx[x, y]
            bpx[x, y] = (r, g, min(255, b + 2))
    canvas.paste(body_dark.convert("RGBA"), (shadow + border, shadow + border))

    header_img = tz_bg.build_inventory_header_bar(inner_w, h=header_h)
    # Trim the bottom 10px inventory-tab groove from header_stone.jpg so the header ends cleanly at its bottom rule
    header_img = header_img.crop((0, 0, inner_w, 62))
    header_h = header_img.height
    canvas.paste(header_img, (shadow + border, shadow + border))

    top_strip = tz_bg.build_braid_border_strip(frame_w, thickness=border)
    bot_strip = top_strip.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
    left_strip = tz_bg.build_braid_border_strip(frame_h, thickness=border).rotate(90, expand=True)
    right_strip = left_strip.transpose(Image.Transpose.FLIP_LEFT_RIGHT)

    frame_layer = Image.new("RGBA", (frame_w, frame_h), (0, 0, 0, 0))
    top_mask = Image.new("L", (frame_w, border), 0)
    ImageDraw.Draw(top_mask).polygon(
        [(0, 0), (frame_w - 1, 0), (frame_w - 1 - border, border - 1), (border, border - 1)],
        fill=255,
    )
    frame_layer.paste(top_strip, (0, 0), top_mask)

    bot_mask = Image.new("L", (frame_w, border), 0)
    ImageDraw.Draw(bot_mask).polygon(
        [(border, 0), (frame_w - 1 - border, 0), (frame_w - 1, border - 1), (0, border - 1)],
        fill=255,
    )
    frame_layer.paste(bot_strip, (0, frame_h - border), bot_mask)

    left_mask = Image.new("L", (border, frame_h), 0)
    ImageDraw.Draw(left_mask).polygon(
        [(0, 0), (border - 1, border), (border - 1, frame_h - 1 - border), (0, frame_h - 1)],
        fill=255,
    )
    frame_layer.paste(left_strip, (0, 0), left_mask)

    right_mask = Image.new("L", (border, frame_h), 0)
    ImageDraw.Draw(right_mask).polygon(
        [(0, border), (border - 1, 0), (border - 1, frame_h - 1), (0, frame_h - 1 - border)],
        fill=255,
    )
    frame_layer.paste(right_strip, (frame_w - border, 0), right_mask)

    fd = ImageDraw.Draw(frame_layer)
    fd.rectangle([0, 0, frame_w - 1, frame_h - 1], outline=(10, 10, 12, 255), width=2)
    fd.rectangle([border, border, frame_w - 1 - border, frame_h - 1 - border], outline=(12, 12, 15, 255), width=2)
    fd.line([(0, 0), (border, border)], fill=(12, 12, 14, 185), width=1)
    fd.line([(frame_w - 1, 0), (frame_w - 1 - border, border)], fill=(12, 12, 14, 185), width=1)
    fd.line([(0, frame_h - 1), (border, frame_h - 1 - border)], fill=(12, 12, 14, 185), width=1)
    fd.line([(frame_w - 1, frame_h - 1), (frame_w - 1 - border, frame_h - 1 - border)], fill=(12, 12, 14, 185), width=1)

    canvas.alpha_composite(frame_layer, (shadow, shadow))

    # Composite inner drop-shadow and bevel onto a separate RGBA layer so canvas alpha stays 255 (never punch transparent holes!)
    detail_layer = Image.new("RGBA", (canvas_w, canvas_h), (0, 0, 0, 0))
    cd = ImageDraw.Draw(detail_layer)
    bx0 = shadow + border
    by0 = shadow + border + header_h
    bx1 = shadow + frame_w - border - 1
    by1 = shadow + frame_h - border - 1
    for i, a in enumerate((190, 130, 75, 35)):
        cd.line([(bx0 + 1, by0 + i), (bx1 - 1, by0 + i)], fill=(3, 3, 5, a))
    cd.rectangle([bx0 + 10, by0 + 10, bx1 - 10, by1 - 10], outline=(38, 39, 43, 180), width=1)
    cd.rectangle([bx0 + 11, by0 + 11, bx1 - 11, by1 - 11], outline=(8, 8, 10, 220), width=1)
    canvas.alpha_composite(detail_layer)

    return canvas


def make_input_well_bg(total_w: int = 800) -> Image.Image:
    """
    Build Blizzard's Character-Name / Chronicle input box (char_input_ref.png, 587x96)
    at exact 1:1 native vertical sharpness (h=82), including the ornate bronze
    spearhead clasps on left & right with clean transparent background cutout,
    and the white text caret cleanly removed.
    """
    from collections import deque

    ref = Image.open(CHAR_INPUT_REF).convert("RGB")
    rw, rh = ref.size
    assert (rw, rh) == (587, 96)

    # Crop exact vertical span y=9..91 (82px tall)
    crop = ref.crop((0, 9, rw, 91)).convert("RGBA")
    cw, ch = crop.size  # 587 x 82

    # Remove the caret line at x=51..59, y=12..68 using clean obsidian stone directly to its right
    caret_patch = crop.crop((68, 12, 78, 68))
    crop.paste(caret_patch, (50, 12))

    # Extract clean RIGHT clasp (x=552..587) — it sits against uniform bright orange desert,
    # making a razor-clean cutout trivial; then mirror for left clasp!
    def cutout_right_clasp(clasp_img: Image.Image) -> Image.Image:
        w_, h_ = clasp_img.size
        cpx = clasp_img.load()
        bg = [[False] * w_ for _ in range(h_)]
        q: deque[tuple[int, int]] = deque()
        for xx in range(w_):
            for yy in (0, 1, 2, h_ - 1, h_ - 2, h_ - 3):
                if not bg[yy][xx]:
                    bg[yy][xx] = True
                    q.append((xx, yy))
        for yy in range(h_):
            if not bg[yy][w_ - 1]:
                bg[yy][w_ - 1] = True
                q.append((w_ - 1, yy))

        def is_bg_pixel(r: int, g: int, b: int, y_pos: int) -> bool:
            if y_pos < 18 or y_pos > 64:
                return True
            # Uniform desert orange/brown background: warm orange hue (r > g * 1.28 and r - b > 30)
            if r > g * 1.28 and (r - b) > 30:
                return True
            return False

        while q:
            cx, cy = q.popleft()
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                nx, ny = cx + dx, cy + dy
                if 0 <= nx < w_ and 0 <= ny < h_ and not bg[ny][nx]:
                    r, g, b, _ = cpx[nx, ny]
                    if is_bg_pixel(r, g, b, ny):
                        bg[ny][nx] = True
                        q.append((nx, ny))

        out_c = clasp_img.copy()
        opx = out_c.load()
        for yy in range(h_):
            for xx in range(w_):
                if bg[yy][xx]:
                    opx[xx, yy] = (0, 0, 0, 0)
        return out_c

    clasp_w = 35  # x=552..587
    right_clasp = cutout_right_clasp(crop.crop((552, 0, rw, ch)))
    left_clasp = right_clasp.transpose(Image.Transpose.FLIP_LEFT_RIGHT)

    # Main box body is x=31..552 (521px wide): left corner x=31..56 (25px), right corner x=527..552 (25px),
    # clean tileable middle x=78..500 (422px wide!)
    corner_w = 25
    mid_src = crop.crop((78, 0, 500, ch))  # 422 x 82
    mid_src_w = mid_src.width

    box_w = total_w - clasp_w * 2
    out = Image.new("RGBA", (total_w, ch), (0, 0, 0, 0))

    # Paste left & right clasps
    out.paste(left_clasp, (0, 0))
    out.paste(right_clasp, (total_w - clasp_w, 0))

    # Paste left & right box corners
    out.paste(crop.crop((31, 0, 31 + corner_w, ch)), (clasp_w, 0))
    out.paste(crop.crop((552 - corner_w, 0, 552, ch)), (clasp_w + box_w - corner_w, 0))

    # Tile clean middle horizontally
    x = clasp_w + corner_w
    end_x = clasp_w + box_w - corner_w
    while x < end_x:
        chunk_w = min(mid_src_w, end_x - x)
        out.paste(mid_src.crop((0, 0, chunk_w, ch)), (x, 0))
        x += chunk_w

    # Keep exact 1:1 native 82px height for crisp borders in the 960x376 modal
    return out


def format_cpp_array(name: str, data: bytes) -> str:
    lines = [f"inline constexpr uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 20):
        chunk = ", ".join(f"0x{b:02X}" for b in data[i : i + 20])
        lines.append(f"\t{chunk},")
    lines.append("};")
    return "\n".join(lines)


def main() -> None:
    assert REF_DIR.is_dir(), f"Missing ref_textures dir: {REF_DIR}"
    assert LOCAL_REF.is_file(), f"Missing advanced_stats_ref.jpg: {LOCAL_REF}"

    adv_bg, adv_thumb = build_advanced_stats_dropdown()
    modal_bg = make_rename_modal_bg(820, 422, shadow=14, border=24)
    input_well = make_input_well_bg(720)

    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    adv_bg.save(PREVIEW_DIR / "preview_dropdown_bg.png")
    adv_thumb.save(PREVIEW_DIR / "preview_scroll_thumb.png")
    input_well.save(PREVIEW_DIR / "preview_input_well.png")

    assets = [
        ("AdvDropBg", adv_bg),
        ("ScrollThm", adv_thumb),
        ("ModalBg",   modal_bg),
        ("InputWell", input_well),
    ]

    parts = [
        "#pragma once",
        "// Auto-generated by tools/gen_assets.py from genuine Blizzard D2R textures.",
        "#include <cstdint>",
        "",
        "namespace StashEmbeddedSprites {",
        "",
    ]

    total_bytes = 0
    for name, img in assets:
        hd, low = make_spa1_pair(img, frame_count=1)
        total_bytes += len(hd) + len(low)
        print(f"  {name:12s} {img.width}x{img.height} -> hd={len(hd):,} B, lowend={len(low):,} B")
        parts.append(format_cpp_array(f"k{name}Hd", hd))
        parts.append("")
        parts.append(format_cpp_array(f"k{name}Low", low))
        parts.append("")

    parts.append("} // namespace StashEmbeddedSprites\n")
    OUT_HEADER.write_text("\n".join(parts), encoding="utf-8")
    print(f"Wrote {OUT_HEADER} ({total_bytes / 1024:.1f} KiB raw sprite bytes)")


if __name__ == "__main__":
    main()
