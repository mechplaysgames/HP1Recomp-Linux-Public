# Changes

## v0.4.0

To update, run `git pull`, then `tools/build-linux.sh` again as the first time. Your saves, quick saves,
settings and achievements stay. If you changed lines in `game.toml`, change them again: the old file is
kept as `game.toml.old`. For the sharper pictures and the movie, run `make-textures.py` again as well.

- Three more European discs work: English, Dutch and Danish (SLES-03665), Spanish, Italian and Portuguese
  (SLES-03663), and Swedish, Norwegian and Finnish (SLES-03664)
- Sharper menus: letters, beans, cards, books and all other small pictures have smooth outlines instead of
  steps. This needs no texture files
- Sharper pictures: the title with its clouds, the save, options and play menus, the list of Quidditch
  matches with the house shields, the story book, the loading screens, the legal notice and the Game Over picture.
  They come in a new file, `hd-textures/MENUS.hdp`. To make it, run `make-textures.py` as before with
  `--pictures` at the end (about an hour on 2 cores)
- In 16:9 the clouds of the title and the menus and the list of Quidditch matches reach the edges of the screen
- With more than 30 pictures a second, the health bolt, the counters, the Quidditch gauges, the black bars,
  the ring in spell lessons and the round opening of a level move as smoothly as the rest
- Lighter on the graphics card: in 16:9 each extra picture takes 34 to 44% less drawing work and copies less
  than half as much, for smooth motion at high resolutions on more computers
- Less graphics memory for smooth motion, 190 to 300 MB at 4K. On a card that is too small for the chosen
  resolution, the resolution now steps down by itself until everything fits. Before, smooth motion was lost
  without a word, or the window stayed black
- The EA movie at the start is sharp and moves at 60 pictures a second. `make-textures.py` makes the file for it,
  `hd-textures/EA.hdm`, in about two minutes, or alone with `--movies`
- Lighter on the processor: waiting for the next picture is slept through, and the disc is only checked in
  full when it changed, so the game starts a little sooner
- Fix: with vibration on, the strong motor of the controller only ran some of the time. A quick save from an
  older version keeps the old behaviour until you load a normal save
- Fix: the sleepwalking troll could get stuck jumping in front of Harry, and only loading a save helped
- The launcher says when a new version is out, on its first page and under **Extras**, **Updates**. This
  begins with the version after this one

## v0.3.1

A new name: *Harry Potter and the Sorcerer's Stone YOL Edition*, and *Harry Potter and the Philosopher's
Stone YOL Edition* from the European disc. YOL is short for Year of Linux. The launcher, the window title and
the README have it; the game itself, its folders and this address stay as they were. If you have v0.3.0, there
is nothing else new.

## v0.3.0

To update, run `git pull`, then `tools/build-linux.sh` again as the first time. Your saves, quick saves,
settings and achievements stay. If you changed lines in `game.toml`, change them again: the old file is
kept as `game.toml.old`.

- The European disc works too: *Harry Potter and the Philosopher's Stone* in English, French and German
  (SLES-03662). The build recognises your disc and makes that version, with its own title. The USA version
  stays as it was
- Only in the European version: **Speed of the USA version**, in the launcher under **Game**, runs it at
  60 Hz instead of 50. Off by default
- `make-textures.py --reuse` takes sharper textures from files you already have, also from the other
  version's, so they take minutes instead of hours
- The launcher says which version a wrong disc is, and which one it needs
- With more than 30 pictures a second, the blinking continue button in dialogs no longer shows a moment too
  long or too short

## v0.2.0

To update, run `git pull`, then `tools/build-linux.sh` again as the first time. Your saves, quick saves,
settings and achievements stay. If you changed lines in `game.toml`, change them again: the old file is
kept as `game.toml.old`.

- Smooth motion: 60 or 120 pictures a second, or as many as the screen shows, while the game keeps
  its own speed. Off by default, in the launcher under **Picture**
- An optional setting that makes the forest's Puffskeins easier to lead, under **Game**
- A lower sound for achievements
- Steadier 3D shapes (PGXP) now work together with the sharper textures, and leave no holes in hair and
  faces. Still off by default, in the launcher under **Extras**
- Faster in places with many see-through pieces, such as the Invisibility Cloak, the floor at Gringotts,
  the Great Hall and Harry's reflection in the mirror
- Sharper textures no longer slow the game down where a surface shimmers, such as the Invisibility
  Cloak
- With several controllers connected, the one you use counts, also when you switch it on during the game
- Fixes: a black line between two pieces of sky with PGXP on, walls and floors that vanished for a moment
  when they touched the camera, and lighter patches beside Hagrid's face when he blinks (sharper
  textures, make them again to get it)

## v0.1.0

First public version. Added to HP1Recomp, on Linux:

- A launcher of its own: a candlelit vault with the Sorcerer's Stone, where each improvement you turn
  on lights a candle. It works with a controller, the keyboard or the mouse, and it remembers your
  settings, also when you close it without playing
- Widescreen (16:9) that shows more of the world instead of stretching it
- A steady 30 fps in scenes where the console slowed to 20
- Right-stick camera
- Xbox button prompts, with a setting for the originals
- Quick saves: one button to save anywhere, one to go back
- 36 achievements, with a page to see them and a pop-up when you earn one
- Sharper textures, made on your own computer from your own disc
- A depth test, so far walls no longer show through near floors
- Fixes: walls close to the camera vanishing at the top of the picture, and a thin white line and
  unblurred edges in blurred cutscenes

Everything but the launcher and the fixes can be turned off. There is nothing to download but the
source: the build makes the game from your own USA disc.
