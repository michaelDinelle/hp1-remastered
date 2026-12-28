"""The app's icon: the original's, painted anew for today's screens. Usage: snitch.py GAMEFOLDER OUT.png

The original is a Golden Snitch of 32 points and sixteen colours: too little to restore. So it is painted again as it sits
there, the ball at the left, one wing over it and one below, each feather for itself; behind it is the stone of the castle,
from the player's own copy. Needs numpy and pillow."""

import pathlib
import sys

import numpy as np
from PIL import Image

sys.path.append(str(pathlib.Path(__file__).resolve().parent.parent))
import game
import uc

N, K = 1024, 2  # its size, and how much finer it is painted
S = N * K
y, x = np.mgrid[0:S, 0:S].astype(np.float32) / S
rng = np.random.default_rng(7)


def soft(a, by):  # three running means are as good as a bell
    n = max(1, int(by * K))
    for _ in range(3):
        for axis in (0, 1):
            pad = [(0, 0)] * a.ndim
            pad[axis] = (n + 1, n)
            c = np.cumsum(np.pad(a, pad, mode='edge'), axis, dtype=np.float64)
            size = c.shape[axis]
            a = ((np.take(c, range(2 * n + 1, size), axis) - np.take(c, range(size - 2 * n - 1), axis)) / (2 * n + 1)).astype(np.float32)
    return a


def step(a, b, v):
    t = np.clip((v - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def ramp(v, stops):  # colours along a line from 0 to 1
    p = [s[0] for s in stops]
    return np.stack([np.interp(v, p, [s[1][i] for s in stops]) for i in range(3)], -1).astype(np.float32)


# --- the wall behind it, lit by what hangs before it ---
stone = uc.find(pathlib.Path(sys.argv[1]), game.SKIN['stone'])[0].mean(2).astype(np.float32)
grey = np.asarray(Image.fromarray(np.tile(stone, (2, 2))[:200, :200]).resize((S, S), Image.LANCZOS))[..., None]
o = (grey / grey.mean()) ** 1.25
glow = np.exp(-(((x - 0.42) / 0.42) ** 2 + ((y - 0.46) / 0.42) ** 2))[..., None]
o = o * (np.array([0.050, 0.043, 0.050]) + glow * np.array([0.40, 0.245, 0.10]))
o *= 1 - 0.55 * step(0.35, 0.75, np.hypot(x - 0.5, y - 0.5))[..., None]
o = o.astype(np.float32)


def lay(colour, alpha, shade, by, off=(0.010, 0.014)):
    """Puts something on the picture, and first its shadow."""
    room = 8 * by * K  # as far as the shadow can reach
    rows, columns = np.flatnonzero(alpha.any(1)), np.flatnonzero(alpha.any(0))
    here = np.s_[max(0, rows[0] - room) : rows[-1] + room, max(0, columns[0] - room) : columns[-1] + room]
    a, part = alpha[here], o[here]
    s = np.roll(soft(a, by), (int(off[1] * S), int(off[0] * S)), (0, 1))
    part *= 1 - shade * s[..., None]
    part += (colour[here] - part) * a[..., None]


def feather(root, angle, bend, length, width, tone):
    """A quill that bends, and the vane at both its sides. Angles in degrees, 0 to the right, 90 down."""
    n = 90
    t = np.linspace(0, 1, n, dtype=np.float32)
    way = np.radians(angle + bend * t**1.3)
    px = root[0] + np.concatenate([[0], np.cumsum(np.cos(way[:-1]))]) * length / (n - 1)
    py = root[1] + np.concatenate([[0], np.cumsum(np.sin(way[:-1]))]) * length / (n - 1)
    x0, x1, y0, y1 = (int(np.clip(v, 0, 1) * S) for v in (px.min() - width, px.max() + width, py.min() - width, py.max() + width))
    a, b = x[y0:y1:2, x0:x1:2], y[y0:y1:2, x0:x1:2]
    far, at, side = np.full(a.shape, 9, np.float32), np.zeros(a.shape, np.float32), np.zeros(a.shape, np.float32)
    for k in range(n):
        dx, dy = a - px[k], b - py[k]
        d = dx * dx + dy * dy
        m = d < far
        far[m], at[m] = d[m], t[k]
        side[m] = (-np.sin(way[k]) * dx + np.cos(way[k]) * dy)[m]
        at[m] += ((np.cos(way[k]) * dx + np.sin(way[k]) * dy)[m] / length).clip(-0.6 / n, 0.6 / n)  # between two of its points
    big = lambda v: np.asarray(Image.fromarray(v).resize((x1 - x0, y1 - y0), Image.BILINEAR))
    far, at, side = np.sqrt(big(far)), big(at), big(side) / width
    wide = np.clip(1 - np.abs(at - 0.52) / 0.52, 0, 1) ** 0.42 * (1 - step(0.80, 1.0, at) * 0.72)  # narrow at the quill, round at the tip
    notch = 0.10 * np.maximum(0, np.sin(at * 23 + tone * 40)) ** 9 * step(0.35, 0.6, at)  # where the vane has parted
    edge = wide * (0.98 - notch)
    vane = np.clip((edge - np.abs(side)) * width * S / 1.6, 0, 1) * step(0.0, 0.02, at) * step(1.0, 0.985, at)
    barbs = np.sin(at * length * 430 + np.abs(side) * width * 620) * 0.5 + 0.5
    fine = np.sin(at * length * 1150 + np.abs(side) * width * 1600 + 3 * np.sin(at * 31)) * 0.5 + 0.5
    round_ = np.sqrt(np.clip(1 - (side * 0.85) ** 2, 0, 1))
    light = 0.17 + 0.42 * round_ - 0.24 * side * np.cos(way[n // 2] - 0.7) + 0.09 * barbs + 0.05 * fine - 0.16 * step(0.5, 0.0, at) - 0.10 * step(0.55, 1.0, at) + tone * 0.13
    c = ramp(light, [(0, (0.07, 0.08, 0.13)), (0.30, (0.25, 0.27, 0.37)), (0.55, (0.57, 0.59, 0.68)), (0.80, (0.90, 0.90, 0.94)), (1, (1, 1, 1))])
    c *= np.array([1.02, 0.98, 0.93])  # by torchlight
    c += (step(0.45, 0.0, at) * 0.20)[..., None] * np.array([0.9, 0.52, 0.14])  # the ball shines on it
    quill = np.clip((0.0052 * (1.15 - at) - np.abs(side) * width) * S / 3 + 0.5, 0, 1) * step(0.97, 0.90, at)
    c = c * (1 - quill[..., None]) + np.array([0.98, 0.95, 0.86]) * quill[..., None] * 0.86
    rim = np.clip(1 - (edge - np.abs(side)) * width * S / 7, 0, 1) * (side < 0)  # light along the upper edge
    c += (rim * 0.24)[..., None]
    full, alpha = np.zeros((S, S, 3), np.float32), np.zeros((S, S), np.float32)
    full[y0:y1, x0:x1], alpha[y0:y1, x0:x1] = c, vane
    lay(full, alpha, 0.55, 5, (0.004, 0.010))


def wing(root, fan, first):
    """fan: (angle, bend, length, width), from the hindmost feather to the foremost."""
    for i, (angle, bend, length, width) in enumerate(fan):
        spread = i / max(1, len(fan) - 1)
        feather((root[0] + first[0] * (spread - 0.5), root[1] + first[1] * (spread - 0.5)), angle, bend, length, width, rng.uniform(-0.4, 0.5))


def flight(n, a, b, bend, long, short, wide):
    q = np.linspace(0, 1, n)
    return [(a + (b - a) * v, bend * (1.1 - 0.35 * v), long + (short - long) * v**1.2, wide * (1 - 0.18 * v)) for v in q]


CX, CY, R = 0.330, 0.555, 0.222
# the wing below, half behind the ball
wing((0.39, 0.72), flight(8, 58, 4, -30, 0.36, 0.49, 0.036), (0.09, 0.03))
wing((0.41, 0.69), flight(5, 40, 6, -24, 0.23, 0.26, 0.030), (0.07, 0.02))

# --- the ball ---
nx, ny = (x - CX) / R, (y - CY) / R
rr = nx * nx + ny * ny
nz = np.sqrt(np.clip(1 - rr, 0, 1))
ball = np.clip((1 - np.sqrt(rr)) * R * S / 1.5 + 0.5, 0, 1)
u, v, w = nx * 0.94 + nz * 0.34, ny * 0.90 - (nz * 0.94 - nx * 0.34) * 0.43, 0
round_about, high = np.arctan2(nz * 0.94 - nx * 0.34 + 1e-6, u), np.clip(nx * 0.30 + ny * 0.90 - nz * 0.30, -1, 1)
rings = np.min([np.abs(high - h) for h in (-0.34, -0.27, 0.27, 0.34)], 0)
swirl = np.abs(high - 0.17 * np.sin(round_about * 5)) * 1.0
swirl2 = np.abs(high + 0.17 * np.sin(round_about * 5))
lobes = np.min([np.abs(np.abs(high) - 0.62 - 0.15 * np.cos(round_about * 6 + (0 if k else 0.5))) for k in (0, 1)], 0)
cut = np.minimum(np.minimum(rings, np.where(np.abs(high) < 0.27, np.minimum(swirl, swirl2), 9)), np.where(np.abs(high) > 0.36, lobes, 9))
groove = step(0.026, 0.008, cut) * step(0, 0.35, nz)
gy, gx = np.gradient(soft(groove.astype(np.float32), 1.3))
bx, by_ = nx + np.clip(gx * 26, -0.7, 0.7), ny + np.clip(gy * 26, -0.7, 0.7)  # what is cut into it catches the light at its edges
bz = np.sqrt(np.clip(1 - bx**2 - by_**2, 0.02, 1))
mirror = 2 * bz * by_  # what the gold reflects: sky above, the dark rim of the hall, warm floor below
gold = ramp(
    np.clip(0.5 - mirror * 0.5 + 0.06 * np.sin(bx * 5 + by_ * 3), 0, 1),
    [(0, (0.98, 0.70, 0.24)), (0.17, (0.78, 0.44, 0.09)), (0.36, (0.33, 0.14, 0.02)), (0.47, (0.62, 0.33, 0.05)), (0.60, (0.98, 0.76, 0.28)), (0.80, (1.0, 0.93, 0.62)), (1, (0.86, 0.60, 0.20))],
)
shine = np.clip(bx * -0.48 + by_ * -0.60 + bz * 0.64, 0, 1)
gold = gold * (0.42 + 0.72 * shine[..., None]) + (shine**46 * 1.3)[..., None] * np.array([1, 0.98, 0.9]) + (shine**9 * 0.20)[..., None]
gold *= 1 - 0.62 * groove[..., None]
gold *= (0.30 + 0.70 * step(0.0, 0.52, nz))[..., None]
gold += (step(0.36, 0.0, nz) * step(-0.1, 0.8, nx * 0.6 + ny * 0.8))[..., None] * np.array([0.55, 0.32, 0.10]) * 0.7  # light from behind
lay(gold, ball, 0.75, 16, (0.012, 0.020))

# the wing above, over the ball's shoulder, sweeping to the right as in the original
wing((0.375, 0.345), flight(12, -44, 46, 74, 0.655, 0.36, 0.043), (0.10, 0.10))
wing((0.352, 0.345), flight(9, -38, 60, 58, 0.40, 0.23, 0.038), (0.08, 0.08))
wing((0.332, 0.345), flight(7, -26, 76, 40, 0.23, 0.14, 0.032), (0.05, 0.06))
# where it is set into the gold
jx, jy = (x - 0.322) / 0.054, (y - 0.368) / 0.040
js = np.clip(1 - jx**2 - jy**2, 0, 1)
jz = np.sqrt(js)
joint = ramp(np.clip(0.55 - jy * 0.45 - jx * 0.15, 0, 1), [(0, (0.30, 0.13, 0.02)), (0.4, (0.72, 0.42, 0.08)), (0.75, (1, 0.84, 0.42)), (1, (1, 0.96, 0.75))])
joint += (np.clip(jx * -0.5 + jy * -0.6 + jz * 0.62, 0, 1) ** 24)[..., None] * 0.9
lay(joint.astype(np.float32), np.clip(js * 40, 0, 1), 0.6, 6)

# it glitters
for gx_, gy_, size in ((0.236, 0.452, 0.070),):
    dx, dy = np.abs(x - gx_) / size, np.abs(y - gy_) / size
    star = np.exp(-((dx**0.55 + dy**0.55) ** 3.2) * 1.4) + 0.25 * np.exp(-((dx**2 + dy**2) * 9))
    o += star[..., None] * np.array([1, 0.93, 0.74])
o = np.clip(o, 0, None)
o = o + soft(np.clip(o - 0.86, 0, 1), 14) * 0.35  # bright gold spills a little light
o = np.clip(o, 0, 1) ** 0.94
icon = Image.fromarray((o * 255).round().astype(np.uint8)).resize((N, N), Image.LANCZOS)
icon.save(sys.argv[2])
icon.save(pathlib.Path(sys.argv[2]).with_suffix('.icns'))
