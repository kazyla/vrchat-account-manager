"""Génère les icônes de l'application (dessin original).

Produit app.ico (16 à 256 px) et les 3 icônes de la zone de notification.
"""

import math

from PIL import Image, ImageDraw

SS = 4  # sur-échantillonnage pour des bords nets à toutes les tailles


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def gradient(S, c1, c2):
    g = Image.new("RGBA", (S, S))
    px = g.load()
    for y in range(S):
        for x in range(S):
            t = (x * 0.35 + y * 0.65) / S
            px[x, y] = lerp(c1, c2, t) + (255,)
    return g


def person(d, cx, cy, s, fill):
    """Silhouette : tête + épaules (cx, cy = centre de la tête, s = rayon de la tête)."""
    d.ellipse((cx - s, cy - s, cx + s, cy + s), fill=fill)
    w, h = s * 2.5, s * 2.2
    top = cy + s * 1.35
    d.pieslice((cx - w, top, cx + w, top + h * 2), 180, 360, fill=fill)


def draw(size, badge=None):
    S = size * SS
    base = gradient(S, (46, 52, 128), (18, 150, 160))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, S - 1, S - 1), radius=int(S * 0.22), fill=255)
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    img.paste(base, (0, 0), mask)
    # reflet léger en haut
    hl = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(hl).rounded_rectangle(
        (0, 0, S - 1, int(S * 0.5)), radius=int(S * 0.22), fill=(255, 255, 255, 30)
    )
    img = Image.alpha_composite(
        img, Image.composite(hl, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask)
    )
    # deux profils (bustes coupés net), celui de derrière en bleu clair, celui de devant en blanc
    people = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    pd = ImageDraw.Draw(people, "RGBA")

    def bust(cx, cy, r, fill):
        pd.ellipse((cx - r, cy - r, cx + r, cy + r), fill=fill)
        w = r * 2.1
        top = cy + r * 1.25
        pd.pieslice((cx - w, top, cx + w, top + w * 1.9), 180, 360, fill=fill)

    bust(S * 0.355, S * 0.275, S * 0.105, (196, 232, 255, 235))
    bust(S * 0.600, S * 0.335, S * 0.135, (255, 255, 255, 255))
    cut = Image.new("L", (S, S), 0)
    ImageDraw.Draw(cut).rectangle((0, 0, S, int(S * (0.66 if size >= 32 else 0.80))), fill=255)
    clipped = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    clipped.paste(people, (0, 0), cut)
    img = Image.alpha_composite(
        img, Image.composite(clipped, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask)
    )
    d = ImageDraw.Draw(img, "RGBA")
    # flèches d'échange (deux arcs), visibles dès 32 px
    if size >= 32:
        mint = (120, 255, 200, 255)
        w = max(2, int(S * 0.04))
        cx, cy, rx, ry = S * 0.5, S * 0.815, S * 0.27, S * 0.11
        d.arc((cx - rx, cy - ry, cx + rx, cy + ry), 195, 345, fill=mint, width=w)
        d.arc((cx - rx, cy - ry, cx + rx, cy + ry), 15, 165, fill=mint, width=w)
        for ang, sign in ((345, 1), (165, -1)):
            ax = cx + math.cos(math.radians(ang)) * rx
            ay = cy + math.sin(math.radians(ang)) * ry
            k = S * 0.06
            d.polygon(
                [
                    (ax + sign * k * 0.9, ay - k * 0.35),
                    (ax - sign * k * 0.55, ay - k * 1.15),
                    (ax - sign * k * 0.55, ay + k * 0.85),
                ],
                fill=mint,
            )
    if badge:
        r = S * 0.22
        cx, cy = S * 0.80, S * 0.80
        d.ellipse(
            (cx - r * 1.18, cy - r * 1.18, cx + r * 1.18, cy + r * 1.18), fill=(18, 22, 40, 255)
        )
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=badge)
    return img.resize((size, size), Image.LANCZOS)


def save_ico(path, sizes, badge=None):
    imgs = [draw(s, badge) for s in sizes]
    imgs[-1].save(
        path, format="ICO", sizes=[(i.width, i.height) for i in imgs], append_images=imgs[:-1]
    )


SIZES_APP = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
save_ico("app.ico", SIZES_APP)
save_ico("tray_idle.ico", [16, 20, 24, 32, 48])
save_ico("tray_busy.ico", [16, 20, 24, 32, 48], badge=(255, 170, 40, 255))
save_ico("tray_ok.ico", [16, 20, 24, 32, 48], badge=(60, 220, 120, 255))
# aperçu
sheet = Image.new("RGBA", (256 + 3 * 80 + 80, 280), (236, 238, 242, 255))
sheet.paste(draw(256), (10, 10), draw(256))
x = 290
for b in (None, (255, 170, 40, 255), (60, 220, 120, 255)):
    for i, sz in enumerate((16, 32, 48)):
        im = draw(sz, b)
        sheet.paste(im, (x, 10 + i * 70), im)
    x += 80
im16 = draw(16)
sheet.paste(im16.resize((64, 64), Image.NEAREST), (10, 220), im16.resize((64, 64), Image.NEAREST))
sheet.convert("RGB").save("preview.png")
print("ok")
