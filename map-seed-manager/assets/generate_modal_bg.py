#!/usr/bin/env python3
"""
Generate a crisp, natural, non-repeating taller native-style Modal_No_Title_BG sprite
from the clean stone bevel & texture in uploaded_media_1796580142478.jpg.
Pure Pillow (zero external dependencies):
- Randomly stamped, randomly flipped/rotated feathered stone patches from the real
  Blizzard texture + organic multi-octave shading & natural inner border vignette.
- Smoothly feathered corner ornaments with zero sharp rectangular cutoff edges.
- Soft native RGBA outer drop shadow.
"""
import math
import os
import random
import struct
from PIL import Image, ImageChops, ImageEnhance, ImageFilter

SRC = "/home/juni/.gemini/antigravity-cli/brain/b521dd8d-909a-4052-a78c-038994aec0ff/.user_uploaded/uploaded_media_1796580142478.jpg"
OUT_DIR = "/home/juni/d2r_mod_manager/map-seed-manager/assets"
HEADER_PATH = "/home/juni/d2r_mod_manager/map-seed-manager/src/embedded_modal_bg.h"

LEFT_X = 15
TOP_Y = 71
BORDER_X = 30
BORDER_Y = 31
CORNER_W = 73
CORNER_H = 61
BAND_Y0, BAND_Y1 = 335, 425

FRAME_W = 1200
FRAME_H = 610
SHADOW = 10


def write_spa1(img: Image.Image, path: str):
    rgba = img.convert("RGBA")
    w, h = rgba.size
    raw = rgba.tobytes()
    header = struct.pack(
        "<4sHHIIIIIIII",
        b"SpA1",
        31,
        w,
        w,
        h,
        0,
        1,
        0,
        0,
        0,
        0,
    )
    with open(path, "wb") as f:
        f.write(header)
        f.write(raw)


def make_radial_mask(size: int) -> Image.Image:
    m = Image.new("L", (size, size), 0)
    px = m.load()
    half = (size - 1) / 2.0
    for y in range(size):
        ny = (y - half) / half
        for x in range(size):
            nx = (x - half) / half
            r = min(1.0, math.hypot(nx, ny))
            v = (0.5 * (1.0 + math.cos(math.pi * r))) ** 1.5
            px[x, y] = int(v * 225)
    return m


def make_smooth_noise(w: int, h: int, cell: int, rng: random.Random) -> Image.Image:
    gw = max(3, w // cell + 2)
    gh = max(3, h // cell + 2)
    g = Image.new("L", (gw, gh))
    g.putdata([rng.randint(0, 255) for _ in range(gw * gh)])
    return g.resize((w, h), Image.BICUBIC)


def synthesize_organic_stone(stone_src: Image.Image, out_w: int, out_h: int) -> Image.Image:
    rng = random.Random(42077)
    src_rgb = stone_src.convert("RGB")
    sw, sh = src_rgb.size

    # Start with a clean base fill matching the median stone color (~21, 21, 23)
    canvas = Image.new("RGB", (out_w, out_h), (20, 20, 22))

    # Pre-build feathered radial masks
    patch_sizes = [72, 82, 88]
    masks = {ps: make_radial_mask(ps) for ps in patch_sizes}

    # Two passes of stratified jittered random patches with random flips/rotations
    for step in (44, 38):
        for gy in range(-step, out_h + step, step):
            for gx in range(-step, out_w + step, step):
                ps = rng.choice(patch_sizes)
                sx = rng.randint(55, sw - ps - 55)
                sy = rng.randint(0, sh - ps)
                patch = src_rgb.crop((sx, sy, sx + ps, sy + ps))

                # Random dihedral transform so no feature ever repeats in the same orientation
                if rng.random() < 0.5:
                    patch = patch.transpose(Image.FLIP_LEFT_RIGHT)
                if rng.random() < 0.5:
                    patch = patch.transpose(Image.FLIP_TOP_BOTTOM)
                rot = rng.choice((0, 90, 180, 270))
                if rot == 90:
                    patch = patch.transpose(Image.ROTATE_90)
                elif rot == 180:
                    patch = patch.transpose(Image.ROTATE_180)
                elif rot == 270:
                    patch = patch.transpose(Image.ROTATE_270)

                # Slight natural brightness variation
                patch = ImageEnhance.Brightness(patch).enhance(rng.uniform(0.92, 1.08))

                dx = gx + rng.randint(-18, 18) - ps // 2
                dy = gy + rng.randint(-18, 18) - ps // 2
                canvas.paste(patch, (dx, dy), masks[ps])

    # Subtle multi-octave mottled shading + natural Blizzard inner-border vignette
    n_large = make_smooth_noise(out_w, out_h, 115, rng).load()
    n_med = make_smooth_noise(out_w, out_h, 44, rng).load()

    cpx = canvas.load()
    inv_w = 1.0 / (out_w * 0.5)
    inv_h = 1.0 / (out_h * 0.5)
    for y in range(out_h):
        d_top = y
        d_bot = out_h - 1 - y
        dv = d_top if d_top < d_bot else d_bot
        ny = (y - out_h * 0.5) * inv_h
        ny2 = ny * ny
        for x in range(out_w):
            d_left = x
            d_right = out_w - 1 - x
            dh = d_left if d_left < d_right else d_right
            ed = dv if dv < dh else dh
            if ed < 52:
                vig_edge = 0.50 + 0.50 * ((ed / 52.0) ** 0.65)
            else:
                vig_edge = 1.0

            nx = (x - out_w * 0.5) * inv_w
            rad = math.sqrt(nx * nx + ny2) * 0.7071
            vig_rad = 1.0 - 0.15 * (rad * rad)

            mottle = 1.0 + 0.085 * ((n_large[x, y] / 127.5) - 1.0) + 0.045 * ((n_med[x, y] / 127.5) - 1.0)
            scale = vig_edge * vig_rad * mottle
            r, g, b = cpx[x, y]
            grain = rng.randint(-1, 1)
            nr = max(0, min(255, int(r * scale) + grain))
            ng = max(0, min(255, int(g * scale) + grain))
            nb = max(0, min(255, int(b * scale) + grain))
            cpx[x, y] = (nr, ng, nb)

    return canvas.convert("RGBA")


def build_feathered_corner_mask(w: int, h: int, border_x: int, border_y: int) -> Image.Image:
    """
    Smooth alpha mask for the top-left corner ornament (73 x 61):
    - Outer border bevel (x < border_x or y < border_y): 100% opaque.
    - Ornate diagonal corner crest inside the frame: 100% opaque, then feathered smoothly
      into the dark stone interior so there is ZERO sharp rectangular cutoff edge.
    """
    m = Image.new("L", (w, h), 0)
    px = m.load()
    for y in range(h):
        for x in range(w):
            if x < border_x or y < border_y:
                px[x, y] = 255
            else:
                ix = x - (border_x - 1)
                iy = y - (border_y - 1)
                diag = ix + iy
                crest = max(0.0, min(1.0, (46.0 - diag) / 18.0))
                fade_x = max(0.0, min(1.0, (w - 1 - x) / 14.0))
                fade_y = max(0.0, min(1.0, (h - 1 - y) / 14.0))
                px[x, y] = int(crest * fade_x * fade_y * 255.0)

    m_blur = m.filter(ImageFilter.GaussianBlur(radius=1.6))
    bpx = m_blur.load()
    for y in range(h):
        for x in range(w):
            if x < border_x or y < border_y:
                bpx[x, y] = 255
    return m_blur


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    src = Image.open(SRC).convert("RGBA")

    left_border = src.crop((LEFT_X, BAND_Y0, LEFT_X + BORDER_X, BAND_Y1))
    left_border_flip = left_border.transpose(Image.FLIP_TOP_BOTTOM)
    right_border = left_border.transpose(Image.FLIP_LEFT_RIGHT)
    right_border_flip = left_border_flip.transpose(Image.FLIP_LEFT_RIGHT)

    top_mid_src = src.crop((LEFT_X + CORNER_W, TOP_Y, LEFT_X + CORNER_W + (FRAME_W - 2 * CORNER_W), TOP_Y + BORDER_Y))
    bot_mid_src = top_mid_src.transpose(Image.FLIP_TOP_BOTTOM)

    tl_corner = src.crop((LEFT_X, TOP_Y, LEFT_X + CORNER_W, TOP_Y + CORNER_H))
    tr_corner = tl_corner.transpose(Image.FLIP_LEFT_RIGHT)
    bl_corner = tl_corner.transpose(Image.FLIP_TOP_BOTTOM)
    br_corner = tr_corner.transpose(Image.FLIP_TOP_BOTTOM)

    tl_mask = build_feathered_corner_mask(CORNER_W, CORNER_H, BORDER_X, BORDER_Y)
    tr_mask = tl_mask.transpose(Image.FLIP_LEFT_RIGHT)
    bl_mask = tl_mask.transpose(Image.FLIP_TOP_BOTTOM)
    br_mask = tr_mask.transpose(Image.FLIP_TOP_BOTTOM)

    # Synthesize completely organic, non-repeating dark stone interior
    stone_w = FRAME_W - 2 * BORDER_X
    stone_h = FRAME_H - 2 * BORDER_Y
    stone_src = src.crop((LEFT_X + BORDER_X, BAND_Y0, LEFT_X + BORDER_X + stone_w, BAND_Y1))
    organic_stone = synthesize_organic_stone(stone_src, stone_w, stone_h)

    frame = Image.new("RGBA", (FRAME_W, FRAME_H), (12, 12, 14, 255))
    frame.paste(organic_stone, (BORDER_X, BORDER_Y))

    # Left & right vertical stone borders
    bh = left_border.size[1]
    y = BORDER_Y
    idx = 0
    while y < FRAME_H - BORDER_Y:
        lb = left_border if (idx % 2 == 0) else left_border_flip
        rb = right_border if (idx % 2 == 0) else right_border_flip
        remain = (FRAME_H - BORDER_Y) - y
        if remain < bh:
            frame.paste(lb.crop((0, 0, BORDER_X, remain)), (0, y))
            frame.paste(rb.crop((0, 0, BORDER_X, remain)), (FRAME_W - BORDER_X, y))
        else:
            frame.paste(lb, (0, y))
            frame.paste(rb, (FRAME_W - BORDER_X, y))
        y += bh
        idx += 1

    # Top & bottom horizontal stone borders
    frame.paste(top_mid_src, (CORNER_W, 0))
    frame.paste(bot_mid_src, (CORNER_W, FRAME_H - BORDER_Y))

    # Alpha-composite all 4 smoothly feathered corner ornaments
    frame.paste(tl_corner, (0, 0), tl_mask)
    frame.paste(tr_corner, (FRAME_W - CORNER_W, 0), tr_mask)
    frame.paste(bl_corner, (0, FRAME_H - CORNER_H), bl_mask)
    frame.paste(br_corner, (FRAME_W - CORNER_W, FRAME_H - CORNER_H), br_mask)

    # Soft native RGBA outer drop shadow
    total_w = FRAME_W + 2 * SHADOW
    total_h = FRAME_H + 2 * SHADOW
    out = Image.new("RGBA", (total_w, total_h), (0, 0, 0, 0))
    opx = out.load()
    for py in range(total_h):
        for px in range(total_w):
            dx = 0
            if px < SHADOW:
                dx = SHADOW - px
            elif px >= SHADOW + FRAME_W:
                dx = px - (SHADOW + FRAME_W - 1)
            dy = 0
            if py < SHADOW:
                dy = SHADOW - py
            elif py >= SHADOW + FRAME_H:
                dy = py - (SHADOW + FRAME_H - 1)
            if dx > 0 or dy > 0:
                dist = math.hypot(dx, dy)
                if dist <= SHADOW:
                    alpha = int(175 * ((1.0 - dist / SHADOW) ** 1.8))
                    opx[px, py] = (0, 0, 0, alpha)

    out.paste(frame, (SHADOW, SHADOW))

    # Crisp 1px dark outer bevel rim
    for x in range(SHADOW, SHADOW + FRAME_W):
        for y_edge in (SHADOW, SHADOW + FRAME_H - 1):
            r, g, b, _ = opx[x, y_edge]
            opx[x, y_edge] = (int(r * 0.45), int(g * 0.45), int(b * 0.45), 255)
    for y in range(SHADOW, SHADOW + FRAME_H):
        for x_edge in (SHADOW, SHADOW + FRAME_W - 1):
            r, g, b, _ = opx[x_edge, y]
            opx[x_edge, y] = (int(r * 0.45), int(g * 0.45), int(b * 0.45), 255)

    preview_path = os.path.join(OUT_DIR, "modal_tall_bg.png")
    out.save(preview_path)

    hi_path = os.path.join(OUT_DIR, "modal_tall_bg.sprite")
    lo_path = os.path.join(OUT_DIR, "modal_tall_bg.lowend.sprite")
    write_spa1(out, hi_path)
    out_lo = out.resize((total_w // 2, total_h // 2), Image.LANCZOS)
    write_spa1(out_lo, lo_path)

    with open(hi_path, "rb") as f:
        hi_bytes = f.read()
    with open(lo_path, "rb") as f:
        lo_bytes = f.read()

    def fmt_arr(name: str, data: bytes) -> str:
        lines = [f"inline constexpr unsigned char {name}[] = {{"]
        for i in range(0, len(data), 16):
            chunk = ", ".join(f"0x{b:02x}" for b in data[i:i + 16])
            lines.append(f"  {chunk},")
        lines.append("};")
        return "\n".join(lines)

    with open(HEADER_PATH, "w") as f:
        f.write("#pragma once\n\nnamespace ModalBgSprites {\n\n")
        f.write(fmt_arr("kModalBgHi", hi_bytes) + "\n\n")
        f.write(fmt_arr("kModalBgLo", lo_bytes) + "\n\n")
        f.write("} // namespace ModalBgSprites\n")

    print(f"Generated {preview_path} ({total_w}x{total_h}), hi={len(hi_bytes)}B, lo={len(lo_bytes)}B")


if __name__ == "__main__":
    main()
