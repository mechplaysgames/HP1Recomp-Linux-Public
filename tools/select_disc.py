#!/usr/bin/env python3
"""Sets the upstream sources up for the disc you have.

    select_disc.py /path/to/game.cue /path/to/work-folder

The sources and patches are written for the USA disc (SLUS-01415). The European
English/French/German disc (SLES-03662) was built from the same code on the same
day: every function is there, a little further along in memory, and the picture
is 256 lines high at 50 Hz where the USA one has 240 at 60. For that disc this
writes a game.toml with the addresses moved, the list of functions its boot
program calls, and disc.cmake with its file names. For both discs it takes the
game's main program out of the image. src/hp1_disc.h moves the addresses that
the C sources use; the two tables must agree.
"""
import hashlib, re, struct, sys
from pathlib import Path

USA = {
    "id": "SLUS-01415", "boot": "SLUS_014.15", "main": "US.GAM",
    "main_sha256": "3335dc9d6f0078bd683f6c5baa37cc21700b326fe72d2910652c5a6c1d39fa5f",
}
EUROPE = {
    "id": "SLES-03662", "boot": "SLES_036.62", "main": "EURO1.GAM",
    "main_sha256": "40acb339706bb15b5b50f4c0c1707a589e93835c2bf4f158490c57251e1d8133",
    "name": "Harry Potter and the Philosopher's Stone",
    "file": "Harry Potter and the Philosopher's Stone (Europe) (En,Fr,De)",
    "entry": 0x00103DE8,
    "size": 623562240,
    "md5": "03cfa8f918e1b10a3023ef41fc58adff",
    "sha1": "07ebc3c37bba72429a817b95798fdfaa15139e79",
    "crc32": "86def74b",
}


def europe(address):
    """Where the main program of the European disc has what the USA one has here."""
    if address < 0x0003105C and not 0x0001120C <= address < 0x00011440:
        return address
    if 0x0003105C <= address < 0x0005D1DC:
        return address + 0x08
    if address >= 0x0006AFF4:
        return address + 0x1C
    raise ValueError(f"no known place for 0x{address:08X} on the European disc")


class Disc:
    def __init__(self, path):
        path = Path(path)
        if path.suffix.lower() == ".cue":
            name = re.search(r'^\W*FILE\s+(?:"([^"]+)"|(\S+))', path.read_text(errors="replace"), re.I | re.M)
            if not name:
                sys.exit(f"No FILE line in {path}")
            path = path.parent / (name[1] or name[2])
        if not path.is_file():
            sys.exit(f"Not found: {path}")
        self.path = path
        root = self.sectors(16, 2048)
        if root[1:6] != b"CD001":
            sys.exit(f"{path} is not a MODE2/2352 PlayStation disc image")
        at, size = struct.unpack_from("<I4xI", root, 158)
        data, self.files, p = self.sectors(at, size), {}, 0
        while p < size:
            n = data[p]
            if not n:                       # records do not cross sectors
                p = (p // 2048 + 1) * 2048
                continue
            name = data[p + 33 : p + 33 + data[p + 32]].decode("latin1").split(";")[0]
            self.files[name] = struct.unpack_from("<I4xI", data, p + 2)
            p += n

    def sectors(self, at, size):
        with self.path.open("rb") as f:
            f.seek(at * 2352)
            raw = f.read(-(-size // 2048) * 2352)
        return b"".join(raw[i + 24 : i + 2072] for i in range(0, len(raw), 2352))[:size]

    def file(self, name):
        return self.sectors(*self.files[name])


def boot_functions(exe):
    """The boot program's entry and every address it calls."""
    entry, = struct.unpack_from("<I", exe, 16)
    base, size = struct.unpack_from("<II", exe, 24)
    found = {entry}
    for word, in struct.iter_unpack("<I", exe[2048 : 2048 + size]):
        target = (word & 0x03FFFFFF) << 2
        if word >> 26 == 3 and base <= target < base + size:
            found.add(target)
    return sorted(found)


def config_for_europe(text):
    def put(pattern, value):
        nonlocal text
        text, n = re.subn(pattern, lambda _: value, text, flags=re.M)
        if n != 1:
            sys.exit(f"game.toml has changed: {n} matches for {pattern}")

    e = EUROPE
    # The addresses first: lists of sites, hooks, and one per code patch.
    move = lambda m: f"0x{europe(int(m[0], 16)):08X}"
    sites = (r"^(?:mod_function_entry_funcs|menu_state_addr|\w+_sites|address) = "
             r"(?:\[[^\]]*\]|\"0x[0-9A-Fa-f]{8}\")")
    text = re.sub(sites, lambda m: re.sub(r"0x000[0-9A-Fa-f]{5}", move, m[0]), text, flags=re.M)

    put(r"^# HP1Recomp configuration for .*$", "# HP1Recomp configuration for the European SLES-03662 disc, written by select_disc.py.")
    put(r'^name = "Harry Potter.*$', f'name = "{e["name"]}"')
    put(r'^id = "SLUS-01415"$', f'id = "{e["id"]}"')
    put(r'^exe = .*$', f'exe = "disc/{e["boot"]}"')
    put(r'^disc = .*$', f'disc = "disc/{e["file"]}.cue"')
    put(r'^entry_pc = .*$', f'entry_pc = "0x{e["entry"]:08X}"')
    put(r'^secondary_exes = .*$', f'secondary_exes = ["disc/{e["main"]}"]')
    put(r'^bin_name = .*$', f'bin_name = "{e["file"]}.bin"')
    put(r'^cue_name = .*$', f'cue_name = "{e["file"]}.cue"')
    put(r'^boot_exe = .*$', f'boot_exe = "{e["boot"]}"')
    put(r'^known_sizes = .*$', f'known_sizes = [{e["size"]}]')
    for key in ("md5", "sha1", "crc32"):
        put(rf'^known_{key} = \[[^\]]*\]', f'known_{key} = ["{e[key]}"]')
    put(r'^seeds = .*$', 'seeds = "seeds/hp1-boot-disc.txt"')
    put(r'^window_title = .*$', f'window_title = "{e["name"]} YOL Edition"')
    put(r'^required_disc_fp = .*\n', "")
    return text


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    disc, work = Disc(sys.argv[1]), Path(sys.argv[2])
    edition = next((e for e in (USA, EUROPE) if e["boot"] in disc.files), None)
    if not edition:
        sys.exit("This disc is not supported. You need the USA disc (SLUS-01415) or the European "
                 "English/French/German one (SLES-03662).")
    main_program = disc.file(edition["main"])
    if hashlib.sha256(main_program).hexdigest() != edition["main_sha256"]:
        sys.exit(f"{edition['main']} on this disc is not the original one.")

    (work / "disc").mkdir(exist_ok=True)
    (work / "disc" / edition["main"]).write_bytes(main_program)
    if edition is EUROPE:
        config = work / "game.toml"
        config.write_text(config_for_europe(config.read_text()))
        seeds = [f"0x{a | 0x80000000:08X}" for a in boot_functions(disc.file(edition["boot"]))]
        (work / "seeds" / "hp1-boot-disc.txt").write_text(
            f"# Entry and call targets of {edition['boot']}, written by select_disc.py.\n"
            + "\n".join(seeds) + "\n")
        (work / "disc.cmake").write_text(
            f'set(HP1_BOOT "{edition["boot"]}")\nset(HP1_MAIN "{edition["main"]}")\n'
            f'set(HP1_TITLE "{edition["name"]}")\nset(HP1_EUROPE 1)\n')
    print(edition["main"])


if __name__ == "__main__":
    main()
