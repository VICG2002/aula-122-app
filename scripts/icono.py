#!/usr/bin/env python3
"""El icono de la app: el logo de Aula 122 como calcomanía de vinil, bien pegada, sobre el tapete de corte verde.

Uso: python3 scripts/icono.py [logo.png] [carpeta para ver los tamaños chicos]   (con build/test_writer ya compilado; necesita Pillow y NumPy)
El tapete lo pinta el mismo código de la app, sin las texturas de Adobe Stock: el icono va en el repositorio.
Deja resources/icono-1024.png y resources/icon.icns.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
BIG = 2048  # se compone al doble y se reduce
BODY = 1648  # la placa de los iconos de macOS: 824 de 1024
ROUND = 370
# De chico el logo ocupa más, para que se lea.
DISC = {16: 1.0, 32: 0.94, 64: 0.88}
# Y su trazo engorda: a su medida, las líneas miden menos de un píxel y se apagan.
THICKEN = {16: 31, 32: 19, 64: 9}
# La orilla blanca, en radios; a 16 píxeles no cabe.
RIM = {16: 0, 32: 0.075, 64: 0.065}


def sticker(logo, size, thicken, rim):
    """El vinil de la pantalla de proyectos (`LogoButton::sticker`), sin la esquina despegada (el autor, 23-dic): orilla
    blanca, grano, rayoncitos y el brillo ancho del plástico."""
    chance = np.random.default_rng(122)
    fine = 2 if size < 1024 else 1
    disc = Image.new("L", (size * 2, size * 2), 0)
    ImageDraw.Draw(disc).ellipse((0, 0, size * 2 - 1, size * 2 - 1), fill=255)
    disc = disc.resize((size, size), Image.LANCZOS)
    border = round(size / 2 * rim)
    inner = size - 2 * border
    mark = logo.resize((inner, inner), Image.LANCZOS)
    if thicken:
        alpha = mark.getchannel("A")
        mark = mark.convert("RGB").filter(ImageFilter.MaxFilter(thicken))
        mark.putalpha(alpha)
    face = Image.new("RGBA", (size, size), (244, 242, 236, 255))
    face.alpha_composite(mark, (border, border))
    # El poro del vinil, que casi no se nota, y las motitas claras y oscuras.
    pore = Image.fromarray(chance.normal(128, 60, (size // 3 * fine, size // 3 * fine)).clip(0, 255).astype("uint8")).resize((size, size), Image.BICUBIC)
    pore = np.asarray(pore.filter(ImageFilter.GaussianBlur(1.6))).astype("float32") - 128
    relief = pore - np.roll(pore, (2, 2), (0, 1))
    soft = Image.fromarray(chance.normal(128, 70, (48, 48)).clip(0, 255).astype("uint8")).resize((size, size), Image.BICUBIC)
    waves = np.asarray(soft).astype("float32") - 128
    # El brillo cruza de arriba a la izquierda; abajo a la derecha cae la sombra.
    down, across = np.mgrid[0:size, 0:size] / size
    slant = (across + down) / 2
    gloss = np.interp(slant + waves / 30000, (0.10, 0.26, 0.36, 0.40), (0, 74, 40, 0)) / 255
    shade = np.interp(slant, (0.70, 0.95), (0, 0.16))
    scratches = Image.new("L", (size, size), 0)
    pen = ImageDraw.Draw(scratches)
    for _ in range(16):
        x, y, turn, long = chance.random() * size, chance.random() * size, chance.random() * np.pi, size * (0.04 + 0.13 * chance.random())
        pen.line((x, y, x + np.cos(turn) * long, y + np.sin(turn) * long), fill=int(chance.integers(24, 60)), width=max(2, size // 700))
    motes = Image.new("L", (size, size), 128)
    pen = ImageDraw.Draw(motes)
    for x, y, wide, tone in zip(chance.random(5200) * size, chance.random(5200) * size, chance.gamma(2, size / 1100, 5200), chance.integers(0, 2, 5200)):
        pen.ellipse((x, y, x + 1 + wide, y + 1 + wide), fill=128 + (46 if tone else -40))
    motes = np.asarray(motes.filter(ImageFilter.GaussianBlur(0.9))).astype("float32") - 128
    white = 1 - (1 - gloss) * (1 - np.asarray(scratches.filter(ImageFilter.GaussianBlur(0.8))) / 255)
    pixels = np.asarray(face.convert("RGB")).astype("float32")
    pixels = pixels * (1 - shade[..., None]) + relief[..., None] * 0.1 + waves[..., None] * 0.02 + motes[..., None] * 0.5
    pixels = pixels + (255 - pixels) * white[..., None]
    # El grueso del vinil: luz en la orilla de arriba, sombra en la de abajo.
    step = max(2, size // 340)
    whole = np.asarray(disc).astype("float32") / 255
    lit = (whole - np.roll(whole, (step, step), (0, 1))).clip(0, 1)[..., None]
    dim = (whole - np.roll(whole, (-step, -step), (0, 1))).clip(0, 1)[..., None]
    pixels = pixels + (255 - pixels) * lit * 0.6
    pixels = pixels * (1 - dim * 0.35)
    done = Image.fromarray(pixels.clip(0, 255).astype("uint8")).convert("RGBA")
    done.putalpha(disc)
    return done


def compose(mat, logo, disc, thicken, rim):
    edge = (BIG - BODY) // 2
    mask = Image.new("L", (BIG, BIG), 0)
    ImageDraw.Draw(mask).rounded_rectangle((edge, edge, edge + BODY - 1, edge + BODY - 1), ROUND, fill=255)
    plate = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0))
    plate.paste(mat, (edge, edge))
    size = round(BODY * disc)
    at = (BIG - size) // 2
    mark = sticker(logo, size, thicken, rim)
    # La sombra del disco, de algo delgado y pegado: casi no se separa.
    for blur, down, alpha in ((8, 5, 0.6), (26, 12, 0.4)):
        shade = Image.new("L", (BIG, BIG), 0)
        shade.paste(mark.getchannel("A"), (at, at + down))
        shade = shade.filter(ImageFilter.GaussianBlur(blur)).point(lambda v, a=alpha: int(v * a))
        plate.paste(Image.new("RGBA", (BIG, BIG), (0, 10, 8, 255)), (0, 0), shade)
    plate.alpha_composite(mark, (at, at))
    # Una luz fina en la orilla de arriba: el grueso del tapete.
    inner = ImageChops.subtract(mask, ImageChops.offset(mask, 0, 5)).point(lambda v: int(v * 0.35))
    plate.paste(Image.new("RGBA", (BIG, BIG), (255, 255, 255, 255)), (0, 0), inner)
    plate.putalpha(mask)
    return plate


def main():
    logo = Image.open(sys.argv[1] if len(sys.argv) > 1 else ROOT / "resources/logo-color.png").convert("RGBA")
    logo = logo.crop(logo.getchannel("A").getbbox())
    with tempfile.TemporaryDirectory() as folder:
        shot = Path(folder) / "tapete.png"
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", AULA_ICONO_TAPETE=str(shot))
        env.pop("AULA_TEXTURAS", None)
        subprocess.run([ROOT / "build/test_writer", "matForTheAppIcon"], env=env, check=True, stdout=subprocess.DEVNULL)
        mat = Image.open(shot).convert("RGBA")
        icons = Path(folder) / "aula.iconset"
        icons.mkdir()
        for points in (16, 32, 128, 256, 512):
            for ratio in (1, 2):
                pixels = points * ratio
                image = compose(mat, logo, DISC.get(pixels, 0.84), THICKEN.get(pixels), RIM.get(pixels, 0.06)).resize((pixels, pixels), Image.LANCZOS)
                image.save(icons / f"icon_{points}x{points}{'@2x' if ratio == 2 else ''}.png")
                if (pixels, ratio) in ((16, 1), (32, 1), (64, 2), (128, 1), (256, 1)) and len(sys.argv) > 2:
                    image.save(Path(sys.argv[2]) / f"icono-{pixels}.png")
                if pixels == 1024:
                    image.save(ROOT / "resources/icono-1024.png")
        subprocess.run(["iconutil", "-c", "icns", icons, "-o", ROOT / "resources/icon.icns"], check=True)


main()
