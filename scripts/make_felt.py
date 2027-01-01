#!/usr/bin/env python3
"""Draw the green felt of the card table from random numbers.

The picture is seamless. Needs NumPy and Pillow. The two copies in this
repository were made with:

  scripts/make_felt.py data/images/felt.png 1920 1080
  scripts/make_felt.py web/felt.png 256 256
"""
import sys
import numpy as np
from PIL import Image

out, W, H = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
rng = np.random.default_rng(16)
fx = np.fft.rfftfreq(W)[None, :]
fy = np.fft.fftfreq(H)[:, None]

def blur(a, sigma):
    """Gaussian blur that wraps around the edges, so the result tiles."""
    return np.fft.irfft2(np.fft.rfft2(a) * np.exp(-2 * (np.pi * sigma) ** 2 * (fx**2 + fy**2)), a.shape)

def noise(sigma):
    n = blur(rng.standard_normal((H, W)), sigma)
    return (n - n.mean()) / n.std()

# Fibres: short, bent strokes that lean roughly along one diagonal. So many
# overlap that single ones hardly show.
n = W * H // 9
x, y = rng.uniform(0, W, n), rng.uniform(0, H, n)
angle = 0.7 + rng.normal(0, 0.45, n)
bend = rng.normal(0, 0.08, n)
length = rng.gamma(3, 2.6, n).clip(3, 24)
weight = rng.uniform(0.3, 1, n)
height = np.zeros(W * H)
STEPS = 24
for i in range(STEPS):
    on = i < length
    fade = np.sin(np.pi * (i + 0.5) / length[on].clip(1)) * weight[on]
    gx, gy = np.floor(x[on]), np.floor(y[on])
    rx, ry = x[on] - gx, y[on] - gy
    for dx, dy, w in ((0, 0, (1 - rx) * (1 - ry)), (1, 0, rx * (1 - ry)), (0, 1, (1 - rx) * ry), (1, 1, rx * ry)):
        cell = ((gy + dy) % H * W + (gx + dx) % W).astype(int)
        height += np.bincount(cell, fade * w, W * H)
    x += np.cos(angle)
    y += np.sin(angle)
    angle += bend
height = height.reshape(H, W)
height = (height - height.mean()) / height.std()

# Light from the upper left, a little shade between the fibres, and soft
# patches where the wool is thicker.
soft = blur(height, 0.9)
light = (np.roll(soft, (-1, -1), (0, 1)) - np.roll(soft, (1, 1), (0, 1)))
light = light / light.std()
v = 0.38 * light + 0.8 * soft / soft.std() + 0.42 * noise(2.2) + 0.33 * noise(6) + 0.2 * noise(40)
v = (v - v.mean()) / v.std()
v = -np.exp(-0.28 * v)  # a few dark flecks, and no bright ones
v = (v - v.mean()) / v.std()

MEAN = np.array([13.6, 78.1, 27.1])  # the game's table green
DEV = np.array([1.5, 6.3, 2.1])
rgb = (MEAN + v[..., None] * DEV).round().clip(0, 255).astype(np.uint8)
Image.fromarray(rgb).quantize(40, dither=Image.Dither.NONE).save(out, optimize=True)
