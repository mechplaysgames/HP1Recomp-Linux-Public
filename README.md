# Harry Potter and the Sorcerer's Stone YOL Edition

![The launcher: a candlelit vault with the Sorcerer's Stone](docs/launcher.jpg)

YOL is short for Year of Linux. This is a native Linux build of *Harry Potter and the Sorcerer's Stone*
(PS1, USA). From a European disc it makes *Harry Potter and the Philosopher's Stone YOL Edition*. The
game's own code was translated to C and compiled for x86-64 Linux, so there is no PS1 emulator to set up.
It is a Linux build of [l0rd92/HP1Recomp](https://github.com/l0rd92/HP1Recomp), which targets Windows.

Added in this version: widescreen, a steady frame rate, smooth motion at 60 or 120 pictures a second,
a right-stick camera, Xbox button prompts, sharper textures, quick saves, achievements, and a launcher
where you turn all of this on and off.

**You need your own disc** (`.cue` and `.bin`), one of the five [below](#the-discs). This repository
has no game code, artwork or disc data in it, only the changes and the scripts that build the game from
your disc. There is no ready-made download either, because the built game contains code translated from the disc.

This is a fan project. It is not made, approved or supported by Warner Bros., Electronic Arts,
Argonaut Games or Sony. The names belong to their owners.

## The discs

| Disc | Number | Languages |
|---|---|---|
| Harry Potter and the Sorcerer's Stone (USA) | SLUS-01415 | English, French, Spanish |
| Harry Potter and the Philosopher's Stone (Europe) | SLES-03662 | English, French, German |
| Harry Potter and the Philosopher's Stone (Europe) | SLES-03663 | Spanish, Italian, Portuguese |
| Harry Potter and the Philosopher's Stone (Scandinavia) | SLES-03664 | Swedish, Norwegian, Finnish |
| Harry Potter and the Philosopher's Stone (Europe) | SLES-03665 | English, Dutch, Danish |

The build recognises your disc, and you get the version that is on it, with its title and languages. The
game it makes needs that disc.

With more than one disc, build each into a play folder of its own; the build refuses to mix them. Saves,
quick saves and achievements don't carry over between the versions.

The European versions were made for 50 Hz televisions: they run a sixth slower and draw 25 pictures a second
instead of 30. **Speed of the USA version**, in the launcher under **Game**, runs them at 60 Hz.

It is off by default. With it on, the game was measured at 30 steps a second, as in the USA; the movies and
the music keep their own speed either way.

## Build

On Ubuntu 24.04, install what the build needs:

    sudo apt install git curl cmake ninja-build g++ python3 pkg-config libfreetype-dev \
      libgl-dev libegl-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
      libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev libdecor-0-dev libdrm-dev libgbm-dev \
      libpipewire-0.3-dev libpulse-dev libasound2-dev libdbus-1-dev libudev-dev libusb-1.0-0-dev

Other distributions have the same packages under other names; only Ubuntu 24.04 was tried. Then:

    git clone https://github.com/mechplaysgames/HP1Recomp-Linux-Public.git && cd HP1Recomp-Linux-Public
    tools/build-linux.sh "/path/to/your/game.cue"

This downloads the exact upstream version used here, applies the two patches in `tools/patches`,
translates the game's code from your disc, and puts everything in the play folder, `HP1Recomp-Linux/`.
To use another folder, name it after the disc. It took about 5 minutes on 4 cores. Running it again updates
that folder and keeps your saves and settings.

### New versions

When a new version is out, the launcher says so on its first page and under **Extras**, **Updates**, and
opens the page that tells what is new. Then run `git pull` and `tools/build-linux.sh` again as the first time.
To find out, the launcher asks GitHub for this project's list of versions when it opens, at most once an
hour, and sends nothing else. It needs `curl` for that. If you delete `recomp.cfg` from the play folder, it
never asks.

A copy that gets finished updates, from its `updates/ready` folder or from an archive named in `recomp.cfg`,
installs them there with one press and opens again. It can also install them by itself (off at first) and
change back to the version before. Saves and settings are never part of an update, and a new version that
doesn't start is changed back by `play.sh`. The first lines of `launcher/recomp-update.cpp` say how it works.

### Sharper textures

    python3 -m venv venv && venv/bin/pip install -r tools/requirements-textures.txt
    venv/bin/python tools/make-textures.py "/path/to/your/game.cue" HP1Recomp-Linux/hd-textures

This enlarges the 12,422 textures on your disc (12,413 to 12,425 on the European ones) with Real-ESRGAN and writes one
file per level (about 780 MB in total). It uses the processor and takes hours; add `--gpu` to use the
graphics card through Vulkan. You can stop it and start it again. `--levels T1L4M001` does one level (the
library). Without these files the game keeps its original textures.

It also makes `EA.hdm` (25 MB), the movie at the start, in about 2 minutes, and `MENUS.hdp` (51 MB), with the
pictures of the title, the menus, the story book, the loading screens and the legal notice, in about an hour on
2 cores. `--movies` makes only the first, `--pictures` only the second.

All but 12 to 24 of a European disc's textures are on the USA disc too. If you have the files for one version,
another's take minutes instead of hours (about 5 on 4 cores). Name the folder with the finished ones:

    venv/bin/python tools/make-textures.py "/path/to/other/game.cue" Other-Folder/hd-textures \
      --reuse HP1Recomp-Linux/hd-textures

## Play

1. Run `play.sh` in the `HP1Recomp-Linux` folder.
2. The launcher should say **Disc verified** at the bottom. If not, or if you moved your disc files,
   open **Extras**, choose **Game disc** and pick your `.cue` file.
3. Choose **Play**.

The launcher works with a controller, the keyboard or the mouse. Each of the eight improvements is
one of the candles floating in the hall, and it burns while the improvement is on. Everything you
change is kept, also when you close the launcher without playing.

F11 or Alt+Enter toggles fullscreen. Saves are in `saves/`.

| PS1 button | Keyboard |
|---|---|
| Move | Arrow keys |
| Cross / Square | X / Z |
| Triangle / Circle | A / S |
| L1 / R1 | Q / W |
| L2 / R2 | E / R |
| Start / Select | Enter / Right Shift |

Controllers work through SDL3. Change the buttons in the launcher under **Controls**, **Change buttons**.
With several connected, the one you use counts, also when you switch it on during the game.

| Extra | Controller | Keyboard |
|---|---|---|
| Quick save, anywhere | hold View, press X | F2 |
| Go back to the quick save | hold View, press Y | F4 |
| Achievements | hold View, press B | F3 |
| Save menu with 12 slots | View + RB | F7 |

## Settings

- **Widescreen (16:9)** is on by default. It shows more of the world on each side and does not
  stretch the picture. Turn it off in the launcher under **Picture**.
- **Steady Frame Rate** is on by default. The original console slowed from 30 to 20 fps in busy
  scenes. This gives the emulated processor twice the headroom, so those scenes hold 30 fps at the
  normal game speed. Turn it off under **Game**.
- **Speed of the USA version** (under **Game**, only in the European versions) runs the game at 60 Hz
  instead of 50, a fifth faster than the European original. It is off by default.
- **Pictures a second** (under **Picture**) is 30 by default, as on the original console (25 in the
  European version at 50 Hz). 60, 120 or
  **Match the screen** draw the scene again in between, with the camera, the characters, their
  animations and sparks partway to their next place. The game itself still runs its 30 steps a
  second (or 25), so speed, jumps and the clock don't change. The gauges, counters and black bars move
  along; the title and menus still change once a step, and movies keep their own rate. It needs the OpenGL renderer and a
  faster computer. When there is no time for all the pictures, every second, third or fourth refresh of
  the screen gets one, so they stay evenly spaced, and the game keeps its speed. **Match the screen**
  looks most even: 120 pictures can't be spread evenly over a 144 Hz
  screen, for example. While this is on, `frame-pacing.log` in the game's folder says every ten
  seconds how evenly the pictures came.
- **Right-Stick Camera** is on by default. Push the right stick left or right to turn the camera
  (further turns faster) and up or down to tilt it; the view levels out when you let go. L2 and R2
  still work. In the aiming view (Triangle) the right stick aims like the left one. Turn speed,
  invert and tilt options are under **Controls**. It needs a controller, because the keyboard has no
  sticks. Quidditch, cutscenes and the pause menu ignore it.
- **Xbox Button Prompts** is on by default. Messages, menus and lessons show A, B, X and Y in place
  of Cross, Circle, Square and Triangle, and LB, RB, LT and RT in place of L1, R1, L2 and R2, also
  where a message spells the name out. The F7 save menu shows them too. It needs the OpenGL renderer
  (the default) and doesn't need the sharper textures. The voices still name the PlayStation
  buttons. Turn it off under **Controls** for the original prompts. It only changes what is shown;
  the buttons themselves are set under **Change buttons**.
- **Attentive Puffskeins** (under **Game**) is off by default. The Puffskeins in the forest notice
  Harry from further away, 150% of the original distance unless you choose another, so they are
  easier to lead to the holes. They also sit down a little further from him.
- **Sleepwalking Troll Fix** is on by default and has no switch in the launcher. In the original, the
  sleepwalking troll can catch Harry without it counting, when he only just brushes him. Then he
  jumps on the spot for good, and only loading a save helps. Now the catch counts there too.
- **Quick Saves** is on by default. There is one quick save; the one before it is kept too, at the end
  of the F7 menu. A quick save is a copy of the running program's memory, so an update of the game's
  code can make it unusable. Save in the save books as well.
- **Achievements** is on by default: 36 for the story, key items, bosses, cards, beans and places, the
  last one for 100%. Those for later parts of the story stay hidden until you reach them. Only
  what you do while playing counts, not what a save already has; **Count earlier progress** under
  **Game** changes that. They are kept in `saves/achievements.cfg` and never leave the computer.
- **Notification Sounds** is on by default: a chime for a new achievement, for quick saves and for
  loads.
- **Sharper Textures** is on by default once you have made the texture files. Walls, floors,
  characters and objects in every level use versions with four times the detail, read from
  `hd-textures/` (one file per level), and so do the menus' and the story book's pictures. Letters and
  small pictures get smooth outlines also without these files. It needs the OpenGL renderer (the default). Turn it off under
  **Picture**.
- **Steadier 3D shapes** (PGXP, under **Extras**) is off by default. It stops walls and floors from
  wobbling and bending while the camera moves, by keeping the exact position of every corner that the
  original rounds to whole pixels. The game also decides from those positions which triangles face
  away, so tiny ones are no longer skipped by mistake and leave no holes in hair and faces. Seen
  working with the sharper textures at 4K on one NVIDIA card.
- **Depth test** is on by default. The original sorts whole surfaces, so a wall further away can show
  through a nearer floor or banister. Each pixel now keeps the nearest surface. It works with PGXP
  off and needs the OpenGL renderer. To turn it off, set `depth_test = false` in `game.toml`.
- **Resolution** defaults to 4K. Change it under **Picture**, with smooth edges, scan lines and full
  screen.
- **Skip this launcher** (under **Extras**) starts the game right away. `play.sh --launcher` brings the
  launcher back.
- **Classic launcher** (under **Extras**) opens the plain launcher this one is built on, for the settings
  that have no place here. Starting with `HP1_CLASSIC_LAUNCHER=1` does the same.

In widescreen, the loading pictures and the opening movie stay 4:3 because the original art has no more
picture at the sides. The clouds of the title and the menus go on to the edges, and the pitch behind the
list of Quidditch matches is stretched to them.

## Status

### European version

Tested with simulated input, on a computer without a graphics card. Nobody has played it through yet.

- Language choice, a new game and the story intro. The menus and messages were read in English and German;
  in French only the language choice was looked at.
- All 54 levels open, with and without the 60 Hz switch in turn. Each was played for a few seconds, quick
  saved and loaded.
- Saving into a book and loading it again.
- The troll, Fluffy and Quirrell's knights were beaten, up to the start of the last fight. That one, Devil's
  Snare, the mine cart, the broom race, the chess and Quidditch start and react, but were not won.
- Widescreen, right-stick camera, Xbox button prompts, smooth motion, sharper textures, quick saves and
  achievements. How even the smooth motion looks was not measured on a graphics card.

That was the disc with English, French and German (SLES-03662). The other three were checked more briefly:

- All nine language choices with their flags. A new game, saving and the start of the story in most of them.
  The texts were not proofread.
- All 54 levels open on each. Each was played for a few seconds, quick saved and loaded.
- Widescreen, sharper menu pictures and the 60 Hz switch, up to the first scene.

### USA version


Played on Linux by a person from a new game to the credits, with an Xbox-style controller on an NVIDIA
RTX 4090, in 16:9 at 4K with the sharper textures and steadier 3D shapes. The last part ran with
**Match the screen** on a 144 Hz screen and held an even 144 pictures a second nearly everywhere.

Tested with simulated input as well, on a computer without a graphics card:

- The whole story, from a new game to the credits, continuing from saved positions, without a crash
  or freeze.
- Every level file opens. Each playable one ran for at least 30 seconds of random input without a
  crash or freeze.
- Story intro, cutscenes, menus, dying and retrying, saving and loading, and Quidditch mode, which
  opens after the credits.
- Sharper textures: 48 of the 54 level files near their start, and 18 levels in play, including
  most of the bosses.
- Xbox button prompts, side by side with the originals: title, save, options and pause menus, spoken
  messages, a book, the Charms lesson, the thorn bushes and Fluffy's flute, at 720p and 4K, with and
  without the sharper textures. Not tested in French or Spanish.
- Quick saves, achievements and their sounds: with keys and with a simulated controller, on the
  OpenGL renderer. The achievements were checked against 83 saved positions from the start of the
  story to the last fight, and the last two in the real ending. An old save and a new game both
  start at 0 of 36. A missed catch in Quidditch goes on with the same match, so it doesn't count
  as a win. Not tried: the 100% ones in play.
- The launcher: every row with keys, the mouse and a simulated controller, changing buttons, windows
  from 4:3 to 32:9, settings kept after closing it and after playing, and the start of the game.
- Right-stick camera: every option, spell aiming, the pause menu, the story intro and the start of
  a Quidditch match.

Known issue: when the camera pushes through a wall or stair rail, or is right beside wall
panelling, a black area can show. The original game does this in 4:3 too.

With more than 30 pictures a second, the picture can stop for a moment while a level loads. The mine
carts at Gringotts were the slowest place on the RTX 4090, 32 to 36 pictures a second; they have been made
faster since, but not measured there again.

The very last scene is black, with only a laugh to hear. The disc has nothing more for it, so this is not
a fault. In 16:9 a small piece of wall shows at the left edge.

In cutscenes with a blur, the picture blurs all the way to the edges in 16:9, and floating dust
specks fade out. In the original a speck could smear into a thin white line across the picture
(`blur_blends_all` in `game.toml`).

Walls close to the camera no longer vanish at the top of the picture. The original reads heights
above the screen as very large numbers when it decides which walls face the camera, and the nearer
edge of the 16:9 view made that show (`signed-screen-y` in `game.toml`).

Not tested: finding everything (100%), the steadier motion on slower graphics cards, and other graphics
cards or controllers than the ones above.

## Report a problem

Open an issue and say what you did, where in the game you were, your distribution, graphics card and
controller, and whether it also happens with the mods turned off. A picture or your memory card file
(`saves/card1.mcd`) helps. Please don't attach the built program, the texture files, save states
(they hold a copy of the game's memory) or anything from the disc.

## Credits and license

- Recompilation project: l0rd92 (HP1Recomp)
- Framework: PSXRecomp, by Matthew Stanley and the RetroPortingToolKit contributors
- Sharper textures: made with Real-ESRGAN (x4plus model), by Xintao Wang and contributors
- Launcher: built on recomp-ui. Its hall was modelled and rendered for this project (`launcher/art`), with
  nothing from the game or the films. Fonts: IM Fell Double Pica by Igino Marini, EB Garamond by Georg
  Duffner and Octavio Pardo
- BIOS replacement: OpenBIOS, by the PCSX-Redux contributors
- Texture format: worked out by OverSurge in PS1-Argonaut-Reverse
- Original game: Argonaut Games, published by Electronic Arts

Required Notice: Copyright (c) 2026 l0rd92

HP1Recomp and PSXRecomp are licensed for **noncommercial use only** (PolyForm Noncommercial 1.0.0).
See `LICENSE` and `licenses/`. The build adds the notices of the libraries it uses.

The built `HP1Recomp` program contains code translated from the original game, and `hd-textures/` is
made from its artwork, so don't share either of them.
