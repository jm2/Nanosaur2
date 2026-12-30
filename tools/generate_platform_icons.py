#!/usr/bin/env python3
"""Generate the Android, iOS and tvOS icons, banners and top-shelf images.

Everything is drawn from the game's own art, so the platform assets match
the desktop icon and the main menu:

  * the egg emblem from packaging/Nanosaur2.icns (largest size)
  * the wormhole backdrop from Data/Sprites/menu/menuback.jpg
  * the title logo from Data/Sprites/menu/nanologo.jpg (+ .png alpha mask)

Usage (from the repository root):  python3 tools/generate_platform_icons.py
Requires Pillow. The output is deterministic, so rerunning it only changes
files when the source art changes.
"""

from __future__ import annotations

import os
import sys

from PIL import Image, ImageEnhance, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ANDROID_RES = os.path.join(ROOT, "AndroidBuild", "app", "src", "main", "res")
IOS_ICONSET = os.path.join(ROOT, "iOSBuild", "Nanosaur2", "Assets.xcassets", "AppIcon.appiconset")
TVOS_BRAND = os.path.join(ROOT, "tvOSBuild", "Nanosaur2", "Assets.xcassets", "App Icon & Top Shelf Image.brandassets")

LANCZOS = Image.Resampling.LANCZOS


def load_emblem() -> Image.Image:
    icns = Image.open(os.path.join(ROOT, "packaging", "Nanosaur2.icns"))
    # Sizes are (width, height, scale); load the largest pixel size
    w, h, scale = max(icns.info["sizes"], key=lambda s: s[0] * s[1] * s[2])
    icns.size = (w, h)
    icns.load(scale=scale)
    emblem = icns.convert("RGBA")
    return emblem.crop(emblem.getbbox())


def load_backdrop() -> Image.Image:
    return Image.open(os.path.join(ROOT, "Data", "Sprites", "menu", "menuback.jpg")).convert("RGB")


def load_logo() -> Image.Image:
    logo = Image.open(os.path.join(ROOT, "Data", "Sprites", "menu", "nanologo.jpg")).convert("RGB")
    mask = Image.open(os.path.join(ROOT, "Data", "Sprites", "menu", "nanologo.png")).convert("L")
    logo.putalpha(mask)
    return logo.crop(logo.getbbox())


def cover(image: Image.Image, size: tuple[int, int], focus: tuple[float, float]) -> Image.Image:
    """Scale to fill `size`, cropping around `focus` (fractions of the source)."""
    w, h = size
    scale = max(w / image.width, h / image.height)
    scaled = image.resize((max(w, round(image.width * scale)), max(h, round(image.height * scale))), LANCZOS)
    left = min(max(0, round(scaled.width * focus[0] - w / 2)), scaled.width - w)
    top = min(max(0, round(scaled.height * focus[1] - h / 2)), scaled.height - h)
    return scaled.crop((left, top, left + w, top + h))


def fit(image: Image.Image, box: tuple[int, int]) -> Image.Image:
    scale = min(box[0] / image.width, box[1] / image.height)
    return image.resize((max(1, round(image.width * scale)), max(1, round(image.height * scale))), LANCZOS)


def drop_shadow(layer: Image.Image, radius: int, opacity: float) -> Image.Image:
    alpha = layer.getchannel("A").point(lambda a: round(a * opacity))
    shadow = Image.new("RGBA", layer.size, (0, 0, 0, 0))
    shadow.putalpha(alpha.filter(ImageFilter.GaussianBlur(radius)))
    return shadow


def paste_centered(canvas: Image.Image, layer: Image.Image, center: tuple[float, float], shadow: int = 0) -> None:
    x = round(center[0] - layer.width / 2)
    y = round(center[1] - layer.height / 2)
    if shadow:
        pad = shadow * 3
        padded = Image.new("RGBA", (layer.width + pad * 2, layer.height + pad * 2), (0, 0, 0, 0))
        padded.paste(layer, (pad, pad))
        s = drop_shadow(padded, shadow, 0.75)
        canvas.alpha_composite(s, (x - pad + shadow // 2, y - pad + shadow))
    canvas.alpha_composite(layer, (x, y))


def backdrop_scene(size: tuple[int, int], darken: float, focus: tuple[float, float] = (0.42, 0.34)) -> Image.Image:
    # The wormhole sits in the upper left of the menu backdrop
    scene = cover(load_backdrop(), size, focus=focus)
    scene = ImageEnhance.Brightness(scene).enhance(darken)
    return scene.convert("RGBA")


def emblem_icon(size: int, fill: float, background: bool) -> Image.Image:
    emblem = fit(load_emblem(), (round(size * fill), round(size * fill)))
    if background:
        canvas = backdrop_scene((size, size), 0.8)
    else:
        canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    paste_centered(canvas, emblem, (size / 2, size / 2), shadow=max(1, size // 64) if background else 0)
    return canvas


def logo_banner(size: tuple[int, int], logo_width: float, darken: float = 0.72,
                focus: tuple[float, float] = (0.42, 0.34), logo_center: tuple[float, float] = (0.5, 0.5)) -> Image.Image:
    """The title logo over the wormhole backdrop. Keep the logo off the wormhole's
    own egg, or the two eggs read as one smudge."""
    w, h = size
    canvas = backdrop_scene(size, darken, focus)
    logo = fit(load_logo(), (round(w * logo_width), round(h * 0.70)))
    paste_centered(canvas, logo, (w * logo_center[0], h * logo_center[1]), shadow=max(2, h // 60))
    return canvas


def logo_layer(size: tuple[int, int], logo_width: float, logo_center: tuple[float, float]) -> Image.Image:
    """Just the title logo (and its shadow) on a transparent canvas: the front
    layer of a tvOS app icon, which floats over the backdrop when focused."""
    w, h = size
    canvas = Image.new("RGBA", size, (0, 0, 0, 0))
    logo = fit(load_logo(), (round(w * logo_width), round(h * 0.70)))
    paste_centered(canvas, logo, (w * logo_center[0], h * logo_center[1]), shadow=max(2, h // 60))
    return canvas


def save(image: Image.Image, path: str, opaque: bool) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if opaque or path.endswith(".jpg"):
        image = image.convert("RGB")
    if path.endswith(".jpg"):
        image.save(path, "JPEG", quality=92, optimize=True, progressive=False)
    else:
        image.save(path, "PNG", optimize=True)
    print(os.path.relpath(path, ROOT), image.size)


def main() -> int:
    # Android launcher icons (transparent egg, like the desktop icon)
    for density, px in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
        save(emblem_icon(px, 0.96, background=False), os.path.join(ANDROID_RES, f"mipmap-{density}", "ic_launcher.png"), opaque=False)

    # Android TV launcher icons
    for density, px in (("mdpi", 80), ("hdpi", 120), ("xhdpi", 160), ("xxhdpi", 240), ("xxxhdpi", 320)):
        save(emblem_icon(px, 0.9, background=False), os.path.join(ANDROID_RES, f"mipmap-television-{density}", "ic_launcher.png"), opaque=False)

    # Android TV banners (16:9, xhdpi = 320x180)
    for folder, px in (("drawable", 320), ("drawable-mdpi", 160), ("drawable-hdpi", 240), ("drawable-xhdpi", 320),
                       ("drawable-xxhdpi", 480), ("drawable-xxxhdpi", 640)):
        save(logo_banner((px, px * 9 // 16), 0.84, focus=(0.5, 0.62), logo_center=(0.5, 0.6)),
             os.path.join(ANDROID_RES, folder, "banner.jpg"), opaque=True)

    # iOS: one opaque 1024 icon (Xcode derives the rest)
    save(emblem_icon(1024, 0.84, background=True), os.path.join(IOS_ICONSET, "Icon-1024.png"), opaque=True)

    # tvOS: layered app icons (tvOS requires at least two layers: the backdrop at
    # the back, the logo in front for the focus parallax) and top shelf images
    for stack, size in (("App Icon.imagestack", (400, 240)), ("App Icon - App Store.imagestack", (1280, 768))):
        name = f"{size[0]}x{size[1]}"
        save(backdrop_scene(size, 0.72, focus=(0.5, 0.62)),
             os.path.join(TVOS_BRAND, stack, "Back.imagestacklayer", "Content.imageset", f"Icon-{name}.png"), opaque=True)
        save(logo_layer(size, 0.84, logo_center=(0.5, 0.6)),
             os.path.join(TVOS_BRAND, stack, "Front.imagestacklayer", "Content.imageset", f"Icon-{name}-Front.png"), opaque=False)
    save(logo_banner((1920, 720), 0.44, focus=(0.5, 0.30), logo_center=(0.7, 0.52)), os.path.join(TVOS_BRAND, "Top Shelf Image.imageset", "TopShelf-1920x720.png"), opaque=True)
    save(logo_banner((2320, 720), 0.38, focus=(0.5, 0.30), logo_center=(0.72, 0.52)), os.path.join(TVOS_BRAND, "Top Shelf Image Wide.imageset", "TopShelf-2320x720.png"), opaque=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
