# Attribution

Reading courses, cars and materials is based on the reverse engineering and source of [Rick-Barber/ScreamerRally-Recomp](https://github.com/Rick-Barber/ScreamerRally-Recomp), distributed under GPL-3.0. Relevant sources there:

- `docs/re/native/world.md`, `extract.md`, `dynamics.md` and the conventions for cameras and materials
- `crates/sr-runtime/src/native/{world,extract,transforms,textures,frame}.rs`

The game core in `Rally` is new code. What it calculates follows the original program, whose functions and variables that project had found and named.

The sounds in `Rally/Sounds` are free recordings by others, under CC BY-SA 3.0, CC BY 4.0, CC0 and the GPL. `CREDITS.md` there names each with its maker, its license and what was changed. A built app has that list and the sounds in `Resources/Sounds`.

The app began as a fork of [ronaldmannak/ScreamerTrilogy](https://github.com/ronaldmannak/ScreamerTrilogy), GPL-3.0-only, which itself builds on the work above. A copy of the license is in `LICENSE`.

A built app also contains Python 3.14, which reads the player's copy of the game. Its license is in `Resources/Python`.

Instruments and menus are set in Manrope 4.505, copyright 2019 The Manrope Project Authors (https://github.com/googlefonts/manrope), under the SIL Open Font License 1.1. The font and its license are in `NativePreview/Fonts` and in the app's `Resources/Fonts`.

Screamer Rally, its program and its artwork belong to their rights holders. They are supplied by the player and are not part of this project.
