#!/usr/bin/env python3
"""Generate authentic D2R HUD button .sprite files using native D2R button frames + hammered Eye icon."""

import math
import os
import random
import struct
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

CLEAN_SHOT = "/home/juni/.gemini/antigravity-cli/brain/b521dd8d-909a-4052-a78c-038994aec0ff/.user_uploaded/uploaded_media_1796539924699.png"


def lerp(a, b, t):
    return a + (b - a) * t


def lerp_rgb(c1, c2, t):
    t = max(0.0, min(1.0, t))
    return (
        int(round(lerp(c1[0], c2[0], t))),
        int(round(lerp(c1[1], c2[1], t))),
        int(round(lerp(c1[2], c2[2], t))),
    )


def scale_rgb(c, factor):
    return tuple(max(0, min(255, int(round(v * factor)))) for v in c)


def add_rgb(c, delta):
    return tuple(max(0, min(255, int(round(v + delta)))) for v in c)


def make_value_noise(w, h, seed, grid_step):
    rng = random.Random(seed)
    gw = w // grid_step + 3
    gh = h // grid_step + 3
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


def extract_clean_native_frame(shot_img, box, target_w, target_h, seed):
    """
    Crop a real D2R button from the HUD screenshot, preserve its exact outer
    weathered gold rim + dark groove + inner forged-iron bevel, and fill the
    center icon area with authentic dark weathered iron sampled from the button's
    own empty interior corners.
    """
    crop = shot_img.crop(box).convert("RGBA")
    cw, ch = crop.size  # 44x43

    # Sample the real weathered dark-iron background pixels from the top-left & bottom-right
    # empty corners of the Sword button (inside the inner bevel, away from the diagonal sword).
    px = crop.load()
    samples = []
    for y in range(9, 17):
        for x in range(9, 18):
            r, g, b, _ = px[x, y]
            if r < 70 and g < 70 and b < 70:
                samples.append((r, g, b))
    for y in range(26, 34):
        for x in range(26, 35):
            r, g, b, _ = px[x, y]
            if r < 70 and g < 70 and b < 70:
                samples.append((r, g, b))
    if not samples:
        samples = [(38, 37, 36), (44, 43, 42), (32, 31, 30)]

    avg_r = sum(c[0] for c in samples) / len(samples)
    avg_g = sum(c[1] for c in samples) / len(samples)
    avg_b = sum(c[2] for c in samples) / len(samples)

    # Upscale the authentic frame to target size first so inner bevel stays razor sharp
    frame = crop.resize((target_w, target_h), Image.Resampling.LANCZOS)

    # Build a weathered iron interior patch matching the exact native color & stone grain
    rng = random.Random(seed)
    n_coarse = make_value_noise(target_w, target_h, seed=seed + 11, grid_step=7)
    n_fine = make_value_noise(target_w, target_h, seed=seed + 29, grid_step=3)

    # Inner cavity mask: keep outer ~11px (authentic gold rim + groove + inner iron bevel)
    pad_l = int(round(target_w * 0.175))
    pad_r = int(round(target_w * 0.175))
    pad_t = int(round(target_h * 0.175))
    pad_b = int(round(target_h * 0.185))

    fpx = frame.load()
    for y in range(pad_t, target_h - pad_b):
        fy = (y - pad_t) / max(1, (target_h - pad_b - pad_t - 1))
        for x in range(pad_l, target_w - pad_r):
            fx = (x - pad_l) / max(1, (target_w - pad_r - pad_l - 1))
            # Subtle top-to-bottom lighting & radial vignette matching real D2R cavity
            rad = min(1.0, math.hypot((fx - 0.5) * 1.8, (fy - 0.5) * 1.8))
            shade = 1.12 - 0.22 * fy - 0.16 * rad
            patina = n_coarse[y][x] * 7.5 + n_fine[y][x] * 5.0 + rng.gauss(0.0, 3.8)
            r = max(0, min(255, int(round(avg_r * shade + patina))))
            g = max(0, min(255, int(round(avg_g * shade + patina))))
            b = max(0, min(255, int(round(avg_b * shade + patina))))
            # Soft 2px blend at the boundary into the native inner bevel
            edge_d = min(x - pad_l, (target_w - pad_r - 1) - x, y - pad_t, (target_h - pad_b - 1) - y)
            if edge_d < 2:
                t = (edge_d + 1) / 3.0
                or_, og, ob, oa = fpx[x, y]
                r = int(round(lerp(or_, r, t)))
                g = int(round(lerp(og, g, t)))
                b = int(round(lerp(ob, b, t)))
            fpx[x, y] = (r, g, b, 255)

    return frame


def render_eye_overlay(width, height, palette, state="normal"):
    """Render a 4x supersampled hammered/embossed D2R gold Eye icon with drop shadow."""
    ss = 4
    W = width * ss
    H = height * ss
    S = min(W, H)

    brightness = {
        "normal": 1.0,
        "hovered": 1.16,
        "pressed": 0.85,
        "disabled": 0.65,
    }[state]

    eye_mask = Image.new("L", (W, H), 0)
    md = ImageDraw.Draw(eye_mask)

    cx = W * 0.5
    cy = H * 0.5
    if state == "pressed":
        cx += ss * 0.8
        cy += ss * 1.2

    rx = W * 0.295
    ry = H * 0.195
    stroke = S * 0.054

    def almond_points(half_w, half_h, steps=96):
        pts = []
        for i in range(steps + 1):
            t = -1.0 + 2.0 * (i / steps)
            x = cx + t * half_w
            arch = (max(0.0, 1.0 - t * t)) ** 0.82
            y = cy - half_h * arch
            pts.append((x, y))
        for i in range(steps + 1):
            t = 1.0 - 2.0 * (i / steps)
            x = cx + t * half_w
            arch = (max(0.0, 1.0 - t * t)) ** 0.82
            y = cy + half_h * arch
            pts.append((x, y))
        return pts

    if palette["open_pupil"]:
        # Open Eye: almond outline + iris ring + bright pupil
        md.polygon(almond_points(rx, ry), fill=255)
        md.polygon(almond_points(rx - stroke * 1.38, ry - stroke * 0.92), fill=0)

        iris_r = S * 0.118
        md.ellipse([cx - iris_r, cy - iris_r, cx + iris_r, cy + iris_r], fill=255)
        ring_r = S * 0.072
        pupil_r = S * 0.044
        md.ellipse([cx - ring_r, cy - ring_r, cx + ring_r, cy + ring_r], fill=0)
        md.ellipse([cx - pupil_r, cy - pupil_r, cx + pupil_r, cy + pupil_r], fill=255)
    else:
        # Closed Eye: graceful downward-curving shut eyelid + subtle downward eyelashes
        lid_cy = cy - H * 0.03
        lid_dip = H * 0.145
        lid_rx = rx * 0.98
        lid_thick = stroke * 1.15
        steps = 96

        # Build thick curved eyelid ribbon (upper curve -> lower curve)
        upper_pts = []
        lower_pts = []
        for i in range(steps + 1):
            t = -1.0 + 2.0 * (i / steps)
            x = cx + t * lid_rx
            arch = (max(0.0, 1.0 - t * t)) ** 0.85
            y_mid = lid_cy + lid_dip * arch
            # Slightly thicker in the center, tapering cleanly at the corners
            half_t = lid_thick * (0.42 + 0.58 * arch)
            upper_pts.append((x, y_mid - half_t * 0.65))
            lower_pts.append((x, y_mid + half_t * 0.85))
        md.polygon(upper_pts + list(reversed(lower_pts)), fill=255)

        # 5 sculpted downward eyelashes along the closed eyelid
        lash_w = stroke * 0.68
        for t_pos, lash_len_scale, tilt in [
            (-0.62, 0.72, -0.45),
            (-0.32, 0.92, -0.22),
            (0.00, 1.05, 0.00),
            (0.32, 0.92, 0.22),
            (0.62, 0.72, 0.45),
        ]:
            arch = (max(0.0, 1.0 - t_pos * t_pos)) ** 0.85
            bx = cx + t_pos * lid_rx
            by = lid_cy + lid_dip * arch + lid_thick * 0.25
            llen = H * 0.125 * lash_len_scale
            ex = bx + llen * tilt
            ey = by + llen
            # Tapered lash polygon (wider at base, slightly narrower at tip)
            dx = ex - bx
            dy = ey - by
            mag = max(1e-5, math.hypot(dx, dy))
            nx, ny = -dy / mag, dx / mag
            bw = lash_w * 0.58
            tw = lash_w * 0.34
            md.polygon(
                [
                    (bx - nx * bw, by - ny * bw),
                    (bx + nx * bw, by + ny * bw),
                    (ex + nx * tw, ey + ny * tw),
                    (ex - nx * tw, ey - ny * tw),
                ],
                fill=255,
            )

    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))

    # Deep dark drop shadow matching Compass / Pentagram / Sword
    shadow_alpha = eye_mask.filter(ImageFilter.GaussianBlur(radius=ss * 1.5))
    shadow_offset = Image.new("L", (W, H), 0)
    shadow_offset.paste(shadow_alpha, (int(ss * 1.3), int(ss * 2.1)))
    shadow_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    shadow_layer.paste(Image.new("RGBA", (W, H), (6, 5, 4, 240)), (0, 0), shadow_offset)
    layer = Image.alpha_composite(layer, shadow_layer)

    # Hammered gold 3D emboss
    n_coarse = make_value_noise(W, H, seed=313, grid_step=ss * 4)
    n_med = make_value_noise(W, H, seed=419, grid_step=ss * 2)
    height_map = eye_mask.filter(ImageFilter.GaussianBlur(radius=ss * 1.3))
    hpx = height_map.load()
    mpx = eye_mask.load()

    icon_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ipx = icon_layer.load()

    icon_hi = scale_rgb(palette["icon_hi"], brightness)
    icon_mid = scale_rgb(palette["icon_mid"], brightness)
    icon_lo = scale_rgb(palette["icon_lo"], brightness)

    y_min = int(cy - ry)
    y_max = int(cy + ry)
    y_span = max(1, y_max - y_min)
    step = ss

    for y in range(H):
        nc_row = n_coarse[y]
        nm_row = n_med[y]
        for x in range(W):
            a = mpx[x, y]
            if a == 0:
                continue
            vt = max(0.0, min(1.0, (y - y_min) / y_span))
            relief = hpx[x, y] / 255.0
            gx = (hpx[min(W - 1, x + step), y] - hpx[max(0, x - step), y]) / 255.0
            gy = (hpx[x, min(H - 1, y + step)] - hpx[x, max(0, y - step)]) / 255.0
            bevel = max(-1.0, min(1.0, (-gx * 0.7 - gy * 0.9) * 1.8))

            if vt < 0.42:
                base = lerp_rgb(icon_hi, icon_mid, vt / 0.42)
            else:
                base = lerp_rgb(icon_mid, icon_lo, (vt - 0.42) / 0.58)
            c = lerp_rgb(icon_lo, base, 0.25 + 0.75 * relief)

            patina = nc_row[x] * 0.5 + nm_row[x] * 0.5
            c = add_rgb(c, bevel * 40.0 + patina * 24.0)
            ipx[x, y] = (*c, a)

    layer = Image.alpha_composite(layer, icon_layer)
    return layer.resize((width, height), Image.Resampling.LANCZOS)


def make_sprite_strip(shot_img, native_box, frame_w, frame_h, palette, seed):
    base_frame = extract_clean_native_frame(shot_img, native_box, frame_w, frame_h, seed)
    states = ["normal", "hovered", "pressed", "disabled"]
    strip = Image.new("RGBA", (frame_w * len(states), frame_h), (0, 0, 0, 0))

    for i, st in enumerate(states):
        frame = base_frame.copy()
        if st == "hovered":
            frame = ImageEnhance.Brightness(frame).enhance(1.18)
        elif st == "pressed":
            frame = ImageEnhance.Brightness(frame).enhance(0.80)
        elif st == "disabled":
            frame = ImageEnhance.Brightness(frame).enhance(0.65)

        eye = render_eye_overlay(frame_w, frame_h, palette, st)
        composed = Image.alpha_composite(frame, eye)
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
    assert len(header) == 40
    with open(path, "wb") as f:
        f.write(header)
        f.write(rgba)


PALETTE_ON = {
    "icon_hi": (255, 236, 166),
    "icon_mid": (218, 178, 96),
    "icon_lo": (98, 70, 30),
    "open_pupil": True,
}

PALETTE_OFF = {
    "icon_hi": (146, 132, 94),
    "icon_mid": (106, 94, 66),
    "icon_lo": (48, 42, 30),
    "open_pupil": False,
}


def main():
    out_dir = "/home/juni/d2r_mod_manager/show-items-button/assets"
    os.makedirs(out_dir, exist_ok=True)
    shot = Image.open(CLEAN_SHOT).convert("RGBA")

    # Authentic Blizzard frames from the user's HUD screenshot:
    # Compass button (bright gold active frame, clean circular interior): (226, 79, 270, 122) = 44x43
    # Party button (dimmed bronze inactive frame): (273, 79, 317, 122) = 44x43
    configs = [
        ("eye_on", (226, 79, 270, 122), PALETTE_ON, 101),
        ("eye_off", (273, 79, 317, 122), PALETTE_OFF, 202),
    ]

    for name, box, pal, seed in configs:
        hd = make_sprite_strip(shot, box, 67, 65, pal, seed)
        le = make_sprite_strip(shot, box, 34, 33, pal, seed)
        write_d2r_sprite(os.path.join(out_dir, f"{name}.sprite"), hd, 4)
        write_d2r_sprite(os.path.join(out_dir, f"{name}.lowend.sprite"), le, 4)
        hd.save(os.path.join(out_dir, f"{name}_preview.png"))

    # Create an in-HUD side-by-side mockup (ON on top, OFF on bottom)
    on_frame = Image.open(os.path.join(out_dir, "eye_on_preview.png")).crop((0, 0, 67, 65)).resize((44, 43), Image.Resampling.LANCZOS)
    off_frame = Image.open(os.path.join(out_dir, "eye_off_preview.png")).crop((0, 0, 67, 65)).resize((44, 43), Image.Resampling.LANCZOS)

    s1 = shot.copy()
    s1.paste(on_frame, (273, 79), on_frame)
    s2 = shot.copy()
    s2.paste(off_frame, (273, 79), off_frame)

    comp = Image.new("RGBA", (shot.width, shot.height * 2 + 8), (10, 10, 10, 255))
    comp.paste(s1, (0, 0))
    comp.paste(s2, (0, shot.height + 8))
    comp.save("/home/juni/.gemini/antigravity-cli/brain/b521dd8d-909a-4052-a78c-038994aec0ff/scratch/hud_mockup.png")
    print("Generated native-frame 65x64 D2R sprites successfully!")


if __name__ == "__main__":
    main()
