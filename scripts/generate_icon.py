#!/usr/bin/env python3
"""Generates crisp AimTrainer desktop/window icons matching the UI palette."""

from __future__ import annotations

import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter


def lerp_color(c0: tuple[int, int, int, int], c1: tuple[int, int, int, int], t: float) -> tuple[int, int, int, int]:
    t = max(0.0, min(1.0, t))
    return (
        int(round(c0[0] + (c1[0] - c0[0]) * t)),
        int(round(c0[1] + (c1[1] - c0[1]) * t)),
        int(round(c0[2] + (c1[2] - c0[2]) * t)),
        int(round(c0[3] + (c1[3] - c0[3]) * t)),
    )


def render_icon(size: int, small_boost: bool = False) -> Image.Image:
    """Render a supersampled AimTrainer reticle badge at `size` x `size` RGBA."""
    ss = 4 if size <= 256 else 2
    s = size * ss
    c = s / 2.0

    # Deep dark-navy rounded-square badge with subtle vertical gradient.
    pad = int(round(s * 0.04))
    radius = int(round(s * 0.22))
    box = (pad, pad, s - pad - 1, s - pad - 1)

    mask = Image.new("L", (s, s), 0)
    mask_draw = ImageDraw.Draw(mask)
    mask_draw.rounded_rectangle(box, radius=radius, fill=255)

    bg = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    grad = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    top_col = (18, 25, 38, 255)      # #121926
    bot_col = (11, 14, 21, 255)      # #0B0E15
    grad_draw = ImageDraw.Draw(grad)
    for y in range(s):
        t = y / max(1, s - 1)
        col = lerp_color(top_col, bot_col, t)
        grad_draw.line([(0, y), (s, y)], fill=col)

    # Subtle radial glow behind center reticle.
    glow = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    glow_draw = ImageDraw.Draw(glow)
    glow_r = s * 0.34
    glow_draw.ellipse((c - glow_r, c - glow_r, c + glow_r, c + glow_r), fill=(34, 211, 238, 52))
    glow = glow.filter(ImageFilter.GaussianBlur(radius=s * 0.08))
    grad = Image.alpha_composite(grad, glow)

    bg.paste(grad, (0, 0), mask)

    # Crisp outer badge border (#2B384D) + subtle inner cyan highlight.
    border_w = max(2, int(round(s * (0.030 if small_boost else 0.022))))
    bg_draw = ImageDraw.Draw(bg)
    bg_draw.rounded_rectangle(box, radius=radius, outline=(43, 56, 77, 255), width=border_w)

    # Cyan accent ring (#22D3EE).
    ring_glow = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    rg_draw = ImageDraw.Draw(ring_glow)
    ring_r = s * (0.31 if small_boost else 0.305)
    ring_w = max(2, int(round(s * (0.055 if small_boost else 0.038))))
    rg_draw.ellipse(
        (c - ring_r, c - ring_r, c + ring_r, c + ring_r),
        outline=(34, 211, 238, 120),
        width=int(round(ring_w * 1.9)),
    )
    ring_glow = ring_glow.filter(ImageFilter.GaussianBlur(radius=s * 0.022))
    bg = Image.alpha_composite(bg, ring_glow)

    draw = ImageDraw.Draw(bg)
    draw.ellipse(
        (c - ring_r, c - ring_r, c + ring_r, c + ring_r),
        outline=(34, 211, 238, 255),
        width=ring_w,
    )

    # Subtle inner diagonal corner ticks for depth (skip on very small icons).
    if not small_boost:
        tick_r0 = s * 0.245
        tick_r1 = s * 0.285
        tick_w = max(1, int(round(s * 0.012)))
        for deg in (45, 135, 225, 315):
            rad = math.radians(deg)
            x0 = c + math.cos(rad) * tick_r0
            y0 = c + math.sin(rad) * tick_r0
            x1 = c + math.cos(rad) * tick_r1
            y1 = c + math.sin(rad) * tick_r1
            draw.line([(x0, y0), (x1, y1)], fill=(34, 211, 238, 145), width=tick_w)

    # Crisp 4-arm tactical crosshair reticle (#E2F4FF with cyan base caps).
    arm_inner = s * (0.14 if small_boost else 0.125)
    arm_outer = s * (0.415 if small_boost else 0.40)
    arm_thick = s * (0.068 if small_boost else 0.048)
    half_t = arm_thick / 2.0
    arm_rad = arm_thick * 0.42
    arm_col = (226, 244, 255, 255)   # #E2F4FF
    cap_col = (34, 211, 238, 255)    # #22D3EE

    # Left, Right, Top, Bottom arms.
    arms = [
        (c - arm_outer, c - half_t, c - arm_inner, c + half_t),
        (c + arm_inner, c - half_t, c + arm_outer, c + half_t),
        (c - half_t, c - arm_outer, c + half_t, c - arm_inner),
        (c - half_t, c + arm_inner, c + half_t, c + arm_outer),
    ]
    for rect in arms:
        draw.rounded_rectangle(rect, radius=arm_rad, fill=arm_col)

    # Vibrant cyan inner tips on the 4 arms for crisp contrast against the navy badge.
    tip_len = s * (0.075 if small_boost else 0.055)
    if not small_boost:
        tips = [
            (c - arm_inner - tip_len, c - half_t, c - arm_inner, c + half_t),
            (c + arm_inner, c - half_t, c + arm_inner + tip_len, c + half_t),
            (c - half_t, c - arm_inner - tip_len, c + half_t, c - arm_inner),
            (c - half_t, c + arm_inner, c + half_t, c + arm_inner + tip_len),
        ]
        for rect in tips:
            draw.rounded_rectangle(rect, radius=arm_rad, fill=cap_col)

    # Central mint-cyan bullseye target dot (#10D18F -> #22D3EE highlight).
    dot_glow = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    dg_draw = ImageDraw.Draw(dot_glow)
    dg_r = s * (0.095 if small_boost else 0.088)
    dg_draw.ellipse((c - dg_r, c - dg_r, c + dg_r, c + dg_r), fill=(16, 209, 143, 180))
    dot_glow = dot_glow.filter(ImageFilter.GaussianBlur(radius=s * 0.025))
    bg = Image.alpha_composite(bg, dot_glow)

    draw = ImageDraw.Draw(bg)
    dot_r = s * (0.076 if small_boost else 0.062)
    draw.ellipse((c - dot_r, c - dot_r, c + dot_r, c + dot_r), fill=(16, 209, 143, 255))
    core_r = dot_r * 0.48
    draw.ellipse(
        (c - core_r - dot_r * 0.1, c - core_r - dot_r * 0.1, c + core_r - dot_r * 0.1, c + core_r - dot_r * 0.1),
        fill=(180, 255, 240, 255),
    )

    return bg.resize((size, size), resample=Image.Resampling.LANCZOS)


def main() -> None:
    repo_root = Path(__file__).resolve().parent.parent
    out_dir = repo_root / "assets" / "icons"
    out_dir.mkdir(parents=True, exist_ok=True)

    icon_256 = render_icon(256, small_boost=False)
    icon_256.save(out_dir / "aimtrainer.png", format="PNG")

    icon_64 = render_icon(64, small_boost=False)
    # Write a 32-bit BMP compatible with SDL_LoadBMP (BGRA, alpha preserved).
    icon_64.save(out_dir / "aimtrainer.bmp", format="BMP")

    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    ico_images = [render_icon(sz, small_boost=(sz <= 32)) for sz in ico_sizes]
    ico_images[-1].save(
        out_dir / "aimtrainer.ico",
        format="ICO",
        sizes=[(sz, sz) for sz in ico_sizes],
        append_images=ico_images[:-1],
    )
    print(f"Generated icons in {out_dir}")


if __name__ == "__main__":
    main()
