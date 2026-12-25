# Checking the app

None of these checks needs a file of the game. `authored.py` makes a course, five cars and a race of its own: checkered walls, a road, fences, water and boxes on wheels. It writes them the way the library does, and it can play the part of the bridge, with all pages of the menus, races by day and night, the mirror, two players, a pause and results.

| Check | Needs | What it does |
| --- | --- | --- |
| `check_units.py` | a C++ compiler | shapes of the cars, shade on the ground, playback between two steps, size of the view, measuring of pictures |
| `check_game.py` | a C++ compiler | plays the [game core](../../Rally/README.md) on a made-up oval, with the computer's driver at the keys: a name, a race, a pause, a record, the ghost, the sounds, a race against five others, and all of it still there the next day |
| `check_channel.py` | a Mac | sends messages of every size through the socket, in both directions, and measures how long they take |
| `check_spare_graphics.py` | a Mac | after a crash inside a graphics driver the next start takes the integrated card, after any other crash it does not |
| `check_pictures.py --output NEW_FOLDER` | a Mac with Metal | draws every page and every kind of race with the real renderer, plays the game itself by its keys, then shows all of it in a window |

`check_pictures.py` builds the app strictly: `StrictMetal.mm` stops it as soon as a Metal encoder is given nothing where it expects something, which some drivers forgive and others do not. `--app` takes a finished app instead, `--quick` draws only a few pictures. Everything that belongs to a picture has to be loaded, no message may be misunderstood, and the graphics card must not report an error. In the window, every race has to be on the screen before its clock may start.

On GitHub, `print_pictures.py` adds small versions of all pictures to the log.

One picture by hand:

```sh
python3 authored.py --library /tmp/library --moment race-day --state /tmp/state.json
"/Applications/Screamer Rally.app/Contents/MacOS/Screamer Rally" --live /tmp/state.json --offscreen /tmp/picture.png --width 1920 --height 1080
```

A real run can be measured with `--report FILE`: pictures per second, how late they were, and the time that the graphics card took. The app writes the same numbers into the folder of every session, `~/Library/Application Support/Screamer Rally Metal/Sessions`.
