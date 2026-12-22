#!/usr/bin/env python3
"""Genera los iconos de Claude98 para Windows 98.

Win98 no entiende los .ico con imágenes PNG ni con alfa de 32 bits: aquí se
escriben a mano como DIB de 4 bits (paleta VGA, para pantallas de 16 colores)
y de 8 bits (paleta propia), con su máscara AND para la transparencia.

Uso: python3 icono.py DIRECTORIO_SALIDA
Escribe claude98.ico, instalar.ico y vista.png (ampliada, para mirarla).
"""
import math
import struct
import sys

from PIL import Image, ImageDraw

BEIGE = (222, 214, 190)
BEIGE_LUZ = (244, 240, 226)
BEIGE_SOMBRA = (150, 140, 112)
BORDE = (64, 58, 44)
PANTALLA = (16, 26, 64)
PANTALLA_LUZ = (40, 58, 120)
NARANJA = (232, 120, 70)
NARANJA_LUZ = (246, 178, 140)
VERDE = (0, 140, 40)
VERDE_LUZ = (90, 210, 110)

VGA = [(0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128),
       (128, 0, 128), (0, 128, 128), (192, 192, 192), (128, 128, 128),
       (255, 0, 0), (0, 255, 0), (255, 255, 0), (0, 0, 255), (255, 0, 255),
       (0, 255, 255), (255, 255, 255)]


def estrella(d, cx, cy, r, color, s):
    """Chispa de 8 puntas (4 largas y 4 cortas)."""
    pts = []
    for i in range(16):
        ang = math.pi / 8 * i - math.pi / 2
        if i % 4 == 0:
            rr = r
        elif i % 2 == 0:
            rr = r * 0.62
        else:
            rr = r * 0.22
        pts.append(((cx + rr * math.cos(ang)) * s, (cy + rr * math.sin(ang)) * s))
    d.polygon(pts, fill=color)


# 16x16 hecho a mano, píxel a píxel: reducir el de 32 lo emborrona.
# . transparente  K borde  L beige claro  B beige  S sombra  N pantalla
# P brillo de pantalla  O naranja  Y naranja claro  G luz verde
PIXELES_16 = [
    ".KKKKKKKKKKKKKK.",
    "KLLLLLLLLLLLLLSK",
    "KLPPPPPPPPPPPBSK",
    "KLNNNNNONNNNNBSK",
    "KLNNNONONONNNBSK",
    "KLNNNNOYONNNNBSK",
    "KLNNOOYYYOONNBSK",
    "KLNNNNOYONNNNBSK",
    "KLNNNONONONNNBSK",
    "KLNNNNNONNNNNBSK",
    "KLBBBBBBBBBBGBSK",
    ".KKKKKKKKKKKKKK.",
    "......KSSK......",
    "..KKKKKKKKKKKK..",
    "..KLLLLLLLLLLK..",
    "..KKKKKKKKKKKK..",
]
# Flecha verde del instalador, encima (V verde, W verde claro, K borde)
FLECHA_16 = [
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "..........KKKK..",
    "..........KWVK..",
    "..........KWVK..",
    "........KKKWVKKK",
    "........KVWWVVVK",
    ".........KVVVVK.",
    "..........KVVK..",
    "...........KK...",
    "................",
]
COLORES_16 = {"K": BORDE, "L": BEIGE_LUZ, "B": BEIGE, "S": BEIGE_SOMBRA,
              "N": PANTALLA, "P": PANTALLA_LUZ, "O": NARANJA,
              "Y": NARANJA_LUZ, "G": (40, 200, 60), "V": VERDE,
              "W": VERDE_LUZ}


def dibujar_16(instalador=False):
    im = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    pix = im.load()
    capas = [PIXELES_16] + ([FLECHA_16] if instalador else [])
    for capa in capas:
        for y, fila in enumerate(capa):
            assert len(fila) == 16, fila
            for x, c in enumerate(fila):
                if c != ".":
                    pix[x, y] = COLORES_16[c] + (255,)
    return im


def dibujar(tam, instalador=False):
    """Dibuja en una rejilla de 32 unidades, a 8x, y reduce."""
    if tam == 16:
        return dibujar_16(instalador)
    s = 8 * tam / 32
    big = int(32 * s)
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)

    def R(x0, y0, x1, y1, **k):
        d.rectangle([x0 * s, y0 * s, x1 * s - 1, y1 * s - 1], **k)

    # Pie y base
    R(13, 22, 19, 26, fill=BEIGE_SOMBRA, outline=BORDE, width=int(s))
    R(7, 25.5, 25, 30, fill=BEIGE, outline=BORDE, width=int(s))
    R(8, 26.5, 24, 27.5, fill=BEIGE_LUZ)
    # Caja del monitor, con relieve
    d.rounded_rectangle([1 * s, 2 * s, 31 * s - 1, 24 * s - 1], radius=2.5 * s,
                        fill=BEIGE, outline=BORDE, width=int(s))
    R(2, 3, 30, 4, fill=BEIGE_LUZ)
    R(2, 3, 3, 23, fill=BEIGE_LUZ)
    R(29, 4, 30, 23, fill=BEIGE_SOMBRA)
    # Pantalla
    R(4.5, 5.5, 27.5, 20.5, fill=BEIGE_SOMBRA)
    R(5.5, 6.5, 27.5, 20.5, fill=PANTALLA)
    R(5.5, 6.5, 27.5, 8, fill=PANTALLA_LUZ)
    # Chispa naranja con brillo
    estrella(d, 16.5, 13.5, 7.2, NARANJA, s)
    estrella(d, 16.5, 13.5, 3.0, NARANJA_LUZ, s)
    # Lucecita de encendido
    R(25, 21.5, 27, 23, fill=(40, 200, 60))

    if instalador:
        # Flecha verde de "instalar" abajo a la derecha
        pts = [(21, 17), (27, 17), (27, 23), (31, 23), (24, 31), (17, 23), (21, 23)]
        d.polygon([(x * s, y * s) for x, y in pts], fill=VERDE, outline=BORDE,
                  width=int(s))
        pts = [(22, 18), (26, 18), (26, 24)]
        d.line([(x * s, y * s) for x, y in pts], fill=VERDE_LUZ, width=int(s))

    return im.resize((tam, tam), Image.LANCZOS)


def a_indices(im, paleta):
    """RGBA -> (índices, máscara) con la paleta dada (lista de RGB)."""
    w, h = im.size
    pix = im.load()
    idx = [[0] * w for _ in range(h)]
    mask = [[1] * w for _ in range(h)]
    cache = {}
    for y in range(h):
        for x in range(w):
            r, g, b, a = pix[x, y]
            if a < 110:
                continue
            mask[y][x] = 0
            c = (r, g, b)
            if c not in cache:
                cache[c] = min(range(len(paleta)), key=lambda i: sum(
                    (p - q) ** 2 for p, q in zip(paleta[i], c)))
            idx[y][x] = cache[c]
    return idx, mask


def paleta_8bits(im):
    opaco = Image.new("RGB", im.size, (0, 0, 0))
    opaco.paste(im, mask=im.split()[3].point(lambda a: 255 if a >= 110 else 0))
    q = opaco.quantize(colors=255, method=Image.MEDIANCUT)
    pal = q.getpalette()[:255 * 3]
    return [tuple(pal[i:i + 3]) for i in range(0, len(pal), 3)]


def dib(im, bpp):
    w, h = im.size
    paleta = VGA if bpp == 4 else paleta_8bits(im)
    paleta = paleta + [(0, 0, 0)] * ((1 << bpp) - len(paleta))
    idx, mask = a_indices(im, paleta)

    fila_xor = ((w * bpp + 31) // 32) * 4
    fila_and = ((w + 31) // 32) * 4
    xor = bytearray()
    andm = bytearray()
    for y in reversed(range(h)):  # DIB: de abajo arriba
        fila = bytearray(fila_xor)
        for x in range(w):
            if bpp == 8:
                fila[x] = idx[y][x]
            else:
                fila[x // 2] |= idx[y][x] << (4 if x % 2 == 0 else 0)
        xor += fila
        fila = bytearray(fila_and)
        for x in range(w):
            if mask[y][x]:
                fila[x // 8] |= 0x80 >> (x % 8)
        andm += fila

    cab = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, bpp, 0,
                      len(xor) + len(andm), 0, 0, 1 << bpp, 0)
    pal = b"".join(struct.pack("<BBBB", b, g, r, 0) for r, g, b in paleta)
    return cab + pal + bytes(xor) + bytes(andm)


def escribir_ico(ruta, imagenes):
    """imagenes: lista de (Image RGBA, bpp)."""
    datos = [(im.size[0], bpp, dib(im, bpp)) for im, bpp in imagenes]
    salida = struct.pack("<HHH", 0, 1, len(datos))
    pos = 6 + 16 * len(datos)
    cuerpo = b""
    for tam, bpp, d in datos:
        salida += struct.pack("<BBBBHHII", tam % 256, tam % 256,
                              16 if bpp == 4 else 0, 0, 1, bpp, len(d), pos)
        pos += len(d)
        cuerpo += d
    with open(ruta, "wb") as f:
        f.write(salida + cuerpo)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "."
    vista = Image.new("RGBA", (16 * 8 + 32 * 8 + 48 * 4 + 40, 32 * 8 * 2 + 30),
                      (0, 128, 128, 255))  # fondo verde azulado de Win98
    for fila, (nombre, inst) in enumerate([("claude98", False),
                                           ("instalar", True)]):
        imgs = {t: dibujar(t, inst) for t in (16, 32, 48)}
        escribir_ico(f"{out}/{nombre}.ico",
                     [(imgs[16], 4), (imgs[32], 4), (imgs[16], 8),
                      (imgs[32], 8), (imgs[48], 8)])
        x = 10
        for t, z in ((16, 8), (32, 8), (48, 4)):
            g = imgs[t].resize((t * z, t * z), Image.NEAREST)
            vista.alpha_composite(g, (x, 10 + fila * (32 * 8 + 10)))
            x += t * z + 10
    vista.save(f"{out}/vista.png")


if __name__ == "__main__":
    main()
