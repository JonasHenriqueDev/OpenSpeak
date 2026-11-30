#!/usr/bin/env python3
"""Gera a arte sorteada para quem entra sem perfil (native/client/assets/guest/).

- avatar-N.gif (128x128, animado) + avatar-N.png (primeiro quadro, para a lista)
- banner-N.gif (480x192, animado, proporção 5:2 do card)

Tudo desenhado do zero aqui (sem imagens de terceiros) e embutido no app: o
servidor só sorteia os números (GuestAvatarCount/GuestBannerCount em
native/common/Protocol.h), então nada é baixado. Rode de novo ao mudar o desenho:
    python scripts/gen_guest_art.py   (requer Pillow)
"""
import math
import random
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'native' / 'client' / 'assets' / 'guest'
SS = 3  # supersample
FRAMES = 16
FRAME_MS = 70

# Corpos dos bonequinhos (balão "blob" com olhos, no espírito do ícone).
BODIES = ['#ff6b6b', '#ffa94d', '#ffd43b', '#69db7c', '#38d9a9', '#4dabf7', '#748ffc', '#da77f2',
          '#f783ac', '#20c997', '#ff8787', '#91a7ff']
BACKS = ['#2b2d42', '#1b263b', '#2d1e2f', '#14213d', '#22223b', '#1a1a2e', '#2f3e46', '#283618',
         '#3d2c2e', '#1d3557', '#312244', '#25283d']


def rgb(hex_color):
    return tuple(int(hex_color[i:i + 2], 16) for i in (1, 3, 5))


def lighter(color, amount):
    return tuple(min(255, int(c + (255 - c) * amount)) for c in color)


def darker(color, amount):
    return tuple(max(0, int(c * (1 - amount))) for c in color)


def ellipse(draw, cx, cy, rx, ry, **kw):
    draw.ellipse([(cx - rx) * SS, (cy - ry) * SS, (cx + rx) * SS, (cy + ry) * SS], **kw)


def poly(draw, points, **kw):
    draw.polygon([(x * SS, y * SS) for x, y in points], **kw)


def line(draw, points, width, **kw):
    draw.line([(x * SS, y * SS) for x, y in points], width=int(width * SS), joint='curve', **kw)


def blob(draw, cx, cy, r, t, body, style):
    """Bonequinho: corpo que pula/estica, olhos que olham em volta e piscam, e um acessório."""
    bounce = abs(math.sin(t * math.pi))  # 0..1..0
    squash = 1 + 0.10 * (1 - bounce) - 0.04 * bounce
    rx, ry = r * squash, r / squash
    cy = cy - bounce * r * 0.18 + (ry - r)
    # sombra
    ellipse(draw, cx, cy + ry + r * 0.10 + bounce * r * 0.18, rx * (0.8 - 0.25 * bounce), r * 0.10, fill=(0, 0, 0, 70))
    ellipse(draw, cx, cy, rx, ry, fill=rgb(body))
    ellipse(draw, cx - rx * 0.35, cy - ry * 0.40, rx * 0.30, ry * 0.18, fill=lighter(rgb(body), 0.45))  # brilho

    look = math.sin(t * 2 * math.pi) * r * 0.08
    blink = style['blink'] and 0.40 < (t % 1) < 0.48
    eye_y = cy - ry * 0.12
    for side in (-1, 1):
        ex = cx + side * rx * 0.34
        if blink:
            line(draw, [(ex - r * 0.14, eye_y), (ex + r * 0.14, eye_y)], r * 0.06, fill=(30, 30, 40))
            continue
        size = r * (0.22 if style['googly'] else 0.17)
        ellipse(draw, ex, eye_y, size, size * 1.1, fill=(255, 255, 255))
        pupil = size * 0.55
        wobble = math.sin(t * 2 * math.pi * (2 if style['googly'] else 1) + side) * size * 0.35 if style['googly'] else 0
        ellipse(draw, ex + look + wobble, eye_y + size * 0.15, pupil, pupil, fill=(25, 25, 35))
        ellipse(draw, ex + look + wobble - pupil * 0.35, eye_y - pupil * 0.2, pupil * 0.3, pupil * 0.3, fill=(255, 255, 255))

    mouth_y = cy + ry * 0.32
    mouth = style['mouth']
    if mouth == 'smile':
        draw.arc([(cx - r * 0.28) * SS, (mouth_y - r * 0.22) * SS, (cx + r * 0.28) * SS, (mouth_y + r * 0.14) * SS],
                 20, 160, fill=(30, 30, 40), width=int(r * 0.07 * SS))
    elif mouth == 'o':
        open_ = 0.08 + 0.08 * bounce
        ellipse(draw, cx, mouth_y, r * 0.10, r * open_ + r * 0.02, fill=(60, 20, 30))
    elif mouth == 'tongue':
        draw.arc([(cx - r * 0.26) * SS, (mouth_y - r * 0.20) * SS, (cx + r * 0.26) * SS, (mouth_y + r * 0.12) * SS],
                 20, 160, fill=(30, 30, 40), width=int(r * 0.07 * SS))
        ellipse(draw, cx + r * 0.08, mouth_y + r * 0.13, r * 0.09, r * (0.10 + 0.05 * bounce), fill=(255, 110, 140))
    elif mouth == 'grin':
        poly(draw, [(cx - r * 0.30, mouth_y - r * 0.04), (cx + r * 0.30, mouth_y - r * 0.04), (cx, mouth_y + r * 0.22)],
             fill=(60, 20, 30))
        poly(draw, [(cx - r * 0.24, mouth_y - r * 0.04), (cx + r * 0.24, mouth_y - r * 0.04), (cx, mouth_y + r * 0.04)],
             fill=(255, 255, 255))
    # bochechas
    for side in (-1, 1):
        ellipse(draw, cx + side * rx * 0.58, cy + ry * 0.16, r * 0.10, r * 0.06, fill=(255, 120, 150, 110))

    top = cy - ry
    acc = style['accessory']
    if acc == 'party':
        poly(draw, [(cx - r * 0.26, top + r * 0.08), (cx + r * 0.26, top + r * 0.08), (cx + r * 0.06, top - r * 0.62)],
             fill=(255, 212, 59))
        for i in range(3):
            y = top - r * 0.08 - i * r * 0.18
            line(draw, [(cx - r * 0.20 + i * r * 0.06, y), (cx + r * 0.18 - i * r * 0.04, y)], r * 0.05, fill=(240, 56, 75))
        ellipse(draw, cx + r * 0.06, top - r * 0.66, r * 0.09, r * 0.09, fill=(77, 171, 247))
    elif acc == 'shades':
        for side in (-1, 1):
            ellipse(draw, cx + side * rx * 0.34, eye_y, r * 0.22, r * 0.16, fill=(20, 20, 28))
        line(draw, [(cx - rx * 0.12, eye_y - r * 0.04), (cx + rx * 0.12, eye_y - r * 0.04)], r * 0.05, fill=(20, 20, 28))
        line(draw, [(cx - rx * 0.42, eye_y - r * 0.10), (cx - rx * 0.30, eye_y - r * 0.10)], r * 0.04, fill=(255, 255, 255))
    elif acc == 'crown':
        base = top + r * 0.06
        poly(draw, [(cx - r * 0.34, base), (cx - r * 0.34, base - r * 0.30), (cx - r * 0.17, base - r * 0.14),
                    (cx, base - r * 0.38), (cx + r * 0.17, base - r * 0.14), (cx + r * 0.34, base - r * 0.30),
                    (cx + r * 0.34, base)], fill=(255, 200, 40))
        ellipse(draw, cx, base - r * 0.12, r * 0.06, r * 0.06, fill=(240, 56, 75))
    elif acc == 'antenna':
        sway = math.sin(t * 2 * math.pi) * r * 0.20
        line(draw, [(cx, top + r * 0.04), (cx + sway, top - r * 0.45)], r * 0.05, fill=darker(rgb(body), 0.35))
        ellipse(draw, cx + sway, top - r * 0.50, r * 0.11, r * 0.11, fill=(255, 235, 90) if bounce > 0.5 else (255, 140, 60))
    elif acc == 'propeller':
        line(draw, [(cx, top + r * 0.04), (cx, top - r * 0.22)], r * 0.05, fill=(60, 60, 70))
        spin = math.cos(t * 2 * math.pi * 4)
        ellipse(draw, cx, top - r * 0.24, r * 0.40 * abs(spin) + r * 0.04, r * 0.06, fill=(240, 56, 75))
        ellipse(draw, cx, top + r * 0.02, r * 0.22, r * 0.10, fill=(77, 171, 247))
    elif acc == 'bow':
        bx, by = cx + r * 0.42, top + r * 0.18
        poly(draw, [(bx, by), (bx - r * 0.24, by - r * 0.16), (bx - r * 0.24, by + r * 0.16)], fill=(255, 100, 160))
        poly(draw, [(bx, by), (bx + r * 0.24, by - r * 0.16), (bx + r * 0.24, by + r * 0.16)], fill=(255, 100, 160))
        ellipse(draw, bx, by, r * 0.07, r * 0.07, fill=(230, 60, 130))


AVATAR_STYLES = [
    dict(mouth='smile', accessory='party', googly=False, blink=True),
    dict(mouth='o', accessory='antenna', googly=True, blink=False),
    dict(mouth='tongue', accessory='shades', googly=False, blink=False),
    dict(mouth='grin', accessory='crown', googly=False, blink=True),
    dict(mouth='smile', accessory='propeller', googly=False, blink=True),
    dict(mouth='o', accessory='bow', googly=False, blink=True),
    dict(mouth='tongue', accessory='antenna', googly=True, blink=False),
    dict(mouth='grin', accessory='shades', googly=False, blink=False),
    dict(mouth='smile', accessory='crown', googly=True, blink=False),
    dict(mouth='o', accessory='party', googly=False, blink=True),
    dict(mouth='tongue', accessory='propeller', googly=True, blink=False),
    dict(mouth='grin', accessory='bow', googly=False, blink=True),
]


def save_gif(frames, path):
    small = [f.convert('RGB').quantize(colors=64, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE) for f in frames]
    small[0].save(path, save_all=True, append_images=small[1:], duration=FRAME_MS, loop=0, optimize=True, disposal=1)


def avatar(index):
    size = 128
    style = AVATAR_STYLES[index]
    back = rgb(BACKS[index])
    frames = []
    for f in range(FRAMES):
        t = f / FRAMES
        img = Image.new('RGBA', (size * SS, size * SS), back + (255,))
        draw = ImageDraw.Draw(img, 'RGBA')
        # fundo com bolinhas que giram devagar
        for k in range(6):
            a = t * 2 * math.pi / 3 + k * math.pi / 3
            ellipse(draw, 64 + math.cos(a) * 52, 64 + math.sin(a) * 52, 5, 5, fill=lighter(back, 0.18))
        blob(draw, 64, 70, 36, t, BODIES[index], style)
        frames.append(img.resize((size, size), Image.LANCZOS))
    save_gif(frames, OUT / f'avatar-{index}.gif')
    frames[0].convert('RGB').save(OUT / f'avatar-{index}.png', optimize=True)


def banner(index):
    w, h = 480, 192
    rng = random.Random(index * 7919)
    frames = []
    for f in range(FRAMES):
        t = f / FRAMES
        img = Image.new('RGBA', (w * SS, h * SS))
        draw = ImageDraw.Draw(img, 'RGBA')
        top, bottom = rgb(BACKS[(index * 3) % len(BACKS)]), rgb(BACKS[(index * 3 + 5) % len(BACKS)])
        for y in range(h):
            mix = y / h
            color = tuple(int(top[i] * (1 - mix) + bottom[i] * mix) for i in range(3))
            draw.rectangle([0, y * SS, w * SS, (y + 1) * SS], fill=color)
        rng.seed(index * 7919)
        if index == 0:  # desfile de bonequinhos
            for k in range(5):
                x = (k * 120 + t * 120) % 600 - 60
                blob(draw, x, 120, 26, (t * 2 + k * 0.3) % 1, BODIES[(k * 2) % len(BODIES)], AVATAR_STYLES[k * 2])
        elif index == 1:  # confete caindo
            for k in range(70):
                x0, y0, speed = rng.uniform(0, w), rng.uniform(0, h), rng.choice((1, 2))
                y = (y0 + t * h * speed) % (h + 20) - 10
                x = x0 + math.sin(t * 2 * math.pi + k) * 8
                spin = abs(math.cos(t * 2 * math.pi * speed + k))
                color = rgb(rng.choice(BODIES))
                poly(draw, [(x - 4, y - 2 * spin), (x + 4, y - 2 * spin), (x + 4, y + 2 * spin), (x - 4, y + 2 * spin)], fill=color)
            blob(draw, 240, 118, 34, t, BODIES[2], AVATAR_STYLES[0])
        elif index == 2:  # céu estrelado com estrela cadente
            for k in range(90):
                x, y = rng.uniform(0, w), rng.uniform(0, h)
                twinkle = 0.5 + 0.5 * math.sin(t * 2 * math.pi * rng.choice((1, 2)) + k)
                ellipse(draw, x, y, 1 + twinkle, 1 + twinkle, fill=(255, 255, 255, int(90 + 150 * twinkle)))
            sx, sy = -60 + t * 600, 20 + t * 80
            line(draw, [(sx - 60, sy - 14), (sx, sy)], 3, fill=(255, 255, 255, 140))
            ellipse(draw, sx, sy, 5, 5, fill=(255, 245, 180))
            blob(draw, 400, 140, 26, t, BODIES[6], AVATAR_STYLES[1])
        elif index == 3:  # ondas com um bonequinho boiando
            for layer in range(3):
                pts = [(0, h)]
                for x in range(0, w + 8, 8):
                    pts.append((x, 120 + layer * 22 + math.sin(x / 40 + t * 2 * math.pi + layer) * 8))
                pts.append((w, h))
                poly(draw, pts, fill=lighter((40, 110, 200), 0.15 * layer) + (255,))
                if layer == 0:
                    bob = math.sin(240 / 40 + t * 2 * math.pi) * 8
                    blob(draw, 240, 96 + bob, 30, 0.0, BODIES[2], AVATAR_STYLES[4])
        elif index == 4:  # pista de dança
            for gx in range(12):
                for gy in range(5):
                    on = (gx + gy + f // 2) % 3 == 0
                    color = rgb(BODIES[(gx * 5 + gy * 3 + f // 2) % len(BODIES)]) if on else (40, 36, 60)
                    draw.rectangle([gx * 40 * SS, (100 + gy * 20) * SS, (gx * 40 + 38) * SS, (100 + gy * 20 + 18) * SS], fill=color)
            ellipse(draw, 240, 22, 18, 18, fill=(220, 220, 235))
            for k in range(8):
                a = t * 2 * math.pi + k * math.pi / 4
                line(draw, [(240, 22), (240 + math.cos(a) * 200, 22 + abs(math.sin(a)) * 120)], 2,
                     fill=rgb(BODIES[k]) + (110,))
            blob(draw, 160, 92, 24, (t * 2) % 1, BODIES[0], AVATAR_STYLES[7])
            blob(draw, 320, 92, 24, (t * 2 + 0.5) % 1, BODIES[9], AVATAR_STYLES[3])
        elif index == 5:  # chuva de carinhas
            for k in range(14):
                x0, speed = rng.uniform(20, w - 20), rng.choice((1, 2))
                y = (rng.uniform(0, h) + t * h * speed) % (h + 40) - 20
                blob(draw, x0, y, 12, (t * speed + k * 0.2) % 1, BODIES[k % len(BODIES)], AVATAR_STYLES[k % len(AVATAR_STYLES)])
        elif index == 6:  # arco-íris rolando
            for k in range(8):
                y = k * 24
                shift = (t * 48 + k * 6) % 48
                for x in range(-48, w + 48, 48):
                    draw.rectangle([(x + shift) * SS, y * SS, (x + shift + 24) * SS, (y + 24) * SS],
                                   fill=lighter(rgb(BODIES[k]), 0.15))
            blob(draw, 240, 100, 40, t, BODIES[10], AVATAR_STYLES[2])
        else:  # minhoca de bolinhas
            for k in range(30):
                phase = t * 2 * math.pi + k * 0.35
                x = (k * 18 + t * 18 * 4) % (w + 40) - 20
                y = 96 + math.sin(phase) * 40
                ellipse(draw, x, y, 10, 10, fill=rgb(BODIES[k % len(BODIES)]))
            head_x = (29 * 18 + t * 72) % (w + 40) - 20
            blob(draw, head_x, 96 + math.sin(t * 2 * math.pi + 29 * 0.35) * 40, 18, t, BODIES[4], AVATAR_STYLES[6])
        frames.append(img.resize((w, h), Image.LANCZOS))
    save_gif(frames, OUT / f'banner-{index}.gif')


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for i in range(len(AVATAR_STYLES)):
        avatar(i)
    for i in range(8):
        banner(i)
    total = sum(p.stat().st_size for p in OUT.iterdir())
    print(f'{len(list(OUT.iterdir()))} arquivos em {OUT.relative_to(ROOT)} ({total // 1024} KB)')


if __name__ == '__main__':
    main()
