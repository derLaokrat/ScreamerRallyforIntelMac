# How it works

The app is one program: a window with a renderer, and a game core that knows nothing of either. Only for the modes that the core does not know yet does a second program join in, the original.

```text
                     Screamer Rally (this app)
      window, keys, sound, Metal: menus, instruments, races
           |                                      |
   the game core (Rally)                   live_bridge.py                DOSBox Staging
   race against the clock,                 reads one finished    <-->    runs the original, unseen:
   free run, all pages                     step after the other          arcade, championship, two players
           |                                      |
           '--------------- library --------------'
              courses and cars, read once from the files of the game
```

**The game core** (`Rally`) is plain C++ without a line for the Mac. It takes the names of keys and the time, and gives back pictures (which things are where, what the instruments say, which page is open), sound and music. It calculates in the steps of the original, thirty milliseconds each, and is always one step ahead of the screen, so that every picture lies between two known ones. [More about it](Rally/README.md).

**The library** (`Conditions`) holds all seven courses, five cars, effects and surroundings as scenes of the app. `library.py` makes it from the files of the game, once, after the import or while the first pages are up. A race therefore needs nothing of its course from the running game. For the game core it also holds what driving needs: the ground with its materials, the walls, the line, the cameras beside the course, and the figures of the cars (`drive_files.py`).

**The original** starts when somebody chooses one of its modes, is led to its page by its keys, and ends as soon as it is back in its own main menu. It runs from a private copy of the game in the folder of the session. Its program file is made anew from the player's own (`bridge/game_program.py`): without the title, the demo, the CD player, the detail level, and without the drawing of the races. Between two steps it waits, and there the bridge reads where everything is.

**The bridge** (`bridge`) turns the numbers of the original into messages: which menu is open and what is chosen, or which race it is, where cameras and things are, and what the instruments say. There are thirty-three a second. The other way it takes the keys. When a race begins, it lets the emulated computer stand still until the app reports the race on its screen.

**The app** (`NativePreview`) is one Objective-C++ file with its parts (`Sources/NativePreview.mm`) and one file for the graphics card (`World.metal`), which is compiled at the start for the card that is there. It draws sixty pictures a second between the steps of the game (`Playback.hpp`). Pages of the menus, flights over a course, the turntable of the cars, races, the mirror and both halves of a game for two come from the same renderer, no matter which of the two games they belong to. `RallyGame.inc` is where the game core meets it, the sound card and the CD.

## What makes a picture

- The course, sorted by material, with a first pass for the depth alone. Walls and grounds get a grain of the same material that lies in the world in fixed sizes, so it stays where it is while the camera moves (`RallySurfaces.inc`).
- The land around the course, if there is one, which blends into the painted sky (`RallyCourse.inc`).
- Cars with round wheels and wheel wells, which reflect their surroundings (`RallyShape.hpp`, `RallyCars.inc`).
- Dust, shadows and marks, sorted by distance.
- Instruments and menus as letters and boxes at the full resolution of the display (`RaceHud.hpp`, `MenuHud.hpp`).

The view itself can have fewer pixels than the display when a card is short of time (`SceneScale.hpp`). It changes its size only at a cut, never while driving.

## Folders

| Folder | What is in it |
| --- | --- |
| `NativePreview/Sources` | the app |
| `Rally` | the game core ([README](Rally/README.md)) and its sounds ([where they come from](Rally/Sounds/CREDITS.md)) |
| `NativePreview/Tests` | a made-up course and game, and all checks of the app ([README](NativePreview/Tests/README.md)) |
| `bridge` | the connection to the original ([README](bridge/README.md)) |
| `Conditions` | the library: courses, cars, materials |
| `Importer` | the player's own game ([README](Importer/README.md)) |
| `RallyArtwork` | skies, charts and grains ([where they come from](RallyArtwork/PROMPTS.md)) |
| `Tools/Engine` | the changes to DOSBox Staging ([README](Tools/Engine/README.md)) |
| `Tools/Packaging` | from the source to the disk image, and a trial of it on any Mac |

`python3 NativeRenderer/run_regressions.py` runs every test that needs neither a Mac nor a file of the game.
