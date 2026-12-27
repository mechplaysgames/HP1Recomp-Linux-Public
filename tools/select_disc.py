#!/usr/bin/env python3
"""Sets the upstream sources up for the disc you have.

    select_disc.py /path/to/game.cue /path/to/work-folder

The sources and patches are written for the USA disc (SLUS-01415). The European
discs were built from the same code within days: every function is there, a
little further along or back in memory, and the picture is 256 lines high at
50 Hz where the USA one has 240 at 60. For those discs this writes a game.toml
with the addresses moved, the list of functions the boot program calls,
disc.cmake with the disc's names, and src/hp1_disc_moves.h, which moves the
addresses in the C sources. For every disc it takes the game's main program out
of the image.
"""
import hashlib, re, struct, sys
from pathlib import Path

USA = {
    "id": "SLUS-01415", "boot": "SLUS_014.15", "main": "US.GAM",
    "main_sha256": "3335dc9d6f0078bd683f6c5baa37cc21700b326fe72d2910652c5a6c1d39fa5f",
}

# "moves" says where the disc's main program has what the USA one has: from this
# address on, so much further along. None: the code there differs, or nothing
# showed where it went.
EUROPE = [
    {
        "id": "SLES-03662", "boot": "SLES_036.62", "main": "EURO1.GAM",
        "main_sha256": "40acb339706bb15b5b50f4c0c1707a589e93835c2bf4f158490c57251e1d8133",
        "languages": "English, French and German",
        "file": "Harry Potter and the Philosopher's Stone (Europe) (En,Fr,De)",
        "size": 623562240,
        "md5": "03cfa8f918e1b10a3023ef41fc58adff",
        "sha1": "07ebc3c37bba72429a817b95798fdfaa15139e79",
        "crc32": "86def74b",
        "moves": [(0x10000, 0), (0x1120C, None), (0x11440, 0), (0x3105C, 0x08), (0x5D1DC, None),
                  (0x6308C, 0x1C), (0x6FDD0, 0x2C), (0x70AA8, None), (0x70AC0, 0x1C), (0x76478, None),
                  (0x76734, 0x1C)],
    },
    {
        "id": "SLES-03663", "boot": "SLES_036.63", "main": "EURO2.GAM",
        "main_sha256": "90f672277592d3b66d34e14c4820df140769b8d582f35fa3e8783bc5aefd5025",
        "languages": "Spanish, Italian and Portuguese",
        "file": "Harry Potter and the Philosopher's Stone (Europe) (Es,It,Pt)",
        "size": 612740688,
        "md5": "3beff6a6ff194145c049c7e446922046",
        "sha1": "f5206151aa3b01fc95b62f3001f7e7e5237dcf79",
        "crc32": "1f3189cf",
        "moves": [(0x10000, 0), (0x1120C, None), (0x11440, 0), (0x19454, None), (0x19460, 0x04),
                  (0x3104C, None), (0x3105C, 0x0C), (0x52858, None), (0x52B2C, -0x54), (0x5D1DC, None),
                  (0x6308C, -0x40), (0x6FDD0, -0x30), (0x70AA8, None), (0x70AC0, -0x40), (0x77A0C, None),
                  (0x77A34, -0x2C)],
    },
    {
        "id": "SLES-03664", "boot": "SLES_036.64", "main": "NORDIC1.GAM",
        "main_sha256": "72f543d02e8c9ae7d3212361c90a02cc8397cc8f9b290e8ce91da732eb17e92f",
        "languages": "Swedish, Norwegian and Finnish",
        "file": "Harry Potter and the Philosopher's Stone (Scandinavia) (Sv,No,Fi)",
        "size": 587482560,
        "md5": "878b676c9904eecc91e103a7baf10e21",
        "sha1": "9cfdf80708341f09cb88fa741246a916bc5740a3",
        "crc32": "4cab2987",
        "moves": [(0x10000, 0), (0x1120C, None), (0x11440, 0), (0x19454, None), (0x19460, 0x04),
                  (0x26F90, None), (0x27010, 0x58), (0x52858, None), (0x52B2C, -0x08), (0x5D1DC, None),
                  (0x6308C, 0x0C), (0x6FDD0, 0x1C), (0x70AA8, None), (0x70AC0, 0x0C), (0x77A0C, None),
                  (0x77A34, 0x20)],
    },
    {
        "id": "SLES-03665", "boot": "SLES_036.65", "main": "NORDIC2.GAM",
        "main_sha256": "c1f8f8653ebc64efea5d340390137936b1f77882b10d259426a0b6b66fdaa09d",
        "languages": "English, Dutch and Danish",
        "file": "Harry Potter and the Philosopher's Stone (Europe) (En,Nl,Da)",
        "size": 595916832,
        "md5": "93894fc424d9ee135618bcbc29301530",
        "sha1": "94cd553effb7b57abcc12443e98746308b40646e",
        "crc32": "71940c8a",
        "moves": [(0x10000, 0), (0x1120C, None), (0x11440, 0), (0x19454, None), (0x19460, 0x04),
                  (0x52858, None), (0x52B2C, -0x5C), (0x5D1DC, None), (0x6308C, -0x48), (0x6FDD0, -0x38),
                  (0x70AA8, None), (0x70AC0, -0x48), (0x77A0C, None), (0x77A34, -0x34)],
    },
]
NAME = "Harry Potter and the Philosopher's Stone"        # on all the European ones


def moved(address, edition):
    """Where the main program of this disc has what the USA one has here."""
    offset = next((by for start, by in reversed(edition["moves"]) if address >= start), None)
    if offset is None:
        sys.exit(f"No known place for 0x{address:08X} on the {edition['id']} disc")
    return address + offset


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


def config(text, e, entry):
    """game.toml for a European disc"""
    def put(pattern, value):
        nonlocal text
        text, n = re.subn(pattern, lambda _: value, text, flags=re.M)
        if n != 1:
            sys.exit(f"game.toml has changed: {n} matches for {pattern}")

    # The addresses first: lists of sites, hooks, and one per code patch.
    move = lambda m: f"0x{moved(int(m[0], 16), e):08X}"
    sites = (r"^(?:mod_function_entry_funcs|\w+_sites|address) = "
             r"(?:\[[^\]]*\]|\"0x[0-9A-Fa-f]{8}\")")
    text = re.sub(sites, lambda m: re.sub(r"0x000[0-9A-Fa-f]{5}", move, m[0]), text, flags=re.M)

    put(r"^# HP1Recomp configuration for .*$", f"# HP1Recomp configuration for the European {e['id']} disc, written by select_disc.py.")
    put(r'^name = "Harry Potter.*$', f'name = "{NAME}"')
    put(r'^id = "SLUS-01415"$', f'id = "{e["id"]}"')
    put(r'^exe = .*$', f'exe = "disc/{e["boot"]}"')
    put(r'^disc = .*$', f'disc = "disc/{e["file"]}.cue"')
    put(r'^entry_pc = .*$', f'entry_pc = "0x{entry:08X}"')
    put(r'^secondary_exes = .*$', f'secondary_exes = ["disc/{e["main"]}"]')
    put(r'^bin_name = .*$', f'bin_name = "{e["file"]}.bin"')
    put(r'^cue_name = .*$', f'cue_name = "{e["file"]}.cue"')
    put(r'^boot_exe = .*$', f'boot_exe = "{e["boot"]}"')
    put(r'^known_sizes = .*$', f'known_sizes = [{e["size"]}]')
    for key in ("md5", "sha1", "crc32"):
        put(rf'^known_{key} = \[[^\]]*\]', f'known_{key} = ["{e[key]}"]')
    put(r'^seeds = .*$', 'seeds = "seeds/hp1-boot-disc.txt"')
    put(r'^window_title = .*$', f'window_title = "{NAME} YOL Edition"')
    put(r'^required_disc_fp = .*\n', "")
    return text


def moves_header(e):
    """hp1_disc_moves.h: the table of moves for the C sources"""
    lines = "".join(f"    (p) >= 0x{start:05X}u ? 0x{by & 0xFFFFFFFF:X}u : \\\n"
                    for start, by in reversed(e["moves"]) if by is not None)
    return (f"/* {e['id']}: how much further along things are than on the USA disc.\n"
            f" * Written by select_disc.py. */\n#define HP1_MOVE(p) ( \\\n{lines}    0u)\n")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    disc, work = Disc(sys.argv[1]), Path(sys.argv[2])
    edition = next((e for e in [USA, *EUROPE] if e["boot"] in disc.files), None)
    if not edition:
        sys.exit("This disc is not supported. You need the USA disc (SLUS-01415) or one of these from Europe:\n"
                 + "\n".join(f"  {e['id']}  {e['languages']}" for e in EUROPE))
    main_program = disc.file(edition["main"])
    if hashlib.sha256(main_program).hexdigest() != edition["main_sha256"]:
        sys.exit(f"{edition['main']} on this disc is not the original one.")

    (work / "disc").mkdir(exist_ok=True)
    (work / "disc" / edition["main"]).write_bytes(main_program)
    if edition is not USA:
        boot = disc.file(edition["boot"])
        path = work / "game.toml"
        path.write_text(config(path.read_text(), edition, struct.unpack_from("<I", boot, 16)[0]))
        seeds = [f"0x{a | 0x80000000:08X}" for a in boot_functions(boot)]
        (work / "seeds" / "hp1-boot-disc.txt").write_text(
            f"# Entry and call targets of {edition['boot']}, written by select_disc.py.\n"
            + "\n".join(seeds) + "\n")
        for source in (work / "src").glob("*.c"):        # stops at one that has no known place
            for address in re.findall(r"HP1_AT\((0x[0-9A-Fa-f]+)", source.read_text()):
                moved(int(address, 16) & 0x1FFFFFFF, edition)
        (work / "src" / "hp1_disc_moves.h").write_text(moves_header(edition))
        # The mods are listed for the USA disc and SLES-03662.
        for manifest in (work / "mods" / "preloaded").glob("**/manifest.toml"):
            manifest.write_text(manifest.read_text().replace('"SLES-03662"', f'"{edition["id"]}"'))
        (work / "disc.cmake").write_text(
            f'set(HP1_BOOT "{edition["boot"]}")\nset(HP1_MAIN "{edition["main"]}")\n'
            f'set(HP1_TITLE "{NAME}")\nset(HP1_EUROPE "{edition["id"]}")\n')
    print(edition["main"])


if __name__ == "__main__":
    main()
