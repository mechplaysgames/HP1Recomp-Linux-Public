#!/usr/bin/env python3
"""Makes the sharper texture packs (hd-textures/*.hdt) from your own disc.

    python3 -m venv venv && venv/bin/pip install -r tools/requirements-textures.txt
    venv/bin/python tools/make-textures.py "/path/to/game.cue" [output-folder]

Reads every level's textures from the USA disc (SLUS-01415) or a European one
(SLES-03662 to SLES-03665), enlarges them four times with Real-ESRGAN, and
writes one pack per level. It can be stopped and started again: finished
textures are kept in the cache folder. The discs share nearly all of their
textures, so with packs made from one, --reuse makes those for another in
minutes.

The packs are made from the game's artwork. Keep them to yourself.

The texture format follows OverSurge/PS1-Argonaut-Reverse (MIT License,
Copyright (c) 2020 OverSurge); see licenses/PS1-Argonaut-Reverse-LICENSE.txt.
"""
import argparse, hashlib, http.client, io, os, re, struct, sys, time, urllib.request, zipfile, zlib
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
        self.folders = {}
        self.files = self.entries(*struct.unpack_from("<I4xI", pvd, 158))

    def entries(self, lba, size):
        data, files, p = self.read(lba, size), {}, 0
        while p < size:
            n = data[p]
            if not n:                      # records do not cross sectors
                p = (p // 2048 + 1) * 2048
                continue
            at, length = struct.unpack_from("<I4xI", data, p + 2)
            name = data[p + 33 : p + 33 + data[p + 32]].decode("latin1").split(";")[0]
            (self.folders if data[p + 25] & 2 else files)[name] = (at, length)
            p += n
        return files

    def folder(self, name):
        return self.entries(*self.folders[name]) if name in self.folders else {}

    def read(self, lba, size):
        return self.raw[lba : lba + -(-size // 2048), 24:2072].tobytes()[:size]

    def file(self, name, start=0, size=None):
        if name not in self.files:
            sys.exit(f"{name} is not on this disc. The USA version (SLUS-01415) or a European "
                     "one (SLES-03662 to SLES-03665) is needed.")
        lba, length = self.files[name]
        size = length - start if size is None else size
        skip = start % 2048
        return self.read(lba + start // 2048, skip + size)[skip:]


def files(disc, ending):
    d = disc.file("POTTER.DIR")
    for i in range(struct.unpack_from("<I", d)[0]):
        name, size, start = struct.unpack_from("<12sII", d, 4 + 20 * i)
        name = name.strip(b"\0").decode()
        if name.endswith(ending):
            yield name[: -len(ending)], disc.file("POTTER.DAT", start, size)


def levels(disc):
    return files(disc, ".WAD")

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

# ---- pictures of the menus and the story book --------------------------------

class Picture:
    """px: 15-bit pixels. cell: size of the separate pieces in it, None for one
    picture. wrap: its left edge continues at its right edge. views: how the game
    keeps it in video memory, False as it is and True upside down. above: empty
    lines added at the top, so that it starts at a multiple of 16 lines there.
    dots: colours are mixed from dots, which are not to be kept. copied: goes to
    the screen as it is, where colour 0 is black and not transparent."""

    def __init__(self, px, cell=None, wrap=False, views=(False,), deep=False, above=0, dots=False, copied=False):
        self.px, self.cell, self.wrap, self.views, self.deep = px, cell, wrap, views, deep
        self.above, self.dots, self.copied = above, dots, copied
        self.key = texture_key(px)


def pictures(disc):
    """The pictures the game draws as textures or copies to the screen as they are
    (the loading pictures LOAD and QUID_, the legal notice), as {name: Picture}."""
    out = {}
    programs = [disc.file(n) for n in disc.files if re.search(r"\.GAM$|^S[A-Z]{3}_\d{3}\.\d\d$", n)]
    # The disc also has pictures the game no longer uses and those of other languages.
    used = {n for p in programs for n in re.findall(rb"([A-Z0-9_]+)\.IMG\0", p)}
    screen = 240 if "US.GAM" in disc.files else 256   # lines; what follows them is never shown
    for name, data in files(disc, ".IMG"):
        if programs and name.encode() not in used and not name.startswith("STORY"):
            continue
        width, lines, deep, cell, more = 512, screen, False, None, {}
        if re.fullmatch(r"STORY\d+", name):
            more = dict(dots=True)
        elif name in ("QUID", "GAMEOVER"):            # QUID: the list of matches
            deep = True
        elif re.match(r"LOAD\d|QUID_|LEGAL", name):   # copied to the screen, some of it unseen
            # Their dots come from the 32 tones per colour. The notice's letters would lose their shape.
            deep, lines, more = True, 256, dict(copied=True, dots=not name.startswith("LEGAL"))
        elif name in ("SKY", "SKY2"):                 # scrolls, over its own mirror image
            more = dict(wrap=True, views=(False, True))
        elif name == "BADGES":
            width, lines, deep, cell = 448, 240, True, (44, 44)
        elif re.fullmatch(r"[A-Z]{2}_TEXT", name):    # the title, one per language
            width = 448
        elif re.fullmatch(r"FLAG\d", name):          # three or six, 128 x 64 each
            px = np.frombuffer(data, "<u2", 256)[np.frombuffer(data, np.uint8, -1, 512)]
            for i, px in enumerate(px.reshape(-1, 64, 128)):
                above = i % 3 * 4                     # in video memory there are 4 lines between them
                out[f"{name}_{i + 1}"] = Picture(np.pad(px, ((above, 0), (0, 0))), above=above)
            continue
        elif name in ("PLAYGAME", "PLAYQUID"):
            width, more = 256, dict(dots=True, above=4)
        elif name == "FORKLIGT":
            width, more, lines = 218, dict(above=10), 128        # all that the game loads
        else:
            continue
        if deep:                                      # the game sets the bit itself
            px = np.frombuffer(data, "<u2") & 0x7FFF
        else:                                         # 256 colours, then a byte per pixel
            px = np.frombuffer(data, "<u2", 256)[np.frombuffer(data, np.uint8, -1, 512)]
        height = min(px.size // width, lines)
        if height and px[: height * width].any():     # LOAD9 is black
            px = np.pad(px[: height * width].reshape(height, width), ((more.get("above", 0), 0), (0, 0)))
            out[name] = Picture(px, cell, deep=deep, **more)
    # The story book comes last, and at its end the sketches, which seem to be left over.
    first = lambda n: (n.startswith("STORY"), bool(re.fullmatch(r"STORY(2[7-9]|3\d|4\d)", n)), len(n), n)
    return {n: out[n] for n in sorted(out, key=first)}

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


def blur(img, sigma):
    k = np.exp(-(np.arange(-4, 5) ** 2) / (2 * sigma**2))
    a, n = np.pad(img, ((4, 4), (4, 4), (0, 0)), "edge"), k / k.sum()
    a = sum(n[i] * a[i : a.shape[0] - 8 + i] for i in range(9))
    return sum(n[i] * a[:, i : a.shape[1] - 8 + i] for i in range(9))


def restore_tones(orig, hd):
    """Keeps the enlarged picture true to the original colours, not to its dots."""
    o, h = orig.astype(np.float32), hd.astype(np.float32)
    small = lambda x: x.reshape(o.shape[0], 4, o.shape[1], 4, 3).mean((1, 3))
    for _ in range(2):
        h += resize4(blur(o - small(h), 1.5), Image.BICUBIC)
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


def through_net(rgb):
    """rgb four times as large; the outer 8 pixels are cut off."""
    import ncnn
    a = np.ascontiguousarray(rgb.transpose(2, 0, 1).astype(np.float32) / 255)
    ex = net.create_extractor()
    ex.input("data", ncnn.Mat(a).clone())
    a = np.clip(np.array(ex.extract("output")[1]).transpose(1, 2, 0) * 255 + 0.5, 0, 255).astype(np.uint8)
    return a[32:-32, 32:-32]


def enlarge(job):
    key, px = job
    mask = px != 0                                   # 0 is transparent on the PS1
    orig = fill(to_rgb(px), mask)
    a = through_net(np.pad(orig, ((8, 8), (8, 8), (0, 0)), "edge"))
    alpha = Image.fromarray((mask * 255).astype(np.uint8)).resize(
        (px.shape[1] * 4, px.shape[0] * 4), Image.BICUBIC)
    return key, np.dstack([restore(orig, a), np.asarray(alpha)])

# A large picture goes through the network in tiles, which keeps the memory small.
# They overlap and fade into each other.
TILE, OVER, AROUND = (120, 128), 4, 16

def tiles(shape):
    for y in range(0, shape[0], TILE[0]):
        for x in range(0, shape[1], TILE[1]):
            yield y, x, min(TILE[0], shape[0] - y), min(TILE[1], shape[1] - x)


def surrounded(rgb, wrap):
    a = np.pad(rgb, ((AROUND, AROUND), (0, 0), (0, 0)), "edge")
    return np.pad(a, ((0, 0), (AROUND, AROUND), (0, 0)), "wrap" if wrap else "edge")


def enlarge_tile(rgb):
    if (rgb == rgb[0, 0]).all():
        return np.repeat(np.repeat(rgb, 4, 0), 4, 1)[32:-32, 32:-32]
    return through_net(rgb)


def enlarge_picture(pic, pool_map):
    """The whole picture enlarged, as RGB."""
    if pic.cell:
        big = np.zeros((pic.px.shape[0] * 4, pic.px.shape[1] * 4, 3), np.uint8)
        (w, h), at = pic.cell, []
        for y in range(0, pic.px.shape[0] - h + 1, h):
            for x in range(0, pic.px.shape[1] - w + 1, w):
                if pic.px[y : y + h, x : x + w].any():
                    at.append((y, x))
        jobs = [((y, x), pic.px[y : y + h, x : x + w]) for y, x in at]
        for (y, x), a in pool_map(enlarge, jobs):
            big[y * 4 : (y + h) * 4, x * 4 : (x + w) * 4] = a[..., :3]
        return big
    H, W = pic.px.shape
    orig = fill(to_rgb(pic.px), (pic.px != 0) | pic.copied)
    wide, m = surrounded(orig, pic.wrap), OVER + 8
    jobs = [wide[y + AROUND - m : y + AROUND + h + m, x + AROUND - m : x + AROUND + w + m]
            for y, x, h, w in tiles((H, W))]
    o = 4 * OVER
    ramp = lambda n: np.minimum(1, np.minimum(np.arange(n) + 0.5, n - np.arange(n) - 0.5) / (2 * o))
    total = np.zeros((H * 4 + 2 * o, W * 4 + 2 * o, 3), np.float32)
    weight = np.zeros((H * 4 + 2 * o, W * 4 + 2 * o, 1), np.float32)
    for (y, x, h, w), a in zip(tiles((H, W)), pool_map(enlarge_tile, jobs)):
        k = (ramp(a.shape[0])[:, None] * ramp(a.shape[1]))[..., None].astype(np.float32)
        to = np.s_[y * 4 : y * 4 + a.shape[0], x * 4 : x * 4 + a.shape[1]]
        total[to] += a * k
        weight[to] += k
    big = (total / weight)[o:-o, o:-o]
    p, q = AROUND, 4 * AROUND                         # so that the edges stay right, too
    edge = np.pad(big, ((q, q), (0, 0), (0, 0)), "edge")
    edge = np.pad(edge, ((0, 0), (q, q), (0, 0)), "wrap" if pic.wrap else "edge")
    return (restore_tones if pic.dots else restore)(wide, edge)[q:-q, q:-q]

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

# ---- the pictures' own pack (read by runtime/src/hd_tex_pictures.c) --------------

CELL = 16

def cells(px):
    """The whole 16 x 16 cells, row by row."""
    h, w = (n // CELL for n in px.shape)
    c = px[: h * CELL, : w * CELL].astype("<u2").reshape(h, CELL, w, CELL).transpose(0, 2, 1, 3)
    return np.ascontiguousarray(c).reshape(-1, CELL * CELL)


def cell_hashes(px):
    """hash_px() of gpu_hd_tex.c for every cell."""
    words = cells(px).view("<u8")
    a = np.full(len(words), 0x9E3779B97F4A7C15 ^ (CELL << 32 | CELL), np.uint64)
    for i in range(words.shape[1]):
        a = (a ^ words[:, i]) * np.uint64(0xFF51AFD7ED558CCD)
        a ^= a >> np.uint64(32)
    a[a == 0] = 1
    return a


def write_pictures(path, items):
    """items: (Picture, enlarged picture as JPEG file). Layout, little endian:
    "PSXHDP1\\0", u32 views, images, cells, sorted; per view u16 w, h, flags (1: of
    separate pieces, 2: upside down), semi-transparency, u32 image, first cell;
    per image u32 position, size, size of the outline, 16 bytes key; u64 cell
    hashes (0: not compared); u32 the numbers of the cells that tell where they belong, by hash;
    per image the outline (a bit per pixel, 0: transparent) and the JPEG file."""
    views, images, hashes, useful, count = b"", [], [], [], 0
    for i, (pic, jpeg) in enumerate(items):
        solid = (pic.px != 0) | pic.copied
        images.append((pic.key, b"" if solid.all() else np.packbits(solid, bitorder="little").tobytes(), jpeg))
        for flip in pic.views:
            px = pic.px[::-1] if flip else pic.px
            blend = px[px != 0] >> 15
            blend = 2 if pic.deep else 0 if not blend.any() else 1 if blend.all() else 2
            h = cell_hashes(px)
            views += struct.pack("<4H2I", px.shape[1], px.shape[0], bool(pic.cell) | flip << 1, blend, i, count)
            flat = cells(px)
            flat = (flat == flat[:, :1]).all(1)
            if pic.above:
                h[: -(-pic.above // CELL) * (px.shape[1] // CELL)] = 0      # "any will do"
            _, back, n = np.unique(h, return_inverse=True, return_counts=True)
            useful.append(np.flatnonzero((n[back] == 1) & ~flat & (h != 0)) + count)
            hashes.append(h)
            count += len(h)
    hashes, useful = np.concatenate(hashes), np.concatenate(useful)
    useful = useful[np.argsort(hashes[useful], kind="stable")]
    at = 24 + len(views) + 28 * len(images) + 8 * count + 4 * len(useful)
    part = path.with_suffix(".part")
    with open(part, "wb") as f:
        f.write(b"PSXHDP1\0" + struct.pack("<4I", len(views) // 16, len(images), count, len(useful)) + views)
        for key, outline, jpeg in images:
            f.write(struct.pack("<3I", at, len(jpeg), len(outline)) + bytes.fromhex(key))
            at += len(outline) + len(jpeg)
        f.write(hashes.astype("<u8").tobytes() + useful.astype("<u4").tobytes())
        for _, outline, jpeg in images:
            f.write(outline + jpeg)
    part.replace(path)


def read_pictures(path):
    """The pictures in a pack as (key, JPEG file)."""
    data = path.read_bytes()
    if data[:8] != b"PSXHDP1\0":
        sys.exit(f"{path} is not a picture pack")
    views, images = struct.unpack_from("<2I", data, 8)
    for i in range(images):
        at, size, outline, key = struct.unpack_from("<3I16s", data, 24 + 16 * views + 28 * i)
        yield key.hex(), data[at + outline : at + outline + size]


def make_pictures(disc, out, cache, reuse, jobs, gpu, only=None):
    pics = pictures(disc)
    if not pics:
        return
    ready = {}
    for pack in sorted(Path(reuse).glob("*.hdp")) if reuse else ():
        ready.update(read_pictures(pack))
    for p in pics.values():
        if p.key in ready and not (cache / f"{p.key}.jpg").exists():
            (cache / f"{p.key}.jpg").write_bytes(ready[p.key])
    if (out / "MENUS.hdp").exists():             # keep what an earlier run has made
        for key, jpeg in read_pictures(out / "MENUS.hdp"):
            if not (cache / f"{key}.jpg").exists():
                (cache / f"{key}.jpg").write_bytes(jpeg)
    if only:
        pics = {n: p for n, p in pics.items() if n in only or (cache / f"{p.key}.jpg").exists()}
    todo = {p.key: (n, p) for n, p in pics.items() if not (cache / f"{p.key}.jpg").exists()}
    print(f"{len(pics)} pictures of the menus and the story book, {len(todo)} to enlarge", flush=True)
    if todo:
        model, start = get_model(cache / "model"), time.time()
        with ProcessPoolExecutor(1 if gpu else jobs, get_context("spawn"), load_net, (model, gpu)) as pool:
            for i, (key, (name, p)) in enumerate(todo.items(), 1):
                f = io.BytesIO()
                Image.fromarray(enlarge_picture(p, pool.map)).save(f, "JPEG", quality=92, subsampling=0)
                part = cache / f"{key}.part"
                part.write_bytes(f.getvalue())
                part.replace(cache / f"{key}.jpg")
                left = (time.time() - start) / i * (len(todo) - i) / 60
                print(f"{name}: {i} of {len(todo)}, about {left:.0f} min left", flush=True)
    write_pictures(out / "MENUS.hdp", [(p, (cache / f"{p.key}.jpg").read_bytes()) for p in pics.values()])
    print(f"MENUS.hdp: {len(pics)} pictures", flush=True)

# ---- movies --------------------------------------------------------------------

def make_movies(disc, out, cache, jobs, gpu):
    """The movies in the disc's folder MOVIES, one pack each."""
    import movies
    found = {n[:-4]: v for n, v in disc.folder("MOVIES").items() if n.endswith(".STR")}
    todo = {n: v for n, v in found.items() if not (out / f"{n}.hdm").exists()}
    print(f"{len(found)} movies, {len(todo)} to enlarge", flush=True)
    if todo:
        nets = movies.Nets(movies.get_models(cache / "model"), jobs, gpu)
        for name, (lba, size) in todo.items():
            movies.make_movie(name, disc.raw[lba : lba + -(-size // 2048)], out / f"{name}.hdm", nets)

# ---- main --------------------------------------------------------------------

def get_model(folder):
    folder.mkdir(parents=True, exist_ok=True)
    good = lambda n, b: hashlib.sha256(b).hexdigest() == MODEL_SHA[n]
    if all((folder / n).exists() and good(n, (folder / n).read_bytes()) for n in MODEL_SHA):
        return folder
    print("Downloading the Real-ESRGAN model (about 50 MB)", flush=True)
    try:
        with urllib.request.urlopen(MODEL_URL, timeout=60) as r:
            z = zipfile.ZipFile(io.BytesIO(r.read()))
    except (OSError, http.client.HTTPException, zipfile.BadZipFile) as e:
        sys.exit(f"Could not download the model from\n{MODEL_URL}\n({e})\n"
                 "Check the internet connection and start again; what is finished is kept.")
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
    a.add_argument("--reuse", metavar="FOLDER", help="take textures from finished packs, also those of another disc")
    a.add_argument("--levels", nargs="*", help="only these levels, such as T1L4M001")
    a.add_argument("--pictures", nargs="*", metavar="NAME",
                   help="only the pictures of the menus and the story book, or only these, such as SKY")
    a.add_argument("--movies", action="store_true", help="only the movies")
    a.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    a.add_argument("--gpu", action="store_true", help="enlarge on the graphics card through Vulkan")
    a = a.parse_args()
    out, cache = Path(a.out), Path(a.cache or a.out.rstrip("/") + "-cache")
    for d in (out, cache):
        d.mkdir(parents=True, exist_ok=True)

    disc = Disc(a.disc)
    if a.movies or (a.pictures is None and not a.levels):
        make_movies(disc, out, cache, a.jobs, a.gpu)
        if a.movies:
            return
    if a.pictures is not None or not a.levels:
        make_pictures(disc, out, cache, a.reuse, a.jobs, a.gpu, a.pictures)
        if a.pictures is not None:
            return

    packs, unique = {}, {}
    for name, wad in levels(disc):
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
