# SPDX-License-Identifier: GPL-3.0-only
"""Bake the grain of walls and grounds (Art/grain-*.png) from charts beside them. Two of these, gravel and
verge, are only in the history of the repository (a86c740).

Red and green hold the slope of the surface, blue its light and dark spots, all
neutral at one half. Each tile repeats without a seam. The renderer lays it over
the enlarged original pictures (rallySurfaceFragment in World.metal). Needs NumPy
and OpenCV, which neither the app nor its build uses: the results are in Art.
"""
from pathlib import Path
import sys

import cv2
import numpy as np

ART = Path(__file__).resolve().parent / 'Art'
SIZE = 512
# name: chart, its quadrant (column, row) or None for all of it, and the size of the coarsest features in pixels
TILES = {
    'asphalt': ('badlands', (0, 1), 14), 'gravel': ('gravel', None, 40), 'dirt': ('outdoors', (0, 0), 40),
    'sand': ('badlands', (0, 0), 48), 'grass': ('verge', None, 48), 'heath': ('hinterland', (0, 0), 60),
    'snow': ('hinterland', (0, 1), 70), 'stone': ('outdoors', (1, 0), 46), 'sandstone': ('badlands', (1, 0), 80),
    'wood': ('outdoors', (0, 1), 40),
}


def blur(image, sigma):
    """A Gaussian blur of a picture that repeats."""
    return cv2.GaussianBlur(np.pad(image, 64, 'wrap'), (0, 0), sigma)[64:-64, 64:-64]


def luminance(chart, quadrant):
    picture = cv2.imread(str(ART / f'{chart}.png')).astype('f4') / 255
    if quadrant:
        half, rim = picture.shape[0] // 2, 10       # neighbours meet without a gap
        column, row = quadrant
        picture = picture[row*half+rim:(row+1)*half-rim, column*half+rim:(column+1)*half-rim]
    return picture[..., ::-1] @ np.array([.26, .63, .11], 'f4')


def seamless(image):
    """Fade the rims into each other, without their broad shades and with constant contrast."""
    rim = SIZE // 6
    detail = cv2.resize(image, (SIZE+rim, SIZE+rim), interpolation=cv2.INTER_AREA)
    detail -= cv2.GaussianBlur(detail, (0, 0), SIZE / 16)
    t = np.linspace(0, 1, rim, dtype='f4')
    t = t*t*(3-2*t)
    length = np.sqrt(t*t + (1-t)**2)
    new, old = t/length, (1-t)/length
    across = detail[:, :SIZE].copy()
    across[:, :rim] = detail[:, :rim]*new + detail[:, SIZE:SIZE+rim]*old
    tile = across[:SIZE].copy()
    tile[:rim] = across[:rim]*new[:, None] + across[SIZE:SIZE+rim]*old[:, None]
    return tile


def grain(chart, quadrant, coarsest):
    tile = seamless(luminance(chart, quadrant))
    spots = tile - blur(tile, coarsest/2)
    contrast = np.sqrt(blur(spots*spots, coarsest))
    spots = np.tanh(spots / (contrast*.6 + contrast.mean()*.4) / 2.2)
    height = 2.2 * (blur(spots, 1.)*.65 + blur(spots, 2.6)*1.1)
    slopes = [(np.roll(height, -1, axis) - np.roll(height, 1, axis)) / 2 for axis in (1, 0)]
    usual = np.sqrt(sum(slope*slope for slope in slopes).mean())
    return np.stack([*(-np.tanh(slope / usual / 2.4) for slope in slopes), spots], -1)*.5 + .5


if __name__ == '__main__':
    for name in sys.argv[1:] or TILES:
        cv2.imwrite(str(ART / f'grain-{name}.png'), (np.clip(grain(*TILES[name]), 0, 1)[..., ::-1]*255 + .5).astype('u1'))
