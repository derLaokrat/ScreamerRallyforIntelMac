# How it works

The app is one program: a window with a renderer, and a game core that knows nothing of either.

```text
      window, keys, mouse, sound, Metal: menus, instruments, races      (NativePreview)
           |  what is pressed, and when the next picture will be seen
           |                          what there is to see and to hear  |
      the game: pages, races, championship, records                     (Rally)
           |
      library: courses and cars, read once from the player's own copy   (Importer)
```

**The game core** (`Rally`) is plain C++ without a line for the Mac. It takes the names of keys and the time, and gives back pictures (which things are where, what the instruments say, which page is open), sound and music. It calculates in the steps of the original, thirty milliseconds each, and is always one step ahead of the screen, so that every picture lies between two known ones. [More about it](Rally/README.md).

**The library** holds all seven courses, five cars, effects and surroundings as scenes of the app. `Importer/library.py` makes it from the files of the game, once, while the first page is up. For the game core it also holds what driving needs: the ground with its materials, the walls, the line, the cameras beside the course, and the figures of the cars (`drive_files.py`).

**The app** (`NativePreview`) is one Objective-C++ file with its parts (`Sources/NativePreview.mm`) and one file for the graphics card (`World.metal`), which is compiled at the start for the card that is there. It draws sixty pictures a second between the steps of the game. Pages of the menus, flights over a course, the turntable of the cars, races, the mirror and both halves of a race for two come from the same renderer. `RallyGame.inc` is where the game core meets it, the sound card and the CD.

## What makes a picture

- The course, sorted by material, with a first pass for the depth alone. Walls and grounds get a grain of the same material that lies in the world in fixed sizes, so it stays where it is while the camera moves (`RallySurfaces.inc`). Things that lie on each other in one plane have an order, so they never flicker (`RallyLayers.hpp`).
- The land around the course, if there is one, which blends into the painted sky (`RallyCourse.inc`).
- Land made of matters, on a guest course that brings it: every corner says how much meadow, wood, scree, rock and snow lies there and how much light comes there, and a noise of the world decides where one ends and the next begins (`RallyTerrain.inc`). It comes in patches, and only those in sight are drawn. A road can end in such land with bays and crumbs instead of a line, and by day one sees the air in front of what is far away.
- Plants with a shape of their own, on a course from another game that brings some. Close by each is a model, farther away a picture of it from the side it is seen from, and trees darken the ground below them (`RallyPlants.hpp`). They are drawn from the closest ones on, before the course gets its grain, so that no pixel is painted for nothing.
- Cars with round wheels, wheel wells and straight sides, which reflect their surroundings (`RallyShape.hpp`, `RallyCars.inc`). Every tire stands on the road below it, and wheels blur as they turn. The shade below a car belongs to the ground.
- The hall around the stadium: rows of seats with people in them, a roof with its girders and lamps, walls and screens, built from a few measures (`RallyHall.hpp`).
- Dust, smoke, snow and clods behind the wheels. The game core says where each begins, and from that follows where it is at any moment (`Rally/dust.hpp`). Clouds change while they fly, and thin out where they touch something (`RallyDust.hpp`).
- Rain: a sky of its own, less light, drops that become longer the faster the car is, and a road that mirrors the clouds at a flat angle and has puddles in its hollows (`RallyView.inc`, `World.metal`). The land keeps its colors. Every ground loses the same share of the grip that it has when it is dry (`Rally/tyres.cpp`).
- Instruments and menus as letters and boxes at the full resolution of the display (`RaceHud.hpp`, `MenuHud.hpp`).

Depth is stored the other way round, 1 close by and 0 where nothing ends. So a number says as much far away as in front of the hood, and nothing has to be cut off in the distance.

The camera behind a car hangs on an arm. Where the ground beside the road is higher than the camera, the arm swings it softly to where the car came from, because there is always room, and lifts it or brings it closer only where that is not enough (`RallyArm.hpp`).

The view itself can have fewer pixels than the display when a card is short of time (`SceneScale.hpp`). It changes its size only at a cut, never while driving.

## Folders

| Folder | What is in it |
| --- | --- |
| `NativePreview/Sources` | the app |
| `Rally` | the game core ([README](Rally/README.md)) and its sounds ([where they come from](Rally/Sounds/CREDITS.md)) |
| `NativePreview/Tests` | a made-up course, and all checks of the app ([README](NativePreview/Tests/README.md)) |
| `Importer` | the player's own game, and the library that is made of it ([README](Importer/README.md)) |
| `RallyArtwork` | skies, the hall, dust, charts and grains ([where they come from](RallyArtwork/PROMPTS.md)) |
| `Tools/Packaging` | from the source to the disk image, and a trial of it on any Mac |

`python3 NativeRenderer/run_regressions.py` runs every test that needs neither a Mac nor a file of the game.
