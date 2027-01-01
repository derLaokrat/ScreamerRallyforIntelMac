# The game core

Screamer Rally as a program of today: plain C++20 without a line for the Mac, without threads of its own, and without anything that emulates the computer of 1997. It is the whole game: all pages, the championship, arcade races, the race against the clock, the free run, two players, and replays.

Whoever uses it (`game.hpp`) hands in keys by their names, clicks by the number of the item on a page, and the time of the next picture. Back come the steps of the race until then, each a complete description of what there is to see, and the sound.

| Files | What they hold |
| --- | --- |
| `game` | the pages, the races and the times from the first page to the end |
| `menus`, `words` | what the pages say and where they lead, in English and German |
| `league` | the three championships: their courses, points and standings, and which races are at night or in fog |
| `race` | a race from the countdown to the finish, for one car or six and for one player or two: clocks, laps, sectors, records, the ghost |
| `car` | a car: its figures, its state, one step of its time |
| `engine`, `tyres`, `body`, `walls` | what moves a car: drive and gears; grip and drift; springs, jumps and rolling over; walls and damage |
| `contact` | cars that hit each other, somewhere in the middle of a step, and cars that stand in one another |
| `field` | who is where in a race, and how the opponents stay close to the player |
| `driver` | how far a car is on the course, and how the computer drives |
| `garage` | from the car as it was built to the car as it starts: setup, tires, gears |
| `course` | the road: what is under a wheel, where the road ends, which way it runs |
| `camera`, `scene` | the six views, and everything that is to be seen from them: cars and their parts, dust, splinters |
| `dust` | what the wheels throw up, by the ground below them: dust, tire smoke, powder snow, clods |
| `sound` | the mixer: the engines of all cars, tires, grounds, wind, crashes |
| `saved`, `drive` | names, settings and best times in the file of the original, and beside it the championships that are not over yet; the best drive on each course and over each distance, for the ghost |

## True to the original

The cars drive exactly as in 1997. The code is new: names instead of addresses, one file for each matter, no global state. But it makes the same sums in the same order, and it rounds where the original did: it calculates with the 80 bits of the old maths processor, which Intel Macs still have, and cuts a number to 32 bits when it is put away (`Real` in `math.hpp`).

This was compared with the program of 1997 itself. Every function got the same input as the original, 9.5 million times on six courses, and gave the same result to the last bit. Then whole races ran side by side on all seven courses, with the same keys: six cars, three laps, collisions and all. From the first seconds until long after the finish, every car was at the same place in every step, with the same speed, gear and revs. `NativePreview/Tests/Game.cpp` checks on every machine that it still calculates these numbers.

Three things differ on purpose, because they were mistakes of the original:

- A blow while a wheel was more than worn out made the old program read numbers that had nothing to do with springs. A car could be thrown away at millions of km/h. Now the spring just gives way.
- A blow against one side of the tail counted up to eight times as much as one against the other.
- **Arrows in the stadium.** The original shows none there: its list of bends belongs to another course, and the first one lies far outside of the hall. The list is made from the driving line instead (`notes_along` in `course.cpp`), by the rules that the lists of the other six courses follow.

Other oddities are part of how the game feels, so they are still there: springs that are pressed too far read into the next line of their table, the dirt in the stadium has a roughness that no other ground has, and on the few stretches in Sweden where the road does not say which way it goes, a car believes what the one before it was told.

The opponents drive a little better than in 1997. They take the same way at the same speed, but in the original their drivers knew only two things, flat out and hard on the brake, and changed between them up to forty times a minute, so that the cars hopped. Now each has one foot for two pedals, which needs its time from one to the other, and he keeps his distance instead of braking at the last moment (`driver.cpp`). The sums in the test are those of this program; the comparison with 1997 was made with the old drivers.

The opponents go by the kind of race, too. In an arcade race they drive their cars as they were built. In all others they prepare them for the course, look less far ahead and brake later. Between two players nobody holds back to let the other one catch up.

Day, night and fog only change the picture. A championship draws them for its races, and in the pause the player can choose for any race.

The championships are new. The original had four leagues with four to seven races, always in the order of the menu, and only for one evening. Now there are three, easy, medium and hard, the last one with every course that the library has. Each opens the next, all of them end in the stadium, and one that is not over yet waits for the player. Points are given as before.

The same keys always make the same race. A replay is therefore no recording of places: the race is driven once more, from the keys of every step.

The game runs in the steps of the original, 30 ms of its clock each. One step is always known in advance, and the pictures in between are blended, never guessed.

## Measures

Lengths are counted in steps of 2.5 mm, 400 to the meter. Seen along -z, x points to the left and y up. Angles are radians, 0 looks along -z, and they grow to the left. Speeds are km/h as the car feels them. The instruments show 1.513 times as much, as they always did.

## Data

Nothing of the game is in here. Courses, cars and the three levels of difficulty come from the player's own copy, by way of the library (`Importer/drive_files.py`), and the music from the player's CD. [The sounds](Sounds/CREDITS.md) are free recordings.

`Sounds/make_sounds.py` and `Sounds/cut_engines.py` make the sounds from their sources. After a change, `shasum -a 256 *.wav > SHA256SUMS.txt` in that folder renews the list that the app and the audit go by.

Rick Barber's [ScreamerRally-Recomp](https://github.com/Rick-Barber/ScreamerRally-Recomp) had found and named the functions and variables of the original. It was the map for this work.
