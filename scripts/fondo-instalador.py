#!/usr/bin/env python3
"""El fondo de la ventana del instalador (.dmg): el tapete de corte azul, con la flecha a la carpeta Aplicaciones.

Uso: python3 -P scripts/fondo-instalador.py     (necesita Pillow y NumPy)
Dibujado en código, sin texturas de Adobe Stock: va en el repositorio. Deja resources/instalador-fondo.png (a 2x, 144 ppp).
"""
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
WIDE, HIGH = 660, 500  # puntos: lo mismo que la ventana en scripts/instalador-mac.sh
S = 4  # se dibuja al doble de lo que se entrega
CM = 30
VINYL, INK = (66, 148, 204), (222, 240, 252)
ICONS = (165, 495), 200  # centros de los dos iconos

chance = np.random.default_rng(122)
w, h = WIDE * S, HIGH * S
# Piel de plástico: granitos suaves en relieve y una luz ancha.
grain = Image.fromarray(chance.normal(128, 55, (h // 5, w // 5)).clip(0, 255).astype("uint8")).resize((w, h), Image.BICUBIC)
grain = np.asarray(grain).astype("float32") - 128
relief = (grain - np.roll(grain, (4, 4), (0, 1))) * 0.10
down, across = np.mgrid[0:h, 0:w]
light = 1.05 - 0.20 * np.hypot((across / w - 0.42), (down / h - 0.35))
base = np.stack([np.full((h, w), c, "float32") * light + relief for c in VINYL], 2)

lines = Image.new("L", (w, h), 0)
pen = ImageDraw.Draw(lines)
x0, y0 = (WIDE % CM) / 2, (HIGH % CM) / 2
for i in range(WIDE // CM + 1):
    x = (x0 + i * CM) * S
    pen.line((x, 0, x, h), fill=120 if i % 5 == 1 else 52, width=S if i % 5 == 1 else S // 2)
for i in range(HIGH // CM + 1):
    y = (y0 + i * CM) * S
    pen.line((0, y, w, y), fill=120 if i % 5 == 2 else 52, width=S if i % 5 == 2 else S // 2)

(left, right), level = ICONS
arrow = Image.new("L", (w, h), 0)
pen = ImageDraw.Draw(arrow)
a, b, y = (left + 92) * S, (right - 92) * S, level * S
pen.line((a, y, b, y), fill=255, width=5 * S)
pen.line((b - 20 * S, y - 18 * S, b, y, b - 20 * S, y + 18 * S), fill=255, width=5 * S, joint="curve")
for px, py in ((a, y), (b, y), (b - 20 * S, y - 18 * S), (b - 20 * S, y + 18 * S)):
    pen.ellipse((px - 2.5 * S, py - 2.5 * S, px + 2.5 * S, py + 2.5 * S), fill=255)

words = Image.new("L", (w, h), 0)
pen = ImageDraw.Draw(words)
font = lambda size, bold: ImageFont.truetype("/System/Library/Fonts/Helvetica.ttc", size * S, index=1 if bold else 0)
pen.text((w / 2, 62 * S), "Arrastra Aula 122 a Aplicaciones", font=font(23, True), fill=255, anchor="mm")
# La tinta de lo impreso no agarró igual en todos lados.
wear = np.clip(0.90 + grain / 420, 0.6, 1)

# Bajo los nombres (Finder los escribe en negro), el vinil un poco más claro para que se lean.
halo = Image.new("L", (w, h), 0)
pen = ImageDraw.Draw(halo)
for x, y, half in ((left, level, 62), (right, level, 62), (WIDE / 2, 380, 84)):  # las dos y el Léeme
    pen.rounded_rectangle(((x - half) * S, (y + 54) * S, (x + half) * S, (y + 80) * S), 13 * S, fill=165)
halo = np.asarray(halo.filter(ImageFilter.GaussianBlur(3 * S))).astype("float32") / 255

for mask, strength in ((lines, 1.0), (arrow, 0.95), (words, 1.0)):
    m = (np.asarray(mask).astype("float32") / 255 * strength * wear)[..., None]
    base = base * (1 - m) + np.array(INK, "float32") * m
base = base * (1 - halo[..., None]) + np.array((236, 246, 253), "float32") * halo[..., None]
image = Image.fromarray(base.clip(0, 255).astype("uint8")).resize((WIDE * 2, HIGH * 2), Image.LANCZOS)
image.save(ROOT / "resources/instalador-fondo.png", dpi=(144, 144), optimize=True)
