#!/usr/bin/env python3
"""D2R-Native Art Generation Pipeline for Charm Bag (v1.1.0).

Pure Python + Pillow 2.5D PBR procedural art shaders crafted to blend seamlessly
with Blizzard's genuine Diablo II: Resurrected HD UI assets:

Public sprite generators (all return PIL RGBA Image):
  - make_charmbag_interior()      -> 1034x1304 (1 frame), placed at (64, 144)
                                     inside PANEL\\Character_Sheet\\Character_Background
  - make_charmbag_controller_bg() -> 1305x1409 (1 frame), standalone controller panel
  - make_button_mold()            -> 54x141   (1 frame), Inventory left-edge arrow clasp
  - make_charmbag_button()        -> 208x60   (4 frames of 52x60: normal/pressed/disabled/hovered)
"""

from __future__ import annotations

import math
import random
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageMath


# ---------------------------------------------------------------------------
# Fast Deterministic Multi-Octave Noise & Ridged Multifractal Utilities
# ---------------------------------------------------------------------------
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
    """Ridged multifractal noise (crisp fissures, stone veins, leather cracks) in [0..255]."""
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
# 2.5D PBR Normal-Map + Cavity AO + Specular Lighting Engine
# ---------------------------------------------------------------------------
def shade_pbr_25d(
    height_f: Image.Image,
    albedo_rgb: Image.Image,
    roughness_f: Image.Image | float = 0.65,
    metallic_f: Image.Image | float = 0.0,
    bump_strength: float = 1.0,
    ao_strength: float = 0.55,
    ambient: tuple[float, float, float] = (0.24, 0.25, 0.27),
    key_dir: tuple[float, float, float] = (-0.52, -0.68, 0.52),
    key_color: tuple[float, float, float] = (1.14, 1.00, 0.84),
    fill_dir: tuple[float, float, float] = (0.62, 0.34, 0.42),
    fill_color: tuple[float, float, float] = (0.24, 0.27, 0.32),
    spec_intensity: float = 0.45,
) -> Image.Image:
    """Computes full per-pixel 2.5D PBR lighting from a float heightmap + albedo."""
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
    blur_m = hl_img.filter(ImageFilter.GaussianBlur(radius=12.0)).convert("F")
    cavity = ImageMath.eval("(h - bs) * 0.60 + (h - bm) * 0.40", h=height_f, bs=blur_s, bm=blur_m)
    ao = ImageMath.eval(
        "min(max(1.0 + cav * s, a_min), 1.15)",
        cav=cavity, s=0.020 * ao_strength, a_min=max(0.20, 1.0 - ao_strength),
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
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.32) + sp * (1.0 - m + m * a/130.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ar, amb=ambient[0], k=key_color[0], d1=ndotl1, f=fill_color[0], d2=ndotl2, ao=ao, m=met, sp=spec_base,
        )
        out_g = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.32) + sp * (1.0 - m + m * a/130.0) * 255.0 * k, 0.0), 255.0), 'L')",
            a=ag, amb=ambient[1], k=key_color[1], d1=ndotl1, f=fill_color[1], d2=ndotl2, ao=ao, m=met, sp=spec_base,
        )
        out_b = ImageMath.eval(
            "convert(min(max(a * (amb + k*d1 + f*d2) * ao * (1.0 - m*0.32) + sp * (1.0 - m + m * a/130.0) * 255.0 * k, 0.0), 255.0), 'L')",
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
# 1. Native-Matched D2R Fractured Charcoal-Slate Stone Texture
#    Calibrated to Character_Background:
#      Upper/mid mean RGB(35, 35, 36) (sigma ~9.1)
#      Lower mean RGB(25, 25, 27) (sigma ~8.3)
#      Inner-frame 25px edge shadow darkening ~4-6 levels
# ---------------------------------------------------------------------------
def make_d2r_fractured_stone(
    w: int,
    h: int,
    seed: int = 101,
    upper_rgb: tuple[float, float, float] = (38.0, 38.0, 40.0),
    lower_rgb: tuple[float, float, float] = (27.0, 27.0, 29.0),
    edge_shadow_px: int = 28,
) -> Image.Image:
    """Generates planar fractured dark charcoal-slate stone matching
    PANEL\\Character_Sheet\\Character_Background (matte basalt slabs + subtle
    angular rock veins + fine mineral grit — zero noisy furry artifacts)."""
    # Broad slate slab variation + gentle meso mineral clouds + crisp thin fissures
    slabs = fbm_noise_f(w, h, seed, [(180, 0.48), (84, 0.32), (38, 0.20)])
    meso = fbm_noise_f(w, h, seed + 400, [(26, 0.50), (11, 0.32), (5, 0.18)])
    # Thin sharp slate cracks/fissures (power 3.4 -> mostly flat matte stone with authentic etched hairline veins!)
    fissures = ridged_noise_f(w, h, seed + 800, [(92, 0.45), (36, 0.35), (15, 0.20)], sharpness=3.4)
    # Fine gritty stone dust
    fine = _seeded_noise_f(w, h, max(4, w // 2), max(4, h // 2), seed + 1300)
    micro = _seeded_noise_f(w, h, w, h, seed + 1700)

    # Planar heightfield: smooth slabs cut by thin recessed fissures & subtle micro-pitting
    height_f = ImageMath.eval(
        "slabs*0.48 + meso*0.26 + fine*0.10 - fissures*0.30 + 68.0",
        slabs=slabs, meso=meso, fine=fine, fissures=fissures,
    )

    # Vertical top-to-bottom lighting gradient calibrated directly to Character_Background
    grad_r = Image.new("F", (1, h))
    grad_g = Image.new("F", (1, h))
    grad_b = Image.new("F", (1, h))
    pr, pg, pb = grad_r.load(), grad_g.load(), grad_b.load()
    for y in range(h):
        t = y / max(1, h - 1)
        # Smooth falloff from upper_rgb to lower_rgb
        s = t ** 1.15
        pr[0, y] = upper_rgb[0] * (1.0 - s) + lower_rgb[0] * s
        pg[0, y] = upper_rgb[1] * (1.0 - s) + lower_rgb[1] * s
        pb[0, y] = upper_rgb[2] * (1.0 - s) + lower_rgb[2] * s
    vr = grad_r.resize((w, h), Image.Resampling.BILINEAR)
    vg = grad_g.resize((w, h), Image.Resampling.BILINEAR)
    vb = grad_b.resize((w, h), Image.Resampling.BILINEAR)

    # Cool-neutral charcoal-slate albedo (B sits +1..+2 above R/G, subtle std ~9)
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

    # Subtle planar normal-map shading (matte slate — bump_strength 0.62, low spec 0.05!)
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

    # Inner-frame edge ambient shadow (~28px vignette darkening 4-6 RGB levels around perimeter)
    if edge_shadow_px > 0:
        vig = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        vd = ImageDraw.Draw(vig)
        for i in range(edge_shadow_px):
            a = int(68 * ((1.0 - i / edge_shadow_px) ** 1.6))
            vd.rectangle((i, i, w - 1 - i, h - 1 - i), outline=(3, 3, 5, a))
        lit = Image.alpha_composite(lit, vig)

    return lit


def apply_edge_feather_alpha(
    img: Image.Image,
    feather_px: int = 5,
) -> Image.Image:
    """Cleanly feathers ONLY the outermost 4-6px border from 0 -> 255 so the cover
    melts invisibly into Character_Background's natural dark inner shadow grooves
    while staying 100% opaque over all Character Sheet stat/name/bottom boxes."""
    w, h = img.size
    mask = Image.new("L", (w, h), 255)
    md = ImageDraw.Draw(mask)
    for i in range(feather_px):
        # Smoothstep alpha ramp across outermost feather_px pixels
        t = (i + 0.5) / feather_px
        a = int(255 * (t * t * (3.0 - 2.0 * t)))
        md.rectangle((i, i, w - 1 - i, h - 1 - i), outline=a)
    out = img.copy()
    out.putalpha(mask)
    return out


# ---------------------------------------------------------------------------
# 2. Pixel-Matched Recessed 10x4 Inventory Grid Well
#    Calibrated directly to inv_grid_crop.png:
#      - Empty cells: deep pitch obsidian RGB(6, 6, 7)
#      - Cell dividers: double-line warm antique-pewter/bronze rim RGB(122, 112, 104)
#        on BOTH sides of a 2px dark groove RGB(36, 30, 24) + 2px inner shadow
#      - 10px recessed outer bezel with warm-pewter bottom/right outer catchlight
# ---------------------------------------------------------------------------
def draw_d2r_inventory_grid(
    canvas: Image.Image,
    grid_x: int,
    grid_y: int,
    cols: int = 10,
    rows: int = 4,
    cell: int = 98,
    seed: int = 808,
) -> Image.Image:
    """Composites an authentic D2R recessed 10x4 grid well matching Blizzard's Inventory grid."""
    gw = cols * cell
    gh = rows * cell
    pad = 14  # Fits a 10px recessed bezel + 4px outer drop shadow cleanly within 1034x1304
    bw = gw + pad * 2
    bh = gh + pad * 2

    metal_n = fbm_noise_f(bw, bh, seed, [(22, 0.40), (8, 0.35), (3, 0.25)])
    fine_n = _seeded_noise_f(bw, bh, bw, bh, seed + 77)

    block = Image.new("RGBA", (bw, bh), (0, 0, 0, 0))

    # 1. Outer 10px recessed dark-stone channel + sculpted beveled outer iron lip
    frame_h = Image.new("L", (bw, bh), 110)
    fd = ImageDraw.Draw(frame_h)
    # Recessed outer channel (pad-10 .. pad+gw+10)
    fd.rectangle((pad - 10, pad - 10, bw - 1 - (pad - 10), bh - 1 - (pad - 10)), fill=162)
    fd.rectangle((pad - 7, pad - 7, bw - 1 - (pad - 7), bh - 1 - (pad - 7)), fill=88)
    fd.rectangle((pad - 2, pad - 2, bw - 1 - (pad - 2), bh - 1 - (pad - 2)), fill=138)
    fd.rectangle((pad, pad, pad + gw - 1, pad + gh - 1), fill=20)

    fh_f = ImageMath.eval("h + (mn - 128.0)*0.18 + (fn - 128.0)*0.08",
                          h=frame_h.convert("F"), mn=metal_n, fn=fine_n)
    ar = ImageMath.eval("convert(min(max(72.0 + (mn-128.0)*0.18, 22.0), 118.0), 'L')", mn=metal_n)
    ag = ImageMath.eval("convert(min(max(67.0 + (mn-128.0)*0.17, 20.0), 112.0), 'L')", mn=metal_n)
    ab = ImageMath.eval("convert(min(max(63.0 + (mn-128.0)*0.16, 19.0), 108.0), 'L')", mn=metal_n)

    outer_bezel = shade_pbr_25d(
        height_f=fh_f,
        albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
        roughness_f=0.58,
        metallic_f=0.45,
        bump_strength=0.95,
        ao_strength=0.62,
        ambient=(0.24, 0.23, 0.23),
        key_dir=(-0.48, -0.72, 0.50),
        key_color=(1.04, 0.98, 0.90),
        spec_intensity=0.25,
    ).convert("RGBA")
    bmask = Image.new("L", (bw, bh), 0)
    ImageDraw.Draw(bmask).rectangle((pad - 10, pad - 10, bw - 1 - (pad - 10), bh - 1 - (pad - 10)), fill=255)
    outer_bezel.putalpha(bmask)
    block = Image.alpha_composite(block, outer_bezel)

    # Outer dark stone shadow + crisp warm-pewter bottom/right catchlight on bezel
    bd = ImageDraw.Draw(block)
    bd.rectangle((pad - 11, pad - 11, bw - 1 - (pad - 11), bh - 1 - (pad - 11)), outline=(8, 8, 10, 235), width=2)
    bd.rectangle((pad - 9, pad - 9, bw - 1 - (pad - 9), bh - 1 - (pad - 9)), outline=(16, 16, 18, 225), width=2)
    bd.line([(pad - 10, bh - 1 - (pad - 10)), (bw - 1 - (pad - 10), bh - 1 - (pad - 10))], fill=(108, 100, 92, 185), width=2)
    bd.line([(bw - 1 - (pad - 10), pad - 10), (bw - 1 - (pad - 10), bh - 1 - (pad - 10))], fill=(104, 96, 88, 175), width=2)
    bd.line([(pad - 10, pad - 10), (bw - 1 - (pad - 10), pad - 10)], fill=(20, 18, 17, 230), width=2)
    bd.line([(pad - 10, pad - 10), (pad - 10, bh - 1 - (pad - 10))], fill=(20, 18, 17, 230), width=2)

    # 2. Individual 98x98 recessed obsidian cells with Blizzard's EXACT double-line
    #    warm antique-pewter/bronze rims (from inv_grid_crop.png!)
    grid_layer = Image.new("RGBA", (bw, bh), (0, 0, 0, 0))
    gd = ImageDraw.Draw(grid_layer)
    # Fill entire 980x392 interior base with dark shadow groove tone RGB(32, 26, 22)
    gd.rectangle((pad, pad, pad + gw - 1, pad + gh - 1), fill=(30, 25, 21, 255))

    for r in range(rows):
        for c in range(cols):
            x0 = pad + c * cell
            y0 = pad + r * cell
            x1 = x0 + cell - 1
            y1 = y0 + cell - 1
            # 1px dark groove separating adjacent cell rims (x0, y0, x1, y1)
            # Inside each cell: 2px warm antique-pewter rim RGB(116, 106, 98) on ALL 4 sides
            # (top/left slightly cooler/dimmer, bottom/right catching warm overhead light!)
            gd.rectangle((x0 + 1, y0 + 1, x1 - 1, y1 - 1), outline=(104, 95, 88, 240), width=2)
            # Brighter warm-pewter catchlight along bottom & right cell rim edges
            gd.line([(x0 + 2, y1 - 1), (x1 - 1, y1 - 1)], fill=(124, 114, 104, 245), width=2)
            gd.line([(x1 - 1, y0 + 2), (x1 - 1, y1 - 1)], fill=(120, 110, 100, 240), width=2)
            # 2px subtle inner top/left drop shadow inside cell cavity
            gd.rectangle((x0 + 3, y0 + 3, x1 - 3, y1 - 3), fill=(6, 6, 7, 255))
            gd.line([(x0 + 3, y0 + 3), (x1 - 3, y0 + 3)], fill=(20, 16, 13, 255), width=2)
            gd.line([(x0 + 3, y0 + 3), (x0 + 3, y1 - 3)], fill=(20, 16, 13, 255), width=2)

    # Modulate the pewter cell rims subtly with hammered-metal noise so they feel forged, not vector!
    gr, gg, gb, ga = grid_layer.split()
    gr = ImageMath.eval("convert(min(max(c * (0.86 + (mn/255.0)*0.26) + (fn-128.0)*0.025, 4.0), 255.0), 'L')",
                        c=gr.convert("F"), mn=metal_n, fn=fine_n)
    gg = ImageMath.eval("convert(min(max(c * (0.86 + (mn/255.0)*0.26) + (fn-128.0)*0.025, 4.0), 255.0), 'L')",
                        c=gg.convert("F"), mn=metal_n, fn=fine_n)
    gb = ImageMath.eval("convert(min(max(c * (0.86 + (mn/255.0)*0.26) + (fn-128.0)*0.025, 4.0), 255.0), 'L')",
                        c=gb.convert("F"), mn=metal_n, fn=fine_n)
    grid_layer = Image.merge("RGBA", (gr, gg, gb, ga))

    block = Image.alpha_composite(block, grid_layer)
    out = canvas.copy()
    out.alpha_composite(block, (grid_x - pad, grid_y - pad))
    return out


# ---------------------------------------------------------------------------
# 3. Carved Gothic Stone Alcove / Vignette Behind the Charm Pouch
# ---------------------------------------------------------------------------
def draw_carved_gothic_niche(
    canvas: Image.Image,
    box: tuple[int, int, int, int],
    seed: int = 404,
) -> Image.Image:
    """Carves a restrained, authentic D2R recessed dark-stone gothic vignette
    directly into the slate interior above the 10x4 charm grid."""
    x0, y0, x1, y1 = box
    nw, nh = x1 - x0, y1 - y0
    if nw <= 40 or nh <= 40:
        return canvas

    niche = Image.new("RGBA", (nw, nh), (0, 0, 0, 0))
    nd = ImageDraw.Draw(niche)

    # Gentle recessed darkening + soft ambient depth from edges (lets native-matched stone read clearly!)
    nd.rectangle((8, 8, nw - 9, nh - 9), fill=(5, 5, 6, 44))
    for i in range(44):
        a = int(68 * ((1.0 - i / 44.0) ** 1.9))
        nd.rectangle((8 + i, 8 + i, nw - 9 - i, nh - 9 - i), outline=(2, 2, 3, a))

    # Restrained sanctuary spotlight behind the pouch (lifts stone gently around the relic silhouette)
    glow = Image.new("RGBA", (nw, nh), (0, 0, 0, 0))
    cx, cy = nw // 2, nh // 2
    rx, ry = int(nw * 0.34), int(nh * 0.38)
    ImageDraw.Draw(glow).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=(82, 74, 62, 34))
    glow = glow.filter(ImageFilter.GaussianBlur(radius=min(nw, nh) // 5))
    niche = Image.alpha_composite(niche, glow)

    # Subtle carved dark-iron/stone inner molding + gothic stepped corners (echoing Character_Background!)
    mn = fbm_noise_f(nw, nh, seed, [(28, 0.45), (10, 0.35), (4, 0.20)])
    hmap = Image.new("L", (nw, nh), 128)
    hd = ImageDraw.Draw(hmap)
    hd.rectangle((10, 10, nw - 11, nh - 11), fill=94)
    # Recessed gothic corner brackets
    cs = 36
    for (cx0, cy0, sx, sy) in [(8, 8, 1, 1), (nw - 9, 8, -1, 1), (8, nh - 9, 1, -1), (nw - 9, nh - 9, -1, -1)]:
        pts = [
            (cx0, cy0),
            (cx0 + sx * cs, cy0),
            (cx0 + sx * cs, cy0 + sy * 8),
            (cx0 + sx * 16, cy0 + sy * 8),
            (cx0 + sx * 8, cy0 + sy * 16),
            (cx0 + sx * 8, cy0 + sy * cs),
            (cx0, cy0 + sy * cs),
        ]
        hd.polygon(pts, fill=162)
        hd.ellipse((cx0 + sx * 12 - 3, cy0 + sy * 12 - 3, cx0 + sx * 12 + 3, cy0 + sy * 12 + 3), fill=82)
    hd.rectangle((20, 20, nw - 21, nh - 21), outline=78, width=2)

    hmap_f = ImageMath.eval("h + (m - 128.0) * 0.14", h=hmap.convert("F"), m=mn)
    ar = ImageMath.eval("convert(min(max(44.0 + (m-128.0)*0.14, 14.0), 78.0), 'L')", m=mn)
    ag = ImageMath.eval("convert(min(max(43.0 + (m-128.0)*0.14, 14.0), 76.0), 'L')", m=mn)
    ab = ImageMath.eval("convert(min(max(45.0 + (m-128.0)*0.14, 15.0), 80.0), 'L')", m=mn)
    carved = shade_pbr_25d(
        height_f=hmap_f,
        albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
        roughness_f=0.84,
        metallic_f=0.14,
        bump_strength=0.85,
        ao_strength=0.60,
        ambient=(0.32, 0.32, 0.34),
        key_color=(0.92, 0.89, 0.85),
        spec_intensity=0.14,
    ).convert("RGBA")

    bmask = Image.new("L", (nw, nh), 0)
    bmd = ImageDraw.Draw(bmask)
    bmd.rectangle((3, 3, nw - 4, nh - 4), outline=215, width=12)
    bmd.rectangle((18, 18, nw - 19, nh - 19), outline=120, width=4)
    for (cx0, cy0, sx, sy) in [(8, 8, 1, 1), (nw - 9, 8, -1, 1), (8, nh - 9, 1, -1), (nw - 9, nh - 9, -1, -1)]:
        pts = [
            (cx0 - sx * 2, cy0 - sy * 2),
            (cx0 + sx * (cs + 3), cy0 - sy * 2),
            (cx0 + sx * (cs + 3), cy0 + sy * 12),
            (cx0 + sx * 12, cy0 + sy * (cs + 3)),
            (cx0 - sx * 2, cy0 + sy * (cs + 3)),
        ]
        bmd.polygon(pts, fill=225)
    bmask = bmask.filter(ImageFilter.GaussianBlur(radius=1.2))
    carved.putalpha(bmask)

    niche = Image.alpha_composite(niche, carved)
    out = canvas.copy()
    out.alpha_composite(niche, (x0, y0))
    return out


# ---------------------------------------------------------------------------
# 4. 2.5D PBR Painterly Leather Charm Pouch Relic (v2 — Refined 3D Volume,
#    Supple Tome-Style Saddle Leather, Forged Antique-Bronze Horadric Seal)
# ---------------------------------------------------------------------------
def _eval_cubic_bezier(p0, p1, p2, p3, steps=32):
    pts = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        x = (u**3) * p0[0] + 3 * (u**2) * t * p1[0] + 3 * u * (t**2) * p2[0] + (t**3) * p3[0]
        y = (u**3) * p0[1] + 3 * (u**2) * t * p1[1] + 3 * u * (t**2) * p2[1] + (t**3) * p3[1]
        pts.append((x, y))
    return pts


def make_charm_pouch_relic(size: int, seed: int = 777) -> Image.Image:
    """Renders a 2.5D normal-mapped weathered leather charm pouch relic with
    supple aged saddle leather, dramatic 3D spherical lighting & radial pleats,
    forged antique-bronze Horadric medallion, stitched gusset, braided drawstring,
    and an organic weathered bone/stone Grand Charm peeking from the dark cuff."""
    S = max(512, size * 2)  # 2x supersampling for crisp detail
    cx = S * 0.50
    cy = S * 0.555
    neck_y = S * 0.302

    # Fine aged saddle-leather micro-grain (tighter, subtler — like Blizzard's Tome of Town Portal!)
    pebble = fbm_noise_f(S, S, seed + 11, [(56, 0.25), (20, 0.25), (7, 0.30), (3, 0.20)])
    pores = ridged_noise_f(S, S, seed + 23, [(18, 0.40), (8, 0.35), (3, 0.25)], sharpness=2.1)
    scuffs = fbm_noise_f(S, S, seed + 37, [(96, 0.55), (38, 0.30), (14, 0.15)])
    metal_hammer = fbm_noise_f(S, S, seed + 53, [(32, 0.45), (12, 0.35), (4, 0.20)])

    # -----------------------------------------------------------------------
    # A. Plump, Full-Bellied Medieval Leather Pouch Silhouette
    # -----------------------------------------------------------------------
    body_pts = []
    n_steps = 128
    for i in range(n_steps):
        ang = (2.0 * math.pi * i) / n_steps
        ca, sa = math.cos(ang), math.sin(ang)
        if sa >= 0:
            # Rounder, fuller weighted medieval sack (less pointy lower corners!)
            rx = S * (0.292 + 0.026 * math.sin(sa * math.pi * 0.92))
            ry = S * (0.290 - 0.012 * (sa ** 2))
        else:
            # Graceful concave sweep inward to the cinched drawstring collar
            up = -sa
            rx = S * (0.292 * (1.0 - 0.57 * (up ** 1.28)))
            ry = S * 0.262
        asym = S * (0.006 * math.sin(ang * 3.0 + 0.4) + 0.004 * math.cos(ang * 5.0 - 0.2))
        body_pts.append((cx + ca * (rx + asym), cy + sa * ry))

    body_mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(body_mask).polygon(body_pts, fill=255)
    body_mask_soft = body_mask.filter(ImageFilter.GaussianBlur(radius=1.2))

    # Layered gathered leather top cuff (back throat darker, front ruffled folds sculpted)
    cuff_back_pts = [
        (cx - S * 0.138, S * 0.222),
        (cx - S * 0.100, S * 0.160),
        (cx - S * 0.042, S * 0.174),
        (cx + S * 0.012, S * 0.152),
        (cx + S * 0.072, S * 0.168),
        (cx + S * 0.132, S * 0.206),
        (cx + S * 0.118, neck_y + S * 0.018),
        (cx - S * 0.118, neck_y + S * 0.018),
    ]
    cuff_front_pts = [
        (cx - S * 0.148, S * 0.224),
        (cx - S * 0.118, S * 0.194),
        (cx - S * 0.074, S * 0.230),
        (cx - S * 0.030, S * 0.198),
        (cx + S * 0.018, S * 0.232),
        (cx + S * 0.068, S * 0.196),
        (cx + S * 0.115, S * 0.224),
        (cx + S * 0.142, S * 0.212),
        (cx + S * 0.122, neck_y + S * 0.020),
        (cx - S * 0.122, neck_y + S * 0.020),
    ]
    cuff_back_mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(cuff_back_mask).polygon(cuff_back_pts, fill=255)
    cuff_front_mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(cuff_front_mask).polygon(cuff_front_pts, fill=255)

    # Organic weathered carved stone/bone Grand Charm peeking softly from inside the pouch mouth
    # Rounded organic carved tablet silhouette (matching real D2R Grand Charms — NOT a sharp tag!)
    charm_pts = [
        (cx - S * 0.022, S * 0.136),
        (cx - S * 0.008, S * 0.122),
        (cx + S * 0.018, S * 0.116),
        (cx + S * 0.044, S * 0.124),
        (cx + S * 0.056, S * 0.140),
        (cx + S * 0.046, S * 0.242),
        (cx - S * 0.032, S * 0.236),
    ]
    charm_mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(charm_mask).polygon(charm_pts, fill=255)

    full_mask = ImageChops.lighter(body_mask, ImageChops.lighter(cuff_back_mask, cuff_front_mask))
    full_mask = ImageChops.lighter(full_mask, charm_mask)

    # -----------------------------------------------------------------------
    # B. Sculpt Dramatic 3D Spherical Volume + Deep Radial Gathered Pleats
    # -----------------------------------------------------------------------
    hs = S // 2
    dome_bytes = bytearray(hs * hs)
    pleat_bytes = bytearray(hs * hs)
    gusset_bytes = bytearray(hs * hs)
    macro_shade_bytes = bytearray(hs * hs)  # Macro 3D directional lighting & heavy core shadow!

    hcx, hcy = hs * 0.50, hs * 0.555
    hneck = hs * 0.302
    inv_rx = 1.0 / (hs * 0.305)
    inv_ry = 1.0 / (hs * 0.292)

    for y in range(hs):
        dy = (y - hcy) * inv_ry
        dy2 = dy * dy
        yn = (y - hneck) / (hs * 0.54)
        yn_c = max(0.0, min(1.0, yn))
        row_off = y * hs
        for x in range(hs):
            dx = (x - hcx) * inv_rx
            r2 = dx * dx + dy2

            # High-relief plump 3D sphere dome (steeper curvature near silhouette edges!)
            if r2 < 1.08:
                z_sph = math.sqrt(max(0.0, 1.0 - min(1.0, r2 * 0.92)))
                dome_val = (z_sph ** 0.78) * (1.0 + 0.12 * max(0.0, dy) * (1.0 - min(1.0, abs(dx))))
                dome_bytes[row_off + x] = min(255, int(dome_val * 235))

                # Compute analytical 3D sphere normal for dramatic macro lighting + core shadow + rim light!
                nx_s = dx * 0.92
                ny_s = dy * 0.92
                nz_s = max(0.08, z_sph)
                nlen = math.sqrt(nx_s * nx_s + ny_s * ny_s + nz_s * nz_s)
                nx_s /= nlen
                ny_s /= nlen
                nz_s /= nlen
                # Upper-left warm torchlight (-0.52, -0.62, 0.58)
                ndotl = max(0.0, nx_s * (-0.52) + ny_s * (-0.62) + nz_s * 0.58)
                # Subtle lower-right rim separation bounce so dark right edge reads cleanly over dark stone
                rim = max(0.0, nx_s * 0.75 + ny_s * 0.30 + nz_s * 0.15) * ((1.0 - nz_s) ** 1.6) * 0.38
                # Dramatic falloff from warm lit upper-left (1.38) to deep espresso lower-right (0.36)
                m_lit = 0.34 + 1.02 * (ndotl ** 1.15) + rim
                macro_shade_bytes[row_off + x] = max(0, min(255, int(m_lit * 165)))
            else:
                dome_bytes[row_off + x] = 0
                macro_shade_bytes[row_off + x] = 85

            # 7 Deep radial gathered pleats radiating down from the cinched collar
            dx_neck = (x - hcx) / (hs * (0.105 + 0.22 * yn_c))
            pleat_env = math.exp(-((yn_c - 0.18) ** 2) / 0.16) * (1.0 if yn >= -0.06 else 0.0)
            pleat_wave = math.cos(dx_neck * math.pi * 4.4 + 0.22 * math.sin(yn_c * 3.2))
            # Sharp pinched troughs, plump rounded fold ridges
            pleat_shaped = (pleat_wave + 0.38 * (pleat_wave * pleat_wave - 0.5)) * pleat_env
            pleat_bytes[row_off + x] = max(0, min(255, int(128 + pleat_shaped * 96)))

            # Curved lower leather reinforcement boot/gusset panel
            g_curve = 0.32 + 0.22 * (dx * dx)
            if dy > g_curve:
                gusset_bytes[row_off + x] = int(min(1.0, (dy - g_curve) / 0.042) * 255)
            else:
                gusset_bytes[row_off + x] = 0

    dome_f = Image.frombytes("L", (hs, hs), bytes(dome_bytes)).resize((S, S), Image.Resampling.BICUBIC).convert("F")
    pleat_f = Image.frombytes("L", (hs, hs), bytes(pleat_bytes)).resize((S, S), Image.Resampling.BICUBIC).convert("F")
    gusset_f = Image.frombytes("L", (hs, hs), bytes(gusset_bytes)).resize((S, S), Image.Resampling.BICUBIC).convert("F")
    macro_f = Image.frombytes("L", (hs, hs), bytes(macro_shade_bytes)).resize((S, S), Image.Resampling.BICUBIC).convert("F")

    # Ruffled leather cuff heightmap
    cuff_h = Image.new("L", (S, S), 0)
    chd = ImageDraw.Draw(cuff_h)
    chd.polygon(cuff_back_pts, fill=88)
    chd.ellipse((cx - S * 0.100, S * 0.178, cx + S * 0.100, S * 0.250), fill=32)
    chd.polygon(cuff_front_pts, fill=148)
    for k, fx in enumerate([-0.095, -0.052, -0.008, 0.038, 0.086]):
        x_top = cx + S * fx * 1.12
        x_bot = cx + S * fx * 0.70
        chd.line([(x_top, S * 0.204), (x_bot, neck_y)], fill=186 if k % 2 == 0 else 104, width=max(10, S // 42))
    cuff_h = cuff_h.filter(ImageFilter.GaussianBlur(radius=S / 110.0))

    # Saddle-stitched waxed-linen seams along curved gusset & lower hem
    stitch_h = Image.new("L", (S, S), 128)
    stitch_mask = Image.new("L", (S, S), 0)
    shd = ImageDraw.Draw(stitch_h)
    smd = ImageDraw.Draw(stitch_mask)

    gusset_pts = []
    for i in range(41):
        t = -0.90 + 1.80 * (i / 40.0)
        sx = cx + t * (S * 0.295)
        sy = cy + (0.32 + 0.22 * t * t) * (S * 0.292) + S * 0.015
        gusset_pts.append((sx, sy))
    shd.line(gusset_pts, fill=82, width=max(3, S // 190))
    for i in range(1, len(gusset_pts) - 1, 2):
        p_a = gusset_pts[i]
        p_b = gusset_pts[min(len(gusset_pts) - 1, i + 1)]
        mx = p_a[0] + (p_b[0] - p_a[0]) * 0.66
        my = p_a[1] + (p_b[1] - p_a[1]) * 0.66
        shd.line([p_a, (mx, my)], fill=208, width=max(3, S // 165))
        smd.line([p_a, (mx, my)], fill=225, width=max(3, S // 165))

    hem_pts = []
    for i in range(29):
        t = -0.74 + 1.48 * (i / 28.0)
        sx = cx + t * (S * 0.275)
        sy = cy + (0.66 + 0.14 * (1.0 - t * t)) * (S * 0.292)
        hem_pts.append((sx, sy))
    shd.line(hem_pts, fill=88, width=max(3, S // 200))
    for i in range(1, len(hem_pts) - 1, 2):
        p_a = hem_pts[i]
        p_b = hem_pts[min(len(hem_pts) - 1, i + 1)]
        mx = p_a[0] + (p_b[0] - p_a[0]) * 0.64
        my = p_a[1] + (p_b[1] - p_a[1]) * 0.64
        shd.line([p_a, (mx, my)], fill=198, width=max(3, S // 180))
        smd.line([p_a, (mx, my)], fill=195, width=max(3, S // 180))
    stitch_h = stitch_h.filter(ImageFilter.GaussianBlur(radius=0.8))

    # Combine leather heightmap: STRONG macro dome + deep pleats + REFINED fine saddle-leather pebble grain!
    bm_f = body_mask.filter(ImageFilter.GaussianBlur(radius=2.2)).convert("F")
    cm_f = cuff_front_mask.filter(ImageFilter.GaussianBlur(radius=1.5)).convert("F")
    cbm_f = cuff_back_mask.filter(ImageFilter.GaussianBlur(radius=1.5)).convert("F")

    leather_h = ImageMath.eval(
        "(dome * 0.92 + (pleat - 128.0) * 0.56 + gusset * 0.068 + (st - 128.0) * 0.24) * (bm / 255.0)"
        " + ch * max(cm, cbm) / 255.0 * (1.0 - bm / 255.0 * 0.68)"
        " + (peb - 128.0) * 0.068 - (por - 128.0) * 0.042",
        dome=dome_f, pleat=pleat_f, gusset=gusset_f, st=stitch_h.convert("F"),
        bm=bm_f, ch=cuff_h.convert("F"), cm=cm_f, cbm=cbm_f, peb=pebble, por=pores,
    )

    # -----------------------------------------------------------------------
    # C. Rich Aged Tome-Style Saddle Leather Albedo + Macro 3D Shading
    # -----------------------------------------------------------------------
    st_f = stitch_mask.convert("F")
    wear = ImageMath.eval(
        "max((dome - 115.0) / 115.0, 0.0) * 0.55 + max((pleat - 128.0) / 110.0, 0.0) * 0.45",
        dome=dome_f, pleat=pleat_f,
    )
    throat_mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(throat_mask).ellipse((cx - S * 0.105, S * 0.172, cx + S * 0.105, S * 0.254), fill=255)
    throat_mask = ImageChops.subtract(throat_mask, cuff_front_mask).filter(ImageFilter.GaussianBlur(radius=3.5))
    th_f = throat_mask.convert("F")

    # Apply macro 3D spherical light multiplier right into the leather shading so left/top glows warm
    # and right/bottom plunges into rich oiled dark espresso!
    lr = ImageMath.eval(
        "convert(min(max((82.0 + wear*34.0 - gus*0.085 + (sc-128.0)*0.22 + (peb-128.0)*0.075 - (por-128.0)*0.075) * (1.0 - th/300.0) * (1.0 - st/255.0) + 148.0*(st/255.0), 10.0), 200.0), 'L')",
        wear=wear, gus=gusset_f, sc=scuffs, peb=pebble, por=pores, th=th_f, st=st_f,
    )
    lg = ImageMath.eval(
        "convert(min(max((46.0 + wear*20.0 - gus*0.058 + (sc-128.0)*0.15 + (peb-128.0)*0.050 - (por-128.0)*0.048) * (1.0 - th/300.0) * (1.0 - st/255.0) + 124.0*(st/255.0), 6.0), 165.0), 'L')",
        wear=wear, gus=gusset_f, sc=scuffs, peb=pebble, por=pores, th=th_f, st=st_f,
    )
    lb = ImageMath.eval(
        "convert(min(max((25.0 + wear*10.0 - gus*0.028 + (sc-128.0)*0.09 + (peb-128.0)*0.032 - (por-128.0)*0.028) * (1.0 - th/300.0) * (1.0 - st/255.0) + 84.0*(st/255.0), 4.0), 122.0), 'L')",
        wear=wear, gus=gusset_f, sc=scuffs, peb=pebble, por=pores, th=th_f, st=st_f,
    )
    leather_albedo = Image.merge("RGB", (lr, lg, lb))

    leather_rough = ImageMath.eval(
        "min(max(0.66 - wear*0.26 + (por - 128.0)*0.0010, 0.34), 0.86)",
        wear=wear, por=pores,
    )

    leather_pbr = shade_pbr_25d(
        height_f=leather_h,
        albedo_rgb=leather_albedo,
        roughness_f=leather_rough,
        metallic_f=0.05,
        bump_strength=1.18,
        ao_strength=0.76,
        ambient=(0.24, 0.21, 0.21),
        key_dir=(-0.52, -0.66, 0.54),
        key_color=(1.26, 1.08, 0.86),
        fill_dir=(0.66, 0.24, 0.38),
        fill_color=(0.26, 0.30, 0.38),
        spec_intensity=0.46,
    )

    # Blend macro spherical volume shading into the body so the pouch has unmistakable heavy 3D mass!
    pr, pg, pb = (c.convert("F") for c in leather_pbr.split())
    # Apply macro volume only on the pouch body (keep cuff brightly readable)
    vol_mult = ImageMath.eval("(1.0 - bm/255.0) * 0.96 + (bm/255.0) * (0.28 + (mf / 165.0) * 0.86)", bm=bm_f, mf=macro_f)
    pr2 = ImageMath.eval("convert(min(max(c * vm, 0.0), 255.0), 'L')", c=pr, vm=vol_mult)
    pg2 = ImageMath.eval("convert(min(max(c * vm, 0.0), 255.0), 'L')", c=pg, vm=vol_mult)
    pb2 = ImageMath.eval("convert(min(max(c * vm, 0.0), 255.0), 'L')", c=pb, vm=vol_mult)
    leather_lit = Image.merge("RGB", (pr2, pg2, pb2)).convert("RGBA")

    # Add deep shadow tucked right underneath the front cuff lip & pinched neck
    neck_ao = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(neck_ao).ellipse(
        (cx - S * 0.16, neck_y - S * 0.01, cx + S * 0.16, neck_y + S * 0.09),
        fill=(8, 4, 2, 160),
    )
    neck_ao = neck_ao.filter(ImageFilter.GaussianBlur(radius=S / 36.0))
    leather_lit = Image.alpha_composite(leather_lit, neck_ao)

    leather_alpha = ImageChops.lighter(body_mask_soft, ImageChops.lighter(cuff_back_mask, cuff_front_mask))
    leather_lit.putalpha(leather_alpha)

    # -----------------------------------------------------------------------
    # D. Organic Weathered Bone/Stone Grand Charm Peeking from Shadowed Mouth
    # -----------------------------------------------------------------------
    charm_h = Image.new("L", (S, S), 0)
    cd = ImageDraw.Draw(charm_h)
    cd.polygon(charm_pts, fill=158)
    inner_charm = [
        (cx - S * 0.015, S * 0.142),
        (cx + S * 0.016, S * 0.128),
        (cx + S * 0.044, S * 0.146),
        (cx + S * 0.036, S * 0.232),
        (cx - S * 0.022, S * 0.228),
    ]
    cd.polygon(inner_charm, fill=198)
    # Incised Horadric rune glyph carved into the bone/stone talisman
    cd.line([(cx + S * 0.016, S * 0.148), (cx + S * 0.008, S * 0.208)], fill=90, width=max(3, S // 185))
    cd.line([(cx - S * 0.002, S * 0.168), (cx + S * 0.032, S * 0.175)], fill=90, width=max(3, S // 195))
    cd.line([(cx + S * 0.014, S * 0.160), (cx + S * 0.030, S * 0.192)], fill=90, width=max(3, S // 205))
    charm_hf = ImageMath.eval("h + (m - 128.0) * 0.10", h=charm_h.filter(ImageFilter.GaussianBlur(1.4)).convert("F"), m=metal_hammer)

    # Aged carved bone/parchment-stone palette matching D2R Grand Charms in screenshot
    cr = ImageMath.eval("convert(min(max(134.0 + (m - 128.0)*0.22, 48.0), 186.0), 'L')", m=metal_hammer)
    cg = ImageMath.eval("convert(min(max(115.0 + (m - 128.0)*0.19, 42.0), 164.0), 'L')", m=metal_hammer)
    cb = ImageMath.eval("convert(min(max(86.0  + (m - 128.0)*0.15, 30.0), 128.0), 'L')", m=metal_hammer)
    charm_lit = shade_pbr_25d(
        height_f=charm_hf,
        albedo_rgb=Image.merge("RGB", (cr, cg, cb)),
        roughness_f=0.62,
        metallic_f=0.10,
        bump_strength=1.10,
        ao_strength=0.62,
        key_color=(1.15, 1.02, 0.84),
        spec_intensity=0.22,
    ).convert("RGBA")
    charm_shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(charm_shadow).rectangle((0, int(S * 0.180), S, int(S * 0.265)), fill=(10, 6, 3, 180))
    charm_shadow = charm_shadow.filter(ImageFilter.GaussianBlur(radius=S / 44.0))
    charm_lit = Image.alpha_composite(charm_lit, charm_shadow)
    charm_lit.putalpha(ImageChops.subtract(charm_mask, cuff_front_mask))

    # -----------------------------------------------------------------------
    # E. Forged Antique-Bronze & Dark-Iron Horadric Medallion
    #    Desaturated Blizzard antique gold RGB(171, 156, 119) / (82, 68, 40)
    # -----------------------------------------------------------------------
    med_cx = int(cx)
    med_cy = int(cy + S * 0.024)
    med_r = int(S * 0.114)

    med_h = Image.new("L", (S, S), 0)
    med_mask = Image.new("L", (S, S), 0)
    med_met = Image.new("L", (S, S), 0)
    med_gold = Image.new("L", (S, S), 0)

    mhd = ImageDraw.Draw(med_h)
    mmd = ImageDraw.Draw(med_mask)
    mmtd = ImageDraw.Draw(med_met)
    mgd = ImageDraw.Draw(med_gold)

    # Outer dark stitched leather bezel ring
    r_bezel = int(med_r * 1.14)
    mmd.ellipse((med_cx - r_bezel, med_cy - r_bezel, med_cx + r_bezel, med_cy + r_bezel), fill=255)
    mhd.ellipse((med_cx - r_bezel, med_cy - r_bezel, med_cx + r_bezel, med_cy + r_bezel), fill=116)

    # Outer beveled forged antique-bronze ring (smooth sculpted metal!)
    mhd.ellipse((med_cx - med_r, med_cy - med_r, med_cx + med_r, med_cy + med_r), fill=216)
    mmtd.ellipse((med_cx - med_r, med_cy - med_r, med_cx + med_r, med_cy + med_r), fill=235)
    mgd.ellipse((med_cx - med_r, med_cy - med_r, med_cx + med_r, med_cy + med_r), fill=242)

    # Recessed dark hammered-iron inner dish
    r_in = int(med_r * 0.80)
    mhd.ellipse((med_cx - r_in, med_cy - r_in, med_cx + r_in, med_cy + r_in), fill=94)
    mgd.ellipse((med_cx - r_in, med_cy - r_in, med_cx + r_in, med_cy + r_in), fill=24)

    # Inner bronze border ring
    r_in2 = int(med_r * 0.72)
    mhd.ellipse((med_cx - r_in2, med_cy - r_in2, med_cx + r_in2, med_cy + r_in2), outline=188, width=max(4, S // 165))
    mgd.ellipse((med_cx - r_in2, med_cy - r_in2, med_cx + r_in2, med_cy + r_in2), outline=212, width=max(4, S // 165))

    # Carved Horadric Gothic Quatrefoil Arcs (echoing the Horadric Cube motif!)
    q_off = int(med_r * 0.42)
    q_r = int(med_r * 0.30)
    for dx_q, dy_q in [(-q_off, 0), (q_off, 0), (0, -q_off), (0, q_off)]:
        mhd.ellipse((med_cx + dx_q - q_r, med_cy + dy_q - q_r, med_cx + dx_q + q_r, med_cy + dy_q + q_r),
                    outline=194, width=max(4, S // 155))
        mgd.ellipse((med_cx + dx_q - q_r, med_cy + dy_q - q_r, med_cx + dx_q + q_r, med_cy + dy_q + q_r),
                    outline=220, width=max(4, S // 155))

    # Raised Horadric elongated diamond crest
    d_h = int(med_r * 0.64)
    d_w = int(med_r * 0.38)
    diam_outer = [(med_cx, med_cy - d_h), (med_cx + d_w, med_cy), (med_cx, med_cy + d_h), (med_cx - d_w, med_cy)]
    diam_mid = [(med_cx, med_cy - int(d_h * 0.66)), (med_cx + int(d_w * 0.62), med_cy),
                (med_cx, med_cy + int(d_h * 0.66)), (med_cx - int(d_w * 0.62), med_cy)]
    diam_core = [(med_cx, med_cy - int(d_h * 0.32)), (med_cx + int(d_w * 0.30), med_cy),
                 (med_cx, med_cy + int(d_h * 0.32)), (med_cx - int(d_w * 0.30), med_cy)]
    mhd.polygon(diam_outer, fill=202)
    mgd.polygon(diam_outer, fill=245)
    mhd.polygon(diam_mid, fill=128)
    mgd.polygon(diam_mid, fill=68)
    mhd.polygon(diam_core, fill=238)
    mgd.polygon(diam_core, fill=255)

    # 4 cardinal forged rivets
    rv_dist = int(med_r * 0.90)
    rv_r = max(5, int(S * 0.010))
    for rx_o, ry_o in [(0, -rv_dist), (rv_dist, 0), (0, rv_dist), (-rv_dist, 0)]:
        mhd.ellipse((med_cx + rx_o - rv_r, med_cy + ry_o - rv_r, med_cx + rx_o + rv_r, med_cy + ry_o + rv_r), fill=248)
        mgd.ellipse((med_cx + rx_o - rv_r, med_cy + ry_o - rv_r, med_cx + rx_o + rv_r, med_cy + ry_o + rv_r), fill=170)

    # Smoother forged metal micro-bump (0.07 instead of 0.18 -> sleek cast bronze, NOT gravelly!)
    med_hf = ImageMath.eval(
        "h + (mh - 128.0) * 0.075",
        h=med_h.filter(ImageFilter.GaussianBlur(radius=1.8)).convert("F"),
        mh=metal_hammer,
    )
    gf = med_gold.filter(ImageFilter.GaussianBlur(radius=1.0)).convert("F")
    mtf = ImageMath.eval("m / 255.0 * 0.84", m=med_met.convert("F"))
    mrough = ImageMath.eval("0.56 - (g / 255.0) * 0.30 + (mh - 128.0) * 0.0008", g=gf, mh=metal_hammer)

    # Grim desaturated Blizzard antique bronze RGB(154, 138, 96) over dark iron RGB(40, 39, 38)
    mr = ImageMath.eval("convert(min(max((38.0 + (g/255.0)*118.0) + (mh-128.0)*0.14, 12.0), 205.0), 'L')", g=gf, mh=metal_hammer)
    mg = ImageMath.eval("convert(min(max((36.0 + (g/255.0)*102.0) + (mh-128.0)*0.12, 11.0), 188.0), 'L')", g=gf, mh=metal_hammer)
    mb = ImageMath.eval("convert(min(max((35.0 + (g/255.0)*60.0)  + (mh-128.0)*0.09, 10.0), 142.0), 'L')", g=gf, mh=metal_hammer)

    med_lit = shade_pbr_25d(
        height_f=med_hf,
        albedo_rgb=Image.merge("RGB", (mr, mg, mb)),
        roughness_f=mrough,
        metallic_f=mtf,
        bump_strength=1.35,
        ao_strength=0.75,
        ambient=(0.24, 0.23, 0.22),
        key_dir=(-0.50, -0.68, 0.54),
        key_color=(1.22, 1.12, 0.94),
        fill_dir=(0.60, 0.30, 0.42),
        fill_color=(0.28, 0.29, 0.33),
        spec_intensity=0.68,
    ).convert("RGBA")
    med_lit.putalpha(med_mask.filter(ImageFilter.GaussianBlur(radius=1.0)))

    med_shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(med_shadow).ellipse(
        (med_cx - r_bezel + 8, med_cy - r_bezel + 11, med_cx + r_bezel + 8, med_cy + r_bezel + 11),
        fill=(5, 3, 2, 185),
    )
    med_shadow = med_shadow.filter(ImageFilter.GaussianBlur(radius=S / 62.0))

    # -----------------------------------------------------------------------
    # F. Double-Wrapped Braided Drawstring + Forged Bronze Clasp & Aglets
    # -----------------------------------------------------------------------
    cord_h = Image.new("L", (S, S), 0)
    cord_mask = Image.new("L", (S, S), 0)
    cord_metal = Image.new("L", (S, S), 0)
    chd2 = ImageDraw.Draw(cord_h)
    cmd2 = ImageDraw.Draw(cord_mask)
    cmtd2 = ImageDraw.Draw(cord_metal)

    left_cord = _eval_cubic_bezier(
        (cx - S * 0.012, neck_y + S * 0.015),
        (cx - S * 0.056, neck_y + S * 0.075),
        (cx - S * 0.138, neck_y + S * 0.115),
        (cx - S * 0.168, neck_y + S * 0.212),
        steps=36,
    )
    right_cord = _eval_cubic_bezier(
        (cx + S * 0.012, neck_y + S * 0.015),
        (cx + S * 0.072, neck_y + S * 0.068),
        (cx + S * 0.132, neck_y + S * 0.125),
        (cx + S * 0.156, neck_y + S * 0.194),
        steps=36,
    )
    cw = max(12, int(S * 0.020))
    for path in (left_cord, right_cord):
        for i in range(len(path) - 1):
            p0, p1 = path[i], path[i + 1]
            cmd2.line([p0, p1], fill=255, width=cw)
            chd2.line([p0, p1], fill=135, width=cw)
            chd2.line([p0, p1], fill=185, width=max(4, cw // 2))
            if i % 2 == 0:
                tx = (p0[0] + p1[0]) * 0.5
                ty = (p0[1] + p1[1]) * 0.5
                chd2.ellipse((tx - cw * 0.40, ty - cw * 0.40, tx + cw * 0.40, ty + cw * 0.40), fill=220)

    # Tapered forged antique-bronze aglets
    for path, tilt in [(left_cord, -0.22), (right_cord, 0.25)]:
        ex, ey = path[-1]
        ag_pts = [
            (ex - S * 0.013, ey - S * 0.008),
            (ex + S * 0.013, ey - S * 0.008),
            (ex + S * 0.020 + S * tilt * 0.03, ey + S * 0.042),
            (ex + S * tilt * 0.04, ey + S * 0.054),
            (ex - S * 0.020 + S * tilt * 0.03, ey + S * 0.042),
        ]
        cmd2.polygon(ag_pts, fill=255)
        cmtd2.polygon(ag_pts, fill=255)
        chd2.polygon(ag_pts, fill=226)
        chd2.ellipse((ex - S * 0.017, ey - S * 0.011, ex + S * 0.017, ey + S * 0.007), fill=248)
        cmd2.ellipse((ex - S * 0.017, ey - S * 0.011, ex + S * 0.017, ey + S * 0.007), fill=255)
        cmtd2.ellipse((ex - S * 0.017, ey - S * 0.011, ex + S * 0.017, ey + S * 0.007), fill=255)

    # Double-wrapped cinched leather collar
    neck_hw = S * 0.130
    wrap_r = max(12, int(S * 0.020))
    for wy_off in (-S * 0.013, S * 0.013):
        wrap_pts = []
        for i in range(25):
            t = -1.0 + 2.0 * (i / 24.0)
            wx = cx + t * neck_hw
            wy = neck_y + wy_off + (1.0 - t * t) * (S * 0.014)
            wrap_pts.append((wx, wy))
        for i in range(len(wrap_pts) - 1):
            p0, p1 = wrap_pts[i], wrap_pts[i + 1]
            cmd2.line([p0, p1], fill=255, width=wrap_r)
            chd2.line([p0, p1], fill=145, width=wrap_r)
            chd2.line([p0, p1], fill=198, width=max(4, wrap_r // 2))
            if i % 2 == 0:
                chd2.line([(p0[0] - 4, p0[1] - wrap_r * 0.40), (p1[0] + 4, p1[1] + wrap_r * 0.40)],
                          fill=232, width=max(4, S // 165))

    # Central forged antique-bronze cinch bead / gothic toggle clasp
    cl_rx, cl_ry = int(S * 0.036), int(S * 0.034)
    cl_y = int(neck_y + S * 0.013)
    cl_box = (int(cx) - cl_rx, cl_y - cl_ry, int(cx) + cl_rx, cl_y + cl_ry)
    cmd2.rounded_rectangle(cl_box, radius=cl_rx // 2, fill=255)
    cmtd2.rounded_rectangle(cl_box, radius=cl_rx // 2, fill=255)
    chd2.rounded_rectangle(cl_box, radius=cl_rx // 2, fill=232)
    chd2.line([(int(cx) - cl_rx + 5, cl_y - cl_ry // 2), (int(cx) + cl_rx - 5, cl_y - cl_ry // 2)], fill=142, width=4)
    chd2.line([(int(cx) - cl_rx + 5, cl_y + cl_ry // 2), (int(cx) + cl_rx - 5, cl_y + cl_ry // 2)], fill=142, width=4)
    b_d = cl_rx // 2
    chd2.polygon([(int(cx), cl_y - b_d), (int(cx) + b_d, cl_y), (int(cx), cl_y + b_d), (int(cx) - b_d, cl_y)], fill=255)

    cord_hf = ImageMath.eval(
        "h + (mh - 128.0) * 0.07",
        h=cord_h.filter(ImageFilter.GaussianBlur(radius=1.6)).convert("F"),
        mh=metal_hammer,
    )
    cmf = cord_metal.filter(ImageFilter.GaussianBlur(radius=0.8)).convert("F")
    c_met = ImageMath.eval("(m / 255.0) * 0.85", m=cmf)
    c_rough = ImageMath.eval("0.68 - (m / 255.0) * 0.38", m=cmf)
    # Dark oiled rawhide cord (96, 62, 34) + grim desaturated antique bronze (158, 140, 96)
    cr2 = ImageMath.eval("convert(min(max(96.0 + (m/255.0)*62.0 + (mh-128.0)*0.12, 18.0), 208.0), 'L')", m=cmf, mh=metal_hammer)
    cg2 = ImageMath.eval("convert(min(max(62.0 + (m/255.0)*78.0 + (mh-128.0)*0.10, 14.0), 188.0), 'L')", m=cmf, mh=metal_hammer)
    cb2 = ImageMath.eval("convert(min(max(34.0 + (m/255.0)*62.0 + (mh-128.0)*0.08, 9.0),  142.0), 'L')", m=cmf, mh=metal_hammer)

    cord_lit = shade_pbr_25d(
        height_f=cord_hf,
        albedo_rgb=Image.merge("RGB", (cr2, cg2, cb2)),
        roughness_f=c_rough,
        metallic_f=c_met,
        bump_strength=1.35,
        ao_strength=0.72,
        ambient=(0.24, 0.22, 0.21),
        key_dir=(-0.50, -0.68, 0.54),
        key_color=(1.22, 1.12, 0.92),
        fill_dir=(0.60, 0.30, 0.42),
        fill_color=(0.26, 0.28, 0.32),
        spec_intensity=0.66,
    ).convert("RGBA")
    cord_lit.putalpha(cord_mask.filter(ImageFilter.GaussianBlur(radius=1.0)))

    cord_sh_mask = ImageChops.offset(cord_mask, int(S * 0.012), int(S * 0.018)).filter(ImageFilter.GaussianBlur(radius=S / 55.0))
    cord_sh_clipped = ImageChops.multiply(cord_sh_mask, body_mask)
    cord_shadow = Image.new("RGBA", (S, S), (5, 3, 2, 0))
    cord_shadow.putalpha(ImageMath.eval("convert(min(a * 0.78, 195.0), 'L')", a=cord_sh_clipped.convert("F")))

    # -----------------------------------------------------------------------
    # G. Composite All Relic Layers + Grounded Cast Shadow onto Stone
    # -----------------------------------------------------------------------
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))

    cast_mask = ImageChops.offset(full_mask, int(S * 0.030), int(S * 0.038)).filter(ImageFilter.GaussianBlur(radius=S / 20.0))
    cast_sh = Image.new("RGBA", (S, S), (2, 2, 3, 0))
    cast_sh.putalpha(ImageMath.eval("convert(min(a * 0.88, 222.0), 'L')", a=cast_mask.convert("F")))
    out = Image.alpha_composite(out, cast_sh)

    ao_mask = full_mask.filter(ImageFilter.GaussianBlur(radius=S / 52.0))
    contact_sh = Image.new("RGBA", (S, S), (3, 2, 2, 0))
    contact_sh.putalpha(ImageMath.eval("convert(min(a * 0.72, 185.0), 'L')", a=ao_mask.convert("F")))
    out = Image.alpha_composite(out, contact_sh)

    back_only_mask = ImageChops.subtract(cuff_back_mask, ImageChops.lighter(body_mask, cuff_front_mask))
    back_cuff = leather_lit.copy()
    back_cuff.putalpha(back_only_mask)
    out = Image.alpha_composite(out, back_cuff)
    out = Image.alpha_composite(out, charm_lit)

    front_leather = leather_lit.copy()
    front_leather.putalpha(ImageChops.lighter(body_mask_soft, cuff_front_mask))
    out = Image.alpha_composite(out, front_leather)

    out = Image.alpha_composite(out, med_shadow)
    out = Image.alpha_composite(out, med_lit)

    out = Image.alpha_composite(out, cord_shadow)
    out = Image.alpha_composite(out, cord_lit)

    return out.resize((size, size), Image.Resampling.LANCZOS)


# ---------------------------------------------------------------------------
# 5. Public Sprite Generators (Exact Coordinates from @asset-scout Spec #5)
# ---------------------------------------------------------------------------
def _mirror_tile_stone(tex: Image.Image, w: int, h: int, seed: int = 101) -> Image.Image:
    """Organic non-repeating weathered grey inventory stone fill built from Attachment 1
    via overlapping softly-feathered patches (zero mirror/Rorschach seams) + crisp fine grain."""
    base_tex = tex.convert("RGBA")
    # Scale up ~2.4x so stone rock scale matches native 1162x1507 Player Inventory
    patch = base_tex.resize((int(base_tex.width * 2.4), int(base_tex.height * 2.4)), Image.Resampling.LANCZOS)
    pw, ph = patch.size

    # Start with a softly blurred stretched base matching exact average tone
    out = base_tex.resize((w, h), Image.Resampling.LANCZOS).filter(ImageFilter.GaussianBlur(radius=12))

    # Build a smooth feathered mask for seamless patch blending
    feather = min(pw, ph) // 4
    mask = Image.new("L", (pw, ph), 255)
    md = ImageDraw.Draw(mask)
    for i in range(feather):
        v = int(round((i / float(feather)) * 255))
        md.rectangle((i, i, pw - 1 - i, ph - 1 - i), outline=v, width=1)

    variants = [
        patch,
        patch.transpose(Image.Transpose.FLIP_LEFT_RIGHT),
        patch.transpose(Image.Transpose.FLIP_TOP_BOTTOM),
        patch.transpose(Image.Transpose.ROTATE_180),
    ]
    rng = random.Random(seed)
    step_x = pw // 2
    step_y = ph // 2
    for gy in range(-step_y, h + step_y, step_y):
        for gx in range(-step_x, w + step_x, step_x):
            ox = gx + rng.randint(-step_x // 4, step_x // 4)
            oy = gy + rng.randint(-step_y // 4, step_y // 4)
            v = rng.choice(variants)
            out.paste(v, (ox, oy), mask)

    # Restore crisp high-frequency stone grit matching native D2R HD resolution
    grit = fbm_noise_f(w, h, seed + 55, [(6, 0.55), (3, 0.45)])
    r, g, b, a = out.split()
    r = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.14, 0.0), 255.0), 'L')", c=r, n=grit)
    g = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.14, 0.0), 255.0), 'L')", c=g, n=grit)
    b = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.14, 0.0), 255.0), 'L')", c=b, n=grit)
    return Image.merge("RGBA", (r, g, b, a))


def make_charmbag_interior(seed: int = 101) -> Image.Image:
    """Generates `charmbag_interior` (1034x1304, 1 frame).

    Layered at (x: 64, y: 144) inside native `PANEL\\Inventory\\Background`
    (1162x1507, frame 0):
      - Hides equipment paperdoll slots & bottom gold bar
      - Preserves 100% of Blizzard's real Inventory outer frame, gothic corners, header, and continuous right border
      - Uses Blizzard's weathered grey inventory stone texture + antique-gold inner framing
      - Upper showcase (x: 24..1010, y: 18..865) frames the 2.5D leather charm pouch relic
      - Local 10x4 grid well at gx=27, gy=891 (980x392, 98x98 cells -> panel 91, 1035)
    """
    w, h = 1034, 1304
    gx, gy = 27, 891

    # Match native 1:1 HD weathered grey stone + ornate gold border from Blizzard's hirelingpanel.png (zero upscaling/blur)
    ref_upper = Path(__file__).resolve().parent / "ref_textures" / "hireling_upper_stone.png"
    stone = make_d2r_fractured_stone(
        w, h, seed=seed,
        upper_rgb=(46.0, 46.0, 48.0),
        lower_rgb=(32.0, 32.0, 34.0),
        edge_shadow_px=22,
    )
    canvas = apply_edge_feather_alpha(stone, feather_px=5)

    niche_box = (24, 18, w - 24, gy - 26)
    nx0, ny0, nx1, ny1 = niche_box
    if ref_upper.exists():
        upper_img = Image.open(ref_upper).convert("RGBA")
        # Paste exact 1:1 native HD stone + ornate rounded gold frame with corner scrolls across the upper chamber
        upper_feathered = apply_edge_feather_alpha(upper_img, feather_px=5)
        canvas.paste(upper_feathered, (0, 12), upper_feathered)
    else:
        niche_shade = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        nsd = ImageDraw.Draw(niche_shade)
        nsd.rectangle((nx0, ny0, nx1, ny1), fill=(8, 8, 10, 52))
        nsd.rectangle((nx0, ny0, nx1, ny1), outline=(146, 122, 74, 215), width=2)
        canvas = Image.alpha_composite(canvas, niche_shade)

    # Native D2R recessed equipment-slot box (9-sliced from hirelingpanel.png) + ~50% smaller, darker, gritty muted Charm Pouch
    ref_box = Path(__file__).resolve().parent / "ref_textures" / "equip_slot_box.png"
    ref_pouch = Path(__file__).resolve().parent / "ref_textures" / "charm_pouch_hd.png"
    if ref_pouch.exists():
        if ref_box.exists():
            from PIL import ImageEnhance
            bsrc = Image.open(ref_box).convert("RGBA")
            box_sz = 456
            b_c = 28
            # Clean 9-slice preserving 1:1 mitered corners & worn antique-gold outer rim
            slot_box = Image.new("RGBA", (box_sz, box_sz), (0, 0, 0, 255))
            bw, bh = bsrc.size
            mid = box_sz - b_c * 2
            # Corners
            slot_box.paste(bsrc.crop((0, 0, b_c, b_c)), (0, 0))
            slot_box.paste(bsrc.crop((bw - b_c, 0, bw, b_c)), (box_sz - b_c, 0))
            slot_box.paste(bsrc.crop((0, bh - b_c, b_c, bh)), (0, box_sz - b_c))
            slot_box.paste(bsrc.crop((bw - b_c, bh - b_c, bw, bh)), (box_sz - b_c, box_sz - b_c))
            # Edges
            slot_box.paste(bsrc.crop((b_c, 0, bw - b_c, b_c)).resize((mid, b_c), Image.Resampling.LANCZOS), (b_c, 0))
            slot_box.paste(bsrc.crop((b_c, bh - b_c, bw - b_c, bh)).resize((mid, b_c), Image.Resampling.LANCZOS), (b_c, box_sz - b_c))
            slot_box.paste(bsrc.crop((0, b_c, b_c, bh - b_c)).resize((b_c, mid), Image.Resampling.LANCZOS), (0, b_c))
            slot_box.paste(bsrc.crop((bw - b_c, b_c, bw, bh - b_c)).resize((b_c, mid), Image.Resampling.LANCZOS), (box_sz - b_c, b_c))
            # Center recessed 1:1 native HD dark basalt stone from panel/inventory/background.png weapon/armor slots
            ref_dark = Path(__file__).resolve().parent / "ref_textures" / "equip_slot_dark_stone.png"
            if ref_dark.exists():
                center_stone = Image.open(ref_dark).convert("RGBA").resize((mid, mid), Image.Resampling.LANCZOS)
            else:
                center_stone = bsrc.crop((b_c, b_c, bw - b_c, bh - b_c)).resize((mid, mid), Image.Resampling.LANCZOS)
                center_stone = ImageEnhance.Brightness(center_stone).enhance(0.52)
                center_stone = ImageEnhance.Contrast(center_stone).enhance(1.42)
            slot_box.paste(center_stone, (b_c, b_c))
            bx = (w - box_sz) // 2
            by = 12 + (860 - box_sz) // 2
            # Trim outer 4px old broken rim from slot_box so the tarnished partygroupborder_7slots sits flush with zero gap
            inset = 4
            trimmed_box = slot_box.crop((inset, inset, box_sz - inset, box_sz - inset))
            canvas.alpha_composite(trimmed_box, (bx + inset, by + inset))
            # Overlay darkened, tarnished continuous hammered-gold panel/party/partygroupborder_7slots
            # flush against the mitered grey-stone inner border (zero gap!)
            ref_pg7 = Path(__file__).resolve().parent / "ref_textures" / "partygroupborder_7slots.png"
            if ref_pg7.exists():
                pg7 = Image.open(ref_pg7).convert("RGBA")
                pg7 = ImageEnhance.Color(pg7).enhance(0.68)
                pg7 = ImageEnhance.Brightness(pg7).enhance(0.64)
                pw, ph = pg7.size
                gc = 14
                g_out = Image.new("RGBA", (box_sz - inset * 2, box_sz - inset * 2), (0, 0, 0, 0))
                gw, gh = g_out.size
                gmid = gw - gc * 2
                g_out.paste(pg7.crop((0, 0, gc, gc)), (0, 0))
                g_out.paste(pg7.crop((pw - gc, 0, pw, gc)), (gw - gc, 0))
                g_out.paste(pg7.crop((0, ph - gc, gc, ph)), (0, gh - gc))
                g_out.paste(pg7.crop((pw - gc, ph - gc, pw, ph)), (gw - gc, gh - gc))
                g_out.paste(pg7.crop((gc, 0, pw - gc, gc)).resize((gmid, gc), Image.Resampling.LANCZOS), (gc, 0))
                g_out.paste(pg7.crop((gc, ph - gc, pw - gc, ph)).resize((gmid, gc), Image.Resampling.LANCZOS), (gc, gh - gc))
                g_out.paste(pg7.crop((0, gc, gc, ph - gc)).resize((gc, gmid), Image.Resampling.LANCZOS), (0, gc))
                g_out.paste(pg7.crop((pw - gc, gc, pw, ph - gc)).resize((gc, gmid), Image.Resampling.LANCZOS), (gw - gc, gc))
                canvas.alpha_composite(g_out, (bx + inset, by + inset))

        # ~50% smaller (396x396) pouch angled LEFT like all D2R gear, with selective material grading:
        #   - Leather body: matched to D2R Hard Leather Armor warm oiled chestnut (R:G:B ~ 1.00 : 0.67 : 0.33), matte & smooth
        #   - Peeking Grand Charm: preserved in its normal warm carved-wood D2R color
        #   - Drawstring cord: cleaner, brighter, crisp freshly-replaced braided cord (zero grit)
        from PIL import ImageEnhance
        pouch_sz = 396
        orig = (
            Image.open(ref_pouch)
            .convert("RGBA")
            .transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            .resize((pouch_sz, pouch_sz), Image.Resampling.LANCZOS)
        )
        or_, og, ob, oa = orig.split()

        # 1. Leather layer: strong matte highlight roll-off (kills glossy pleat shine) + D2R Hard Leather Armor tone
        def _matte_ch(scale: float):
            def _fn(v: int) -> int:
                # Smooth matte shoulder starting at v=105 so bright specular pleats flatten naturally
                m = v * 0.86 if v < 105 else (105 * 0.86) + (v - 105) * 0.22
                return max(0, min(255, int(round(m * scale))))
            return _fn

        lr = or_.point(_matte_ch(1.06))
        lg = og.point(_matte_ch(0.89))
        lb = ob.point(_matte_ch(0.60))
        fine_grit = fbm_noise_f(pouch_sz, pouch_sz, seed + 919, [(3, 0.6), (2, 0.4)])
        lr = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.04, 0.0), 255.0), 'L')", c=lr, n=fine_grit)
        lg = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.04, 0.0), 255.0), 'L')", c=lg, n=fine_grit)
        lb = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.04, 0.0), 255.0), 'L')", c=lb, n=fine_grit)
        leather = Image.merge("RGBA", (lr, lg, lb, oa))
        leather = ImageEnhance.Contrast(leather).enhance(1.01)

        # 2. Freshly replaced drawstring cord layer (crisp, clean, slightly brighter, zero grit)
        cord_clean = ImageEnhance.Brightness(orig).enhance(1.10)
        cord_clean = ImageEnhance.Color(cord_clean).enhance(1.12)
        cord_clean = ImageEnhance.Contrast(cord_clean).enhance(1.06)

        # 3. Build selective soft masks for (a) peeking Grand Charm (now leaning LEFT!) and (b) drawstring cord
        opx = orig.load()
        charm_mask = Image.new("L", (pouch_sz, pouch_sz), 0)
        cord_mask = Image.new("L", (pouch_sz, pouch_sz), 0)
        cmpx = charm_mask.load()
        cdpx = cord_mask.load()
        for y in range(pouch_sz):
            ny = y / float(pouch_sz)
            for x in range(pouch_sz):
                r, g, b, a = opx[x, y]
                if a < 40:
                    continue
                nx = x / float(pouch_sz)
                # All 3 peeking charms (Bearfoot with red rings, Eye Grand Charm, M-Coin) inside upper mouth
                if ny < 0.295 and 0.25 < nx < 0.75:
                    # Preserve natural wood, silver-coin, and bright red-ring pixels; keep dark leather cuff lip matte
                    is_red_ring = (r > 110 and r > g * 1.8)
                    is_silver_coin = (r > 55 and g > 55 and b > 48 and abs(r - b) < 28)
                    is_wood_charm = (r > 72 and g > 50 and ny < 0.275)
                    if is_red_ring or is_silver_coin or is_wood_charm:
                        cmpx[x, y] = 255
                # Drawstring cord: cinched neck band + hanging left/right cords (strictly olive-khaki hue)
                in_cord_zone = (0.33 <= ny <= 0.435 and 0.27 <= nx <= 0.73) or (0.35 <= ny <= 0.67 and (nx <= 0.28 or nx >= 0.72))
                if in_cord_zone and (g * 1.18 >= r) and (g > b + 6):
                    cdpx[x, y] = 255

        charm_mask = charm_mask.filter(ImageFilter.GaussianBlur(radius=2.2))
        cord_mask = cord_mask.filter(ImageFilter.GaussianBlur(radius=1.6))

        # Combine: matte dark leather base + normal-color Grand Charm + fresh clean drawstring cord
        pouch = leather.copy()
        pouch.paste(orig, (0, 0), charm_mask)
        pouch.paste(cord_clean, (0, 0), cord_mask)
        pouch.putalpha(oa)

        px = (w - pouch_sz) // 2
        py = 12 + (860 - pouch_sz) // 2
        # Grounded dark cast drop shadow inside the recessed slot box
        sh = Image.new("RGBA", (pouch_sz, pouch_sz), (0, 0, 0, 0))
        sh.putalpha(oa.point(lambda a: int(a * 0.85)))
        sh = sh.filter(ImageFilter.GaussianBlur(radius=11))
        canvas.alpha_composite(sh, (px + 5, py + 9))
        canvas.alpha_composite(pouch, (px, py))
    else:
        nw = nx1 - nx0
        nh = ny1 - ny0
        pouch_sz = int(min(nw, nh) * 0.86)
        pouch = make_charm_pouch_relic(pouch_sz, seed=seed + 777)
        px = nx0 + (nw - pouch_sz) // 2
        py = ny0 + (nh - pouch_sz) // 2 + 4
        canvas.alpha_composite(pouch, (px, py))

    # Pixel-matched recessed 10x4 charm grid well
    canvas = draw_d2r_inventory_grid(canvas, gx, gy, cols=10, rows=4, cell=98, seed=seed + 808)
    return canvas


def make_charmbag_controller_bg(seed: int = 202) -> Image.Image:
    """Generates `charmbag_controller_bg` (1349x1453, 1 frame) for Controller UI
    (rendered at rect {-22, -22} so its outer bevel sits flush with D2R's controller frame;
    grid at panel-local x: 163, y: 893 -> bg-local x: 185, y: 915, 980x392)."""
    pad = 22
    w, h = 1305 + pad * 2, 1409 + pad * 2
    gx, gy = 163 + pad, 893 + pad

    ref_dir = Path(__file__).resolve().parent / "ref_textures"
    ref_left = ref_dir / "controller_panel_stone_left.jpg"
    if ref_left.exists():
        # Build the 1305x1409 base from the real D2R controller inventory stone strip,
        # mirrored horizontally for the right side so top/bottom bevels & corner filigrees
        # align with 100% pixel accuracy.
        l_src = Image.open(ref_left).convert("RGBA")
        lw = round(l_src.width * (h / l_src.height))
        l_img = l_src.resize((lw, h), Image.Resampling.LANCZOS)
        r_img = l_img.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        rw = lw

        canvas = Image.new("RGBA", (w, h), (38, 38, 40, 255))
        # Fill the center span with mirrored interior stone (skipping the filigree/border columns)
        mid_strip = l_img.crop((140, 0, lw, h))
        mid_flip = mid_strip.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        cur_x = lw - 32
        toggle = False
        while cur_x < w - rw + 32:
            tile = mid_flip if toggle else mid_strip
            canvas.paste(tile, (cur_x, 0))
            cur_x += tile.width - 24
            toggle = not toggle

        # Paste left and right strips with a soft horizontal feather on their inner edges
        def _feather_inner_edge(im: Image.Image, side: str, fade_px: int = 48) -> Image.Image:
            out = im.copy()
            iw, ih = out.size
            mask = Image.new("L", (iw, ih), 255)
            md = ImageDraw.Draw(mask)
            for i in range(fade_px):
                a = int(255 * (i + 1) / (fade_px + 1))
                x = (iw - 1 - i) if side == "right" else i
                md.line([(x, 0), (x, ih - 1)], fill=a)
            out.putalpha(mask)
            return out

        l_feathered = _feather_inner_edge(l_img, "right", 48)
        r_feathered = _feather_inner_edge(r_img, "left", 48)
        canvas.alpha_composite(l_feathered, (0, 0))
        canvas.alpha_composite(r_feathered, (w - rw, 0))
    else:
        canvas = make_d2r_fractured_stone(
            w, h, seed=seed,
            upper_rgb=(49.0, 49.0, 49.5),
            lower_rgb=(35.0, 35.0, 36.5),
            edge_shadow_px=42,
        )

    # Upper showcase: exact same recessed basalt slot + hammered-gold frame + HD 3-charm leather pouch as Desktop
    top_y = 72 + pad
    niche_box = (gx - 8, top_y, gx + 980 + 8, gy - 32)
    ref_upper = Path(__file__).resolve().parent / "ref_textures" / "hireling_upper_stone.png"
    if ref_upper.exists():
        upper_img = Image.open(ref_upper).convert("RGBA").resize((996, gy - 32 - top_y), Image.Resampling.LANCZOS)
        upper_feathered = apply_edge_feather_alpha(upper_img, feather_px=5)
        canvas.paste(upper_feathered, (gx - 8, top_y), upper_feathered)
    else:
        canvas = draw_carved_gothic_niche(canvas, niche_box, seed=seed + 303)

    ref_box = Path(__file__).resolve().parent / "ref_textures" / "equip_slot_box.png"
    ref_pouch = Path(__file__).resolve().parent / "ref_textures" / "charm_pouch_hd.png"
    cx_ctrl = gx + 980 // 2  # 653 + pad
    cy_ctrl = (top_y + (gy - 32)) // 2  # 466 + pad
    if ref_pouch.exists():
        from PIL import ImageEnhance
        if ref_box.exists():
            bsrc = Image.open(ref_box).convert("RGBA")
            box_sz = 456
            b_c = 28
            slot_box = Image.new("RGBA", (box_sz, box_sz), (0, 0, 0, 255))
            bw, bh = bsrc.size
            mid = box_sz - b_c * 2
            slot_box.paste(bsrc.crop((0, 0, b_c, b_c)), (0, 0))
            slot_box.paste(bsrc.crop((bw - b_c, 0, bw, b_c)), (box_sz - b_c, 0))
            slot_box.paste(bsrc.crop((0, bh - b_c, b_c, bh)), (0, box_sz - b_c))
            slot_box.paste(bsrc.crop((bw - b_c, bh - b_c, bw, bh)), (box_sz - b_c, box_sz - b_c))
            slot_box.paste(bsrc.crop((b_c, 0, bw - b_c, b_c)).resize((mid, b_c), Image.Resampling.LANCZOS), (b_c, 0))
            slot_box.paste(bsrc.crop((b_c, bh - b_c, bw - b_c, bh)).resize((mid, b_c), Image.Resampling.LANCZOS), (b_c, box_sz - b_c))
            slot_box.paste(bsrc.crop((0, b_c, b_c, bh - b_c)).resize((b_c, mid), Image.Resampling.LANCZOS), (0, b_c))
            slot_box.paste(bsrc.crop((bw - b_c, b_c, bw, bh - b_c)).resize((b_c, mid), Image.Resampling.LANCZOS), (box_sz - b_c, b_c))
            ref_dark = Path(__file__).resolve().parent / "ref_textures" / "equip_slot_dark_stone.png"
            if ref_dark.exists():
                center_stone = Image.open(ref_dark).convert("RGBA").resize((mid, mid), Image.Resampling.LANCZOS)
            else:
                center_stone = bsrc.crop((b_c, b_c, bw - b_c, bh - b_c)).resize((mid, mid), Image.Resampling.LANCZOS)
                center_stone = ImageEnhance.Brightness(center_stone).enhance(0.52)
                center_stone = ImageEnhance.Contrast(center_stone).enhance(1.42)
            slot_box.paste(center_stone, (b_c, b_c))
            bx = cx_ctrl - box_sz // 2
            by = cy_ctrl - box_sz // 2
            inset = 4
            trimmed_box = slot_box.crop((inset, inset, box_sz - inset, box_sz - inset))
            canvas.alpha_composite(trimmed_box, (bx + inset, by + inset))
            ref_pg7 = Path(__file__).resolve().parent / "ref_textures" / "partygroupborder_7slots.png"
            if ref_pg7.exists():
                pg7 = Image.open(ref_pg7).convert("RGBA")
                pg7 = ImageEnhance.Color(pg7).enhance(0.68)
                pg7 = ImageEnhance.Brightness(pg7).enhance(0.64)
                pw, ph = pg7.size
                gc = 14
                g_out = Image.new("RGBA", (box_sz - inset * 2, box_sz - inset * 2), (0, 0, 0, 0))
                gw, gh = g_out.size
                gmid = gw - gc * 2
                g_out.paste(pg7.crop((0, 0, gc, gc)), (0, 0))
                g_out.paste(pg7.crop((pw - gc, 0, pw, gc)), (gw - gc, 0))
                g_out.paste(pg7.crop((0, ph - gc, gc, ph)), (0, gh - gc))
                g_out.paste(pg7.crop((pw - gc, ph - gc, pw, ph)), (gw - gc, gh - gc))
                g_out.paste(pg7.crop((gc, 0, pw - gc, gc)).resize((gmid, gc), Image.Resampling.LANCZOS), (gc, 0))
                g_out.paste(pg7.crop((gc, ph - gc, pw - gc, ph)).resize((gmid, gc), Image.Resampling.LANCZOS), (gc, gh - gc))
                g_out.paste(pg7.crop((0, gc, gc, ph - gc)).resize((gc, gmid), Image.Resampling.LANCZOS), (0, gc))
                g_out.paste(pg7.crop((pw - gc, gc, pw, ph - gc)).resize((gc, gmid), Image.Resampling.LANCZOS), (gw - gc, gc))
                canvas.alpha_composite(g_out, (bx + inset, by + inset))

        pouch_sz = 396
        orig = (
            Image.open(ref_pouch)
            .convert("RGBA")
            .transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            .resize((pouch_sz, pouch_sz), Image.Resampling.LANCZOS)
        )
        or_, og, ob, oa = orig.split()

        def _matte_ch_ctrl(scale: float):
            def _fn(v: int) -> int:
                m = v * 0.86 if v < 105 else (105 * 0.86) + (v - 105) * 0.22
                return max(0, min(255, int(round(m * scale))))
            return _fn

        lr = or_.point(_matte_ch_ctrl(1.06))
        lg = og.point(_matte_ch_ctrl(0.89))
        lb = ob.point(_matte_ch_ctrl(0.60))
        fine_grit = fbm_noise_f(pouch_sz, pouch_sz, seed + 919, [(3, 0.6), (2, 0.4)])
        lr = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.04, 0.0), 255.0), 'L')", c=lr, n=fine_grit)
        lg = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.04, 0.0), 255.0), 'L')", c=lg, n=fine_grit)
        lb = ImageMath.eval("convert(min(max(float(c) + (n - 128.0) * 0.04, 0.0), 255.0), 'L')", c=lb, n=fine_grit)
        leather = Image.merge("RGBA", (lr, lg, lb, oa))
        leather = ImageEnhance.Contrast(leather).enhance(1.01)

        cord_clean = ImageEnhance.Brightness(orig).enhance(1.10)
        cord_clean = ImageEnhance.Color(cord_clean).enhance(1.12)
        cord_clean = ImageEnhance.Contrast(cord_clean).enhance(1.06)

        opx = orig.load()
        charm_mask = Image.new("L", (pouch_sz, pouch_sz), 0)
        cord_mask = Image.new("L", (pouch_sz, pouch_sz), 0)
        cmpx = charm_mask.load()
        cdpx = cord_mask.load()
        for y in range(pouch_sz):
            ny = y / float(pouch_sz)
            for x in range(pouch_sz):
                r, g, b, a = opx[x, y]
                if a < 40:
                    continue
                nx = x / float(pouch_sz)
                if ny < 0.295 and 0.25 < nx < 0.75:
                    is_red_ring = (r > 110 and r > g * 1.8)
                    is_silver_coin = (r > 55 and g > 55 and b > 48 and abs(r - b) < 28)
                    is_wood_charm = (r > 72 and g > 50 and ny < 0.275)
                    if is_red_ring or is_silver_coin or is_wood_charm:
                        cmpx[x, y] = 255
                in_cord_zone = (0.33 <= ny <= 0.435 and 0.27 <= nx <= 0.73) or (0.35 <= ny <= 0.67 and (nx <= 0.28 or nx >= 0.72))
                if in_cord_zone and (g * 1.18 >= r) and (g > b + 6):
                    cdpx[x, y] = 255

        charm_mask = charm_mask.filter(ImageFilter.GaussianBlur(radius=2.2))
        cord_mask = cord_mask.filter(ImageFilter.GaussianBlur(radius=1.6))

        pouch = leather.copy()
        pouch.paste(orig, (0, 0), charm_mask)
        pouch.paste(cord_clean, (0, 0), cord_mask)
        pouch.putalpha(oa)

        px = cx_ctrl - pouch_sz // 2
        py = cy_ctrl - pouch_sz // 2
        sh = Image.new("RGBA", (pouch_sz, pouch_sz), (0, 0, 0, 0))
        sh.putalpha(oa.point(lambda a: int(a * 0.85)))
        sh = sh.filter(ImageFilter.GaussianBlur(radius=11))
        canvas.alpha_composite(sh, (px + 5, py + 9))
        canvas.alpha_composite(pouch, (px, py))
    else:
        nw = niche_box[2] - niche_box[0]
        nh = niche_box[3] - niche_box[1]
        pouch_sz = int(min(nw, nh) * 0.86)
        pouch = make_charm_pouch_relic(pouch_sz, seed=seed + 777)
        canvas.alpha_composite(pouch, (niche_box[0] + (nw - pouch_sz) // 2, niche_box[1] + (nh - pouch_sz) // 2 + 4))

    # Recessed 10x4 charm grid well
    canvas = draw_d2r_inventory_grid(canvas, gx, gy, cols=10, rows=4, cell=98, seed=seed + 808)
    return canvas


def make_button_mold(seed: int = 901) -> Image.Image:
    """Generates `button_mold` (54x141, 1 frame) for InventoryButtonhd.json (x: 3, y: 672).

    Matches Blizzard's Character Sheet Advanced Stats clasp mount (cs_adv_btn.png):
      - Transparent outer ~10px top & bottom so Inventory's diamond border flows cleanly in
      - Dark obsidian/slate recessed socket in the center (y: 34..107)
      - Top (y: 12..35) & bottom (y: 106..129) ornate antique-gold filigree clasps + diamond studs
    """
    w, h = 54, 141
    S = 2
    W, H = w * S, h * S
    mh = fbm_noise_f(W, H, seed, [(22, 0.45), (8, 0.35), (3, 0.20)])

    hmap = Image.new("L", (W, H), 0)
    mask = Image.new("L", (W, H), 0)
    gold = Image.new("L", (W, H), 0)
    hd = ImageDraw.Draw(hmap)
    md = ImageDraw.Draw(mask)
    gd = ImageDraw.Draw(gold)

    # Dark recessed central socket sitting inside Inventory's 54px gothic iron border
    # Leave outer ~10px top/bottom transparent so Blizzard's real diamond border shows right above/below!
    sock_top = int(32 * S)
    sock_bot = int(109 * S)
    md.rectangle((4, sock_top, W - 5, sock_bot), fill=255)
    hd.rectangle((4, sock_top, W - 5, sock_bot), fill=52)
    # Subtle vertical side rails blending seamlessly into Inventory's left gothic border
    hd.rectangle((4, sock_top, 9, sock_bot), fill=96)
    hd.rectangle((W - 10, sock_top, W - 5, sock_bot), fill=96)

    # Top (y=12..35 -> 24..70) & Bottom (y=106..129 -> 212..258) ornate antique-gold filigree clasps
    for sign, cy_bar in [(-1, int(33 * S)), (1, int(108 * S))]:
        # Horizontal scrolled antique-gold bar
        bar_box = (8, cy_bar - 7, W - 9, cy_bar + 7)
        md.rounded_rectangle(bar_box, radius=3, fill=255)
        hd.rounded_rectangle(bar_box, radius=3, fill=208)
        gd.rounded_rectangle(bar_box, radius=3, fill=236)

        # Left & right diamond-cut brass corner studs (matching cs_adv_btn.png!)
        for rx in (11, W - 12):
            d_pts = [(rx, cy_bar - 10), (rx + 10, cy_bar), (rx, cy_bar + 10), (rx - 10, cy_bar)]
            md.polygon(d_pts, fill=255)
            hd.polygon(d_pts, fill=248)
            gd.polygon(d_pts, fill=255)

        # Ornate gothic diamond & scroll finial extending outward (up on top, down on bottom)
        cx_f = W // 2
        # Twin side filigree curls
        for sx in (-1, 1):
            curl_box = (cx_f + sx * 12 - 9, cy_bar + sign * 12 - 7, cx_f + sx * 12 + 9, cy_bar + sign * 12 + 7)
            md.ellipse(curl_box, fill=255)
            hd.ellipse(curl_box, fill=192)
            gd.ellipse(curl_box, fill=218)
            # Hollow curl center
            hd.ellipse((cx_f + sx * 12 - 3, cy_bar + sign * 12 - 3, cx_f + sx * 12 + 3, cy_bar + sign * 12 + 3), fill=72)
            gd.ellipse((cx_f + sx * 12 - 3, cy_bar + sign * 12 - 3, cx_f + sx * 12 + 3, cy_bar + sign * 12 + 3), fill=40)

        # Central pointed gothic diamond finial tip
        fy = cy_bar + sign * 24
        fin_pts = [
            (cx_f, fy + sign * 12),
            (cx_f + 14, cy_bar + sign * 15),
            (cx_f, cy_bar + sign * 4),
            (cx_f - 14, cy_bar + sign * 15),
        ]
        md.polygon(fin_pts, fill=255)
        hd.polygon(fin_pts, fill=215)
        gd.polygon(fin_pts, fill=240)
        # Tiny dark recessed diamond eye inside finial
        eye_pts = [
            (cx_f, fy + sign * 4),
            (cx_f + 5, cy_bar + sign * 15),
            (cx_f, cy_bar + sign * 10),
            (cx_f - 5, cy_bar + sign * 15),
        ]
        hd.polygon(eye_pts, fill=64)
        gd.polygon(eye_pts, fill=28)

    hf = ImageMath.eval("h + (m - 128.0) * 0.06", h=hmap.filter(ImageFilter.GaussianBlur(1.2)).convert("F"), m=mh)
    gf = gold.filter(ImageFilter.GaussianBlur(0.8)).convert("F")
    # Dark obsidian socket RGB(14, 15, 17) vs Blizzard antique gold RGB(154, 140, 108)
    ar = ImageMath.eval("convert(min(max(16.0 + (g/255.0)*142.0 + (m-128.0)*0.08, 8.0), 215.0), 'L')", g=gf, m=mh)
    ag = ImageMath.eval("convert(min(max(17.0 + (g/255.0)*126.0 + (m-128.0)*0.08, 8.0), 198.0), 'L')", g=gf, m=mh)
    ab = ImageMath.eval("convert(min(max(19.0 + (g/255.0)*88.0  + (m-128.0)*0.07, 9.0), 156.0), 'L')", g=gf, m=mh)

    lit = shade_pbr_25d(
        height_f=hf,
        albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
        roughness_f=ImageMath.eval("0.72 - (g/255.0)*0.40", g=gf),
        metallic_f=ImageMath.eval("0.20 + (g/255.0)*0.66", g=gf),
        bump_strength=1.35,
        ao_strength=0.72,
        ambient=(0.24, 0.24, 0.25),
        key_color=(1.22, 1.14, 0.96),
        spec_intensity=0.68,
    ).convert("RGBA")
    lit.putalpha(mask.filter(ImageFilter.GaussianBlur(0.9)))
    return lit.resize((w, h), Image.Resampling.LANCZOS)


def make_charmbag_button(seed: int = 909) -> Image.Image:
    """Generates `charmbag_button` (208x60 = 4 frames of 52x60) for InventoryButtonhd.json.

    Exact left-pointing mirror (`<`) of Blizzard's Advanced Stats triangle (cs_adv_btn.png):
      - Frame 0: Normal (antique gold RGB 171, 156, 119 -> bevel highlight 227, 207, 172)
      - Frame 1: Pressed (slightly recessed & shifted left 1px)
      - Frame 2: Disabled (tarnished desaturated iron)
      - Frame 3: Hovered (warm glowing antique gold 248, 228, 182)
      - Tiny cool steel/blue-grey domed cabochon rivet stud centered inside the recessed triangle
    """
    fw, fh = 52, 60
    S = 2
    W, H = fw * S, fh * S
    mh = fbm_noise_f(W, H, seed, [(20, 0.45), (8, 0.35), (3, 0.20)])
    sheet = Image.new("RGBA", (fw * 4, fh), (0, 0, 0, 0))

    # (gold_rgb, iron_rgb, stud_rgb, key_mult, dx_shift)
    states = [
        ((171, 156, 119), (38, 36, 34), (118, 134, 148), 1.16, 0),   # 0 normal
        ((134, 118, 86),  (28, 26, 25), (92, 104, 116),  0.92, -1),  # 1 pressed
        ((82, 80, 76),    (32, 32, 34), (66, 70, 74),    0.76, 0),   # 2 disabled
        ((226, 204, 152), (50, 46, 42), (146, 168, 186), 1.38, 0),   # 3 hovered
    ]

    for idx, (g_rgb, i_rgb, s_rgb, kmult, dx_s) in enumerate(states):
        hmap = Image.new("L", (W, H), 0)
        mask = Image.new("L", (W, H), 0)
        gold = Image.new("L", (W, H), 0)
        stud = Image.new("L", (W, H), 0)
        hd = ImageDraw.Draw(hmap)
        md = ImageDraw.Draw(mask)
        gd = ImageDraw.Draw(gold)
        sd = ImageDraw.Draw(stud)

        cx = W // 2 + dx_s * S
        cy = H // 2
        tip_x = cx - int(W * 0.40)
        base_x = cx + int(W * 0.36)
        half_h = int(H * 0.44)

        outer_tri = [(tip_x, cy), (base_x, cy - half_h), (base_x, cy + half_h)]
        inner_tri = [
            (tip_x + int(W * 0.18), cy),
            (base_x - int(W * 0.10), cy - int(half_h * 0.62)),
            (base_x - int(W * 0.10), cy + int(half_h * 0.62)),
        ]
        # Sculpted outer beveled antique-gold triangle
        md.polygon(outer_tri, fill=255)
        hd.polygon(outer_tri, fill=226)
        gd.polygon(outer_tri, fill=255)
        # Recessed dark hammered-bronze/iron inner triangle
        hd.polygon(inner_tri, fill=76)
        gd.polygon(inner_tri, fill=28)

        # Tiny cool blue-grey steel cabochon rivet stud centered inside the recessed triangle
        bx = cx + int(W * 0.08)
        br = max(6, int(W * 0.105))
        hd.ellipse((bx - br - 2, cy - br - 2, bx + br + 2, cy + br + 2), fill=145)
        gd.ellipse((bx - br - 2, cy - br - 2, bx + br + 2, cy + br + 2), fill=185)
        hd.ellipse((bx - br, cy - br, bx + br, cy + br), fill=248)
        sd.ellipse((bx - br, cy - br, bx + br, cy + br), fill=255)

        hf = ImageMath.eval("h + (m - 128.0) * 0.05", h=hmap.filter(ImageFilter.GaussianBlur(1.2)).convert("F"), m=mh)
        gf = gold.filter(ImageFilter.GaussianBlur(0.8)).convert("F")
        sf = stud.filter(ImageFilter.GaussianBlur(0.8)).convert("F")

        # Blend iron -> gold -> steel cabochon stud
        ar = ImageMath.eval(
            "convert(min(max((ir + (g/255.0)*(gr - ir))*(1.0 - s/255.0) + sr*(s/255.0) + (m-128.0)*0.08, 8.0), 252.0), 'L')",
            ir=float(i_rgb[0]), gr=float(g_rgb[0]), sr=float(s_rgb[0]), g=gf, s=sf, m=mh,
        )
        ag = ImageMath.eval(
            "convert(min(max((ig + (g/255.0)*(gg - ig))*(1.0 - s/255.0) + sg*(s/255.0) + (m-128.0)*0.08, 8.0), 248.0), 'L')",
            ig=float(i_rgb[1]), gg=float(g_rgb[1]), sg=float(s_rgb[1]), g=gf, s=sf, m=mh,
        )
        ab = ImageMath.eval(
            "convert(min(max((ib + (g/255.0)*(gb - ib))*(1.0 - s/255.0) + sb*(s/255.0) + (m-128.0)*0.08, 8.0), 235.0), 'L')",
            ib=float(i_rgb[2]), gb=float(g_rgb[2]), sb=float(s_rgb[2]), g=gf, s=sf, m=mh,
        )

        lit = shade_pbr_25d(
            height_f=hf,
            albedo_rgb=Image.merge("RGB", (ar, ag, ab)),
            roughness_f=ImageMath.eval("0.50 - (g/255.0)*0.24 - (s/255.0)*0.28", g=gf, s=sf),
            metallic_f=ImageMath.eval("0.45 + (g/255.0)*0.45 + (s/255.0)*0.40", g=gf, s=sf),
            bump_strength=1.42,
            ao_strength=0.68,
            key_color=(1.20 * kmult, 1.12 * kmult, 0.94 * kmult),
            spec_intensity=0.82 if idx == 3 else 0.62,
        ).convert("RGBA")
        lit.putalpha(mask.filter(ImageFilter.GaussianBlur(0.8)))
        frame = lit.resize((fw, fh), Image.Resampling.LANCZOS)
        sheet.paste(frame, (idx * fw, 0))

    return sheet
