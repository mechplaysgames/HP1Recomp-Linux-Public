"""Turns hall.py's passes into the pictures the launcher loads.

    python mix.py <render-folder> <launcher-assets-folder> [preview.png]

Each pass becomes a JPEG holding the square root of its light, scaled to the
pass's own brightest useful value. The launcher squares them, adds them in the
amounts it wants and applies the same film curve as film() here.
"""
import sys

import numpy as np
import OpenEXR
from PIL import Image

SCALE = {"night": 1.0, "stone": 3.0, "candles": 3.0}   # light that maps to white


def load(path):
    with OpenEXR.File(path) as f:
        return np.asarray(f.channels()["RGB" if "RGB" in f.channels() else "RGBA"].pixels)[..., :3].astype(np.float32)


def film(x):
    x = x * 1.15
    return np.clip((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0, 1) ** (1 / 2.2)


src, out = sys.argv[1:3]
total = 0
amount = {"night": 1.0, "stone": 1.0, "candles": 1.0}
for name, white in SCALE.items():
    x = load("%s/%s.exr" % (src, name))
    enc = np.sqrt(np.clip(x / white, 0, 1))
    Image.fromarray((enc * 255 + 0.5).astype(np.uint8)).save("%s/hall-%s.jpg" % (out, name), quality=93, subsampling=0)
    print(name, "mean %.4f  p99 %.3f  max %.2f" % (x.mean(), np.percentile(x, 99), x.max()))
    total = total + enc ** 2 * white * amount[name]
    if len(sys.argv) > 3:
        Image.fromarray((film(enc ** 2 * white) * 255).astype(np.uint8)).save(sys.argv[3].replace(".png", "-%s.png" % name))
if len(sys.argv) > 3:
    Image.fromarray((film(total) * 255).astype(np.uint8)).save(sys.argv[3])
