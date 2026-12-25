# The game core

Screamer Rally as a program of today: plain C++20 without a line for the Mac, without threads of its own, and without anything that emulates the computer of 1997. It is the whole game: all pages, the championship, arcade races, the race against the clock, the free run, two players, and replays.

Whoever uses it (`game.hpp`) hands in keys by their names, clicks by the number of the item on a page, and the time of the next picture. Back come the steps of the race until then, each a complete description of what there is to see, and the sound.

| Files | What they hold |
| --- | --- |
| `game` | the pages, the races and the times from the first page to the end |
| `menus`, `words` | what the pages say and where they lead, in English and German |
| `league` | the championship: its races, points and standings, and who drives at night or in fog |
| `race` | a race from the countdown to the finish, for one car or six and for one player or two: clocks, laps, sectors, records, the ghost |
| `car` | a car: its figures, its state, one step of its time |
| `engine`, `tyres`, `body`, `walls` | what moves a car: drive and gears; grip and drift; springs, jumps and rolling over; walls and damage |
| `contact` | cars that hit each other, somewhere in the middle of a step, and cars that stand in one another |
| `field` | who is where in a race, and how the opponents stay close to the player |
| `driver` | how far a car is on the course, and how the computer drives |
| `garage` | from the car as it was built to the car as it starts: setup, tires, gears |
| `course` | the road: what is under a wheel, where the road ends, which way it runs |
| `camera`, `scene` | the six views, and everything that is to be seen from them: cars and their parts, shadows, dust, sparks |
| `sound` | the mixer: the engines of all cars, tires, grounds, wind, crashes |
| `saved`, `drive` | names, settings and best times in the file of the original; the best drive on each course, for the ghost |

## True to the original

The formulas are those of 1997, function by function. The code is new: names instead of addresses, one file for each matter, no global state. Each function was compared with the original. Both calculated the same moments of real races on all seven courses, with and without damage, up to 36,000 times each. For engine, steering, walls, the order of the field and the pace of the opponents there was no difference. In the rest up to two results in a hundred differ by a rounding, mostly by a single step of 2.5 mm. Collisions happen at the same moment and send the cars the same way, to the millimeter.

Some oddities are part of how the game feels, so they are kept on purpose: springs that are pressed too far read into the next line of their table, and the dirt in the stadium has a roughness that no other ground has.

The same keys always make the same race. A replay is therefore no recording of places: the race is driven once more, from the keys of every step.

The game runs in the steps of the original, 30 ms of its clock each. One step is always known in advance, and the pictures in between are blended, never guessed.

## Measures

Lengths are counted in steps of 2.5 mm, 400 to the meter. Seen along -z, x points to the left and y up. Angles are radians, 0 looks along -z, and they grow to the left. Speeds are km/h as the car feels them. The instruments show 1.513 times as much, as they always did.

## Data

Nothing of the game is in here. Courses, cars and the three levels of difficulty come from the player's own copy, by way of the library (`Importer/drive_files.py`), and the music from the player's CD. [The sounds](Sounds/CREDITS.md) are free recordings.

`Sounds/make_sounds.py` and `Sounds/cut_engines.py` make the sounds from their sources. After a change, `shasum -a 256 *.wav > SHA256SUMS.txt` in that folder renews the list that the app and the audit go by.

Rick Barber's [ScreamerRally-Recomp](https://github.com/Rick-Barber/ScreamerRally-Recomp) had found and named the functions and variables of the original. It was the map for this work.
