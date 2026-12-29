#!/usr/bin/env python3
"""D2R-Native 2.5D PBR Procedural Art Pipeline for Terror Zone Manager (v0.2.0).

Pure Python + Pillow 2.5D PBR procedural shaders modeled after charm-bag/tools/art_gen.py
and calibrated to Blizzard's genuine Diablo II: Resurrected HD UI assets:

Public sprite generators (all return PIL RGBA Image):
  - make_tz_button_strip(desynced: bool) -> 344x86  (4 frames of 86x86: normal/hovered/pressed/disabled)
  - make_modal_bg()                      -> 1220x700 (1 frame, 1200x680 modal + 10px soft RGBA drop shadow)
  - make_status_well()                   -> 1642x106 (1 frame, recessed pitch-obsidian gothic stone well)
  - make_slot_button_strip(active: bool) -> 3160x44  (4 frames of 790x44: normal/hovered/pressed/disabled)
  - make_tab_button_strip(active: bool)  -> 960x50   (4 frames of 240x50: normal/hovered/pressed/disabled)
"""

from __future__ import annotations

import math
import os
import random
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageFont, ImageMath

# Optional genuine Blizzard stone modal texture (from map-seed-manager workspace)
BLIZZARD_STONE_SRC = Path("")


# ---------------------------------------------------------------------------
# Helpers & Deterministic Multi-Octave Noise
# ---------------------------------------------------------------------------
def clamp(v: float, lo: int = 0, hi: int = 255) -> int:
    return max(lo, min(hi, int(round(v))))


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def lerp_rgb(c1: tuple[int, int, int], c2: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    t = max(0.0, min(1.0, t))
    return (
        clamp(lerp(c1[0], c2[0], t)),
        clamp(lerp(c1[1], c2[1], t)),
        clamp(lerp(c1[2], c2[2], t)),
    )


def find_serif_font(size: int) -> ImageFont.FreeTypeFont:
    candidates = [
        "/usr/share/fonts/opentype/urw-base35/P052-Bold.otf",
        "/usr/share/fonts/truetype/freefont/FreeSerifBold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",
        "/usr/share/fonts/opentype/urw-base35/NimbusRoman-Bold.otf",
    ]
    for p in candidates:
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def _seeded_noise_f(w: int, h: int, gw: int, gh: int, seed: int) -> Image.Image:
    """Deterministic float [0..255] value noise upscaled smoothly from (gw, gh)."""
    rng = random.Random(seed)
    gw = max(2, gw)
    gh = max(2, gh)
    raw = rng.randbytes(gw * gh)
    img = Image.frombytes("L", (gw, gh), raw)
    if gw != w or gh != h:
        img = img.resize((w, h), Image.Resampling.BICUBIC)
    return img.convert("F")


def fbm_noise_f(
    w: int,
    h: int,
    seed: int,
    octaves: list[tuple[int, float]],
    aniso_y: float = 1.0,
) -> Image.Image:
    """Multi-octave FBM noise in float [0..255]."""
    acc = None
    total_w = sum(wt for _, wt in octaves)
    for idx, (div, wt) in enumerate(octaves):
        gw = max(3, int(round(w / div)))
        gh = max(3, int(round(h / (div * aniso_y))))
        layer = _seeded_noise_f(w, h, gw, gh, seed + idx * 7919)
        w_norm = wt / total_w
        if acc is None:
            acc = ImageMath.eval("a * w", a=layer, w=w_norm)
        else:
            acc = ImageMath.eval("acc + a * w", acc=acc, a=layer, w=w_norm)
    return acc


def ridged_noise_f(
    w: int,
    h: int,
    seed: int,
    octaves: list[tuple[int, float]],
    sharpness: float = 2.0,
) -> Image.Image:
    """Ridged multifractal noise (crisp stone veins / hairline fissures) in [0..255]."""
    acc = None
    total_w = sum(wt for _, wt in octaves)
    for idx, (div, wt) in enumerate(octaves):
        gw = max(3, int(round(w / div)))
        gh = max(3, int(round(h / div)))
        n = _seeded_noise_f(w, h, gw, gh, seed + idx * 104729)
        ridge = ImageMath.eval("((1.0 - abs(n / 127.5 - 1.0)) ** s) * 255.0", n=n, s=sharpness)
        w_norm = wt / total_w
        if acc is None:
            acc = ImageMath.eval("r * w", r=ridge, w=w_norm)
        else:
            acc = ImageMath.eval("acc + r * w", acc=acc, r=ridge, w=w_norm)
    return acc


def clamp_l(img_f: Image.Image) -> Image.Image:
    return ImageMath.eval("convert(min(max(v, 0.0), 255.0), 'L')", v=img_f)


# ---------------------------------------------------------------------------
# 2.5D PBR Normal-Map + Cavity AO + Blinn-Phong Specular Lighting Engine
# ---------------------------------------------------------------------------
def shade_pbr_25d(
    height_f: Image.Image,
    albedo_rgb: Image.Image,
    roughness_f: Image.Image | float = 0.65,
    metallic_f: Image.Image | float = 0.0,
    bump_strength: float = 1.0,
    ao_strength: float = 0.55,
    ambient: tuple[float, float, float] = (0.24, 0.24, 0.25),
    key_dir: tuple[float, float, float] = (-0.50, -0.70, 0.52),
    key_color: tuple[float, float, float] = (1.18, 1.08, 0.90),
    fill_dir: tuple[float, float, float] = (0.60, 0.32, 0.42),
    fill_color: tuple[float, float, float] = (0.24, 0.27, 0.32),
    spec_intensity: float = 0.48,
) -> Image.Image:
    """Computes per-pixel 2.5D PBR lighting from a float heightmap + RGB albedo."""
    kl = math.sqrt(sum(c * c for c in key_dir))
    lx, ly, lz = (c / kl for c in key_dir)
    fl = math.sqrt(sum(c * c for c in fill_dir))
    fx, fy, fz = (c / fl for c in fill_dir)
    hx, hy, hz = lx, ly, lz + 1.0
    hl = math.sqrt(hx * hx + hy * hy + hz * hz)
    hx, hy, hz = hx / hl, hy / hl, hz / hl

    tl = ImageChops.offset(height_f, 1, 1)
    tc = ImageChops.offset(height_f, 0, 1)
    tr = ImageChops.offset(height_f, -1, 1)
    ml = ImageChops.offset(height_f, 1, 0)
    mr = ImageChops.offset(height_f, -1, 0)
    bl = ImageChops.offset(height_f, 1, -1)
    bc = ImageChops.offset(height_f, 0, -1)
    br = ImageChops.offset(height_f, -1, -1)

    gx = ImageMath.eval(
        "((tr + 2.0*mr + br) - (tl + 2.0*ml + bl)) * s",
        tr=tr, mr=mr, br=br, tl=tl, ml=ml, bl=bl, s=0.25 * bump_strength,
    )
    gy = ImageMath.eval(
        "((bl + 2.0*bc + br) - (tl + 2.0*tc + tr)) * s",
        bl=bl, bc=bc, br=br, tl=tl, tc=tc, tr=tr, s=0.25 * bump_strength,
    )

    nz_c = 15.0
    inv_len = ImageMath.eval("1.0 / ((gx*gx + gy*gy + nz2)**0.5)", gx=gx, gy=gy, nz2=nz_c * nz_c)
    nx = ImageMath.eval("-gx * il", gx=gx, il=inv_len)
    ny = ImageMath.eval("-gy * il", gy=gy, il=inv_len)
    nz = ImageMath.eval("nz_c * il", nz_c=nz_c, il=inv_len)

    hl_img = clamp_l(height_f)
    blur_s = hl_img.filter(ImageFilter.GaussianBlur(radius=3.0)).convert("F")
    blur_m = hl_img.filter(ImageFilter.GaussianBlur(radius=10.0)).convert("F")
    cavity = ImageMath.eval("(h - bs) * 0.62 + (h - bm) * 0.38", h=height_f, bs=blur_s, bm=blur_m)
    ao = ImageMath.eval(
        "min(max(1.0 + cav * s, a_min), 1.15)",
        cav=cavity, s=0.020 * ao_strength, a_min=max(0.22, 1.0 - ao_strength),
    )

    ndotl1 = ImageMath.eval("max(nx*lx + ny*ly + nz*lz, 0.0)", nx=nx, ny=ny, nz=nz, lx=lx, ly=ly, lz=lz)
    ndotl2 = ImageMath.eval("max(nx*fx + ny*fy + nz*fz, 0.0)", nx=nx, ny=ny, nz=nz, fx=fx, fy=fy, fz=fz)
    ndoth = ImageMath.eval("max(nx*hx + ny*hy + nz*hz, 0.0)", nx=nx, ny=ny, nz=nz, hx=hx, hy=hy, hz=hz)

    if isinstance(roughness_f, (int, float)):
        r_val = float(roughness_f)
        shininess = max(3.0, 28.0 * (1.0 - r_val) ** 1.6 + 3.0)
        spec_base = ImageMath.eval(
            "(ndoth ** sh) * si * (1.0 - rv)",
            ndoth=ndoth, sh=shininess, si=spec_intensity, rv=r_val * 0.85,
        )
    else:
        spec_soft = ImageMath.eval("ndoth ** 9.0", ndoth=ndoth)
        spec_sharp = ImageMath.eval("ndoth ** 26.0", ndoth=ndoth)
        spec_base = ImageMath.eval(
            "(ss * rf + sh * (1.0 - rf)) * (1.0 - rf * 0.88) * si",
            ss=spec_soft, sh=spec_sharp, rf=roughness_f, si=spec_intensity,
        )

    ar, ag, ab = (c.convert("F") for c in albedo_rgb.convert("RGB").split())
    if isinstance(metallic_f, (int, float)):
        met = float(metallic_f)
        out_r = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.30) + sp * (1.0 - m + m * a/130.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ar, amb=ambient[0], k=key_color[0], d1=ndotl1, f=fill_color[0], d2=ndotl2, ao=ao, m=met, sp=spec_base,
        )
        out_g = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.30) + sp * (1.0 - m + m * a/130.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ag, amb=ambient[1], k=key_color[1], d1=ndotl1, f=fill_color[1], d2=ndotl2, ao=ao, m=met, sp=spec_base,
        )
        out_b = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.30) + sp * (1.0 - m + m * a/130.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ab, amb=ambient[2], k=key_color[2], d1=ndotl1, f=fill_color[2], d2=ndotl2, ao=ao, m=met, sp=spec_base,
        )
    else:
        out_r = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.30) + sp * (1.0 - m + m * a/128.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ar, amb=ambient[0], k=key_color[0], d1=ndotl1, f=fill_color[0], d2=ndotl2, ao=ao, m=metallic_f, sp=spec_base,
        )
        out_g = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.30) + sp * (1.0 - m + m * a/128.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ag, amb=ambient[1], k=key_color[1], d1=ndotl1, f=fill_color[1], d2=ndotl2, ao=ao, m=metallic_f, sp=spec_base,
        )
        out_b = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.30) + sp * (1.0 - m + m * a/128.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ab, amb=ambient[2], k=key_color[2], d1=ndotl1, f=fill_color[2], d2=ndotl2, ao=ao, m=metallic_f, sp=spec_base,
        )

    return Image.merge("RGB", (out_r, out_g, out_b))


# ---------------------------------------------------------------------------
# D2R Weathered Charcoal-Slate Stone Generator (Procedural + Real Patch Blend)
# ---------------------------------------------------------------------------
def _make_radial_mask(size: int) -> Image.Image:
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


def make_d2r_fractured_stone(
    w: int,
    h: int,
    seed: int = 101,
    upper_rgb: tuple[float, float, float] = (38.0, 38.0, 40.0),
    lower_rgb: tuple[float, float, float] = (27.0, 27.0, 29.0),
    edge_shadow_px: int = 32,
) -> Image.Image:
    """Generates authentic D2R matte fractured charcoal-slate stone (cool basalt
    slabs + hairline ridged fissures + fine mineral grit)."""
    slabs = fbm_noise_f(w, h, seed, [(180, 0.48), (84, 0.32), (38, 0.20)])
    meso = fbm_noise_f(w, h, seed + 400, [(26, 0.50), (11, 0.32), (5, 0.18)])
    fissures = ridged_noise_f(w, h, seed + 800, [(92, 0.45), (36, 0.35), (15, 0.20)], sharpness=3.4)
    fine = _seeded_noise_f(w, h, max(4, w // 2), max(4, h // 2), seed + 1300)
    micro = _seeded_noise_f(w, h, w, h, seed + 1700)

    height_f = ImageMath.eval(
        "slabs*0.48 + meso*0.26 + fine*0.10 - fissures*0.30 + 68.0",
        slabs=slabs, meso=meso, fine=fine, fissures=fissures,
    )

    grad_r = Image.new("F", (1, h))
    grad_g = Image.new("F", (1, h))
    grad_b = Image.new("F", (1, h))
    pr, pg, pb = grad_r.load(), grad_g.load(), grad_b.load()
    for y in range(h):
        t = (y / max(1, h - 1)) ** 1.15
        pr[0, y] = upper_rgb[0] * (1.0 - t) + lower_rgb[0] * t
        pg[0, y] = upper_rgb[1] * (1.0 - t) + lower_rgb[1] * t
        pb[0, y] = upper_rgb[2] * (1.0 - t) + lower_rgb[2] * t
    vr = grad_r.resize((w, h), Image.Resampling.BILINEAR)
    vg = grad_g.resize((w, h), Image.Resampling.BILINEAR)
    vb = grad_b.resize((w, h), Image.Resampling.BILINEAR)

    ar = ImageMath.eval(
        "convert(min(max(v + (s-128.0)*0.16 + (m-128.0)*0.10 - f*0.09 + (mi-128.0)*0.06, 6.0), 86.0), 'L')",
        v=vr, s=slabs, m=meso, f=fissures, mi=micro,
    )
    ag = ImageMath.eval(
        "convert(min(max(v + (s-128.0)*0.16 + (m-128.0)*0.10 - f*0.09 + (mi-128.0)*0.06, 6.0), 86.0), 'L')",
        v=vg, s=slabs, m=meso, f=fissures, mi=micro,
    )
    ab = ImageMath.eval(
        "convert(min(max(v + (s-128.0)*0.16 + (m-128.0)*0.10 - f*0.08 + (mi-128.0)*0.06, 7.0), 90.0), 'L')",
        v=vb, s=slabs, m=meso, f=fissures, mi=micro,
    )

    lit = shade_pbr_25d(
        height_f=height_f,
        albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
        roughness_f=0.92,
        metallic_f=0.02,
        bump_strength=0.62,
        ao_strength=0.45,
        ambient=(0.50, 0.50, 0.51),
        key_dir=(-0.48, -0.74, 0.47),
        key_color=(0.76, 0.76, 0.75),
        fill_dir=(0.50, 0.35, 0.55),
        fill_color=(0.14, 0.14, 0.15),
        spec_intensity=0.05,
    ).convert("RGBA")

    if edge_shadow_px > 0:
        vig = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        vd = ImageDraw.Draw(vig)
        for i in range(edge_shadow_px):
            a = int(76 * ((1.0 - i / edge_shadow_px) ** 1.6))
            vd.rectangle((i, i, w - 1 - i, h - 1 - i), outline=(3, 3, 5, a))
        lit = Image.alpha_composite(lit, vig)

    return lit


def _synthesize_blizzard_stone_patches(w: int, h: int, seed: int = 42077) -> Image.Image | None:
    """Synthesizes organic, non-repeating dark stone from feathered random-dihedral
    patches of Blizzard's genuine stone texture if available."""
    if not BLIZZARD_STONE_SRC.exists():
        return None
    rng = random.Random(seed)
    src = Image.open(BLIZZARD_STONE_SRC).convert("RGB")
    band = src.crop((45, 335, src.width - 45, 425))
    sw, sh = band.size
    canvas = Image.new("RGB", (w, h), (22, 22, 24))
    patch_sizes = [72, 82, 88]
    masks = {ps: _make_radial_mask(ps) for ps in patch_sizes}

    for step in (44, 38):
        for gy in range(-step, h + step, step):
            for gx in range(-step, w + step, step):
                ps = rng.choice(patch_sizes)
                sx = rng.randint(0, max(0, sw - ps))
                sy = rng.randint(0, max(0, sh - ps))
                patch = band.crop((sx, sy, sx + ps, sy + ps))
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
                patch = ImageEnhance.Brightness(patch).enhance(rng.uniform(0.92, 1.08))
                dx = gx + rng.randint(-16, 16) - ps // 2
                dy = gy + rng.randint(-16, 16) - ps // 2
                canvas.paste(patch, (dx, dy), masks[ps])
    return canvas.convert("RGBA")


# ---------------------------------------------------------------------------
# 1. Native 86x86 Gold-Bezeled "TZ" Buttons (Synced & Desynced, 4 Frames)
#    4x supersampled (344x344 -> 86x86) 2.5D PBR antique-gold bezel + rivets
#    + recessed inner groove + weathered stone / royal amethyst enamel cavity
#    + chiseled 3D beveled serif "TZ" glyph.
# ---------------------------------------------------------------------------
def _render_tz_button_frame(size: int, desynced: bool, state: str, seed: int) -> Image.Image:
    S = 4
    W = H = size * S  # 344x344 for 86x86
    cx = cy = W * 0.5

    # Procedural hammered metal & stone/enamel micro-noise
    metal_n = fbm_noise_f(W, H, seed + 11, [(28, 0.45), (11, 0.35), (4, 0.20)])
    stone_n = fbm_noise_f(W, H, seed + 37, [(44, 0.42), (18, 0.34), (6, 0.24)])
    vein_n = ridged_noise_f(W, H, seed + 71, [(36, 0.55), (14, 0.45)], sharpness=3.0)

    # Chamfered outer silhouette (matches D2R's Character Select Gear button)
    cham = 4 * S
    outer_poly = [
        (cham, 0), (W - 1 - cham, 0),
        (W - 1, cham), (W - 1, H - 1 - cham),
        (W - 1 - cham, H - 1), (cham, H - 1),
        (0, H - 1 - cham), (0, cham),
    ]
    outer_mask = Image.new("L", (W, H), 0)
    ImageDraw.Draw(outer_mask).polygon(outer_poly, fill=255)

    # Build 2.5D PBR sculpted antique-gold bezel + corner brackets + rivets
    # Outer bezel occupies ~11.6% of width (~10px at 86x86 -> 40px at 344x344)
    bezel_h = Image.new("L", (W, H), 0)
    bezel_gold = Image.new("L", (W, H), 0)
    bd = ImageDraw.Draw(bezel_h)
    gd = ImageDraw.Draw(bezel_gold)

    # Dark iron outer lip (0..2px)
    bd.polygon(outer_poly, fill=76)

    # Raised antique-gold sculpted bezel ridge (2..8px)
    def chamfer_poly(inset: int) -> list[tuple[int, int]]:
        c = max(2, cham - inset // 2)
        return [
            (inset + c, inset), (W - 1 - inset - c, inset),
            (W - 1 - inset, inset + c), (W - 1 - inset, H - 1 - inset - c),
            (W - 1 - inset - c, H - 1 - inset), (inset + c, H - 1 - inset),
            (inset, H - 1 - inset - c), (inset, inset + c),
        ]

    bd.polygon(chamfer_poly(2 * S), fill=168)
    gd.polygon(chamfer_poly(2 * S), fill=235)
    bd.polygon(chamfer_poly(4 * S), fill=224)
    gd.polygon(chamfer_poly(4 * S), fill=255)
    bd.polygon(chamfer_poly(6 * S), fill=174)
    gd.polygon(chamfer_poly(6 * S), fill=215)

    # Recessed dark-iron groove (8..10px)
    groove_in = 8 * S
    bd.rectangle((groove_in, groove_in, W - 1 - groove_in, H - 1 - groove_in), fill=38)
    gd.rectangle((groove_in, groove_in, W - 1 - groove_in, H - 1 - groove_in), fill=25)

    # Inner gold hairline lip framing the cavity (9.5..10.5px)
    cav_in = 10 * S
    bd.rectangle((cav_in - 3, cav_in - 3, W - 1 - cav_in + 3, H - 1 - cav_in + 3), fill=142)
    gd.rectangle((cav_in - 3, cav_in - 3, W - 1 - cav_in + 3, H - 1 - cav_in + 3), fill=190)

    # Sculpted gothic corner filigree brackets + 4 forged dome rivets
    cs = 13 * S
    for (x0, y0, sx, sy) in [
        (2 * S, 2 * S, 1, 1),
        (W - 1 - 2 * S, 2 * S, -1, 1),
        (2 * S, H - 1 - 2 * S, 1, -1),
        (W - 1 - 2 * S, H - 1 - 2 * S, -1, -1),
    ]:
        pts = [
            (x0 + sx * 2 * S, y0),
            (x0 + sx * cs, y0),
            (x0 + sx * cs, y0 + sy * 5 * S),
            (x0 + sx * 8 * S, y0 + sy * 8 * S),
            (x0 + sx * 5 * S, y0 + sy * cs),
            (x0, y0 + sy * cs),
            (x0, y0 + sy * 2 * S),
        ]
        bd.polygon(pts, fill=218)
        gd.polygon(pts, fill=248)
        # Corner forged rivet stud
        rx = x0 + sx * int(4.8 * S)
        ry = y0 + sy * int(4.8 * S)
        rr = int(2.3 * S)
        bd.ellipse((rx - rr, ry - rr, rx + rr, ry + rr), fill=252)
        gd.ellipse((rx - rr, ry - rr, rx + rr, ry + rr), fill=255)

    # Subtle cardinal mid-frame gothic notches (top, bottom, left, right)
    mid = W // 2
    nw = int(5.5 * S)
    for (nx0, ny0, nx1, ny1) in [
        (mid - nw, 3 * S, mid + nw, 6 * S),
        (mid - nw, H - 1 - 6 * S, mid + nw, H - 1 - 3 * S),
        (3 * S, mid - nw, 6 * S, mid + nw),
        (W - 1 - 6 * S, mid - nw, W - 1 - 3 * S, mid + nw),
    ]:
        bd.rounded_rectangle((nx0, ny0, nx1, ny1), radius=S, fill=236)
        gd.rounded_rectangle((nx0, ny0, nx1, ny1), radius=S, fill=255)

    # Smooth heightmap + subtle hammered bronze micro-texture (0.07 height scale)
    bezel_hf = ImageMath.eval(
        "h + (m - 128.0) * 0.075",
        h=bezel_h.filter(ImageFilter.GaussianBlur(radius=2.0)).convert("F"),
        m=metal_n,
    )
    gf = bezel_gold.filter(ImageFilter.GaussianBlur(radius=1.2)).convert("F")

    # Calibrated Blizzard antique-gold RGB(171, 156, 119) over dark hammered iron RGB(36, 34, 33)
    if desynced:
        gold_rgb = (182.0, 156.0, 108.0)
    else:
        gold_rgb = (168.0, 150.0, 112.0)

    br_c = ImageMath.eval(
        "convert(min(max(34.0 + (g/255.0)*(gr - 34.0) + (m-128.0)*0.12, 10.0), 235.0), 'L')",
        g=gf, gr=gold_rgb[0], m=metal_n,
    )
    bg_c = ImageMath.eval(
        "convert(min(max(32.0 + (g/255.0)*(gg - 32.0) + (m-128.0)*0.11, 10.0), 220.0), 'L')",
        g=gf, gg=gold_rgb[1], m=metal_n,
    )
    bb_c = ImageMath.eval(
        "convert(min(max(31.0 + (g/255.0)*(gb - 31.0) + (m-128.0)*0.09, 9.0), 175.0), 'L')",
        g=gf, gb=gold_rgb[2], m=metal_n,
    )

    kdir = (0.45, 0.55, 0.58) if state == "pressed" else (-0.50, -0.70, 0.52)
    kmult = {"normal": 1.0, "hovered": 1.22, "pressed": 0.80, "disabled": 0.62}[state]
    bezel_lit = shade_pbr_25d(
        height_f=bezel_hf,
        albedo_rgb=Image.merge("RGB", (br_c, bg_c, bb_c)),
        roughness_f=ImageMath.eval("0.58 - (g/255.0)*0.28", g=gf),
        metallic_f=ImageMath.eval("0.38 + (g/255.0)*0.48", g=gf),
        bump_strength=1.35,
        ao_strength=0.68,
        ambient=(0.24, 0.23, 0.23),
        key_dir=kdir,
        key_color=(1.20 * kmult, 1.10 * kmult, 0.92 * kmult),
        fill_color=(0.24 * kmult, 0.26 * kmult, 0.30 * kmult),
        spec_intensity=0.72 if state == "hovered" else 0.55,
    ).convert("RGBA")
    bezel_lit.putalpha(outer_mask.filter(ImageFilter.GaussianBlur(radius=0.8)))

    # -----------------------------------------------------------------------
    # Inner Recessed Enamel / Weathered Stone Cavity
    # -----------------------------------------------------------------------
    cav_size = W - 2 * cav_in
    cav = Image.new("RGBA", (cav_size, cav_size), (0, 0, 0, 255))
    cpx = cav.load()
    sn_l = clamp_l(stone_n.crop((cav_in, cav_in, W - cav_in, H - cav_in))).load()
    vn_l = clamp_l(vein_n.crop((cav_in, cav_in, W - cav_in, H - cav_in))).load()

    if desynced:
        fill_top = (104, 38, 152)
        fill_bot = (36, 12, 60)
        rim_shimmer = (206, 124, 255)
    else:
        fill_top = (48, 45, 54)
        fill_bot = (20, 19, 24)
        rim_shimmer = (146, 126, 98)

    state_mul = {"normal": 1.0, "hovered": 1.20, "pressed": 0.78, "disabled": 0.58}[state]

    for y in range(cav_size):
        fy = y / max(1, cav_size - 1)
        row_base = lerp_rgb(fill_top, fill_bot, fy)
        for x in range(cav_size):
            fx = x / max(1, cav_size - 1)
            # Domed radial highlight + outer edge vignette
            rad = math.hypot((fx - 0.5) * 1.62, (fy - 0.44) * 1.62)
            dome = max(0.52, 1.16 - 0.36 * (rad ** 1.55))

            # Crisp 3px (12px @ 4x) recessed inner bevel inside the gold frame
            d_top = y
            d_bot = cav_size - 1 - y
            d_left = x
            d_right = cav_size - 1 - x
            emin = min(d_top, d_bot, d_left, d_right)

            bevel = 1.0
            if emin < 3:
                bevel = 0.36
            elif emin < 7:
                bevel = 0.58 if (d_top < 7 or d_left < 7) else 0.74
            elif emin < 11 and (d_top < 11 or d_left < 11):
                bevel = 1.14

            grain = ((sn_l[x, y] - 128.0) * 0.14) - (vn_l[x, y] * (0.04 if desynced else 0.07))
            r = clamp((row_base[0] * dome * bevel + grain) * state_mul)
            g = clamp((row_base[1] * dome * bevel + grain) * state_mul)
            b = clamp((row_base[2] * dome * bevel + grain) * state_mul)

            # Subtle arcane rune-edge shimmer inside cavity perimeter
            if emin < 14 and emin >= 4:
                sh_t = (14 - emin) / 10.0 * (0.38 if desynced else 0.14)
                if state == "hovered":
                    sh_t *= 1.35
                elif state == "disabled":
                    sh_t *= 0.2
                r, g, b = lerp_rgb((r, g, b), rim_shimmer, min(0.65, sh_t))

            cpx[x, y] = (r, g, b, 255)

    # Subtle carved arcane corner notches inside the cavity (gives authentic D2R depth)
    cd = ImageDraw.Draw(cav)
    cd.rectangle((0, 0, cav_size - 1, cav_size - 1), outline=(10, 8, 12, 230), width=4)

    frame = bezel_lit.copy()
    frame.paste(cav, (cav_in, cav_in), cav)

    # -----------------------------------------------------------------------
    # Chiseled 3D Beveled Serif "TZ" Glyph (2.5D PBR Normal-Mapped Relief!)
    # -----------------------------------------------------------------------
    y_shift = S if state == "pressed" else 0
    font = find_serif_font(int(41 * S))
    glyph_mask = Image.new("L", (W, H), 0)
    gmd = ImageDraw.Draw(glyph_mask)
    bbox = gmd.textbbox((0, 0), "TZ", font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    tx = (W - tw) // 2 - bbox[0]
    ty = (H - th) // 2 - bbox[1] - S + y_shift
    gmd.text((tx, ty), "TZ", fill=255, font=font)

    # Soft arcane / antique-gold aura behind the chiseled letters
    aura_r = (3.8 if desynced else 2.2) * S
    aura_mask = glyph_mask.filter(ImageFilter.GaussianBlur(radius=aura_r))
    aura_col = (196, 108, 255) if desynced else (196, 158, 92)
    aura_str = (0.72 if state == "hovered" else 0.50) if desynced else (0.38 if state == "hovered" else 0.16)
    if state == "disabled":
        aura_str *= 0.15
    aura_layer = Image.new("RGBA", (W, H), (*aura_col, 255))
    aura_layer.putalpha(aura_mask.point(lambda a: clamp(a * aura_str)))

    # Crisp dark drop shadow behind glyph
    sh_mask = ImageChops.offset(glyph_mask, int(2.2 * S), int(3.0 * S)).filter(ImageFilter.GaussianBlur(radius=1.8 * S))
    sh_layer = Image.new("RGBA", (W, H), (6, 4, 8, 255))
    sh_layer.putalpha(sh_mask.point(lambda a: clamp(a * 0.84)))

    # Sculpt chiseled 3D bevel heightmap for "TZ" (blurred distance-like ridge!)
    g_h1 = glyph_mask.filter(ImageFilter.GaussianBlur(radius=1.6 * S)).convert("F")
    g_h2 = glyph_mask.filter(ImageFilter.GaussianBlur(radius=3.8 * S)).convert("F")
    g_hf = ImageMath.eval("h1 * 0.58 + h2 * 0.42 + (m - 128.0) * 0.08", h1=g_h1, h2=g_h2, m=metal_n)

    if desynced:
        g_top = (252, 242, 255)
        g_bot = (192, 158, 232)
    else:
        g_top = (250, 232, 188)
        g_bot = (182, 146, 86)

    g_albedo = Image.new("RGB", (W, H), g_top)
    gd_a = ImageDraw.Draw(g_albedo)
    for y in range(max(0, ty - 4), min(H, ty + th + 8)):
        t = max(0.0, min(1.0, (y - ty) / max(1.0, float(th))))
        gd_a.line([(0, y), (W - 1, y)], fill=lerp_rgb(g_top, g_bot, t))

    glyph_lit = shade_pbr_25d(
        height_f=g_hf,
        albedo_rgb=g_albedo,
        roughness_f=0.28,
        metallic_f=0.65 if not desynced else 0.42,
        bump_strength=1.75,
        ao_strength=0.45,
        ambient=(0.36, 0.35, 0.36),
        key_dir=(-0.50, -0.72, 0.50),
        key_color=(1.22 * kmult, 1.15 * kmult, 1.04 * kmult),
        spec_intensity=0.82 if state == "hovered" else 0.64,
    ).convert("RGBA")
    glyph_lit.putalpha(glyph_mask)

    frame = Image.alpha_composite(frame, aura_layer)
    frame = Image.alpha_composite(frame, sh_layer)
    frame = Image.alpha_composite(frame, glyph_lit)

    # Disabled desaturation pass
    if state == "disabled":
        rgb = frame.convert("RGB")
        rgb = ImageEnhance.Color(rgb).enhance(0.22)
        rgb = ImageEnhance.Brightness(rgb).enhance(0.76)
        frame = Image.merge("RGBA", (*rgb.split(), frame.split()[3]))

    return frame.resize((size, size), Image.Resampling.LANCZOS)


def _load_d2rloader_cog_sheet() -> Image.Image:
    """Load the exact 1:1 D2RLoader Settings button sprite (368x88 = 4 frames of 92x88)."""
    ui_lib = Path(os.environ.get("D2R_UI_REF_LIBRARY", str(Path(__file__).resolve().parent.parent.parent / "ui_ref_library")))
    cog_path = ui_lib / "extracted_native" / "frontend" / "hd" / "final" / "frontend_d2rloader_cog.png"
    return Image.open(cog_path).convert("RGBA")


def _render_tz_button_on_cog_frame(cog_sheet: Image.Image, desynced: bool, state: str, seed: int) -> Image.Image:
    """Render a 92x88 TZ button using D2RLoader's exact 92x88 sharp gold/iron border."""
    FW, FH = 92, 88
    # D2RLoader cog frame mapping: 0=normal, 1=pressed, 2=hovered, 3=disabled
    frame_idx = {"normal": 0, "hovered": 2, "pressed": 1, "disabled": 3}[state]
    base = cog_sheet.crop((frame_idx * FW, 0, (frame_idx + 1) * FW, FH)).copy()

    # Exact inner cavity inside D2RLoader's 92x88 frame: x=11..80 (70px), y=12..75 (64px)
    cx0, cy0, cx1, cy1 = 11, 12, 81, 76
    cw, ch = cx1 - cx0, cy1 - cy0

    S = 4
    W, H = cw * S, ch * S
    metal_n = fbm_noise_f(W, H, seed + 11, [(28, 0.45), (11, 0.35), (4, 0.20)])
    stone_n = fbm_noise_f(W, H, seed + 37, [(44, 0.42), (18, 0.34), (6, 0.24)])
    vein_n = ridged_noise_f(W, H, seed + 71, [(36, 0.55), (14, 0.45)], sharpness=3.0)

    cav = Image.new("RGBA", (W, H), (0, 0, 0, 255))
    cpx = cav.load()
    sn_l = clamp_l(stone_n).load()
    vn_l = clamp_l(vein_n).load()

    if desynced:
        fill_top = (104, 38, 152)
        fill_bot = (36, 12, 60)
        rim_shimmer = (206, 124, 255)
    else:
        fill_top = (48, 45, 54)
        fill_bot = (20, 19, 24)
        rim_shimmer = (146, 126, 98)

    state_mul = {"normal": 1.0, "hovered": 1.22, "pressed": 0.78, "disabled": 0.56}[state]

    for y in range(H):
        fy = y / max(1, H - 1)
        row_base = lerp_rgb(fill_top, fill_bot, fy)
        for x in range(W):
            fx = x / max(1, W - 1)
            rad = math.hypot((fx - 0.5) * 1.62, (fy - 0.44) * 1.62)
            dome = max(0.52, 1.16 - 0.36 * (rad ** 1.55))

            emin = min(y, H - 1 - y, x, W - 1 - x)
            bevel = 1.0
            if emin < 3:
                bevel = 0.36
            elif emin < 7:
                bevel = 0.58 if (y < 7 or x < 7) else 0.74
            elif emin < 11 and (y < 11 or x < 11):
                bevel = 1.14

            grain = ((sn_l[x, y] - 128.0) * 0.14) - (vn_l[x, y] * (0.04 if desynced else 0.07))
            r = clamp((row_base[0] * dome * bevel + grain) * state_mul)
            g = clamp((row_base[1] * dome * bevel + grain) * state_mul)
            b = clamp((row_base[2] * dome * bevel + grain) * state_mul)

            if 4 <= emin < 14:
                sh_t = (14 - emin) / 10.0 * (0.38 if desynced else 0.14)
                if state == "hovered":
                    sh_t *= 1.35
                elif state == "disabled":
                    sh_t *= 0.2
                r, g, b = lerp_rgb((r, g, b), rim_shimmer, min(0.65, sh_t))

            cpx[x, y] = (r, g, b, 255)

    # Chiseled 3D Beveled Serif "TZ" Glyph centered inside the 70x64 cavity
    y_shift = S if state == "pressed" else 0
    kmult = {"normal": 1.0, "hovered": 1.22, "pressed": 0.80, "disabled": 0.62}[state]
    font = find_serif_font(int(40 * S))
    glyph_mask = Image.new("L", (W, H), 0)
    gmd = ImageDraw.Draw(glyph_mask)
    bbox = gmd.textbbox((0, 0), "TZ", font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    tx = (W - tw) // 2 - bbox[0]
    ty = (H - th) // 2 - bbox[1] - S + y_shift
    gmd.text((tx, ty), "TZ", fill=255, font=font)

    aura_r = (3.6 if desynced else 2.0) * S
    aura_mask = glyph_mask.filter(ImageFilter.GaussianBlur(radius=aura_r))
    aura_col = (196, 108, 255) if desynced else (196, 158, 92)
    aura_str = (0.72 if state == "hovered" else 0.50) if desynced else (0.38 if state == "hovered" else 0.16)
    if state == "disabled":
        aura_str *= 0.15
    aura_layer = Image.new("RGBA", (W, H), (*aura_col, 255))
    aura_layer.putalpha(aura_mask.point(lambda a: clamp(a * aura_str)))

    sh_mask = ImageChops.offset(glyph_mask, int(2.2 * S), int(3.0 * S)).filter(ImageFilter.GaussianBlur(radius=1.8 * S))
    sh_layer = Image.new("RGBA", (W, H), (6, 4, 8, 255))
    sh_layer.putalpha(sh_mask.point(lambda a: clamp(a * 0.84)))

    g_h1 = glyph_mask.filter(ImageFilter.GaussianBlur(radius=1.6 * S)).convert("F")
    g_h2 = glyph_mask.filter(ImageFilter.GaussianBlur(radius=3.8 * S)).convert("F")
    g_hf = ImageMath.eval("h1 * 0.58 + h2 * 0.42 + (m - 128.0) * 0.08", h1=g_h1, h2=g_h2, m=metal_n)

    if desynced:
        g_top = (252, 242, 255)
        g_bot = (192, 158, 232)
    else:
        g_top = (250, 232, 188)
        g_bot = (182, 146, 86)

    g_albedo = Image.new("RGB", (W, H), g_top)
    gd_a = ImageDraw.Draw(g_albedo)
    for y in range(max(0, ty - 4), min(H, ty + th + 8)):
        t = max(0.0, min(1.0, (y - ty) / max(1.0, float(th))))
        gd_a.line([(0, y), (W - 1, y)], fill=lerp_rgb(g_top, g_bot, t))

    glyph_lit = shade_pbr_25d(
        height_f=g_hf,
        albedo_rgb=g_albedo,
        roughness_f=0.28,
        metallic_f=0.65 if not desynced else 0.42,
        bump_strength=1.75,
        ao_strength=0.45,
        ambient=(0.36, 0.35, 0.36),
        key_dir=(-0.50, -0.72, 0.50),
        key_color=(1.22 * kmult, 1.15 * kmult, 1.04 * kmult),
        spec_intensity=0.82 if state == "hovered" else 0.64,
    ).convert("RGBA")
    glyph_lit.putalpha(glyph_mask)

    cav = Image.alpha_composite(cav, aura_layer)
    cav = Image.alpha_composite(cav, sh_layer)
    cav = Image.alpha_composite(cav, glyph_lit)

    if state == "disabled":
        rgb = cav.convert("RGB")
        rgb = ImageEnhance.Color(rgb).enhance(0.22)
        rgb = ImageEnhance.Brightness(rgb).enhance(0.76)
        cav = Image.merge("RGBA", (*rgb.split(), cav.split()[3]))

    cav_1x = cav.resize((cw, ch), Image.Resampling.LANCZOS)
    base.paste(cav_1x, (cx0, cy0))
    return base


def make_tz_button_strip(desynced: bool, seed: int = 500) -> Image.Image:
    """Generates `tz-btn-synced` or `tz-btn-desynced` (368x88 = 4 frames of 92x88 matching D2RLoader Settings)."""
    cog_sheet = _load_d2rloader_cog_sheet()
    states = ["normal", "hovered", "pressed", "disabled"]
    strip = Image.new("RGBA", (92 * 4, 88), (0, 0, 0, 0))
    for i, st in enumerate(states):
        frame = _render_tz_button_on_cog_frame(cog_sheet, desynced=desynced, state=st, seed=seed + (200 if desynced else 0))
        strip.paste(frame, (i * 92, 0))
    return strip


# ---------------------------------------------------------------------------
# 2. Native Weathered Gothic Stone Modal Background (1220x700 with 10px shadow)
# ---------------------------------------------------------------------------
def make_modal_bg(frame_w: int = 1818, frame_h: int = 1030, shadow: int = 15, seed: int = 77421) -> Image.Image:
    """Generates native 1:1 `modal-bg` (1848x1060 HD, 1 frame, zero upscaling blur)."""
    total_w = frame_w + shadow * 2
    total_h = frame_h + shadow * 2

    # 1. Weathered charcoal-slate stone interior
    pbr_stone = make_d2r_fractured_stone(
        frame_w, frame_h, seed=seed,
        upper_rgb=(36.0, 36.0, 38.0),
        lower_rgb=(25.0, 25.0, 27.0),
        edge_shadow_px=42,
    )
    blizz_patches = _synthesize_blizzard_stone_patches(frame_w, frame_h, seed=seed + 19)
    if blizz_patches is not None:
        # Blend genuine Blizzard stone patches (65%) with PBR fractured slate (35%) for authentic grit + subtle fissures
        stone = Image.blend(pbr_stone, blizz_patches, 0.62)
        # Re-apply gentle inner edge vignette so the perimeter sits darkly under the frame
        vig = Image.new("RGBA", (frame_w, frame_h), (0, 0, 0, 0))
        vd = ImageDraw.Draw(vig)
        for i in range(48):
            a = int(105 * ((1.0 - i / 48.0) ** 1.7))
            vd.rectangle((i, i, frame_w - 1 - i, frame_h - 1 - i), outline=(3, 3, 5, a))
        panel = Image.alpha_composite(stone, vig)
    else:
        panel = pbr_stone

    # 2. Subtle carved gothic header banner bar across top (native 1:1 coords matching Content y = 26..102)
    banner_y0, banner_y1 = 26, 102
    banner = Image.new("RGBA", (frame_w, frame_h), (0, 0, 0, 0))
    bd = ImageDraw.Draw(banner)
    # Recessed dark obsidian-slate banner field
    bd.rectangle((28, banner_y0, frame_w - 29, banner_y1), fill=(10, 9, 13, 134))
    # Subtle warm central glow behind the title text
    glow = Image.new("RGBA", (frame_w, frame_h), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse(
        (frame_w // 2 - 420, banner_y0 - 8, frame_w // 2 + 420, banner_y1 + 8),
        fill=(96, 78, 52, 42),
    )
    glow = glow.filter(ImageFilter.GaussianBlur(radius=28))
    banner = Image.alpha_composite(banner, glow)
    # Carved antique-pewter & gold divider rule at bottom of header banner
    bd = ImageDraw.Draw(banner)
    bd.line([(28, banner_y1 - 3), (frame_w - 29, banner_y1 - 3)], fill=(128, 106, 72, 205), width=1)
    bd.line([(28, banner_y1 - 2), (frame_w - 29, banner_y1 - 2)], fill=(72, 58, 42, 215), width=1)
    bd.line([(28, banner_y1), (frame_w - 29, banner_y1)], fill=(6, 6, 8, 240), width=2)
    # Small ornamental diamond crest centered on the divider rule
    mx = frame_w // 2
    bd.polygon([(mx, banner_y1 - 7), (mx + 12, banner_y1 - 1), (mx, banner_y1 + 5), (mx - 12, banner_y1 - 1)],
               fill=(178, 148, 96, 235), outline=(28, 22, 14, 245))
    panel = Image.alpha_composite(panel, banner)

    # 3. Sculpted 2.5D PBR wrought-iron/stone outer frame + antique-gold beveled inner trim + corner filigree
    mn = fbm_noise_f(frame_w, frame_h, seed + 505, [(36, 0.45), (14, 0.35), (4, 0.20)])
    fh = Image.new("L", (frame_w, frame_h), 0)
    fgold = Image.new("L", (frame_w, frame_h), 0)
    fmask = Image.new("L", (frame_w, frame_h), 0)
    fhd = ImageDraw.Draw(fh)
    fgd = ImageDraw.Draw(fgold)
    fmd = ImageDraw.Draw(fmask)

    # Frame band occupies outer 30px (crisp 1:1 native HD)
    fmd.rectangle((0, 0, frame_w - 1, frame_h - 1), outline=255, width=30)
    # Outer iron lip (0..4)
    fhd.rectangle((0, 0, frame_w - 1, frame_h - 1), outline=115, width=4)
    # Sculpted dark iron/stone main rail (4..22)
    fhd.rectangle((4, 4, frame_w - 5, frame_h - 5), outline=188, width=18)
    fhd.rectangle((8, 8, frame_w - 9, frame_h - 9), outline=216, width=10)
    # Recessed dark channel (22..25)
    fhd.rectangle((22, 22, frame_w - 23, frame_h - 23), outline=62, width=3)
    # Antique-gold beveled inner trim (25..29)
    fhd.rectangle((25, 25, frame_w - 26, frame_h - 26), outline=232, width=4)
    fgd.rectangle((25, 25, frame_w - 26, frame_h - 26), outline=248, width=4)
    # Subtle outer antique-gold hairline accent (4..6)
    fgd.rectangle((4, 4, frame_w - 5, frame_h - 5), outline=170, width=2)

    # Ornate gothic corner filigree brackets (4 corners, crisp 1:1 native HD)
    cs = 76
    for (x0, y0, sx, sy) in [
        (4, 4, 1, 1),
        (frame_w - 5, 4, -1, 1),
        (4, frame_h - 5, 1, -1),
        (frame_w - 5, frame_h - 5, -1, -1),
    ]:
        arm_pts = [
            (x0, y0),
            (x0 + sx * cs, y0),
            (x0 + sx * cs, y0 + sy * 20),
            (x0 + sx * 40, y0 + sy * 20),
            (x0 + sx * 20, y0 + sy * 40),
            (x0 + sx * 20, y0 + sy * cs),
            (x0, y0 + sy * cs),
        ]
        fmd.polygon(arm_pts, fill=255)
        fhd.polygon(arm_pts, fill=222)
        fgd.polygon(arm_pts, fill=238)

        fin_pts = [
            (x0 + sx * 22, y0 + sy * 22),
            (x0 + sx * 48, y0 + sy * 28),
            (x0 + sx * 56, y0 + sy * 56),
            (x0 + sx * 28, y0 + sy * 48),
        ]
        fmd.polygon(fin_pts, fill=242)
        fhd.polygon(fin_pts, fill=204)
        fgd.polygon(fin_pts, fill=214)
        eye_pts = [
            (x0 + sx * 29, y0 + sy * 29),
            (x0 + sx * 41, y0 + sy * 32),
            (x0 + sx * 44, y0 + sy * 44),
            (x0 + sx * 32, y0 + sy * 41),
        ]
        fhd.polygon(eye_pts, fill=70)
        fgd.polygon(eye_pts, fill=34)

        dx_s, dy_s = x0 + sx * 14, y0 + sy * 14
        st_pts = [(dx_s, dy_s - 8), (dx_s + 8, dy_s), (dx_s, dy_s + 8), (dx_s - 8, dy_s)]
        fhd.polygon(st_pts, fill=252)
        fgd.polygon(st_pts, fill=255)

        for off_r in (35, 60):
            for (rx, ry) in [(x0 + sx * off_r, y0 + sy * 10), (x0 + sx * 10, y0 + sy * off_r)]:
                fhd.ellipse((rx - 4, ry - 4, rx + 4, ry + 4), fill=246)
                fgd.ellipse((rx - 4, ry - 4, rx + 4, ry + 4), fill=242)

    fh_f = ImageMath.eval(
        "h + (m - 128.0) * 0.12",
        h=fh.filter(ImageFilter.GaussianBlur(radius=1.1)).convert("F"),
        m=mn,
    )
    gf = fgold.filter(ImageFilter.GaussianBlur(radius=0.8)).convert("F")

    # Dark wrought iron RGB(52, 50, 52) blending to Blizzard antique gold RGB(166, 146, 102)
    ar = ImageMath.eval("convert(min(max(50.0 + (g/255.0)*118.0 + (m-128.0)*0.16, 16.0), 220.0), 'L')", g=gf, m=mn)
    ag = ImageMath.eval("convert(min(max(49.0 + (g/255.0)*98.0  + (m-128.0)*0.15, 16.0), 200.0), 'L')", g=gf, m=mn)
    ab = ImageMath.eval("convert(min(max(52.0 + (g/255.0)*52.0  + (m-128.0)*0.14, 17.0), 158.0), 'L')", g=gf, m=mn)

    frame_lit = shade_pbr_25d(
        height_f=fh_f,
        albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
        roughness_f=ImageMath.eval("0.62 - (g/255.0)*0.30", g=gf),
        metallic_f=ImageMath.eval("0.32 + (g/255.0)*0.52", g=gf),
        bump_strength=1.22,
        ao_strength=0.65,
        ambient=(0.24, 0.24, 0.25),
        key_dir=(-0.50, -0.70, 0.52),
        key_color=(1.18, 1.08, 0.90),
        spec_intensity=0.52,
    ).convert("RGBA")
    frame_lit.putalpha(fmask.filter(ImageFilter.GaussianBlur(radius=0.7)))
    panel = Image.alpha_composite(panel, frame_lit)

    # Crisp 1px dark outer bevel rim on the panel edge
    pd = ImageDraw.Draw(panel)
    pd.rectangle((0, 0, frame_w - 1, frame_h - 1), outline=(10, 9, 10, 255), width=1)
    pd.rectangle((22, 22, frame_w - 23, frame_h - 23), outline=(8, 7, 10, 235), width=1)

    # 4. Soft 10px RGBA outer drop shadow (smooth analytical falloff)
    out = Image.new("RGBA", (total_w, total_h), (0, 0, 0, 0))
    sh_rect = Image.new("RGBA", (total_w, total_h), (0, 0, 0, 0))
    ImageDraw.Draw(sh_rect).rectangle(
        (shadow, shadow, shadow + frame_w - 1, shadow + frame_h - 1),
        fill=(0, 0, 0, 215),
    )
    sh_rect = sh_rect.filter(ImageFilter.GaussianBlur(radius=5.2))
    out = Image.alpha_composite(out, sh_rect)
    out.paste(panel, (shadow, shadow), panel)
    return out


# ---------------------------------------------------------------------------
# 3. Recessed Pitch-Obsidian Gothic Stone Well (`status-well`: 1642x106, 1 frame)
#    Calibrated to charm-bag's draw_d2r_inventory_grid well:
#      - Pitch-obsidian stone interior RGB(8, 8, 11) with subtle carved grain
#      - Antique-pewter double-line rim RGB(104, 95, 88) / (126, 115, 102)
#      - 2px dark groove RGB(28, 24, 20) + 10px top-left inner drop shadow
# ---------------------------------------------------------------------------
def make_status_well(w: int = 1642, h: int = 106, seed: int = 808) -> Image.Image:
    """Generates `status-well` (1642x106 HD, 1 frame) to replace the flat StatusBg RectangleWidget."""
    metal_n = fbm_noise_f(w, h, seed, [(28, 0.45), (10, 0.35), (4, 0.20)])
    fine_n = _seeded_noise_f(w, h, max(4, w // 2), max(4, h // 2), seed + 91)

    # Pitch-obsidian recessed cavity with subtle dark basalt variation
    ar = ImageMath.eval("convert(min(max(10.0 + (mn-128.0)*0.045 + (fn-128.0)*0.025, 5.0), 22.0), 'L')", mn=metal_n, fn=fine_n)
    ag = ImageMath.eval("convert(min(max(9.5  + (mn-128.0)*0.045 + (fn-128.0)*0.025, 5.0), 21.0), 'L')", mn=metal_n, fn=fine_n)
    ab = ImageMath.eval("convert(min(max(13.0 + (mn-128.0)*0.055 + (fn-128.0)*0.030, 6.0), 27.0), 'L')", mn=metal_n, fn=fine_n)
    well = Image.merge("RGB", (ar, ag, ab)).convert("RGBA")

    # Subtle vertical darkening from top to bottom + 10px top-left inner cast shadow
    sh = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sh)
    for i in range(12):
        a_tl = int(140 * ((1.0 - i / 12.0) ** 1.5))
        sd.line([(6, 6 + i), (w - 7, 6 + i)], fill=(2, 2, 3, a_tl))
        sd.line([(6 + i, 6), (6 + i, h - 7)], fill=(2, 2, 3, a_tl))
    for i in range(6):
        a_br = int(55 * ((1.0 - i / 6.0) ** 1.6))
        sd.line([(6, h - 7 - i), (w - 7, h - 7 - i)], fill=(3, 3, 5, a_br))
        sd.line([(w - 7 - i, 6), (w - 7 - i, h - 7)], fill=(3, 3, 5, a_br))
    well = Image.alpha_composite(well, sh)

    # Outer antique-pewter double-line rim (matching Blizzard's Inventory grid well!)
    rim = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rim)
    # 1. Outer 1px dark stone shadow groove
    rd.rectangle((0, 0, w - 1, h - 1), outline=(7, 6, 8, 245), width=1)
    # 2. Outer antique-pewter rim line (x/y = 1..2)
    rd.rectangle((1, 1, w - 2, h - 2), outline=(92, 84, 76, 245), width=2)
    rd.line([(2, h - 2), (w - 2, h - 2)], fill=(124, 114, 102, 250), width=2)
    rd.line([(w - 2, 2), (w - 2, h - 2)], fill=(120, 110, 98, 245), width=2)
    # 3. 2px dark recessed channel (x/y = 3..4)
    rd.rectangle((3, 3, w - 4, h - 4), outline=(24, 20, 17, 255), width=2)
    # 4. Inner antique-pewter/bronze hairline rim (x/y = 5)
    rd.rectangle((5, 5, w - 6, h - 6), outline=(108, 96, 82, 225), width=1)
    rd.line([(5, h - 6), (w - 6, h - 6)], fill=(134, 120, 100, 235), width=1)
    rd.line([(w - 6, 5), (w - 6, h - 6)], fill=(128, 114, 96, 230), width=1)

    # Subtle forged corner accent brackets (16px)
    for (x0, y0, sx, sy) in [(2, 2, 1, 1), (w - 3, 2, -1, 1), (2, h - 3, 1, -1), (w - 3, h - 3, -1, -1)]:
        rd.line([(x0, y0), (x0 + sx * 16, y0)], fill=(154, 134, 98, 230), width=2)
        rd.line([(x0, y0), (x0, y0 + sy * 16)], fill=(154, 134, 98, 230), width=2)

    # Modulate rim subtly with hammered metal noise so it feels forged, not vector
    rr, rg, rb, ra = rim.split()
    rr = ImageMath.eval("convert(min(max(c * (0.86 + (mn/255.0)*0.26), 4.0), 255.0), 'L')", c=rr.convert("F"), mn=metal_n)
    rg = ImageMath.eval("convert(min(max(c * (0.86 + (mn/255.0)*0.26), 4.0), 255.0), 'L')", c=rg.convert("F"), mn=metal_n)
    rb = ImageMath.eval("convert(min(max(c * (0.86 + (mn/255.0)*0.26), 4.0), 255.0), 'L')", c=rb.convert("F"), mn=metal_n)
    rim = Image.merge("RGBA", (rr, rg, rb, ra))

    return Image.alpha_composite(well, rim)


# ---------------------------------------------------------------------------
# 4. Recessed Gothic Stone / Amethyst List Row Buttons (`slot-btn`, `slot-btn-active`)
#    790x44 x4 HD (3160x44 strip: normal / hovered / pressed / disabled)
# ---------------------------------------------------------------------------
def _render_slot_frame(w: int, h: int, active: bool, state: str, seed: int) -> Image.Image:
    mn = fbm_noise_f(w, h, seed, [(26, 0.45), (10, 0.35), (4, 0.20)])
    fn = _seeded_noise_f(w, h, max(4, w // 2), max(4, h // 2), seed + 47)

    if active:
        palettes = {
            "normal":   ((74, 28, 108),  (38, 14, 58),  (184, 152, 92), (146, 86, 204)),
            "hovered":  ((98, 40, 142),  (52, 20, 80),  (228, 194, 126),(182, 116, 240)),
            "pressed":  ((48, 18, 72),   (28, 10, 44),  (132, 108, 66), (92, 52, 134)),
            "disabled": ((42, 32, 48),   (26, 20, 30),  (92, 82, 68),   (64, 52, 72)),
        }
    else:
        palettes = {
            "normal":   ((26, 25, 30),   (16, 15, 19),  (106, 96, 86),  (54, 48, 46)),
            "hovered":  ((48, 36, 58),   (28, 21, 36),  (198, 166, 104),(114, 88, 62)),
            "pressed":  ((14, 13, 17),   (10, 9, 13),   (78, 70, 62),   (34, 30, 32)),
            "disabled": ((20, 20, 22),   (14, 14, 16),  (62, 60, 58),   (36, 35, 36)),
        }

    top_c, bot_c, rim_c, inner_c = palettes[state]

    # Build vertical gradient + hammered stone grain
    grad = Image.new("RGB", (1, h))
    gpx = grad.load()
    for y in range(h):
        t = y / max(1, h - 1)
        gpx[0, y] = lerp_rgb(top_c, bot_c, t)
    base = grad.resize((w, h), Image.Resampling.BILINEAR)
    br, bg, bb = (c.convert("F") for c in base.split())

    ar = ImageMath.eval("convert(min(max(c + (mn-128.0)*0.075 + (fn-128.0)*0.030, 4.0), 250.0), 'L')", c=br, mn=mn, fn=fn)
    ag = ImageMath.eval("convert(min(max(c + (mn-128.0)*0.070 + (fn-128.0)*0.028, 4.0), 250.0), 'L')", c=bg, mn=mn, fn=fn)
    ab = ImageMath.eval("convert(min(max(c + (mn-128.0)*0.080 + (fn-128.0)*0.032, 5.0), 252.0), 'L')", c=bb, mn=mn, fn=fn)
    img = Image.merge("RGB", (ar, ag, ab)).convert("RGBA")

    # Subtle recessed top-left inner drop shadow (or deeper when pressed)
    sh = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sh)
    sh_depth = 7 if state == "pressed" else 5
    sh_alpha = 155 if state == "pressed" else 95
    for i in range(sh_depth):
        a = int(sh_alpha * ((1.0 - i / sh_depth) ** 1.6))
        sd.line([(3, 3 + i), (w - 4, 3 + i)], fill=(3, 2, 5, a))
        sd.line([(3 + i, 3), (3 + i, h - 4)], fill=(3, 2, 5, a))
    # Subtle warm top sheen on hover / active
    if active or state == "hovered":
        sd.line([(4, 4), (w - 5, 4)], fill=(*inner_c, 85), width=1)
    img = Image.alpha_composite(img, sh)

    # Forged double-line bevel border
    rim = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rim)
    rd.rectangle((0, 0, w - 1, h - 1), outline=(8, 7, 10, 250), width=1)
    # Main bevel border (top/left slightly cooler/dimmer, bottom/right catching light unless pressed)
    tl_c = lerp_rgb(rim_c, (24, 20, 18), 0.35 if state == "pressed" else 0.12)
    br_c = lerp_rgb(rim_c, (255, 244, 214), 0.12 if state != "pressed" else 0.0)
    rd.line([(1, 1), (w - 2, 1)], fill=(*tl_c, 245), width=1)
    rd.line([(1, 1), (1, h - 2)], fill=(*tl_c, 245), width=1)
    rd.line([(1, h - 2), (w - 2, h - 2)], fill=(*br_c, 248), width=1)
    rd.line([(w - 2, 1), (w - 2, h - 2)], fill=(*br_c, 248), width=1)
    # Inner dark groove + subtle accent line
    rd.rectangle((2, 2, w - 3, h - 3), outline=(18, 15, 18, 220), width=1)
    rd.rectangle((3, 3, w - 4, h - 4), outline=(*inner_c, 110), width=1)

    # Left vertical antique-gold indicator bar for active TZ row
    if active:
        bar_c = lerp_rgb(rim_c, (255, 236, 180), 0.25) if state == "hovered" else rim_c
        rd.rectangle((3, 4, 6, h - 5), fill=(*bar_c, 235))

    # Hammered metal modulation on border
    rr, rg, rb, ra = rim.split()
    rr = ImageMath.eval("convert(min(max(c * (0.88 + (mn/255.0)*0.24), 4.0), 255.0), 'L')", c=rr.convert("F"), mn=mn)
    rg = ImageMath.eval("convert(min(max(c * (0.88 + (mn/255.0)*0.24), 4.0), 255.0), 'L')", c=rg.convert("F"), mn=mn)
    rb = ImageMath.eval("convert(min(max(c * (0.88 + (mn/255.0)*0.24), 4.0), 255.0), 'L')", c=rb.convert("F"), mn=mn)
    rim = Image.merge("RGBA", (rr, rg, rb, ra))

    return Image.alpha_composite(img, rim)


def make_slot_button_strip(active: bool, w: int = 790, h: int = 44, seed: int = 1200) -> Image.Image:
    """Generates `slot-btn` or `slot-btn-active` (3160x44 = 4 frames of 790x44)."""
    states = ["normal", "hovered", "pressed", "disabled"]
    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, st in enumerate(states):
        frame = _render_slot_frame(w, h, active=active, state=st, seed=seed + (300 if active else 0) + i * 17)
        strip.paste(frame, (i * w, 0))
    return strip


# ---------------------------------------------------------------------------
# 5. Native Gothic Beveled Tab / Nav Buttons (`tab-btn`, `tab-btn-active`)
#    240x50 x4 HD (960x50 strip: normal / hovered / pressed / disabled)
#    2x supersampled 2.5D PBR sculpted metal bezel + corner rivets + recessed face
# ---------------------------------------------------------------------------
def _render_tab_frame(w: int, h: int, active: bool, state: str, seed: int) -> Image.Image:
    S = 2
    W, H = w * S, h * S
    mn = fbm_noise_f(W, H, seed, [(28, 0.45), (10, 0.35), (4, 0.20)])

    cham = 3 * S
    outer_poly = [
        (cham, 0), (W - 1 - cham, 0),
        (W - 1, cham), (W - 1, H - 1 - cham),
        (W - 1 - cham, H - 1), (cham, H - 1),
        (0, H - 1 - cham), (0, cham),
    ]
    mask = Image.new("L", (W, H), 0)
    ImageDraw.Draw(mask).polygon(outer_poly, fill=255)

    # Heightmap & gold mask for sculpted beveled frame
    hmap = Image.new("L", (W, H), 0)
    gmap = Image.new("L", (W, H), 0)
    hd = ImageDraw.Draw(hmap)
    gd = ImageDraw.Draw(gmap)

    hd.polygon(outer_poly, fill=90)
    hd.rectangle((2 * S, 2 * S, W - 1 - 2 * S, H - 1 - 2 * S), fill=215)
    gd.rectangle((2 * S, 2 * S, W - 1 - 2 * S, H - 1 - 2 * S), fill=245)
    hd.rectangle((5 * S, 5 * S, W - 1 - 5 * S, H - 1 - 5 * S), fill=115)
    gd.rectangle((5 * S, 5 * S, W - 1 - 5 * S, H - 1 - 5 * S), fill=40)
    hd.rectangle((6 * S, 6 * S, W - 1 - 6 * S, H - 1 - 6 * S), fill=152)
    gd.rectangle((6 * S, 6 * S, W - 1 - 6 * S, H - 1 - 6 * S), fill=0)

    # 4 corner forged rivets
    for (rx, ry) in [(4 * S, 4 * S), (W - 1 - 4 * S, 4 * S), (4 * S, H - 1 - 4 * S), (W - 1 - 4 * S, H - 1 - 4 * S)]:
        hd.ellipse((rx - 3, ry - 3, rx + 3, ry + 3), fill=250)
        gd.ellipse((rx - 3, ry - 3, rx + 3, ry + 3), fill=255)

    hf = ImageMath.eval("h + (m - 128.0) * 0.08", h=hmap.filter(ImageFilter.GaussianBlur(1.4)).convert("F"), m=mn)
    gf = gmap.filter(ImageFilter.GaussianBlur(0.8)).convert("F")

    if active:
        face_rgb = (78.0, 32.0, 114.0)
        trim_rgb = (196.0, 164.0, 106.0)
    else:
        face_rgb = (42.0, 39.0, 46.0) if state != "hovered" else (58.0, 44.0, 68.0)
        trim_rgb = (138.0, 122.0, 94.0) if state != "hovered" else (196.0, 164.0, 108.0)

    ar = ImageMath.eval("convert(min(max(fr + (g/255.0)*(tr - fr) + (m-128.0)*0.12, 8.0), 240.0), 'L')",
                        fr=face_rgb[0], tr=trim_rgb[0], g=gf, m=mn)
    ag = ImageMath.eval("convert(min(max(fg + (g/255.0)*(tg - fg) + (m-128.0)*0.11, 8.0), 225.0), 'L')",
                        fg=face_rgb[1], tg=trim_rgb[1], g=gf, m=mn)
    ab = ImageMath.eval("convert(min(max(fb + (g/255.0)*(tb - fb) + (m-128.0)*0.11, 9.0), 220.0), 'L')",
                        fb=face_rgb[2], tb=trim_rgb[2], g=gf, m=mn)

    kdir = (0.42, 0.58, 0.56) if state == "pressed" else (-0.48, -0.72, 0.50)
    kmult = {"normal": 1.0, "hovered": 1.24, "pressed": 0.78, "disabled": 0.58}[state]

    lit = shade_pbr_25d(
        height_f=hf,
        albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
        roughness_f=ImageMath.eval("0.68 - (g/255.0)*0.34", g=gf),
        metallic_f=ImageMath.eval("0.18 + (g/255.0)*0.64", g=gf),
        bump_strength=1.28,
        ao_strength=0.62,
        ambient=(0.26, 0.25, 0.26),
        key_dir=kdir,
        key_color=(1.18 * kmult, 1.08 * kmult, 0.92 * kmult),
        spec_intensity=0.64 if state == "hovered" else 0.45,
    ).convert("RGBA")

    # Subtle bottom-shadow vignette on inner face for crisp legibility behind Formal gold/ivory text
    vig = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    vd = ImageDraw.Draw(vig)
    for y in range(H // 2, H - 5 * S):
        t = (y - H // 2) / max(1, (H - 5 * S) - H // 2)
        vd.line([(6 * S, y), (W - 1 - 6 * S, y)], fill=(4, 2, 8, int(t * 70)))
    lit = Image.alpha_composite(lit, vig)
    lit.putalpha(mask.filter(ImageFilter.GaussianBlur(0.7)))

    if state == "disabled":
        rgb = lit.convert("RGB")
        rgb = ImageEnhance.Color(rgb).enhance(0.22)
        rgb = ImageEnhance.Brightness(rgb).enhance(0.75)
        lit = Image.merge("RGBA", (*rgb.split(), lit.split()[3]))

    return lit.resize((w, h), Image.Resampling.LANCZOS)


def make_tab_button_strip(active: bool, w: int = 240, h: int = 50, seed: int = 2400) -> Image.Image:
    """Generates `tab-btn` or `tab-btn-active` (960x50 = 4 frames of 240x50)."""
    states = ["normal", "hovered", "pressed", "disabled"]
    strip = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    for i, st in enumerate(states):
        frame = _render_tab_frame(w, h, active=active, state=st, seed=seed + (400 if active else 0) + i * 23)
        strip.paste(frame, (i * w, 0))
    return strip
