#!/usr/bin/env python3
"""
Generate authentic 86x86 D2R-native Character Select icon buttons for Map Seed Manager:
  1. reroll_btn        - Rich D2R dark emerald enamel + hammered ivory circular reroll arrows
  2. seeds_saved_btn   - Rich D2R royal sapphire enamel + hammered warm-ivory folded map icon (saved seed active)
  3. seeds_unsaved_btn - Washed-out slate/charcoal stone + muted grey folded map icon (unsaved/random seed)

Each sprite has 4 frames (normal, hovered, pressed, disabled), exported in both HD (86x86)
and lowend (43x43) SpA1 format, and embedded as C++ byte arrays in src/embedded_bar_buttons.h.
"""

import math
import os
import random
import struct
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

OUT_DIR = os.path.dirname(os.path.abspath(__file__))
HEADER_PATH = os.path.abspath(os.path.join(OUT_DIR, "..", "src", "embedded_bar_buttons.h"))
SHOT_PATH = os.environ.get("D2R_FRAME_SHOT", "")
SCRATCH_DIR = os.environ.get("D2R_SCRATCH_DIR", OUT_DIR)

REROLL_ICON_SRC = os.path.join(OUT_DIR, "almond_reroll_src.jpg")
SEED_ICON_SRC   = os.path.join(OUT_DIR, "ripped_map_src.jpg")

# Exact native Game Settings gear button box in the 1500x843 screenshot (34x33 -> ~86x86 in 4K)
GEAR_BOX = (574, 787, 608, 820)

HD_W, HD_H = 86, 86
LE_W, LE_H = 43, 43


def clamp(v, lo=0, hi=255):
    return max(lo, min(hi, int(round(v))))


def lerp(a, b, t):
    return a + (b - a) * t


def lerp_rgb(c1, c2, t):
    t = max(0.0, min(1.0, t))
    return (
        clamp(lerp(c1[0], c2[0], t)),
        clamp(lerp(c1[1], c2[1], t)),
        clamp(lerp(c1[2], c2[2], t)),
    )


def make_value_noise(w, h, seed, grid_step):
    rng = random.Random(seed)
    gw = w // grid_step + 4
    gh = h // grid_step + 4
    grid = [[rng.uniform(-1.0, 1.0) for _ in range(gw)] for _ in range(gh)]
    out = [[0.0] * w for _ in range(h)]
    for y in range(h):
        gy = y / grid_step
        y0 = int(gy)
        ty = gy - y0
        ty = ty * ty * (3.0 - 2.0 * ty)
        row0 = grid[y0]
        row1 = grid[y0 + 1]
        out_row = out[y]
        for x in range(w):
            gx = x / grid_step
            x0 = int(gx)
            tx = gx - x0
            tx = tx * tx * (3.0 - 2.0 * tx)
            a = row0[x0] + (row0[x0 + 1] - row0[x0]) * tx
            b = row1[x0] + (row1[x0 + 1] - row1[x0]) * tx
            out_row[x] = a + (b - a) * ty
    return out


def build_button_base(shot_img, target_w, target_h, fill_top, fill_bot, rim_desat, seed):
    """
    Start from the authentic D2R gold-bezeled Gear button frame, keep its exact outer
    gold rim + dark inner groove, and paint a rich weathered D2R enamel/stone cavity.
    """
    crop = shot_img.crop(GEAR_BOX).convert("RGBA")
    frame = crop.resize((target_w, target_h), Image.Resampling.LANCZOS)

    if rim_desat < 1.0:
        # Gently desaturate & slightly dim the gold rim for the washed-out unsaved state
        rgb = frame.convert("RGB")
        rgb = ImageEnhance.Color(rgb).enhance(rim_desat)
        rgb = ImageEnhance.Brightness(rgb).enhance(0.84)
        frame = Image.merge("RGBA", (*rgb.split(), frame.split()[3]))

    rng = random.Random(seed)
    n_coarse = make_value_noise(target_w, target_h, seed=seed + 13, grid_step=max(2, target_w // 10))
    n_fine = make_value_noise(target_w, target_h, seed=seed + 37, grid_step=max(2, target_w // 24))

    # Keep outer authentic gold rim (~11.5% on each side -> ~10px on 86x86)
    pad = max(4, int(round(target_w * 0.118)))
    inner_l, inner_r = pad, target_w - pad
    inner_t, inner_b = pad, target_h - pad
    inner_w = max(1, inner_r - inner_l)
    inner_h = max(1, inner_b - inner_t)

    px = frame.load()
    for y in range(inner_t, inner_b):
        fy = (y - inner_t) / max(1, inner_h - 1)
        for x in range(inner_l, inner_r):
            fx = (x - inner_l) / max(1, inner_w - 1)
            base = lerp_rgb(fill_top, fill_bot, fy)

            # Subtle domed radial highlight + darkened inner bevel edges (matches D2R enamel cavities)
            rad = math.hypot((fx - 0.5) * 1.65, (fy - 0.42) * 1.65)
            dome = max(0.55, 1.14 - 0.34 * (rad ** 1.6))

            # Crisp 3px inner bevel recess inside the gold frame
            d_top = y - inner_t
            d_bot = (inner_b - 1) - y
            d_left = x - inner_l
            d_right = (inner_r - 1) - x
            edge_min = min(d_top, d_bot, d_left, d_right)

            bevel = 1.0
            if edge_min == 0:
                bevel = 0.42
            elif edge_min == 1:
                bevel = 0.65 if (d_top == 1 or d_left == 1) else 0.72
            elif edge_min == 2 and (d_top == 2 or d_left == 2):
                bevel = 1.16  # subtle top-left inner catch-light

            grain = n_coarse[y][x] * 10.0 + n_fine[y][x] * 5.5 + rng.gauss(0.0, 2.2)
            r = clamp(base[0] * dome * bevel + grain)
            g = clamp(base[1] * dome * bevel + grain)
            b = clamp(base[2] * dome * bevel + grain)
            px[x, y] = (r, g, b, 255)

    return frame


def apply_relief_and_shadow(glyph_mask_hi, target_w, target_h, icon_hi, icon_mid, icon_lo, state, grunge=0.0, seed=777):
    """
    Take a supersampled (4x) alpha mask of the icon, add hammered warm metallic/parchment
    gradient, optional multi-octave grunge/patina/edge-aging, top-left highlight bevel,
    bottom-right dark bevel, and crisp dark drop shadow.
    """
    sw, sh = glyph_mask_hi.size
    # Create drop shadow slightly offset down-right
    shadow = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    sh_alpha = glyph_mask_hi.point(lambda a: int(a * 0.78))
    sh_layer = Image.new("RGBA", (sw, sh), (8, 6, 4, 255))
    sh_layer.putalpha(sh_alpha)
    off = max(2, sw // 40)
    shadow.paste(sh_layer, (off, off + max(1, off // 2)), sh_layer)
    shadow = shadow.filter(ImageFilter.GaussianBlur(radius=max(1.5, sw / 54.0)))

    # Precompute blurred distance-like edge mask for darkened weathered edge patina
    edge_blur = glyph_mask_hi.filter(ImageFilter.GaussianBlur(radius=max(3.0, sw / 28.0)))
    eb_px = edge_blur.load()

    # Multi-octave grunge & hammered patina noise
    n_blotch = make_value_noise(sw, sh, seed=seed + 101, grid_step=max(4, sw // 7))
    n_med    = make_value_noise(sw, sh, seed=seed + 211, grid_step=max(3, sw // 18))
    n_grain  = make_value_noise(sw, sh, seed=seed + 307, grid_step=max(2, sw // 42))
    n_scrat  = make_value_noise(sw, sh, seed=seed + 409, grid_step=max(2, sw // 64))
    rng = random.Random(seed + 503)

    # Render weathered metallic/parchment fill inside mask
    icon_img = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    mpx = glyph_mask_hi.load()
    ipx = icon_img.load()

    st_mul = 1.0
    if state == "hovered":
        st_mul = 1.18
    elif state == "pressed":
        st_mul = 0.82
    elif state == "disabled":
        st_mul = 0.58

    y_shift = max(2, sw // 42) if state == "pressed" else 0

    for y in range(sh):
        fy = y / max(1, sh - 1)
        c_row = lerp_rgb(icon_hi, icon_mid, min(1.0, max(0.0, (fy - 0.18) * 1.45)))
        for x in range(sw):
            a = mpx[x, y]
            if a == 0:
                continue

            # Directional bevel using mask gradient
            d = max(2, sw // 86)
            a_tl = mpx[max(0, x - d), max(0, y - d)]
            a_br = mpx[min(sw - 1, x + d), min(sh - 1, y + d)]
            if a_tl < 140:
                c = lerp_rgb(c_row, icon_hi, 0.50)
            elif a_br < 140:
                c = lerp_rgb(c_row, icon_lo, 0.62)
            else:
                c = c_row

            if grunge > 0.0:
                # Darken weathered/scorched outer edges & carved inner symbol crevices
                interior = eb_px[x, y] / 255.0  # 1.0 deep inside, ~0.5 at edges
                edge_wear = max(0.0, 1.0 - interior) * 1.55
                # Mottled patina blotches + pitted grain + tiny dark grime specks
                patina_n = n_blotch[y][x] * 0.48 + n_med[y][x] * 0.34 + n_grain[y][x] * 0.22
                # Dark oxidized pits where high-freq noise dips low
                pit = -0.26 if n_scrat[y][x] < -0.45 else 0.0
                # Blend toward dark umber/lo tone in worn/patinated areas
                wear_t = max(0.0, min(0.82, (edge_wear * 0.55 - patina_n * 0.38 - pit) * grunge))
                c = lerp_rgb(c, icon_lo, wear_t)
                # Subtle bright hammered ridge specks
                if patina_n > 0.32:
                    c = lerp_rgb(c, icon_hi, min(0.45, (patina_n - 0.32) * 0.9 * grunge))
                # Fine tactile grain
                g_jitter = (n_grain[y][x] * 14.0 + rng.gauss(0.0, 4.5)) * grunge
                c = (clamp(c[0] + g_jitter), clamp(c[1] + g_jitter * 0.92), clamp(c[2] + g_jitter * 0.78))

            ipx[x, y] = (
                clamp(c[0] * st_mul),
                clamp(c[1] * st_mul),
                clamp(c[2] * st_mul),
                a,
            )

    composed_hi = Image.alpha_composite(shadow, icon_img)
    if y_shift:
        shifted = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
        shifted.paste(composed_hi, (0, y_shift), composed_hi)
        composed_hi = shifted

    return composed_hi.resize((target_w, target_h), Image.Resampling.LANCZOS)


def draw_reroll_mask(size):
    """Draw a bold, unmistakable circular 2-arrow reroll glyph at supersampled resolution."""
    m = Image.new("L", (size, size), 0)
    d = ImageDraw.Draw(m)
    cx, cy = size * 0.5, size * 0.5
    r_outer = size * 0.275
    stroke = max(4, int(round(size * 0.068)))
    bbox = [cx - r_outer, cy - r_outer, cx + r_outer, cy + r_outer]

    # Two clean thick circular arcs (top-right to bottom-right, and bottom-left to top-left)
    # PIL angles: 0 is 3 o'clock, increasing clockwise
    # Arc 1: 205 deg to 340 deg (top arc going clockwise to right)
    # Arc 2: 25 deg to 160 deg (bottom arc going clockwise to left)
    d.arc(bbox, start=202, end=338, fill=255, width=stroke)
    d.arc(bbox, start=22, end=158, fill=255, width=stroke)

    # Round the tail caps slightly
    r_mid = r_outer - stroke * 0.5
    for ang_deg in (202, 22):
        rad = math.radians(ang_deg)
        px = cx + r_mid * math.cos(rad)
        py = cy + r_mid * math.sin(rad)
        cap_r = stroke * 0.48
        d.ellipse([px - cap_r, py - cap_r, px + cap_r, py + cap_r], fill=255)

    # Two bold triangular arrowheads at the leading ends (342 deg and 162 deg)
    head_len = size * 0.135
    head_half_w = size * 0.102
    for tip_deg in (348, 168):
        rad = math.radians(tip_deg)
        # Tangent direction (clockwise)
        tx = -math.sin(rad)
        ty = math.cos(rad)
        # Outward radial direction
        rx = math.cos(rad)
        ry = math.sin(rad)

        # Base sits slightly behind the tip
        base_rad = math.radians(tip_deg - 24)
        bx = cx + r_mid * math.cos(base_rad)
        by = cy + r_mid * math.sin(base_rad)
        tip_x = bx + tx * head_len
        tip_y = by + ty * head_len

        p1 = (tip_x, tip_y)
        p2 = (bx + rx * head_half_w - tx * (head_len * 0.18), by + ry * head_half_w - ty * (head_len * 0.18))
        p3 = (bx - rx * head_half_w - tx * (head_len * 0.18), by - ry * head_half_w - ty * (head_len * 0.18))
        d.polygon([p1, p2, p3], fill=255)

    return m


def draw_old_map_mask(size):
    """
    Draw an authentic old-time medieval parchment treasure map scroll icon:
    - Unrolled antique parchment sheet with curled top & bottom scroll cylinders (with curled ends)
    - Subtle weathered tear notch on the right edge
    - Crisp negative-space old-world map markings: 4-point compass star (top-left),
      winding dotted path (bottom-left -> center -> right), and bold 'X' mark.
    """
    m = Image.new("L", (size, size), 0)
    d = ImageDraw.Draw(m)

    # Slightly tilted / organic antique scroll proportions
    # Main unrolled parchment body
    body_l = size * 0.245
    body_r = size * 0.755
    body_t = size * 0.275
    body_b = size * 0.725

    # Draw ragged, hand-torn antique parchment body with deckled edges & weathered notches
    body_poly = [
        (body_l + size * 0.014, body_t),
        (body_r - size * 0.010, body_t),
        (body_r - size * 0.020, size * 0.36),
        (body_r - size * 0.005, size * 0.41),
        (body_r - size * 0.036, size * 0.445),  # small torn V-notch on right edge
        (body_r - size * 0.010, size * 0.475),
        (body_r - size * 0.022, size * 0.56),
        (body_r - size * 0.006, size * 0.63),
        (body_r - size * 0.014, body_b),
        (body_l + size * 0.012, body_b),
        (body_l + size * 0.026, size * 0.62),
        (body_l + size * 0.004, size * 0.56),
        (body_l + size * 0.030, size * 0.525),  # subtle worn tear on left edge
        (body_l + size * 0.010, size * 0.49),
        (body_l + size * 0.022, size * 0.39),
    ]
    d.polygon(body_poly, fill=255)

    # Top & bottom curled parchment scroll rolls (extending wider than the sheet!)
    roll_h = size * 0.115
    roll_r = roll_h * 0.5
    top_y = size * 0.205
    bot_y = size * 0.680
    roll_l = size * 0.185
    roll_r_x = size * 0.815

    # Top roll cylinder with rounded curled ends + tiny weathered chips
    d.rounded_rectangle([roll_l, top_y, roll_r_x, top_y + roll_h], radius=roll_r, fill=255)
    # Bottom roll cylinder with rounded curled ends
    d.rounded_rectangle([roll_l, bot_y, roll_r_x, bot_y + roll_h], radius=roll_r, fill=255)

    # Subtle weathered nick on top & bottom scroll edges so they feel ancient, not vector-clean
    d.polygon([
        (size * 0.43, top_y - 1),
        (size * 0.46, top_y - 1),
        (size * 0.445, top_y + size * 0.024),
    ], fill=0)
    d.polygon([
        (size * 0.58, bot_y + roll_h + 1),
        (size * 0.615, bot_y + roll_h + 1),
        (size * 0.595, bot_y + roll_h - size * 0.024),
    ], fill=0)

    # Carve crisp shadow crease lines underneath the top roll and above the bottom roll
    # so the curled rolls pop in 3D from the flat parchment sheet!
    crease_w = max(3, int(round(size * 0.020)))
    d.line([(body_l + size * 0.005, top_y + roll_h + crease_w * 0.35),
            (body_r - size * 0.005, top_y + roll_h + crease_w * 0.35)], fill=0, width=crease_w)
    d.line([(body_l + size * 0.005, bot_y - crease_w * 0.35),
            (body_r - size * 0.005, bot_y - crease_w * 0.35)], fill=0, width=crease_w)

    # Carve small spiral-curl holes inside the left & right scroll cylinder ends
    hole_r = size * 0.019
    for cy_roll in (top_y + roll_r, bot_y + roll_r):
        d.ellipse([roll_l + roll_r * 0.55 - hole_r, cy_roll - hole_r,
                   roll_l + roll_r * 0.55 + hole_r, cy_roll + hole_r], fill=0)
        d.ellipse([roll_r_x - roll_r * 0.55 - hole_r, cy_roll - hole_r,
                   roll_r_x - roll_r * 0.55 + hole_r, cy_roll + hole_r], fill=0)

    # Carve a classic 4-point compass rose star in the top-left of the map
    sx, sy = size * 0.355, size * 0.415
    sr_out = size * 0.056
    sr_in = size * 0.017
    star_pts = [
        (sx, sy - sr_out),
        (sx + sr_in, sy - sr_in),
        (sx + sr_out, sy),
        (sx + sr_in, sy + sr_in),
        (sx, sy + sr_out),
        (sx - sr_in, sy + sr_in),
        (sx - sr_out, sy),
        (sx - sr_in, sy - sr_in),
    ]
    d.polygon(star_pts, fill=0)

    # Carve a winding old-world dotted trail from bottom-left curving toward the X on the right
    dot_r = size * 0.022
    trail_pts = [
        (size * 0.335, size * 0.585),
        (size * 0.425, size * 0.595),
        (size * 0.495, size * 0.530),
        (size * 0.560, size * 0.485),
    ]
    for px, py in trail_pts:
        d.ellipse([px - dot_r, py - dot_r, px + dot_r, py + dot_r], fill=0)

    # Carve a bold treasure 'X' mark on the right side of the parchment
    xc, yc = size * 0.648, size * 0.475
    xr = size * 0.062
    xw = max(4, int(round(size * 0.032)))
    d.line([(xc - xr, yc - xr), (xc + xr, yc + xr)], fill=0, width=xw)
    d.line([(xc - xr, yc + xr), (xc + xr, yc - xr)], fill=0, width=xw)

    return m


def extract_icon_from_black(src_path, target_w, target_h, fill_ratio, desat, bright, state, flood_fill=False):
    """
    Extract a Nano Banana icon rendered on a pure #000000 black background into a crisp
    anti-aliased RGBA layer with zero dark halo, fitted inside (target_w, target_h)
    with a subtle dark drop shadow and button-state lighting.
    When flood_fill=True, only exterior black pixels reachable from the border become
    transparent, preserving dark interior ink (e.g. 'X' and creases on a parchment map).
    """
    from collections import deque
    # Downscale to 256x256 first for fast & super clean alpha extraction
    src = Image.open(src_path).convert("RGB").resize((256, 256), Image.Resampling.LANCZOS)
    sw, sh = src.size
    spx = src.load()

    alpha = Image.new("L", (sw, sh), 255 if flood_fill else 0)
    apx = alpha.load()

    if flood_fill:
        visited = [[False] * sw for _ in range(sh)]
        q = deque()
        for x in range(sw):
            for y in (0, sh - 1):
                if max(spx[x, y]) <= 22 and not visited[y][x]:
                    visited[y][x] = True
                    q.append((x, y))
        for y in range(sh):
            for x in (0, sw - 1):
                if max(spx[x, y]) <= 22 and not visited[y][x]:
                    visited[y][x] = True
                    q.append((x, y))
        while q:
            cx, cy = q.popleft()
            apx[cx, cy] = 0
            for nx, ny in ((cx - 1, cy), (cx + 1, cy), (cx, cy - 1), (cx, cy + 1)):
                if 0 <= nx < sw and 0 <= ny < sh and not visited[ny][nx]:
                    lum = max(spx[nx, ny])
                    if lum <= 22:
                        visited[ny][nx] = True
                        q.append((nx, ny))
                    elif lum < 44:
                        # Soft anti-aliased edge pixel
                        apx[nx, ny] = int(round((lum - 22) / (44 - 22) * 255))
        # Slight 0.6px alpha feather on outer edge for razor-smooth compositing
        alpha = alpha.filter(ImageFilter.GaussianBlur(radius=0.6))
        apx = alpha.load()
    else:
        for y in range(sh):
            for x in range(sw):
                lum = max(spx[x, y])
                if lum <= 14:
                    apx[x, y] = 0
                elif lum >= 42:
                    apx[x, y] = 255
                else:
                    apx[x, y] = int(round((lum - 14) / (42 - 14) * 255))

    min_x, min_y, max_x, max_y = sw, sh, 0, 0
    for y in range(sh):
        for x in range(sw):
            if apx[x, y] > 24:
                if x < min_x: min_x = x
                if x > max_x: max_x = x
                if y < min_y: min_y = y
                if y > max_y: max_y = y

    pad = 2
    min_x = max(0, min_x - pad)
    min_y = max(0, min_y - pad)
    max_x = min(sw - 1, max_x + pad)
    max_y = min(sh - 1, max_y + pad)

    rgba = Image.merge("RGBA", (*src.split(), alpha)).crop((min_x, min_y, max_x + 1, max_y + 1))

    # Apply desaturation / brightness for OFF / Unsaved states & button interaction states
    st_mul = bright
    if state == "hovered":
        st_mul *= 1.18
    elif state == "pressed":
        st_mul *= 0.80
    elif state == "disabled":
        st_mul *= 0.58
        desat *= 0.35

    rgb_adj = rgba.convert("RGB")
    if desat != 1.0:
        rgb_adj = ImageEnhance.Color(rgb_adj).enhance(desat)
    if st_mul != 1.0:
        rgb_adj = ImageEnhance.Brightness(rgb_adj).enhance(st_mul)
    # Slight contrast boost so small 34px icons stay razor crisp
    rgb_adj = ImageEnhance.Contrast(rgb_adj).enhance(1.10)
    rgba = Image.merge("RGBA", (*rgb_adj.split(), rgba.split()[3]))

    # Fit proportionally inside target button inner cavity
    max_dim = int(round(min(target_w, target_h) * fill_ratio))
    cw, ch = rgba.size
    scale = max_dim / max(cw, ch)
    nw = max(1, int(round(cw * scale)))
    nh = max(1, int(round(ch * scale)))
    resized = rgba.resize((nw, nh), Image.Resampling.LANCZOS)

    # Compose onto full button canvas with crisp drop shadow
    layer = Image.new("RGBA", (target_w, target_h), (0, 0, 0, 0))
    ox = (target_w - nw) // 2
    oy = (target_h - nh) // 2 + (1 if state == "pressed" else 0)

    sh_alpha = resized.split()[3].point(lambda v: int(v * 0.78))
    sh_img = Image.new("RGBA", (nw, nh), (6, 4, 3, 255))
    sh_img.putalpha(sh_alpha)
    sh_canvas = Image.new("RGBA", (target_w, target_h), (0, 0, 0, 0))
    sh_off = max(1, target_w // 40)
    sh_canvas.paste(sh_img, (ox + sh_off, oy + sh_off), sh_img)
    sh_canvas = sh_canvas.filter(ImageFilter.GaussianBlur(radius=max(0.8, target_w / 56.0)))

    layer = Image.alpha_composite(layer, sh_canvas)
    icon_canvas = Image.new("RGBA", (target_w, target_h), (0, 0, 0, 0))
    icon_canvas.paste(resized, (ox, oy), resized)
    return Image.alpha_composite(layer, icon_canvas)


def make_sprite_strip(shot_img, frame_w, frame_h, cfg):
    base = build_button_base(
        shot_img,
        frame_w,
        frame_h,
        cfg["fill_top"],
        cfg["fill_bot"],
        cfg["rim_desat"],
        cfg["seed"],
    )

    states = ["normal", "hovered", "pressed", "disabled"]
    strip = Image.new("RGBA", (frame_w * len(states), frame_h), (0, 0, 0, 0))

    for i, st in enumerate(states):
        frame = base.copy()
        if st == "hovered":
            frame = ImageEnhance.Brightness(frame).enhance(1.22)
        elif st == "pressed":
            frame = ImageEnhance.Brightness(frame).enhance(0.76)
        elif st == "disabled":
            rgb = frame.convert("RGB")
            rgb = ImageEnhance.Color(rgb).enhance(0.25)
            rgb = ImageEnhance.Brightness(rgb).enhance(0.62)
            frame = Image.merge("RGBA", (*rgb.split(), frame.split()[3]))

        icon = extract_icon_from_black(
            cfg["icon_src"],
            frame_w,
            frame_h,
            cfg["fill_ratio"],
            cfg["icon_desat"],
            cfg["icon_bright"],
            st,
            flood_fill=cfg.get("flood_fill", False),
        )
        composed = Image.alpha_composite(frame, icon)
        strip.paste(composed, (i * frame_w, 0))

    return strip


def write_d2r_sprite(path, strip_img, frame_count):
    w, h = strip_img.size
    frame_w = w // frame_count
    rgba = strip_img.convert("RGBA").tobytes()
    header = struct.pack(
        "<4sHHIIIIIIII",
        b"SpA1",
        31,          # RGBA8888 uncompressed
        frame_w,
        w,
        h,
        0,
        frame_count,
        0,
        0,
        0,
        0,
    )
    with open(path, "wb") as f:
        f.write(header)
        f.write(rgba)
    return header + rgba


def emit_cpp_header(arrays, path):
    with open(path, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("#include <cstdint>\n\n")
        f.write("namespace BarButtonSprites {\n\n")
        for var_name, data in arrays:
            f.write(f"static constexpr uint8_t {var_name}[{len(data)}] = {{\n")
            for i in range(0, len(data), 16):
                chunk = data[i : i + 16]
                hex_str = ", ".join(f"0x{b:02X}" for b in chunk)
                f.write(f"\t{hex_str},\n")
            f.write("};\n\n")
        f.write("} // namespace BarButtonSprites\n")


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    os.makedirs(SCRATCH_DIR, exist_ok=True)
    shot = Image.open(SHOT_PATH).convert("RGBA")

    configs = [
        {
            "name": "reroll_btn",
            "cpp_hi": "kRerollHi",
            "cpp_lo": "kRerollLo",
            "icon_src": REROLL_ICON_SRC,
            "fill_ratio": 0.68,
            "icon_desat": 1.05,
            "icon_bright": 1.08,
            # Deep weathered D2R emerald/forest green enamel (ON: Generate new map layouts enabled)
            "fill_top": (34, 118, 52),
            "fill_bot": (16, 66, 28),
            "rim_desat": 1.0,
            "seed": 1001,
        },
        {
            "name": "reroll_off_btn",
            "cpp_hi": "kRerollOffHi",
            "cpp_lo": "kRerollOffLo",
            "icon_src": REROLL_ICON_SRC,
            "fill_ratio": 0.68,
            "icon_desat": 0.12,
            "icon_bright": 0.72,
            # Washed-out dark slate/charcoal stone (OFF: keep current map layout)
            "fill_top": (64, 64, 66),
            "fill_bot": (36, 36, 38),
            "rim_desat": 0.45,
            "seed": 1002,
        },
        {
            "name": "seeds_saved_btn",
            "cpp_hi": "kSeedsSavedHi",
            "cpp_lo": "kSeedsSavedLo",
            "icon_src": SEED_ICON_SRC,
            "fill_ratio": 0.56,
            "flood_fill": True,
            "icon_desat": 1.05,
            "icon_bright": 1.08,
            # Rich weathered D2R royal sapphire/cobalt enamel (active saved seed)
            "fill_top": (36, 98, 168),
            "fill_bot": (16, 48, 96),
            "rim_desat": 1.0,
            "seed": 2002,
        },
        {
            "name": "seeds_unsaved_btn",
            "cpp_hi": "kSeedsUnsavedHi",
            "cpp_lo": "kSeedsUnsavedLo",
            "icon_src": SEED_ICON_SRC,
            "fill_ratio": 0.56,
            "flood_fill": True,
            "icon_desat": 0.12,
            "icon_bright": 0.76,
            # Washed-out dark slate/charcoal stone (unsaved random seed)
            "fill_top": (64, 64, 66),
            "fill_bot": (36, 36, 38),
            "rim_desat": 0.45,
            "seed": 3003,
        },
    ]

    cpp_arrays = []
    hd_normal_frames = {}

    for cfg in configs:
        hd_strip = make_sprite_strip(shot, HD_W, HD_H, cfg)
        le_strip = make_sprite_strip(shot, LE_W, LE_H, cfg)

        hd_bytes = write_d2r_sprite(os.path.join(OUT_DIR, f"{cfg['name']}.sprite"), hd_strip, 4)
        le_bytes = write_d2r_sprite(os.path.join(OUT_DIR, f"{cfg['name']}.lowend.sprite"), le_strip, 4)

        cpp_arrays.append((cfg["cpp_hi"], hd_bytes))
        cpp_arrays.append((cfg["cpp_lo"], le_bytes))

        hd_strip.save(os.path.join(SCRATCH_DIR, f"{cfg['name']}_strip.png"))
        hd_normal_frames[cfg["name"]] = hd_strip.crop((0, 0, HD_W, HD_H))

    emit_cpp_header(cpp_arrays, HEADER_PATH)

    # Build a crisp in-context mockup over the user's screenshot (Saved on top, Unsaved on bottom)
    # In the 1500x843 screenshot: 1px = 2.56 4K units.
    # Our buttons at 4K:
    #   Reroll: x = -297.. -211 (screen x = (1920-297)/2.56 = 634), y = -144 (screen y = (2160-144)/2.562 = 787)
    #   Seeds:  x = -193.. -107 (screen x = (1920-193)/2.56 = 675), y = -144 (screen y = 787)
    btn_px = 34  # 86 / 2.56 = 33.6
    reroll_sm = hd_normal_frames["reroll_btn"].resize((btn_px, btn_px), Image.Resampling.LANCZOS)
    saved_sm = hd_normal_frames["seeds_saved_btn"].resize((btn_px, btn_px), Image.Resampling.LANCZOS)
    unsaved_sm = hd_normal_frames["seeds_unsaved_btn"].resize((btn_px, btn_px), Image.Resampling.LANCZOS)

    base_crop = shot.crop((470, 725, 1030, 840))
    # Coordinates relative to (470, 725)
    rx, ry = 634 - 470, 787 - 725
    mx, my = 675 - 470, 787 - 725

    mock_saved = base_crop.copy()
    mock_saved.paste(reroll_sm, (rx, ry), reroll_sm)
    mock_saved.paste(saved_sm, (mx, my), saved_sm)

    mock_unsaved = base_crop.copy()
    mock_unsaved.paste(reroll_sm, (rx, ry), reroll_sm)
    mock_unsaved.paste(unsaved_sm, (mx, my), unsaved_sm)

    # Stack 2x zoomed for crystal-clear inspection
    w2, h2 = base_crop.width, base_crop.height
    preview = Image.new("RGBA", (w2, h2 * 2 + 8), (15, 15, 15, 255))
    preview.paste(mock_saved, (0, 0))
    preview.paste(mock_unsaved, (0, h2 + 8))
    preview.save(os.path.join(SCRATCH_DIR, "bar_buttons_mockup.png"))
    print("Generated bar button sprites, C++ header, and in-context mockup!")


if __name__ == "__main__":
    main()
