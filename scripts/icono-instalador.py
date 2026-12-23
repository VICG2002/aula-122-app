#!/usr/bin/env python3
"""El icono del instalador: una caja de cartón con el logo de Aula (el autor, 23-dic). La caja la hace Blender, en código, sin fotos.

Uso: python3 -P scripts/icono-instalador.py   (necesita Blender en Aplicaciones y Pillow; un minuto)
Deja resources/instalador-1024.png, resources/instalador.icns (Mac) y resources/instalador.ico (Windows).
"""
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
BLENDER = "/Applications/Blender.app/Contents/MacOS/Blender"
FILLS = 0.9  # lo que ocupa la caja en el cuadro


def render(folder, name, pixels, samples, small, logo):
    out = folder / f"{name}.png"
    if out.exists():
        return Image.open(out).convert("RGBA")
    subprocess.run([BLENDER, "-b", "--factory-startup", "-P", ROOT / "scripts/icono-instalador-3d.py", "--", out,
                    str(pixels), str(samples), str(int(small)), logo, folder], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return Image.open(out).convert("RGBA")


def kraft(folder, size=3072, flutes=32):
    """El papel del cartón, que se repite sin costura: fibras de verdad (trazos cortos, casi todos a lo largo), motas de
    corteza, grano fino y las ondas del corrugado, que apenas se marcan. Deja kraft.png (color) y relieve.png."""
    chance = np.random.default_rng(122)

    def cloud(cells, across=1.0):
        small = chance.random((cells, max(1, round(cells * across)))).astype("float32")
        small = np.pad(small, 2, mode="wrap")
        big = Image.fromarray(small).resize((round(size * small.shape[1] / (small.shape[1] - 4)), round(size * small.shape[0] / (small.shape[0] - 4))), Image.BICUBIC)
        x, y = (big.width - size) // 2, (big.height - size) // 2
        return np.asarray(big.crop((x, y, x + size, y + size))) - 0.5

    def fibres(count, long, thick, spread, soft):
        sheet = Image.new("L", (size, size), 128)
        pen = ImageDraw.Draw(sheet)
        for x, y, turn, bend, reach, tone in zip(chance.random(count) * size, chance.random(count) * size, chance.normal(0, spread, count),
                                                 chance.normal(0, 0.5, count), chance.gamma(3, long / 3, count), chance.normal(128, 46, count)):
            line = []
            for step in range(6):
                line.append((x, y))
                x, y, turn = x + np.sin(turn) * reach / 5, y + np.cos(turn) * reach / 5, turn + bend / 5
            tone = int(np.clip(tone, 0, 255))
            for dx in (0, size if min(p[0] for p in line) < 0 else -size if max(p[0] for p in line) > size else 0):
                for dy in (0, -size if max(p[1] for p in line) > size else size if min(p[1] for p in line) < 0 else 0):
                    pen.line([(a + dx, b + dy) for a, b in line], fill=tone, width=thick)
        return np.asarray(sheet.filter(ImageFilter.GaussianBlur(soft))).astype("float32") / 128 - 1

    deep = fibres(42000, 120, 5, 0.55, 2.2)
    top = fibres(60000, 80, 3, 0.8, 0.9)
    grain = chance.normal(0, 1, (size, size)).astype("float32")
    flecks = Image.new("L", (size, size), 0)
    pen = ImageDraw.Draw(flecks)
    for x, y, long, wide, tone in zip(chance.random(1500) * size, chance.random(1500) * size, chance.gamma(2, 6, 1500), chance.gamma(2, 1.6, 1500), chance.integers(60, 230, 1500)):
        pen.ellipse((x, y, x + 1 + wide, y + 1 + long), fill=int(tone))
    flecks = np.asarray(flecks.filter(ImageFilter.GaussianBlur(0.8))).astype("float32") / 255
    # La onda: el papel queda pegado en cada cresta y se hunde un poco entre una y otra, nunca igual a todo lo largo.
    phase = (np.arange(size) / size * flutes * 2 * np.pi)[None] + cloud(6) * 1.1
    wave = np.cos(phase) * (0.75 + cloud(9) * 0.9)
    shade = 1 + 0.105 * deep + 0.12 * top + 0.016 * grain + 0.05 * cloud(5) + 0.05 * cloud(40) + 0.018 * wave
    color = np.array([186, 143, 98], "float32") * shade[..., None]
    color += np.array([-2, 0, 5], "float32") * (deep + top)[..., None] * 4
    color = color * (1 - flecks[..., None] * 0.62) + np.array([74, 47, 26], "float32") * flecks[..., None] * 0.62
    Image.fromarray(np.clip(color, 0, 255).astype("uint8")).save(folder / "kraft.png")
    height = 0.5 + 0.17 * wave + 0.10 * deep + 0.11 * top + 0.012 * grain
    Image.fromarray((np.clip(height, 0, 1) * 65535).astype("uint16")).save(folder / "relieve.png")


def frame(image, fills):
    """La caja sola y centrada, sin sombra (el autor, 23-dic)."""
    left, top, right, bottom = image.getchannel("A").point(lambda a: 255 * (a > 127)).getbbox()
    side = round(max(right - left, bottom - top) / fills)
    x, y = (left + right - side) // 2, (top + bottom - side) // 2
    return image.crop((x, y, x + side, y + side))


def main():
    logo = ROOT / "resources/logo-color.png"
    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(sys.argv[1] if len(sys.argv) > 1 else temporary)  # con una carpeta, los renders que ya estén ahí no se repiten
        # De chico, el trazo del logo engorda: a su medida mide menos de un píxel y se apaga.
        bold = Image.open(logo).convert("RGBA")
        alpha = bold.getchannel("A")
        bold = bold.convert("RGB").filter(ImageFilter.MaxFilter(9))
        bold.putalpha(alpha)
        bold.save(folder / "grueso.png")
        kraft(folder)
        whole = frame(render(folder, "caja", 1500, 64, False, logo), FILLS)
        small = frame(render(folder, "chica", 640, 64, True, folder / "grueso.png"), 0.97)
        made = {}
        for size in (16, 20, 24, 32, 40, 48, 64, 128, 256, 512, 1024):
            made[size] = (small if size <= 48 else whole).resize((size, size), Image.LANCZOS)
            if size <= 48:
                made[size] = made[size].filter(ImageFilter.UnsharpMask(0.6, 60, 0))
        made[1024].save(ROOT / "resources/instalador-1024.png")
        made[256].save(ROOT / "resources/instalador.ico", sizes=[(s, s) for s in made if s <= 256],
                       append_images=[made[s] for s in made if s < 256])
        icons = folder / "caja.iconset"
        icons.mkdir(exist_ok=True)
        for points in (16, 32, 128, 256, 512):
            for ratio in (1, 2):
                made[points * ratio].save(icons / f"icon_{points}x{points}{'@2x' if ratio == 2 else ''}.png")
        subprocess.run(["iconutil", "-c", "icns", icons, "-o", ROOT / "resources/instalador.icns"], check=True)


main()
