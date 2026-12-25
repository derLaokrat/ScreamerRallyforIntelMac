# How it works

The app and the original are two separate programs.

```text
Screamer Rally (this app)            live_bridge.py                   DOSBox Staging
window, keys, Metal          <-->    reads one finished step    <-->  runs the original, unseen
menus, instruments, races            after the other                  driving, rules, sounds
        |                                   |
        '------------- library -------------'
                courses and cars, read once from the files of the game
```

**The library** (`Conditions`) holds all seven courses, five cars, effects and surroundings as scenes of the app. `library.py` makes it from the files of the game, once, after the import or while the first pages are up. A race therefore needs nothing of its course from the running game.

**The original** runs from a private copy of the game in the folder of the session. Its program file is made anew from the player's own (`bridge/game_program.py`): without the title, the demo, the CD player, the detail level, and without the drawing of the races. Between two steps it waits, and there the bridge reads where everything is.

**The bridge** (`bridge`) turns the numbers of the original into messages: which menu is open and what is chosen, or which race it is, where cameras and things are, and what the instruments say. There are thirty-three a second. The other way it takes the keys. When a race begins, it lets the emulated computer stand still until the app reports the race on its screen.

**The app** (`NativePreview`) is one Objective-C++ file with its parts (`Sources/NativePreview.mm`) and one file for the graphics card (`World.metal`), which is compiled at the start for the card that is there. It draws sixty pictures a second between the steps of the game (`Playback.hpp`). Pages of the menus, flights over a course, the turntable of the cars, races, the mirror and both halves of a game for two come from the same renderer.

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
| `NativePreview/Tests` | a made-up course and game, and all checks of the app ([README](NativePreview/Tests/README.md)) |
| `bridge` | the connection to the original ([README](bridge/README.md)) |
| `Conditions` | the library: courses, cars, materials |
| `Importer` | the player's own game ([README](Importer/README.md)) |
| `RallyArtwork` | skies, charts and grains ([where they come from](RallyArtwork/PROMPTS.md)) |
| `Tools/Engine` | the changes to DOSBox Staging ([README](Tools/Engine/README.md)) |
| `Tools/Packaging` | from the source to the disk image, and a trial of it on any Mac |

`python3 NativeRenderer/run_regressions.py` runs every test that needs neither a Mac nor a file of the game.
