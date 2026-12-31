# Checking the app

None of these checks needs a file of the game. `authored.py` makes an oval course and five cars: checkered walls, a road, fences, trees, glass and boxes on wheels. It writes them the way the library does. On this course the game plays itself, with keys that press themselves and the computer at the wheel.

| Check | Needs | What it does |
| --- | --- | --- |
| `check_units.py` | a C++ compiler | shapes of the cars, shade on the ground, what lies on what, the hall, size of the view, measuring of pictures |
| `check_game.py` | a C++ compiler | plays the [game core](../../Rally/README.md): a name, a race, a pause with other weather, dust, arrows before the bends, a record, the ghost, the sounds, the mouse, the volume, a race against five others and its replay, a whole championship over two days, two players, and all of it still there the next day |
| `check_spare_graphics.py` | a Mac | after a crash inside a graphics driver the next start takes the integrated card, after any other crash it does not |
| `check_pictures.py --output NEW_FOLDER` | a Mac with Metal | lets the whole app play: every page, every kind of race, by day, at night and in fog, results, replays, the mouse, and last a race in a window |

`check_pictures.py` builds the app strictly: `StrictMetal.mm` stops it as soon as a Metal encoder is given nothing where it expects something, which some drivers forgive and others do not. `--app` takes a finished app instead, `--quick` draws only a few pictures. Each case names the keys and the page that has to be there at the end. Everything that belongs to the picture has to be loaded, and the graphics card must not report an error. In the window, a race has to be on the screen before its clock may start. At the end the strict app gets a small private pack, with other letters and with pictures painted anew, and has to use both.

On GitHub, `print_pictures.py` adds small versions of all pictures to the log.

One picture by hand, with a library of its own or that of a real game:

```sh
python3 -c "import authored, pathlib; authored.library(pathlib.Path('/tmp/library'))"
"/Applications/Screamer Rally.app/Contents/MacOS/Screamer Rally" --play /tmp/library --keys "autopilot a b c enter enter enter enter enter enter . . . . . . . . ." --offscreen /tmp/picture.png --width 1920 --height 1080 --frames 60
```

`SCREAMER_SUPPORT_DIRECTORY` names another folder for names and times, so that the own ones stay as they are.

A real run can be measured with `--report FILE`: pictures per second, how late they were, and the time that the graphics card took. The app writes the same numbers into `~/Library/Application Support/Screamer Rally Metal/Notes`.
