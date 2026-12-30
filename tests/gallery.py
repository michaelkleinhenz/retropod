#!/usr/bin/env python3
"""tests/gallery.py FOLDER: paints a shelf of invented games, to see the launcher at work.
Needs Pillow and numpy. GPL-2.0-or-later"""
import math
import os
import random
import sys

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, '../app/fonts/BarlowSemiCondensed-ExtraBoldItalic.ttf')


def sky(w, h, *stops):
    y = np.linspace(0, 1, h)
    at = np.linspace(0, 1, len(stops))
    a = np.stack([np.interp(y, at, [s[k] for s in stops]) for k in range(3)], -1)
    return Image.fromarray(np.repeat(a[:, None], w, 1).astype('uint8'))


def glow(im, x, y, r, c, k=1.0):
    w, h = im.size
    yy, xx = np.mgrid[0:h, 0:w]
    f = np.clip(1 - np.hypot(xx - x, yy - y) / r, 0, 1)[..., None] ** 2 * k
    a = np.asarray(im).astype(float)
    return Image.fromarray(np.clip(a + np.array(c) * f, 0, 255).astype('uint8'))


def ridge(w, base, amp, rng, rough=3):
    x = np.arange(w)
    y = np.zeros(w)
    for o in range(rough):
        f = 2 ** o * rng.uniform(1.2, 2.2)
        y += np.sin(x / w * f * 2 * math.pi + rng.uniform(0, 7)) * amp / 2 ** o
    return base + y


def ground(im, ys, top, low):
    a = np.asarray(im).copy()
    h = a.shape[0]
    for x, y in enumerate(ys):
        y = max(0, int(y))
        if y < h:
            t = np.linspace(0, 1, h - y)[:, None]
            a[y:, x] = np.array(top) * (1 - t) + np.array(low) * t
    return Image.fromarray(a)


def stars(d, w, h, rng, n):
    for _ in range(n):
        x, y, b = rng.randrange(w), int(h * rng.random() ** 1.4), rng.randrange(90, 255)
        d.point((x, y), (b, b, min(255, b + 30)))


def space(w, h, rng, box):
    im = glow(glow(sky(w, h, (10, 8, 40), (38, 16, 88), (92, 34, 120)), w * .8, h * .75, w * .7, (190, 70, 60)), w * .1, h * .3, w * .5, (30, 60, 150))
    d = ImageDraw.Draw(im); stars(d, w, h, rng, w * h // 400)
    r = w * .34; px, py = w * .88, h * .86
    for i in range(int(r), 0, -1):
        t = 1 - i / r; d.ellipse((px - i + t * -r * .3, py - i - t * r * .3, px + i - t * r * .3, py + i - t * r * .3), fill=(int(90 + 150 * t), int(40 + 100 * t), int(80 + 60 * t)))
    for _ in range(9):
        x, y, s = rng.randrange(w), rng.randrange(int(h * .3), h), rng.uniform(.02, .055) * w
        p = [(x + math.cos(a) * s * rng.uniform(.7, 1.1), y + math.sin(a) * s * rng.uniform(.7, 1.1)) for a in np.arange(0, 6.28, .7)]
        d.polygon(p, fill=(92, 74, 98)); d.polygon([(a * .72 + x * .28 - s * .12, b * .72 + y * .28 - s * .14) for a, b in p], fill=(142, 118, 134))
    s, x, y = w * (.2 if box else .08), w * .42, h * .6
    im = glow(im, x - s * .9, y + s * .75, s * 1.6, (90, 170, 255), 1.1); d = ImageDraw.Draw(im)
    def at(*p): return [(x + (a * .8 + b * .6) * s, y + (-a * .6 + b * .8) * s) for a, b in p]
    for k, c in ((1.7, (60, 110, 255)), (1.2, (120, 220, 255)), (.8, (255, 255, 255))): d.polygon(at((-.7, -.16), (-.7 - k, 0), (-.7, .16)), fill=c)
    d.polygon(at((-.7, -.75), (.25, -.2), (.25, .2), (-.7, .75), (-.45, 0)), fill=(196, 60, 84)); d.polygon(at((-.7, 0), (.25, 0), (.25, .2), (-.7, .75), (-.45, 0)), fill=(142, 34, 70))
    d.polygon(at((-.75, -.2), (.4, -.22), (1.1, 0), (.4, .22), (-.75, .2)), fill=(226, 232, 246)); d.polygon(at((-.75, 0), (1.1, 0), (.4, .22), (-.75, .2)), fill=(150, 162, 196)); d.polygon(at((.1, -.12), (.6, 0), (.1, .1)), fill=(40, 120, 200))
    return im


def city(w, h, rng, box):
    im = glow(sky(w, h, (24, 10, 70), (120, 24, 120), (255, 96, 90), (255, 190, 90)).resize((w, int(h * .62))), w * .5, h * .5, w * .5, (255, 120, 60))
    out = Image.new('RGB', (w, h)); out.paste(im); d = ImageDraw.Draw(out); hz = int(h * .6)
    d.ellipse((w * .33, hz - w * .3, w * .67, hz + w * .04), fill=(255, 226, 140))
    for layer, c in enumerate(((112, 32, 110), (62, 18, 84), (26, 10, 48))):
        x = -5
        while x < w:
            bw, bh = rng.randrange(w // 22, w // 9), h * rng.uniform(.08, .34) * (1 if abs(x - w / 2) > w * .16 else .35)
            d.rectangle((x, hz - bh, x + bw, hz), fill=c)
            if layer: [d.point((a, b), fill=rng.choice(((255, 214, 120), (120, 240, 255), (255, 120, 190)))) for a in range(x + 2, x + bw - 1, 3) for b in range(int(hz - bh) + 3, hz - 2, 4) if rng.random() < .4]
            x += bw + rng.randrange(1, 4)
    for y in range(hz, h):
        t = (y - hz) / (h - hz); half = w * (.02 + .62 * t); z = 1 / (t + .06); on = int(z * 3.2) % 2
        d.line((0, y, w, y), fill=(30 + 20 * on, 8, 58 + 18 * on)); d.line((w / 2 - half, y, w / 2 + half, y), fill=(38, 32, 58)); e = half * .06 + 1
        for s in (-1, 1): d.line((w / 2 + s * half, y, w / 2 + s * (half + e), y), fill=(255, 70, 150) if on else (255, 240, 250))
        if on: d.line((w / 2 - half * .03, y, w / 2 + half * .03, y), fill=(120, 240, 255))
    s, x, y = w * (.2 if box else .12), w * .56, h * .84
    out = glow(out, x, y + s * .3, s * 1.8, (255, 30, 90), .8); d = ImageDraw.Draw(out)
    d.polygon([(x - s, y), (x - s * .6, y - s * .5), (x + s * .6, y - s * .5), (x + s, y), (x + s * .95, y + s * .4), (x - s * .95, y + s * .4)], fill=(20, 170, 200)); d.polygon([(x - s * .62, y - s * .06), (x - s * .46, y - s * .42), (x + s * .46, y - s * .42), (x + s * .62, y - s * .06)], fill=(18, 20, 50))
    for k in (-1, 1): d.rectangle((x + k * s * .7 - s * .2, y + s * .06, x + k * s * .7 + s * .2, y + s * .2), fill=(255, 60, 80)); d.rectangle((x + k * s * .72 - s * .16, y + s * .4, x + k * s * .72 + s * .16, y + s * .56), fill=(10, 8, 20))
    return out


def deep(w, h, rng, box):
    im = sky(w, h, (120, 230, 220), (20, 140, 180), (10, 60, 120), (4, 20, 56)); ray = Image.new('L', (w, h)); d = ImageDraw.Draw(ray)
    for _ in range(9): x, s = rng.uniform(0, w), rng.uniform(.02, .08) * w; d.polygon([(x, -2), (x + s, -2), (x + s * 3 - w * .22, h), (x - s - w * .22, h)], fill=60)
    im = Image.composite(Image.new('RGB', (w, h), (190, 255, 240)), im, ray.filter(ImageFilter.GaussianBlur(w / 60)))
    im = ground(im, ridge(w, h * .74, h * .06, rng), (14, 84, 120), (8, 36, 76)); im = ground(im, ridge(w, h * .87, h * .05, rng), (16, 46, 80), (4, 14, 36)); d = ImageDraw.Draw(im)
    for _ in range(26):
        x, y, n, c = rng.randrange(w), h * rng.uniform(.88, 1), rng.randrange(5, 13), rng.choice(((240, 92, 110), (255, 160, 80), (60, 190, 130), (170, 90, 210)))
        for i in range(n): r = w * .012 * (1 - i / n) + 1; a = x + math.sin(i * .7 + x) * w * .012; d.ellipse((a - r, y - i * h * .018 - r, a + r, y - i * h * .018 + r), fill=c)
    for _ in range(16): x, y, s = rng.uniform(0, w), h * rng.uniform(.2, .75), w * rng.uniform(.008, .02); c = rng.choice(((255, 206, 80), (255, 130, 90), (200, 250, 255))); d.ellipse((x - s, y - s * .5, x + s, y + s * .5), fill=c); d.polygon([(x - s * .8, y), (x - s * 1.7, y - s * .6), (x - s * 1.7, y + s * .6)], fill=c)
    s, x, y = w * (.2 if box else .11), w * .46, h * .56; im = glow(im, x + s * 1.5, y, s * 2, (255, 230, 130), .7); d = ImageDraw.Draw(im)
    d.rounded_rectangle((x - s * .25, y - s * .85, x + s * .25, y), s * .1, fill=(206, 128, 20)); d.ellipse((x - s, y - s * .5, x + s, y + s * .5), fill=(255, 190, 40)); d.pieslice((x - s, y - s * .5, x + s, y + s * .5), 0, 180, fill=(224, 140, 24)); d.polygon([(x - s * .8, y), (x - s * 1.3, y - s * .45), (x - s * 1.3, y + s * .45)], fill=(206, 104, 24))
    for k in (-.35, .1, .55): d.ellipse((x + k * s - s * .15, y - s * .2, x + k * s + s * .15, y + s * .1), fill=(24, 60, 96)); d.ellipse((x + k * s - s * .1, y - s * .15, x + k * s, y - s * .05), fill=(150, 240, 255))
    for _ in range(22): a, b, r = x - s * rng.uniform(1, 2), y - rng.random() ** 2 * h * .5, rng.uniform(.5, w * .008); d.ellipse((a - r, b - r, a + r, b + r), outline=(220, 255, 255))
    return im


def desert(w, h, rng, box):
    im = sky(w, h, (60, 40, 110), (224, 96, 90), (255, 176, 90), (255, 222, 150)); im = glow(im, w * .68, h * .4, w * .5, (255, 160, 60)); d = ImageDraw.Draw(im); r = w * .13
    d.ellipse((w * .68 - r, h * .4 - r, w * .68 + r, h * .4 + r), fill=(255, 244, 200))
    for x, s in ((.2, .2), (.36, .13)): d.polygon([(w * (x - s), h * .66), (w * x, h * (.66 - s * 1.2 * w / h)), (w * (x + s), h * .66)], fill=(186, 88, 80)); d.polygon([(w * (x - s * .1), h * .66), (w * x, h * (.66 - s * 1.2 * w / h)), (w * (x - s), h * .66)], fill=(232, 130, 92))
    for b, c, e in ((.64, (240, 146, 82), (196, 90, 70)), (.75, (222, 110, 66), (150, 56, 62)), (.87, (150, 58, 62), (66, 22, 50))): im = ground(im, ridge(w, h * b, h * .045, rng, 2), c, e)
    d = ImageDraw.Draw(im); s = w * (.13 if box else .08)
    for i in range(4):
        x, y = w * .24 + i * s * 1.5, h * .77 + math.sin(i) * h * .012; c = (52, 18, 44); d.ellipse((x - s * .4, y - s * .75, x + s * .4, y - s * .3), fill=c); d.ellipse((x - s * .15, y - s, x + s * .2, y - s * .5), fill=c)
        for k in (-.3, -.18, .18, .3): d.line((x + k * s, y - s * .4, x + k * s, y + s * .1), fill=c, width=max(1, int(s * .08)))
        d.line((x + s * .3, y - s * .55, x + s * .55, y - s * .95), fill=c, width=max(1, int(s * .14))); d.ellipse((x + s * .48, y - s * 1.05, x + s * .75, y - s * .85), fill=c); d.polygon([(x - s * .2, y - s * .8), (x, y - s * 1.35), (x + s * .15, y - s * .8)], fill=(210, 50, 70))
    return im


def frost(w, h, rng, box):
    im = sky(w, h, (6, 14, 50), (16, 50, 96), (70, 120, 160)); d = ImageDraw.Draw(im); stars(d, w, h // 2, rng, w * h // 500); a = np.asarray(im).astype(float); yy, xx = np.mgrid[0:h, 0:w]
    for k, c in enumerate(((40, 255, 170), (90, 160, 255), (200, 90, 255))): m = h * (.16 + .07 * k) + np.sin(xx / w * 7 + k * 1.7) * h * .06; a += np.clip(1 - np.abs(yy - m) / (h * .13), 0, 1)[..., None] ** 2 * np.array(c) * (.55 + .35 * np.sin(xx / w * 40 + k))[..., None]
    im = Image.fromarray(np.clip(a, 0, 255).astype('uint8'))
    for b, amp, c, e in ((.55, .12, (120, 160, 205), (60, 90, 150)), (.68, .09, (180, 210, 236), (80, 120, 170))): im = ground(im, ridge(w, h * b, h * amp, rng, 5), c, e)
    d = ImageDraw.Draw(im); s, x, y = w * (.3 if box else .22), w * .56, h * .76
    for k, t in ((-.75, .8), (-.35, 1.25), (.1, 1.6), (.5, 1.1), (.82, .7)):
        a, b, r = x + k * s, y - t * s, s * .16; d.rectangle((a - r, b, a + r, y), fill=(52, 62, 110)); d.rectangle((a - r, b, a - r * .3, y), fill=(84, 100, 156)); d.polygon([(a - r * 1.35, b), (a, b - s * .42), (a + r * 1.35, b)], fill=(222, 238, 250))
        for q in range(3): d.rectangle((a - r * .2, b + s * (.14 + q * .22), a + r * .25, b + s * (.2 + q * .22)), fill=(255, 206, 110))
    d.rectangle((x - s * .8, y - s * .45, x + s * .85, y), fill=(66, 78, 130)); d.pieslice((x - s * .16, y - s * .34, x + s * .16, y + s * .2), 180, 360, fill=(255, 190, 90))
    im = ground(im, ridge(w, h * .82, h * .03, rng, 2), (236, 246, 255), (110, 150, 200)); d = ImageDraw.Draw(im)
    for _ in range(12):
        a, b, q = rng.choice((rng.uniform(0, .3), rng.uniform(.8, 1))) * w, h * rng.uniform(.86, 1), w * rng.uniform(.03, .07)
        for i in range(3): d.polygon([(a - q * (1 - i * .25), b - i * q), (a, b - q * 1.8 - i * q), (a + q * (1 - i * .25), b - i * q)], fill=(24 + i * 14, 62 + i * 22, 90 + i * 20))
    for _ in range(w * h // 700): d.point((rng.randrange(w), rng.randrange(h)), (255, 255, 255))
    return im


def rail(w, h, rng, box):
    im = sky(w, h, (40, 8, 30), (150, 24, 34), (248, 96, 40), (255, 180, 80)); im = glow(im, w * .25, h * .62, w * .55, (255, 110, 30)); im = ground(im, ridge(w, h * .56, h * .08, rng, 5), (120, 24, 34), (70, 12, 28)); im = ground(im, ridge(w, h * .72, h * .06, rng, 4), (62, 12, 28), (24, 4, 16)); d = ImageDraw.Draw(im); y, c = h * .66, (22, 6, 16)
    d.rectangle((0, y, w, y + h * .025), fill=c)
    for i in range(-1, 9): x = i * w * .14; d.rectangle((x, y, x + w * .018, h), fill=c); d.arc((x + w * .01, y + h * .02, x + w * .15, y + h * .3), 180, 360, fill=c, width=max(2, w // 70))
    s = w * (.15 if box else .1); x = w * .66
    for i in range(46): t = i / 46; r = s * (.18 + t * .8) * rng.uniform(.7, 1.2); a, b = x + s * .75 - t * w * .75, y - s * 1.45 - t * h * .2 + rng.uniform(-1, 1) * s * .3; g = int(210 - 120 * t); d.ellipse((a - r, b - r, a + r, b + r), fill=(g, int(g * .55), int(g * .5)))
    d.rectangle((x - s, y - s * .62, x + s * 1.0, y - s * .14), fill=(30, 12, 26)); d.rectangle((x - s, y - s * 1.05, x - s * .35, y - s * .14), fill=(44, 16, 30)); d.rectangle((x - s * .85, y - s * .92, x - s * .5, y - s * .62), fill=(255, 214, 110)); d.rectangle((x + s * .6, y - s * 1.2, x + s * .82, y - s * .6), fill=(30, 12, 26)); d.polygon([(x + s, y - s * .14), (x + s * 1.35, y), (x + s, y)], fill=(180, 40, 40)); d.line((x - s, y - s * .4, x + s, y - s * .4), fill=(240, 90, 50), width=max(1, int(s * .06)))
    for k in (-.7, -.2, .3, .75): d.ellipse((x + k * s - s * .2, y - s * .36, x + k * s + s * .2, y + s * .04), fill=(16, 6, 14), outline=(230, 80, 50))
    for i in range(1, 6): a = x - i * s * 1.9; d.rectangle((a - s * .82, y - s * .75, a + s * .82, y - s * .1), fill=(58, 18, 34)); [d.rectangle((a + q * s - s * .14, y - s * .6, a + q * s + s * .14, y - s * .34), fill=(255, 200, 100)) for q in (-.55, -.18, .19, .56)]
    im = glow(im, x + s * 1.2, y - s * .5, s * 1.6, (255, 230, 150), .9); d = ImageDraw.Draw(im); [d.point((rng.randrange(w), rng.randrange(h)), (255, 170, 70)) for _ in range(w // 3)]
    return im


def forest(w, h, rng, box):
    im = glow(sky(w, h, (170, 240, 160), (60, 170, 110), (14, 80, 72)), w * .6, h * .2, w * .6, (170, 170, 60))
    for layer, c in enumerate(((70, 170, 118), (32, 114, 88), (12, 60, 62))):
        d = ImageDraw.Draw(im)
        for _ in range(11 - layer * 2):
            x, t = rng.uniform(0, w), w * (.012 + .014 * layer)
            if layer == 2 and .24 < x / w < .76: continue
            d.polygon([(x - t, h), (x - t * .6, 0), (x + t * .6, 0), (x + t, h)], fill=c)
            for _ in range(5): a, b, r = x + rng.uniform(-1, 1) * w * .1, rng.uniform(-.05, .24) * h, w * rng.uniform(.05, .1); d.ellipse((a - r, b - r * .7, a + r, b + r * .7), fill=c)
        im = ground(im, ridge(w, h * (.68 + .09 * layer), h * .03, rng), tuple(v + 12 for v in c), tuple(v // 2 for v in c))
    ray = Image.new('L', (w, h)); d = ImageDraw.Draw(ray); [d.polygon([(x * w, 0), ((x + .06) * w, 0), ((x - .12) * w, h), ((x - .3) * w, h)], fill=70) for x in (.45, .62, .8, .95)]
    im = Image.composite(Image.new('RGB', (w, h), (240, 255, 190)), im, ray.filter(ImageFilter.GaussianBlur(w / 50))); d = ImageDraw.Draw(im)
    for _ in range(9 if box else 13):
        x, y, s = rng.uniform(.02, .98) * w, h * rng.uniform(.84, .98), w * rng.uniform(.02, .05); d.rectangle((x - s * .25, y - s, x + s * .25, y), fill=(250, 236, 206)); d.pieslice((x - s, y - s * 1.9, x + s, y - s * .1), 180, 360, fill=(238, 60, 74)); [d.ellipse((x + q * s - s * .13, y - s * 1.55 + abs(q) * s * .4, x + q * s + s * .13, y - s * 1.3 + abs(q) * s * .4), fill=(255, 250, 240)) for q in (-.5, 0, .5)]
    s, x, y = w * (.13 if box else .075), w * .46, h * .82; im = glow(im, x + s, y - s * .8, s * 2.4, (255, 220, 110), .8); d = ImageDraw.Draw(im)
    d.polygon([(x - s * .55, y), (x, y - s * 1.3), (x + s * .55, y)], fill=(214, 66, 60)); d.ellipse((x - s * .33, y - s * 1.5, x + s * .33, y - s * .85), fill=(255, 220, 180)); d.polygon([(x - s * .5, y - s * 1.3), (x + s * .1, y - s * 2.2), (x + s * .5, y - s * 1.3)], fill=(150, 34, 60)); d.line((x + s * .3, y - s * .6, x + s, y - s * .9), fill=(90, 50, 40), width=max(1, int(s * .12))); d.ellipse((x + s * .8, y - s, x + s * 1.2, y - s * .5), fill=(255, 244, 170))
    return im


def harbor(w, h, rng, box):
    im = sky(w, h, (8, 14, 46), (28, 44, 100), (110, 88, 140), (240, 150, 130)).resize((w, int(h * .64))); out = Image.new('RGB', (w, h)); out.paste(im); d = ImageDraw.Draw(out); stars(d, w, h // 2, rng, w * h // 600); hz = int(h * .62); d.ellipse((w * .16, h * .1, w * .3, h * .1 + w * .14), fill=(250, 240, 214)); d.ellipse((w * .195, h * .085, w * .33, h * .085 + w * .135), fill=(16, 24, 64))
    s, x, y = w * (.12 if box else .075), w * .72, h * .6; beam = Image.new('L', (w, h)); b = ImageDraw.Draw(beam); b.polygon([(x, y - s * 3.9), (-w * .1, h * .06), (-w * .1, h * .4)], fill=150); b.polygon([(x, y - s * 3.9), (w * 1.2, y - s * 5), (w * 1.2, y - s * 3)], fill=110)
    out = Image.composite(Image.new('RGB', (w, h), (255, 240, 180)), out, beam.filter(ImageFilter.GaussianBlur(w / 90))); d = ImageDraw.Draw(out); d.polygon([(w * .5, hz), (w * .58, y - s * .1), (w * .86, y - s * .2), (w, hz)], fill=(20, 22, 50))
    for i in range(6): a, c = 1 - i * .09, 1 - (i + 1) * .09; d.polygon([(x - s * .5 * a, y - i * s * .56), (x + s * .5 * a, y - i * s * .56), (x + s * .5 * c, y - (i + 1) * s * .56), (x - s * .5 * c, y - (i + 1) * s * .56)], fill=(236, 232, 226) if i % 2 else (214, 56, 62))
    d.rectangle((x - s * .34, y - s * 4.1, x + s * .34, y - s * 3.4), fill=(255, 246, 190)); d.polygon([(x - s * .45, y - s * 4.1), (x, y - s * 4.7), (x + s * .45, y - s * 4.1)], fill=(150, 34, 50)); top = out.crop((0, hz - (h - hz), w, hz)).transpose(Image.FLIP_TOP_BOTTOM); a = np.asarray(top).astype(float) * .55 + np.array((6, 20, 46)); hh = a.shape[0]
    for r in range(hh): a[r] = np.roll(a[r], int(math.sin(r * .9) * (1 + r / hh * w * .015)), 0)
    out.paste(Image.fromarray(np.clip(a, 0, 255).astype('uint8')), (0, hz)); out = glow(out, x, y - s * 3.8, s * 2.6, (255, 220, 120), .9); d = ImageDraw.Draw(out); q, a, b = w * (.15 if box else .1), w * .3, h * .76
    d.polygon([(a - q, b - q * .2), (a + q, b - q * .2), (a + q * .7, b + q * .22), (a - q * .75, b + q * .22)], fill=(60, 26, 44)); d.line((a, b - q * .2, a, b - q * 1.6), fill=(60, 26, 44), width=max(1, int(q * .06))); d.polygon([(a + q * .06, b - q * 1.55), (a + q * .8, b - q * .35), (a + q * .06, b - q * .35)], fill=(250, 226, 200)); d.polygon([(a - q * .06, b - q * 1.4), (a - q * .6, b - q * .35), (a - q * .06, b - q * .35)], fill=(226, 150, 140))
    return out


GAMES = [   # title, publisher, year, type, scene, letters top / bottom, outline, box size, text
    ('Starfall', 'RetroPod', 2026, 'GBA', space, (255, 250, 200), (255, 168, 30), (60, 10, 70), (440, 440), 'Steer a small ship through a night full of rocks and catch every star you can. Hold B to fly faster. The best score is kept on the card.'),
    ('Neon Overdrive', 'Halogen Works', 1993, 'GENESIS', city, (140, 250, 255), (255, 60, 170), (30, 6, 70), (400, 560), 'The highway closes at dawn. Until then it belongs to you: nine districts, forty rivals and one tank of fuel. Slipstream the convoys, jump the canal bridges and be first at the harbor when the sun comes up.\n\nTwo players can race on a split screen.'),
    ('Sunken Relay', 'Blue Lantern', 1991, 'TG16', deep, (255, 246, 170), (255, 150, 40), (6, 40, 80), (460, 440), 'A string of old radio buoys has gone silent. Take the little submarine Marigold down to the sea floor and wake them one by one.'),
    ('Dune Courier', 'Saltworks', 2002, 'GBA', desert, (255, 240, 190), (255, 110, 60), (90, 20, 50), (440, 440), 'Forty letters, one caravan and a desert that moves. Choose your route by the stars, trade water for rumours and deliver every letter before the summer storms.'),
    ('Frostkeep', 'Nordlys', 1992, 'GENESIS', frost, (240, 252, 255), (90, 180, 255), (10, 26, 70), (400, 560), 'The keep above the glacier has not opened its gate for a hundred winters. Tonight there is light in the windows.'),
    ('Ember Rail', 'Coal & Co', 2001, 'GBA', rail, (255, 230, 130), (255, 70, 30), (60, 6, 20), (440, 440), 'Drive the last night train across the burning hills. Keep the boiler hot, the carriages coupled and the passengers calm.'),
    ('Mosswick', 'Fernhand', 2003, 'GBA', forest, (240, 255, 190), (110, 220, 90), (10, 60, 50), (440, 440), 'Tend a forest that grows by night. Plant spores, follow the lantern bugs and find out who keeps moving the stones.'),
    ('Harbor 9', 'Saltworks', 1994, 'GENESIS', harbor, (255, 244, 210), (250, 140, 120), (16, 20, 60), (400, 560), 'The last ferry has gone and the lamp must not go out. Repair the machine room, read the weather and decide which ships to call in.\n\nForty nights, two endings and a radio that knows your name. Every night adds a new part of the tower, from the coal store to the lens room, and every ship you guide home changes what the harbor can trade in spring.'),
]


def logo(title, top, low, edge, w, h):
    words, size = title.split(), 120
    lines = [' '.join(words[:-1]), words[-1]] if len(title) > 9 and len(words) > 1 else [title]
    f = ImageFont.truetype(FONT, size); im = Image.new('L', (1400, 160 * len(lines) + 60)); d = ImageDraw.Draw(im); step = 104
    for i, l in enumerate(lines): d.text((60 + i * 40, 20 + i * step), l, font=f, fill=255)
    box = im.getbbox(); im = im.crop((box[0] - 16, box[1] - 16, box[2] + 16, box[3] + 16)); W, H = im.size
    out = Image.new('RGBA', im.size); out.paste(edge + (255,), mask=im.filter(ImageFilter.MaxFilter(17))); out.paste((255, 255, 255, 255), mask=im.filter(ImageFilter.MaxFilter(7)))
    y = np.linspace(0, len(lines), H) % 1; k = np.clip((y - .25) * 1.6, 0, 1)[:, None]; shine = np.where(np.abs(y - .5) < .02, 1.0, 0)[:, None]
    row = np.array(top) * (1 - k) + np.array(low) * k; row = np.clip(row + shine * 60, 0, 255)
    fill = Image.fromarray(np.repeat(row[:, None], W, 1).astype('uint8')); out.paste(fill, mask=im)
    out.thumbnail((w, h), Image.LANCZOS)
    return out


def paint(folder, only=None):
    art, roms = os.path.join(folder, 'art'), os.path.join(folder, 'roms')
    os.makedirs(art, exist_ok=True); os.makedirs(roms, exist_ok=True)
    text = 'games:\n'
    for n, (title, publisher, year, kind, scene, top, low, edge, size, about) in enumerate(GAMES):
        name = title.lower().replace(' ', '-')
        if only and name != only: continue
        shot = scene(480, 320, random.Random(n + 7), False).resize((240, 160), Image.BOX)
        shot.quantize(64, dither=0).convert('RGB').save(f'{art}/{name}-screen.png')
        w, h = size
        box = scene(w, h, random.Random(n + 3), True); mark = logo(title, top, low, edge, int(w * .88), int(h * .34))
        shade = Image.new('L', size); ImageDraw.Draw(shade).rectangle((0, 0, w, h * .36), fill=90); box = Image.composite(Image.new('RGB', size, edge), box, shade.filter(ImageFilter.GaussianBlur(h / 12)))
        box.paste(mark, ((w - mark.width) // 2, int(h * .06)), mark); d = ImageDraw.Draw(box); f = ImageFont.truetype(FONT, 22)
        d.text((w - 16 - d.textlength(publisher, font=f), h - 34), publisher, font=f, fill=(255, 255, 255), stroke_width=2, stroke_fill=edge); d.rectangle((0, 0, w - 1, h - 1), outline=tuple(min(255, v + 60) for v in edge), width=3)
        box.save(f'{art}/{name}-box.jpg', quality=90); logo(title, top, low, edge, 480, 180).save(f'{art}/{name}-logo.png')
        ext = {'GBA': 'gba', 'GENESIS': 'md', 'TG16': 'pce'}[kind]; about = about.replace('\n', '\\n')
        text += f'  - {{title: "{title}", publisher: "{publisher}", year: {year}, type: {kind}, rom: roms/{name}.{ext}, logo: art/{name}-logo.png, box: art/{name}-box.jpg, screenshot: art/{name}-screen.png, description: "{about}"}}\n'
    if not only:
        with open(os.path.join(folder, 'games.yaml'), 'w', encoding='utf-8') as f: f.write(text)


if __name__ == '__main__':
    paint(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
