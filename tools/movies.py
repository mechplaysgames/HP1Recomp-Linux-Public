"""The movies on the disc, larger and with pictures in between, for make-textures.py.

Reads .STR files (MDEC, version 2), enlarges every picture four times with
Real-ESRGAN's network for videos and makes pictures in between with RIFE. Both
run on the processor in under a second a picture. The result is one pack of JPEG
files per movie (*.hdm), read by runtime/src/hd_movie.c.
"""
import hashlib, http.client, io, struct, sys, time, urllib.request, zipfile
from pathlib import Path

import numpy as np
from PIL import Image

ESR_URL = ("https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/"
           "realesrgan-ncnn-vulkan-20220424-ubuntu.zip")
RIFE_URL = ("https://github.com/nihui/rife-ncnn-vulkan/releases/download/20221029/"
            "rife-ncnn-vulkan-20221029-ubuntu.zip")
MODELS = {      # file here: (archive, name in it, SHA-256)
    "realesr-animevideov3-x4.param": (ESR_URL, "models/realesr-animevideov3-x4.param",
        "850a248e7c14c27e5bd8cf7265113a9441036a7db63963bb8aa5169d788a435e"),
    "realesr-animevideov3-x4.bin": (ESR_URL, "models/realesr-animevideov3-x4.bin",
        "548a36f9c3f4ab8da56cd3b13badf23968bee207b396dad14d04b830e5f2ab2d"),
    "rife-v4.6.param": (RIFE_URL, "rife-ncnn-vulkan-20221029-ubuntu/rife-v4.6/flownet.param",
        "724569596bcd1e7b9fa50455c604777ebed99746d2ef40aa86e31b5725f1053c"),
    "rife-v4.6.bin": (RIFE_URL, "rife-ncnn-vulkan-20221029-ubuntu/rife-v4.6/flownet.bin",
        "f334ed2260149ce0188a6dcf049844e8b0cdd912e01cbcfb63553157d2508958"),
}

# ---- reading a movie -----------------------------------------------------------

def codes():
    """MPEG-1's table of run and level, by the next 17 bits: (bits, run, level)."""
    t = {"11": (0, 1), "011": (1, 1), "0100": (0, 2), "0101": (2, 1)}
    def block(zeros, width, first, pairs):
        for i, p in enumerate(pairs):
            t["0" * zeros + format(first - i, f"0{width}b")] = p
    block(2, 3, 7, [(3, 1), (4, 1), (0, 3)])
    block(3, 3, 7, [(5, 1), (1, 2), (6, 1), (7, 1)])
    block(4, 3, 7, [(8, 1), (0, 4), (9, 1), (2, 2)])
    block(2, 6, 39, [(10, 1), (0, 5), (1, 3), (3, 2), (11, 1), (12, 1), (0, 6), (13, 1)])
    block(6, 4, 15, [(4, 2), (14, 1), (15, 1), (1, 4), (2, 3), (0, 7), (5, 2), (16, 1)])
    block(7, 5, 31, [(17, 1), (6, 2), (0, 8), (3, 3), (1, 5), (18, 1), (19, 1), (0, 9), (20, 1),
                     (21, 1), (7, 2), (2, 4), (0, 10), (4, 3), (8, 2), (0, 11)])
    block(8, 5, 31, [(22, 1), (23, 1), (24, 1), (25, 1), (26, 1), (0, 12), (0, 13), (0, 14), (0, 15),
                     (1, 6), (1, 7), (2, 5), (3, 4), (5, 3), (9, 2), (10, 2)])
    block(9, 5, 31, [(0, n) for n in range(16, 32)])
    block(10, 5, 31, [(1, n) for n in range(8, 15)] + [(0, n) for n in range(32, 41)])
    block(11, 5, 31, [(27, 1), (28, 1), (29, 1), (30, 1), (31, 1), (11, 2), (12, 2), (13, 2), (14, 2),
                      (15, 2), (16, 2), (6, 3), (1, 15), (1, 16), (1, 17), (1, 18)])
    out = [None] * (1 << 17)
    for code, (run, level) in t.items():
        n = len(code) + 1
        for sign in (0, 1):
            at = (int(code, 2) << 1 | sign) << (17 - n)
            out[at : at + (1 << 17 - n)] = [(n, run, -level if sign else level)] * (1 << 17 - n)
    return out


ZIGZAG = sorted(range(64), key=lambda i: (i // 8 + i % 8, (i // 8 if (i // 8 + i % 8) % 2 else i % 8)))
QUANT = np.array([2, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38,
                  22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58,
                  26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83], np.float32)
_table = []


def decode(data, width, height):
    """One picture as RGB. data: the frame put together from its sectors."""
    if not _table:
        _table.extend(codes())
    _, magic, scale, version = struct.unpack_from("<4H", data)
    if magic != 0x3800 or version != 2:
        raise ValueError(f"unknown kind of movie (version {version})")
    words = np.frombuffer(data, "<u2", (len(data) - 8) // 2, 8).astype(">u2").tobytes()
    bits, have, at = 0, 0, 0
    W, H = -(-width // 16), -(-height // 16)
    c = np.zeros((W * H * 6, 64), np.float32)
    row = [0] * 64
    for b in range(W * H * 6):
        k, first = 0, True
        row = [0] * 64
        while True:
            if have < 32:
                bits = (bits & ((1 << have) - 1)) << 128 | int.from_bytes(words[at : at + 16].ljust(16, b"\0"), "big")
                have, at = have + 128, at + 16
            if first:
                have -= 10
                v = bits >> have & 1023
                row[0], first = v - 1024 if v > 511 else v, False
                continue
            v = bits >> have - 17 & 0x1FFFF
            if v >> 15 == 2:                         # 10: end of block
                have -= 2
                break
            if v >> 11 == 1:                         # 000001: run and level as they are
                have -= 22
                v = bits >> have & 0xFFFF
                run, level = v >> 10, v & 1023
                level = level - 1024 if level > 511 else level
            else:
                if not _table[v]:
                    raise ValueError("bad movie data")
                n, run, level = _table[v]
                have -= n
            k += run + 1
            if k > 63:
                raise ValueError("bad movie data")
            row[k] = level
        c[b] = row
    flat = np.zeros_like(c)
    flat[:, ZIGZAG] = c
    flat[:, 0] *= QUANT[0]
    flat[:, 1:] *= QUANT[1:] * scale / 8
    u = np.arange(8)
    basis = np.cos((2 * u[:, None] + 1) * u * np.pi / 16) * np.where(u, 0.5, 0.5 / np.sqrt(2))
    px = basis @ flat.reshape(-1, 8, 8) @ basis.T
    mb = px.reshape(W, H, 6, 8, 8)                   # columns of macroblocks: Cr, Cb, four of Y
    cr, cb = (mb[:, :, i].transpose(1, 2, 0, 3).reshape(H * 8, W * 8) for i in (0, 1))
    y = mb[:, :, 2:].reshape(W, H, 2, 2, 8, 8).transpose(1, 2, 4, 0, 3, 5).reshape(H * 16, W * 16)
    big = lambda a: np.asarray(Image.fromarray(a.astype(np.float32)).resize((W * 16, H * 16), Image.BILINEAR))
    cr, cb = big(cr), big(cb)
    rgb = np.stack([y + 1.402 * cr, y - 0.3437 * cb - 0.7143 * cr, y + 1.772 * cb], -1) + 128
    return np.clip(rgb[:height, :width] + 0.5, 0, 255).astype(np.uint8)


def read_movie(sectors):
    """sectors: the file's sectors of 2352 bytes. Returns the pictures and how many there are a second."""
    parts, at, size = {}, [], (0, 0)
    for i, s in enumerate(sectors):
        kind, magic, chunk, count, number, length, w, h = struct.unpack_from("<4H2I2H", s[24:48].tobytes())
        if kind == 0x160 and magic == 0x8001 and not s[18] & 4:
            parts.setdefault(number, []).append((chunk, s[56:2072].tobytes()))
            size = (w, h)
            if not chunk:
                at.append(i)
    if len(at) < 2:
        return [], 0
    # 150 sectors a second; the usual speeds are fractions of the screen's 60 pictures.
    fps = min((60, 30, 25, 20, 15, 12, 10), key=lambda f: abs(150 / f - (at[-1] - at[0]) / (len(at) - 1)))
    return [decode(b"".join(d for _, d in sorted(parts[n])), *size) for n in sorted(parts)], fps

# ---- enlarging -------------------------------------------------------------------

class Remote(io.RawIOBase):
    """A file on a server, of which only the parts read are fetched."""

    def __init__(self, url):
        with urllib.request.urlopen(urllib.request.Request(url, method="HEAD"), timeout=60) as r:
            self.url, self.size, self.at = r.url, int(r.headers["Content-Length"]), 0

    def readable(self): return True
    def seekable(self): return True
    def tell(self): return self.at

    def seek(self, offset, whence=0):
        self.at = (0, self.at, self.size)[whence] + offset
        return self.at

    def readinto(self, to):
        n = min(len(to), self.size - self.at)
        if n <= 0:
            return 0
        part = urllib.request.Request(self.url, headers={"Range": f"bytes={self.at}-{self.at + n - 1}"})
        with urllib.request.urlopen(part, timeout=60) as r:
            if r.status != 206:
                raise OSError("the server sends whole files only")
            data = r.read()
        to[: len(data)] = data
        self.at += len(data)
        return len(data)


def get_models(folder):
    folder.mkdir(parents=True, exist_ok=True)
    good = lambda n, b: hashlib.sha256(b).hexdigest() == MODELS[n][2]
    missing = [n for n in MODELS if not (folder / n).exists() or not good(n, (folder / n).read_bytes())]
    if missing:
        print("Downloading the networks for the movies (about 12 MB)", flush=True)
    archives = {}
    for n in missing:
        url, name, _ = MODELS[n]
        try:
            if url not in archives:
                archives[url] = zipfile.ZipFile(io.BufferedReader(Remote(url), 1 << 20))
            data = archives[url].read(name)
        except (OSError, http.client.HTTPException, zipfile.BadZipFile, KeyError) as e:
            sys.exit(f"Could not download {n} from\n{url}\n({e})\n"
                     "Check the internet connection and start again; what is finished is kept.")
        if not good(n, data):
            sys.exit(f"{n} is not the expected file")
        (folder / n).write_bytes(data)
    return folder


def without_warp(text):
    """RIFE's own layer rife.Warp in terms of ncnn's GridSample. The two new inputs
    are the place of every pixel, from -1 to 1, and the size of a pixel on that scale."""
    lines = [l for l in text.split("\n")[2:] if l.strip()]
    n, i = sum(l.startswith("rife.Warp") for l in lines), 0
    out = [f"Input {x} 0 1 {x}\nSplit {x}s 1 {n} {x} " + " ".join(f"{x}{k}" for k in range(n)) for x in ("grid", "size")]
    for l in lines:
        p = l.split()
        if p[0] == "rife.Warp":
            l = (f"BinaryOp gm{i} 2 1 {p[5]} size{i} moved{i} 0=2\nBinaryOp ga{i} 2 1 moved{i} grid{i} to{i} 0=0\n"
                 f"GridSample {p[1]} 2 1 {p[4]} to{i} {p[6]} 0=1 1=2 2=1 3=1")
            i += 1
        out.append(l)
    out = "\n".join(out).split("\n")
    return f"7767517\n{len(out)} {sum(int(l.split()[3]) for l in out)}\n" + "\n".join(out) + "\n"


class Nets:
    def __init__(self, folder, threads, gpu):
        import ncnn
        self.ncnn = ncnn
        (folder / "rife-grid.param").write_text(without_warp((folder / "rife-v4.6.param").read_text()))
        self.large = self.load(folder / "realesr-animevideov3-x4.param", folder / "realesr-animevideov3-x4.bin", threads, gpu)
        self.middle = self.load(folder / "rife-grid.param", folder / "rife-v4.6.bin", threads, False)

    def load(self, param, weights, threads, gpu):
        net = self.ncnn.Net()
        net.opt.num_threads, net.opt.use_vulkan_compute = threads, gpu
        if net.load_param(str(param)) or net.load_model(str(weights)):
            sys.exit(f"{param} cannot be read")
        return net

    def run(self, net, output, **inputs):
        # The arrays have to live until the end: a Mat only points to them.
        inputs = {name: np.ascontiguousarray(a, np.float32) for name, a in inputs.items()}
        ex = net.create_extractor()
        for name, a in inputs.items():
            ex.input(name, self.ncnn.Mat(a))
        failed, out = ex.extract(output)
        out = np.array(out).transpose(1, 2, 0)
        if failed or not np.abs(out).max() < 100:
            sys.exit("the network failed")
        return out * 255

    def enlarge(self, rgb, pad=12):
        """Four times as large, in the colours of the original."""
        a = np.pad(rgb, ((pad, pad), (pad, pad), (0, 0)), "edge").astype(np.float32)
        big = self.run(self.large, "output", data=a.transpose(2, 0, 1) / 255)
        h, w = a.shape[:2]
        off = a - big.reshape(h, 4, w, 4, 3).mean((1, 3))
        for i in range(3):                           # only what differs over a larger area
            d = Image.fromarray(off[..., i]).resize((w // 4, h // 4), Image.BOX)
            big[..., i] += np.asarray(d.resize((w * 4, h * 4), Image.BICUBIC))
        p = 4 * pad
        return np.clip(big[p:-p, p:-p], 0, 255)

    def between(self, a, b, t):
        h, w = a.shape[:2]
        H, W = -(-h // 32) * 32, -(-w // 32) * 32
        chw = lambda x: np.pad(x, ((0, H - h), (0, W - w), (0, 0)), "edge").transpose(2, 0, 1) / 255
        y, x = np.mgrid[-1 : 1 : H * 1j, -1 : 1 : W * 1j]
        out = self.run(self.middle, "out0", in0=chw(a), in1=chw(b), in2=np.full((1, H, W), t), grid=np.stack([x, y]),
                       size=np.reshape([2 / (W - 1), 2 / (H - 1)], (2, 1, 1)))
        return np.clip(out[:h, :w] + 0.5, 0, 255).astype(np.uint8)


def spread(a, r):
    """The largest value within r pixels."""
    for axis in (0, 1):
        p = np.pad(a, [(r, r) if i == axis else (0, 0) for i in (0, 1)], "edge")
        a = np.lib.stride_tricks.sliding_window_view(p, 2 * r + 1, axis).max(-1)
    return a


def still(a, b, limit=4):
    """1 where nothing moves between two pictures, 0 where something does, soft in
    between. The noise of the compression goes both ways, so its mean stays small."""
    d = b.astype(np.float32) - a
    for axis in (0, 1):
        p = np.pad(d, [(2, 2) if i == axis else (0, 0) for i in range(3)], "edge")
        d = np.lib.stride_tricks.sliding_window_view(p, 5, axis).mean(-1)
    return np.clip(2 - spread(np.abs(d).max(-1), 4) / limit, 0, 1).astype(np.float32)[..., None]


def quiet(pictures):
    """Takes the crawling noise out of parts that stand still over three pictures."""
    out = []
    for i, p in enumerate(pictures):
        a, b = pictures[max(i - 1, 0)], pictures[min(i + 1, len(pictures) - 1)]
        k = still(p, a) * still(p, b)
        out.append((p * (1 - k) + (p.astype(np.float32) * 2 + a + b) / 4 * k + 0.5).astype(np.uint8))
    return out

# ---- the pack ----------------------------------------------------------------------

TILE = 16

def signature(rgb):
    """What hd_movie.c compares: the mean colour of every 16 x 16 pixels, eight steps to a
    colour value. The last column is left out, the game's own picture sometimes ends before it."""
    h, w = (n // TILE for n in rgb.shape[:2])
    m = rgb[: h * TILE, : w * TILE].reshape(h, TILE, w, TILE, 3)[:, :, :-1].astype(np.float32).mean((1, 3))
    return (m * 8 + 0.5).astype("<u2").tobytes()


def make_movie(name, sectors, path, nets, quality=93):
    """Layout, little endian: "PSXHDM1\\0", u32 width, height of the original, how many
    times larger, pictures, steps from one to the next, pictures a second; per picture
    its signature; per step u32 position, size of its JPEG file; the files, each once."""
    start = time.time()
    small, fps = read_movie(sectors)
    if not small:
        return print(f"{name}: no pictures")
    read = time.time() - start
    steps = max(1, 60 // fps)
    clean, files, seen = quiet(small), [], {}
    def keep(img):
        f = io.BytesIO()
        Image.fromarray(img).save(f, "JPEG", quality=quality, subsampling=0)
        files.append(f.getvalue())
    big, shown = nets.enlarge(clean[0]), start
    for i, p in enumerate(clean):
        keep((big + 0.5).astype(np.uint8))
        same = i + 1 == len(clean) or (clean[i + 1] == p).all()
        after = big if same else nets.enlarge(clean[i + 1])
        for s in range(1, steps):
            if same:
                files.append(b"")
                continue
            t = s / steps
            # Where nothing moves both pictures are mixed, so letters stay as they are.
            k = still(p, clean[i + 1])[..., 0]
            k = np.asarray(Image.fromarray(k).resize((k.shape[1] * 4, k.shape[0] * 4), Image.BILINEAR))[..., None]
            m = big * (1 - t) + after * t
            if k.min() < 1:
                m = m * k + nets.enlarge(nets.between(p, clean[i + 1], t)) * (1 - k)
            keep((m + 0.5).astype(np.uint8))
        big = after
        if time.time() - shown > 15:
            shown = time.time()
            print(f"{name}: {i + 1} of {len(clean)} pictures", flush=True)
    h, w = small[0].shape[:2]
    head = b"PSXHDM1\0" + struct.pack("<6I", w, h, 4, len(small), steps, fps) + b"".join(map(signature, small))
    at = len(head) + 8 * len(files)
    index = b""
    for d in files:                                  # an empty one: as the one before
        place = (at, len(d)) if d else place
        index += struct.pack("<2I", *place)
        at += len(d)
    part = path.with_suffix(".part")
    with open(part, "wb") as f:
        f.write(head + index + b"".join(files))
    part.replace(path)
    print(f"{path.name}: {len(small)} pictures, {fps} a second, now {fps * steps}; {at / 1e6:.1f} MB, "
          f"{read:.0f} s to read, {time.time() - start - read:.0f} s to enlarge", flush=True)
