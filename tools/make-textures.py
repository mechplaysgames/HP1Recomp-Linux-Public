#!/usr/bin/env python3
"""Makes the sharper texture packs (hd-textures/*.hdt) from your own disc.

    python3 -m venv venv && venv/bin/pip install -r tools/requirements-textures.txt
    venv/bin/python tools/make-textures.py "/path/to/game.cue" [output-folder]

Reads every level's textures from the USA disc (SLUS-01415) or the European one
(SLES-03662), enlarges them four times with Real-ESRGAN, and writes one pack per
level. It can be stopped and started again: finished textures are kept in the
cache folder. The two discs share nearly all of their textures, so with packs
made from the one, --reuse makes those for the other in minutes.

The packs are made from the game's artwork. Keep them to yourself.

The texture format follows OverSurge/PS1-Argonaut-Reverse (MIT License,
Copyright (c) 2020 OverSurge); see licenses/PS1-Argonaut-Reverse-LICENSE.txt.
"""
import argparse, hashlib, io, os, re, struct, sys, time, urllib.request, zipfile, zlib
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from multiprocessing import get_context
from pathlib import Path

import numpy as np
from PIL import Image

MODEL_URL = ("https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/"
             "realesrgan-ncnn-vulkan-20220424-ubuntu.zip")
MODEL_SHA = {
    "realesrgan-x4plus.param": "35330ececcea33b6c397a72548e788d5d53becee4734c50b7fada36e89f10a86",
    "realesrgan-x4plus.bin": "713ee713b0353afaa27976f0563a64a5043bd70b9bd8936c2e26e25ebcdbcddf",
}

# ---- disc ------------------------------------------------------------------

class Disc:
    """The ISO 9660 root folder of a one-track MODE2/2352 image."""

    def __init__(self, path):
        path = Path(path)
        if path.suffix.lower() == ".cue":
            name = re.search(r'FILE\s+"([^"]+)"', path.read_text(errors="replace"), re.I)
            if not name:
                sys.exit(f"No FILE line in {path}")
            path = path.parent / name[1]
        self.raw = np.memmap(path, np.uint8, "r")
        self.raw = self.raw[: self.raw.size // 2352 * 2352].reshape(-1, 2352)
        pvd = self.read(16, 2048)
        if pvd[1:6] != b"CD001":
            sys.exit(f"{path} is not a MODE2/2352 PlayStation disc image")
        lba, size = struct.unpack_from("<I4xI", pvd, 158)
        data, self.files, p = self.read(lba, size), {}, 0
        while p < size:
            n = data[p]
            if not n:                      # records do not cross sectors
                p = (p // 2048 + 1) * 2048
                continue
            at, length = struct.unpack_from("<I4xI", data, p + 2)
            name = data[p + 33 : p + 33 + data[p + 32]].decode("latin1").split(";")[0]
            self.files[name] = (at, length)
            p += n

    def read(self, lba, size):
        return self.raw[lba : lba + -(-size // 2048), 24:2072].tobytes()[:size]

    def file(self, name, start=0, size=None):
        if name not in self.files:
            sys.exit(f"{name} is not on this disc. The USA version (SLUS-01415) or the European "
                     "one (SLES-03662) is needed.")
        lba, length = self.files[name]
        size = length - start if size is None else size
        skip = start % 2048
        return self.read(lba + start // 2048, skip + size)[skip:]


def levels(disc):
    d = disc.file("POTTER.DIR")
    for i in range(struct.unpack_from("<I", d)[0]):
        name, size, start = struct.unpack_from("<12sII", d, 4 + 20 * i)
        name = name.strip(b"\0").decode()
        if name.endswith(".WAD"):
            yield name[:-4], disc.file("POTTER.DAT", start, size)

# ---- textures in a level file ------------------------------------------------

def textures(wad):
    """The level's textures as {key: 15-bit pixels}, in file order."""
    p = wad.find(b"XSPT", 0, 64)
    if p < 0:
        return {}
    size, flags = struct.unpack_from("<II", wad, p + 4)
    end = p + 8 + size
    p += 12
    if flags & 4:                                    # level titles
        if flags & 16:
            p += 4 + 48 * struct.unpack_from("<I", wad, p)[0]
        else:
            p += 32
        p += 2052
    count = struct.unpack_from("<I", wad, p)[0] - 16     # the last 16 are empty
    p += 8
    records = [struct.unpack_from("<2BH2BH4B", wad, p + 12 * i) for i in range(count)]
    p += 12 * (count + 16)
    p += 8 + 4 * struct.unpack_from("<I", wad, p)[0]
    if flags & 8:
        p += 15360
    vram = bytearray()                               # run-length coded, 16-bit units
    while p < end:
        run = struct.unpack_from("<h", wad, p)[0]
        p += 2
        if run < 0:
            vram += wad[p : p + 2] * -run
            p += 2
        elif run:
            vram += wad[p : p + 2 * run]
            p += 2 * run
        else:
            raise ValueError("bad texture data")
    raw = np.frombuffer(bytes(vram).ljust(1 << 19, b"\0"), np.uint8)[: 1 << 19]
    im8 = raw.reshape(1024, 512)
    im4 = np.empty((1024, 1024), np.uint8)
    im4[:, ::2], im4[:, 1::2] = im8 & 15, im8 >> 4
    im16 = raw.view("<u2").reshape(1024, 256)

    out = {}
    for x1, y1, pal, x2, y2, flag, x3, y3, x4, y4 in records:
        kind, div = (im16, 4) if flag & 0x100 else (im8, 2) if flag & 0x80 else (im4, 1)
        dx = 256 // div * (flag & 3)
        dy = 256 * (((flag & 4) >> 1) + ((flag & 16) >> 4))
        xy = [(x1, y1), (x2, y2), (x3, y3), (x4, y4)]
        first = (1 if x1 > x2 else 0) + (2 if y1 > y3 else 0)    # stored flipped?
        even = lambda v: v + (v & 1)
        (l, t), (r, b) = xy[first], xy[3 - first]
        px = kind[even(t + dy) : even(b + dy), even(l + dx) : even(r + dx)]
        if div != 4:
            at, n = ((pal & 0xFFC0) << 3) + ((pal & 0xF) << 5), 256 if div == 2 else 16
            clut = raw[at : at + 2 * n]
            if len(clut) < 2 * n:
                continue
            px = clut.view("<u2")[px]
        if px.size:
            out.setdefault(texture_key(px), px.copy())
    return out


def texture_key(px):
    return hashlib.md5(px.tobytes() + struct.pack("<HH", *px.shape)).hexdigest()

# ---- enlarging ---------------------------------------------------------------

def to_rgb(px):
    c = np.stack([(px >> s) & 31 for s in (0, 5, 10)], -1).astype(np.uint8)
    return (c << 3) | (c >> 2)


def fill(img, mask):
    """Spreads colour into the transparent parts, so edges do not go dark."""
    img, mask = img.astype(np.float32), mask.copy()
    if mask.all() or not mask.any():
        return img.astype(np.uint8)
    while not mask.all():
        total, n = np.zeros_like(img), np.zeros(mask.shape, np.float32)
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            a, m = (np.roll(v, (dy, dx), (0, 1)) for v in (img, mask.astype(np.float32)))
            if dy: m[0 if dy == 1 else -1] = 0
            if dx: m[:, 0 if dx == 1 else -1] = 0
            total += a * m[..., None]
            n += m
        new = ~mask & (n > 0)
        img[new] = total[new] / n[new][:, None]
        mask |= new
    return img.astype(np.uint8)


def resize4(img, how, pad=4):
    a = np.pad(img, ((pad, pad), (pad, pad), (0, 0)), "edge")
    size = (a.shape[1] * 4, a.shape[0] * 4)
    a = np.stack([np.asarray(Image.fromarray(a[..., i].astype(np.float32), "F").resize(size, how))
                  for i in range(3)], -1)
    return a[pad * 4 : -pad * 4, pad * 4 : -pad * 4]


def restore(orig, hd):
    """Keeps the enlarged picture true to the original colours and grain."""
    o, h = orig.astype(np.float32), hd.astype(np.float32)
    H, W = o.shape[:2]
    smooth = resize4(o, Image.LANCZOS)
    small = lambda x: x.reshape(H, 4, W, 4, 3).mean((1, 3))
    # Plain, grainy surfaces such as stone take less of the invented detail.
    soft, contrast = 0.35, 99
    if min(H, W) >= 4:
        contrast = o[: H // 4 * 4, : W // 4 * 4].mean(2).reshape(H // 4, 4, W // 4, 4).mean((1, 3)).std()
    if contrast < 15:
        grain = np.abs((h - smooth).mean(2)).mean() / (contrast + 4)
        soft = float(np.clip(0.35 + (grain - 0.55) * 1.2, 0.35, 0.7))
    h = h * (1 - soft) + smooth * soft
    for _ in range(3):
        h += resize4(o - small(h), Image.BICUBIC)
    return np.clip(h + 0.5, 0, 255).astype(np.uint8)


net = None

def load_net(model, gpu):
    global net
    import ncnn
    net = ncnn.Net()
    net.opt.num_threads = 1
    net.opt.use_vulkan_compute = gpu
    net.load_param(str(model / "realesrgan-x4plus.param"))
    net.load_model(str(model / "realesrgan-x4plus.bin"))


def enlarge(job):
    import ncnn
    key, px = job
    mask = px != 0                                   # 0 is transparent on the PS1
    orig = fill(to_rgb(px), mask)
    a = np.pad(orig, ((8, 8), (8, 8), (0, 0)), "edge")
    a = np.ascontiguousarray(a.transpose(2, 0, 1).astype(np.float32) / 255)
    ex = net.create_extractor()
    ex.input("data", ncnn.Mat(a).clone())
    a = np.clip(np.array(ex.extract("output")[1]).transpose(1, 2, 0) * 255 + 0.5, 0, 255).astype(np.uint8)
    a = a[32:-32, 32:-32]
    alpha = Image.fromarray((mask * 255).astype(np.uint8)).resize(
        (px.shape[1] * 4, px.shape[0] * 4), Image.BICUBIC)
    return key, np.dstack([restore(orig, a), np.asarray(alpha)])

# Hagrid's face with closed eyes shows the hair beside it in a lighter brown than
# the face with open eyes, so a pale patch flashes up at every blink. That part
# of the picture is taken from the open eyes instead.
CLOSED, OPEN, PALE = "744dc6c0324602638bcba4d843f8fab2", "550779449f8d7a2d1ac8e91d0bf569e8", 0x8CC9

def quiet_blink(px, closed, opened):
    """The enlarged closed eyes with the hair of the open ones."""
    pale = px == PALE
    hair = np.zeros_like(pale)
    hair[:, 0] = pale[:, 0]
    while True:                                      # spreads in from the left edge
        a = np.pad(hair, 1)
        near = a[:-2, 1:-1] | a[2:, 1:-1] | a[1:-1, :-2] | a[1:-1, 2:]
        grown = hair | (near & pale)
        if (grown == hair).all():
            break
        hair = grown
    hair |= near                                     # and the soft edge around it
    part = Image.fromarray((hair * 255).astype(np.uint8)).resize(
        (px.shape[1] * 4, px.shape[0] * 4), Image.BILINEAR)
    part = np.asarray(part)[..., None] / 255
    return (closed * (1 - part) + opened * part + 0.5).astype(np.uint8)

# ---- packs (read by runtime/src/gpu_hd_tex.c) ----------------------------------

BORDER, LAYER = 8, 2048

def write_pack(path, items):
    items = sorted(items, key=lambda t: (-t[1].shape[0], -t[1].shape[1]))
    layers, entries, pixels, offset = [], b"", [], 0
    x = y = row = LAYER
    for px, hd in items:
        h, w = hd.shape[:2]
        h2, w2 = h + 2 * BORDER, w + 2 * BORDER
        if x + w2 > LAYER:
            x, y, row = 0, y + row, h2
        if y + h2 > LAYER or not layers:
            layers.append(np.zeros((LAYER, LAYER, 4), np.uint8))
            x, y, row = 0, 0, h2
        layers[-1][y : y + h2, x : x + w2] = np.pad(hd, ((BORDER, BORDER), (BORDER, BORDER), (0, 0)), "edge")
        blend = px[px != 0] >> 15                    # the "semi-transparent" bit
        blend = 0 if not blend.any() else 1 if blend.all() else 2
        entries += struct.pack("<6HI", px.shape[1], px.shape[0], len(layers) - 1,
                               x + BORDER, y + BORDER, blend, offset)
        pixels.append(px.astype("<u2").tobytes())
        offset += px.size
        x += w2

    def squeeze(a):
        d = a.copy()
        d[:, 1:] -= a[:, :-1]
        return zlib.compress(d.tobytes(), 6)

    with ThreadPoolExecutor(4) as pool:
        packed = list(pool.map(squeeze, layers))
    head = zlib.compress(entries + b"".join(pixels), 9)
    part = path.with_suffix(".part")
    with open(part, "wb") as f:
        f.write(b"PSXHDT1\0" + struct.pack("<5I", len(items), len(layers), LAYER, offset, len(head)) + head)
        for z in packed:
            f.write(struct.pack("<I", len(z)) + z)
    part.replace(path)


def read_pack(path):
    """The textures in a pack as (key, enlarged picture)."""
    data = path.read_bytes()
    if data[:8] != b"PSXHDT1\0":
        sys.exit(f"{path} is not a texture pack")
    count, n_layers, size, _, p = struct.unpack_from("<5I", data, 8)
    head, p, layers = zlib.decompress(data[28 : 28 + p]), 28 + p, []
    for _ in range(n_layers):
        n, = struct.unpack_from("<I", data, p)
        d = np.frombuffer(zlib.decompress(data[p + 4 : p + 4 + n]), np.uint8).reshape(size, size, 4)
        layers.append(np.cumsum(d, 1, np.uint8))
        p += 4 + n
    for i in range(count):
        w, h, layer, x, y, _, offset = struct.unpack_from("<6HI", head, 16 * i)
        px = np.frombuffer(head, "<u2", w * h, 16 * count + 2 * offset).reshape(h, w)
        yield texture_key(px), layers[layer][y : y + 4 * h, x : x + 4 * w]

# ---- main --------------------------------------------------------------------

def get_model(folder):
    folder.mkdir(parents=True, exist_ok=True)
    good = lambda n, b: hashlib.sha256(b).hexdigest() == MODEL_SHA[n]
    if all((folder / n).exists() and good(n, (folder / n).read_bytes()) for n in MODEL_SHA):
        return folder
    print("Downloading the Real-ESRGAN model (about 50 MB)", flush=True)
    with urllib.request.urlopen(MODEL_URL) as r:
        z = zipfile.ZipFile(io.BytesIO(r.read()))
    for n in MODEL_SHA:
        data = z.read("models/" + n)
        if not good(n, data):
            sys.exit(f"{n} is not the expected file")
        (folder / n).write_bytes(data)
    return folder


def save(path, img):
    part = path.with_suffix(".part")
    Image.fromarray(img).save(part, "PNG")
    part.replace(path)


def main():
    a = argparse.ArgumentParser(description="Makes the sharper texture packs from your own disc.")
    a.add_argument("disc", help=".cue (or .bin) of your disc")
    a.add_argument("out", nargs="?", default="hd-textures", help="output folder (default: hd-textures)")
    a.add_argument("--cache", default=None, help="folder for finished textures (default: <out>-cache)")
    a.add_argument("--reuse", metavar="FOLDER", help="take textures from finished packs, also those of the other disc")
    a.add_argument("--levels", nargs="*", help="only these levels, such as T1L4M001")
    a.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    a.add_argument("--gpu", action="store_true", help="enlarge on the graphics card through Vulkan")
    a = a.parse_args()
    out, cache = Path(a.out), Path(a.cache or a.out.rstrip("/") + "-cache")
    for d in (out, cache):
        d.mkdir(parents=True, exist_ok=True)

    packs, unique = {}, {}
    for name, wad in levels(Disc(a.disc)):
        if a.levels and name not in a.levels:
            continue
        t = textures(wad)
        if not t:                                    # the sounds are kept as a level too
            continue
        packs[name] = list(t)
        unique.update((k, v) for k, v in t.items() if k not in unique)
    if not packs:
        sys.exit("No levels found")
    if a.reuse:
        ready = sorted(Path(a.reuse).glob("*.hdt"))
        if not ready:
            sys.exit(f"No texture packs (.hdt) in {a.reuse}")
        print(f"Taking textures from {len(ready)} finished packs", flush=True)
        for pack in ready:
            for k, img in read_pack(pack):
                # The closed eyes were mixed with the open ones, so they are made anew.
                if k in unique and k != CLOSED and not (cache / f"{k}.png").exists():
                    save(cache / f"{k}.png", img)
    todo = [(k, v) for k, v in unique.items() if not (cache / f"{k}.png").exists()]
    print(f"{len(packs)} levels, {len(unique)} textures, {len(todo)} to enlarge", flush=True)
    if todo:
        model = get_model(cache / "model")
        start, shown = time.time(), time.time()
        # A fresh process per worker, because ncnn does not survive a fork.
        with ProcessPoolExecutor(1 if a.gpu else a.jobs, get_context("spawn"), load_net, (model, a.gpu)) as pool:
            for i, (k, img) in enumerate(pool.map(enlarge, todo, chunksize=4), 1):
                save(cache / f"{k}.png", img)
                if time.time() - shown > 15 or i == len(todo):
                    shown = time.time()
                    left = (shown - start) / i * (len(todo) - i) / 60
                    print(f"{i} of {len(todo)}, about {left:.0f} min left", flush=True)
    for name, keys in packs.items():
        hd = {k: np.asarray(Image.open(cache / f"{k}.png")) for k in keys}
        if CLOSED in hd and OPEN in hd:
            hd[CLOSED] = quiet_blink(unique[CLOSED], hd[CLOSED], hd[OPEN])
        write_pack(out / f"{name}.hdt", [(unique[k], hd[k]) for k in keys])
        print(f"{name}.hdt: {len(keys)} textures", flush=True)


if __name__ == "__main__":
    main()
