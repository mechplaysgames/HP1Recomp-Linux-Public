# Changes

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
