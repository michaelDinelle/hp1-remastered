"""What our menus for the first game are made of: its own parchment, crystal bars and title, cut out of the pages they were
painted on and redrawn for wide, sharp screens. Usage: skin.py GAME OUT; writes OUT/*.png (numpy, pillow)."""
import pathlib
import sys

import numpy as np
from PIL import Image, ImageFilter

from uc import Package, Reader, properties

game, out = map(pathlib.Path, sys.argv[1:3])
out.mkdir(parents=True, exist_ok=True)


def pictures(file):
    file = next(f for f in game.glob('*/*') if f.name.lower() == file.lower())
    p, found = Package(file), {}
    places = {p.obj(i + 1, True): i for i in range(len(p.exports))}
    for name, i in places.items():
        e = p.exports[i]
        if p.kind(e) != 'Texture' or not e[5]:
            continue

        def read(e=e):
            r = Reader(p.d, e[6])
            q = dict(properties(p, r))
            r.idx(), r.raw('I')
            size = r.idx()
            px = np.frombuffer(p.d, np.uint8, size, r.at).reshape(int(q['VSize']), int(q['USize']))
            r = Reader(p.d, p.exports[places[q['Palette']]][6])
            properties(p, r)
            pal = np.frombuffer(p.d, np.uint8, r.idx() * 4, r.at).reshape(-1, 4)[:, :3]
            return pal[px].astype(float), px != 0  # color 0 is a hole
        found[name.lower().split('.')[-1]] = read
    return found


def page(t, name):  # six pieces of 256
    rgb, solid = np.zeros((512, 768, 3)), np.zeros((512, 768), bool)
    for i in range(6):
        c, s = t[f'{name}{i + 1}'.lower()]()
        y, x = i // 3 * 256, i % 3 * 256
        rgb[y:y + len(c), x:x + len(c[0])], solid[y:y + len(c), x:x + len(c[0])] = c, s
    return rgb[:480, :640], solid[:480, :640]


def blur(a, k):
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], k) for i in range(3)])
    n = int(k * 3) | 1
    w = np.exp(-(np.arange(-n, n + 1) / k) ** 2 / 2)
    w /= w.sum()
    for ax in (0, 1):
        a = np.apply_along_axis(lambda v: np.convolve(np.pad(v, n, 'edge'), w, 'valid'), ax, a)
    return a


def bigger(a, w, h):  # numbers from 0 to 255, or 0 to 1
    a = a if a.ndim == 3 else a[..., None]
    return np.dstack([np.asarray(Image.fromarray(a[..., i].astype('f4')).resize((w, h), Image.LANCZOS)) for i in range(a.shape[2])]).squeeze()


def save(name, rgb, a):
    Image.fromarray(np.dstack([np.clip(rgb, 0, 255), np.clip(a, 0, 1) * 255]).round().astype('u1'), 'RGBA').save(out / name, compress_level=1)


menu = pictures('HPMenu.u')
rng = np.random.default_rng(1)

# --- a sheet of parchment, 860 wide: its edges and border as they are, its knot in the middle, more room between them ---
rgb, solid = page(menu, 'FEScrollBackTexture')
yy, xx = np.mgrid[0:480, 0:640]
r, g, b = rgb.transpose(2, 0, 1)
hole = (g > 1.25 * r) | (r > 2.1 * g) | (b > .95 * r) | (rgb.max(2) < 26)  # around the sheet are black, red, green and blue
near_edge = np.minimum(np.minimum(yy, 479 - yy), np.minimum(xx, 639 - xx)) < 44
inside = solid & ~(blur((hole & near_edge).astype(float), 1.2) > .4)
near = blur(inside.astype(float), 1)
fill = blur(rgb * inside[..., None], 4) / np.maximum(blur(inside.astype(float), 4), 1e-3)[..., None]
rgb = np.where(inside[..., None], rgb, fill)
soft = blur(rgb, 14)
fine = rgb - soft
W, H, G = 860, 480, 220


def wide(a):  # what is at the left stays there, what is at the right too; between them the pattern goes on
    o = np.zeros((H, W) + a.shape[2:])
    o[:, :320], o[:, W - 320:] = a[:, :320], a[:, 320:]
    o[:, 320:320 + G] = a[:, 210:210 + G]
    k = (np.arange(24) + .5) / 24
    k = k.reshape((1, 24) + (1,) * (a.ndim - 2))
    o[:, 308:332] = a[:, 308:332] * (1 - k) + a[:, 198:222] * k
    o[:, 528:552] = a[:, 418:442] * (1 - k) + a[:, 308:332] * k
    return o


knot = np.zeros((H, W, 3))
knot[:, 110:750] = fine
y, x = np.mgrid[0:H, 0:W]


def room(left, k):
    return np.clip(np.minimum(np.minimum(y - 64, 414 - y), np.minimum(x - left, W - left - x)) / k, 0, 1)[..., None]


light = np.asarray([bigger(soft[..., i], W, H) for i in range(3)]).transpose(1, 2, 0)
flat = light.mean((0, 1))
sheet = flat + (light - flat) * .62 + wide(fine) * (1 - room(84, 14)) + knot * room(110 + 84, 40) * .5  # calmer in the middle: words are written here
sheet = bigger(sheet, W * 2, H * 2)
grain = blur(rng.normal(size=(H * 2, W * 2)), .7) * 7 + blur(rng.normal(size=(H * 2, W * 2)), 3) * 9
edge = bigger(wide(near), W * 2, H * 2)
save('sheet.png', sheet + grain[..., None] * np.array([1, .95, .8]), np.clip((edge - .5) * 3 + .5, 0, 1))

# --- its own pages, as wide as the screen: what they show stays in the middle, their edges go out to the sides ---

def spread(name, to, keep, feather, dark=1.0):  # KEEP: how much at each side is edge and not what the page shows
    c, _ = page(menu, name)
    low = blur(c, 14)
    around = np.asarray([bigger(low[..., i], W, H) for i in range(3)]).transpose(1, 2, 0)
    m = np.clip(np.minimum(x - (110 + keep), W - 111 - keep - x) / feather, 0, 1)[..., None]
    m = m * m * (3 - 2 * m)
    middle = np.zeros((H, W, 3))
    middle[:, 110:750] = c
    rows = np.clip(np.minimum(y - 62, 416 - y) / 10, 0, 1)[..., None]  # above and below is the border, which goes on
    o = around + wide(c - low) * (1 - rows * np.clip(np.minimum(x - keep, W - 1 - keep - x) / 10, 0, 1)[..., None])
    o = o * (1 - m * rows) + middle * m * rows
    o = bigger(o * dark, W * 3 // 2, H * 3 // 2)
    o += (blur(rng.normal(size=o.shape[:2]), .7) * 5)[..., None] * np.clip(o.mean(2, keepdims=True) / 90, 0, 1)
    save(to, o, np.ones(o.shape[:2]))


spread('HPStoryTextureBackground', 'page-story.png', 84, 60)
spread('HPLevelInfoBackground', 'page-level.png', 84, 60)
spread('FEReportBackTexture', 'page-report.png', 84, 60)
spread('FEFolioBackTexture', 'page-folio.png', 40, 16)
spread('FEFolioHarryTexture', 'page-harry.png', 40, 16)
# the wooden frame of the Quidditch pages: only its plain beams grow
c, _ = page(menu, 'FEQuidBackTexture')
at = np.interp(np.arange(W * 3 // 2) / 1.5, [0, 118, 272, 588, 742, 860], [0, 118, 162, 478, 522, 640])
c = bigger(c, 960, 720)
save('page-quidditch.png', c[:, np.clip((at * 1.5).round().astype(int), 0, 959)], np.ones((720, W * 3 // 2)))

# --- the bars of its options page: what is not on the empty sheet ---
bars, _ = page(menu, 'FEOptionsBackTexture')
off = blur(np.abs(bars - rgb).max(2), .8)


def rim(h, w, k):  # nothing ends at the edge of the cutting
    y, x = np.mgrid[0:h, 0:w]
    return np.clip(np.minimum(np.minimum(y, h - 1 - y), np.minimum(x, w - 1 - x)) / k, 0, 1)


def cut(name, x0, y0, x1, y1, low=16, high=44):
    a = np.clip((off[y0:y1, x0:x1] - low) / (high - low), 0, 1) * rim(y1 - y0, x1 - x0, 4)
    c = bars[y0:y1, x0:x1]
    w, h = (x1 - x0) * 3, (y1 - y0) * 3
    save(name, bigger(c, w, h), np.clip(bigger(a, w, h) * 1.4 - .2, 0, 1))


cut('crystal.png', 142, 77, 313, 116)
cut('rod.png', 143, 236, 311, 262)

# --- the title: its letters and their light, taken off the clouds ---
art = pictures('MenuArt.utx')
rgb, _ = page(art, 'MoonTitle')
for i in (1, 2):
    c, s = art[f'logo{i}']()
    x = 74 + 256 * (i - 1)
    h = min(len(c), 480 - 243)
    rgb[243:243 + h, x:x + 256] = np.where(s[:h, :, None], c[:h], rgb[243:243 + h, x:x + 256])
gold = np.clip((np.minimum(rgb[..., 0], rgb[..., 1] * 1.35) - rgb[..., 2] * 1.02 - 8) / 30, 0, 1)
body = np.clip(blur(gold, 2.2) * 2.6 - .5, 0, 1)  # the dark lines inside the letters belong to them
lum = rgb @ [.3, .5, .2]
sky = np.clip(lum - 62, 0, 255) / 150
sky[np.hypot(xx - 317, yy - 65) < 74] *= 0
sky[(yy < 60) | (yy > 350)] = 0
shine = np.clip(blur(sky * (body < .5), 1.6), 0, 1) ** 1.1 * np.clip((yy - 60) / 50, 0, 1)
a = np.maximum(body, shine * .8 * np.clip(np.minimum(xx - 10, 629 - xx) / 60, 0, 1))
c = np.where(body[..., None] > shine[..., None], rgb, np.array([214, 200, 255.]))
x0, y0, x1, y1 = 10, 60, 630, 362
save('title.png', bigger(c[y0:y1, x0:x1], (x1 - x0) * 2, (y1 - y0) * 2), bigger(a[y0:y1, x0:x1], (x1 - x0) * 2, (y1 - y0) * 2))
