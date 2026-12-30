#!/usr/bin/env python3
"""Generate the Android, iOS and tvOS launcher art from Bugdom's own assets.

The repository only ships a 512x512 icon (packaging/Bugdom512.png: Rollie McFly
on a transparent background), but phones and the Apple TV also want opaque
square icons, landscape banners and top-shelf images. This script makes them
from two sources:

- Rollie, from packaging/Bugdom512.png;
- the game's title scene (trees, leaves, the BUGDOM logo), rendered at each
  banner size by a desktop build of the game through its headless smoke-test
  hooks (SDL offscreen video driver, see src/Headers/smoketest.h).

Outputs (paths relative to the repository root):
  iOSBuild/Bugdom/Assets.xcassets/AppIcon.appiconset/Icon-1024.png
  tvOSBuild/Bugdom/Assets.xcassets/App Icon & Top Shelf Image.brandassets/...
  AndroidBuild/app/src/main/res/mipmap-*/ic_launcher.png
  AndroidBuild/app/src/main/res/drawable*/banner.jpg

Usage: python3 Tools/make_platform_art.py path/to/desktop/Bugdom [--frames N]
Requires Pillow and a software OpenGL driver (Mesa llvmpipe) on Linux.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
ROLLIE = ROOT / "packaging" / "Bugdom512.png"
TV_BRAND = ROOT / "tvOSBuild" / "Bugdom" / "Assets.xcassets" / "App Icon & Top Shelf Image.brandassets"
ANDROID_RES = ROOT / "AndroidBuild" / "app" / "src" / "main" / "res"

# Frame of the title fly-through to capture: the BUGDOM logo is fully in view.
DEFAULT_FRAMES = 90


def render_title(binary: Path, width: int, height: int, frames: int) -> Image.Image:
	with tempfile.TemporaryDirectory(prefix="bugdom-art-") as scratch:
		dump = Path(scratch) / "frame.ppm"
		env = os.environ.copy()
		env.update(
			SDL_VIDEODRIVER="offscreen",
			SDL_AUDIODRIVER="dummy",
			LIBGL_ALWAYS_SOFTWARE="1",
			HOME=scratch,
			XDG_CONFIG_HOME=scratch,
			XDG_DATA_HOME=scratch,
			BUGDOM_SMOKE_SCREEN="title",
			BUGDOM_SMOKE_FRAMES=str(frames),
			BUGDOM_SMOKE_WIDTH=str(width),
			BUGDOM_SMOKE_HEIGHT=str(height),
			BUGDOM_SMOKE_DUMP=str(dump),
		)
		subprocess.run([str(binary)], env=env, cwd=binary.parent, check=True,
					   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
		with Image.open(dump) as frame:
			frame.load()
			if frame.size != (width, height):
				raise RuntimeError(f"Rendered {frame.size}, expected {(width, height)}")
			return frame.convert("RGB")


def square_icon(scene: Image.Image, size: int) -> Image.Image:
	"""Rollie in front of a soft, out-of-focus title scene (opaque RGB)."""
	backdrop = scene.resize((size, size), Image.LANCZOS)
	backdrop = backdrop.filter(ImageFilter.GaussianBlur(size / 64))
	backdrop = ImageEnhance.Brightness(backdrop).enhance(0.9)

	rollie = Image.open(ROLLIE).convert("RGBA")
	# Centre on Rollie's opaque body, not on the soft drop shadow trailing to his right.
	body = rollie.getchannel("A").point(lambda a: 255 if a > 200 else 0).getbbox()
	scale = (size * 0.84) / max(body[2] - body[0], body[3] - body[1])
	rollie = rollie.resize((round(rollie.width * scale), round(rollie.height * scale)), Image.LANCZOS)
	body_cx = (body[0] + body[2]) / 2 * scale
	body_cy = (body[1] + body[3]) / 2 * scale
	icon = backdrop.convert("RGBA")
	layer = Image.new("RGBA", icon.size)
	layer.paste(rollie, (round(size / 2 - body_cx), round(size / 2 - body_cy)))
	icon.alpha_composite(layer)
	return icon.convert("RGB")


def front_layer(width: int, height: int) -> Image.Image:
	"""Rollie alone on a transparent canvas: the tvOS icon's parallax front layer.

	He stands in the lower right, clear of the BUGDOM logo in the back layer, and
	inside the area that stays visible when tvOS crops and scales a focused icon.
	"""
	rollie = Image.open(ROLLIE).convert("RGBA")
	body = rollie.getchannel("A").point(lambda a: 255 if a > 200 else 0).getbbox()
	scale = (height * 0.62) / (body[3] - body[1])
	rollie = rollie.resize((round(rollie.width * scale), round(rollie.height * scale)), Image.LANCZOS)
	body_cx = (body[0] + body[2]) / 2 * scale
	body_cy = (body[1] + body[3]) / 2 * scale
	layer = Image.new("RGBA", (width, height))
	layer.alpha_composite(rollie, (round(width * 0.73 - body_cx), round(height * 0.60 - body_cy)))
	return layer


def rounded(icon: Image.Image, radius_frac: float = 0.18) -> Image.Image:
	"""Legacy Android launchers show the bitmap as-is: round its corners."""
	ss = 4
	w, h = icon.size
	mask = Image.new("L", (w * ss, h * ss), 0)
	ImageDraw.Draw(mask).rounded_rectangle((0, 0, w * ss - 1, h * ss - 1), radius=round(w * ss * radius_frac), fill=255)
	mask = mask.resize((w, h), Image.LANCZOS)
	out = icon.convert("RGBA")
	out.putalpha(mask)
	return out


def save_png(image: Image.Image, path: Path):
	path.parent.mkdir(parents=True, exist_ok=True)
	image.save(path, optimize=True)


def save_jpeg(image: Image.Image, path: Path):
	path.parent.mkdir(parents=True, exist_ok=True)
	image.convert("RGB").save(path, quality=90, optimize=True, progressive=False)


def main() -> int:
	parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
	parser.add_argument("binary", type=Path, help="desktop Bugdom executable (Linux build)")
	parser.add_argument("--frames", type=int, default=DEFAULT_FRAMES)
	args = parser.parse_args()
	binary = args.binary.resolve()

	# The title scene drives every backdrop. Wide renders keep the BUGDOM logo whole.
	wide = render_title(binary, 2320, 720, args.frames)
	shelf = render_title(binary, 1920, 720, args.frames)
	square = render_title(binary, 1024, 1024, args.frames)
	icon = square_icon(square, 1024)

	# iOS: a single 1024 marketing icon; Xcode derives the rest. Must be opaque.
	save_png(icon, ROOT / "iOSBuild/Bugdom/Assets.xcassets/AppIcon.appiconset/Icon-1024.png")

	# tvOS: layered app icon (scene behind, Rollie in front for the parallax effect;
	# tvOS wants at least two layers with art, the middle one stays empty) and the
	# top-shelf banners.
	tv_logo = wide.crop((1000, 0, 2200, 720))			# ladybug + BUGDOM logo, 5:3
	for stack, (w, h) in (("App Icon - App Store.imagestack", (1280, 768)), ("App Icon.imagestack", (400, 240))):
		back = tv_logo.resize((w, h), Image.LANCZOS)
		save_png(back, TV_BRAND / stack / "Back.imagestacklayer/Content.imageset" / f"Icon-{w}x{h}.png")
		save_png(front_layer(w, h), TV_BRAND / stack / "Front.imagestacklayer/Content.imageset" / f"Icon-{w}x{h}.png")
	save_png(shelf, TV_BRAND / "Top Shelf Image.imageset/TopShelf-1920x720.png")
	save_png(wide, TV_BRAND / "Top Shelf Image Wide.imageset/TopShelf-2320x720.png")

	# Android: launcher icons (phones/tablets and Android TV), and the Android TV banner.
	for density, size in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
		save_png(rounded(icon.resize((size, size), Image.LANCZOS)), ANDROID_RES / f"mipmap-{density}/ic_launcher.png")
	for density, size in (("mdpi", 80), ("hdpi", 120), ("xhdpi", 160), ("xxhdpi", 240), ("xxxhdpi", 320)):
		save_png(rounded(icon.resize((size, size), Image.LANCZOS)), ANDROID_RES / f"mipmap-television-{density}/ic_launcher.png")
	banner = wide.crop((960, 0, 2240, 720))				# 16:9: ladybug + BUGDOM logo
	for density, (w, h) in (("mdpi", (160, 90)), ("hdpi", (240, 135)), ("xhdpi", (320, 180)),
							("xxhdpi", (480, 270)), ("xxxhdpi", (640, 360))):
		save_jpeg(banner.resize((w, h), Image.LANCZOS), ANDROID_RES / f"drawable-{density}/banner.jpg")
	save_jpeg(banner.resize((320, 180), Image.LANCZOS), ANDROID_RES / "drawable/banner.jpg")
	return 0


if __name__ == "__main__":
	sys.exit(main())
