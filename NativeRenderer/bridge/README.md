# The connection to the original

The app needs it for the modes that the [game core](../Rally/README.md) does not know yet: arcade, championship and two players. `live_bridge.py` starts the original in its emulated computer, reads it after every step, and tells the app what to draw. The app starts it when somebody chooses such a mode, and ends it when the original is back in its main menu:

```sh
python3 live_bridge.py --engine /path/to/dosbox --content /path/to/Content \
  --data-dir /path/for/names/and/times --session-dir /path/for/notes --parent-pid 12345 [--channel /path/to/socket]
```

`Content` holds the files of the game (`game`) and, if there is one already, the library (`library`). Without a library for exactly these files the bridge has one made, next to names and times.

| File | What it does |
| --- | --- |
| `live_bridge.py` | begins and ends everything, holds a race until the app shows it |
| `engine.py` | a private copy of the game, the settings of the emulated computer, its process |
| `game_program.py` | the program file for this copy, made from the player's own; every change with its reason |
| `saved_game.py` | names, settings, best times and leagues: written as soon as they change |
| `live_api.py` | the engine's end of the line: memory, keys, standing still |
| `game_feed.py` | one finished step after another: a menu, a race or neither |
| `menu_state.py`, `race_result.py`, `race_hud.py` | menus, results and instruments in words and numbers |
| `game_scene.py` | cameras and things in the terms of the app |
| `german.py` | the pages in German |
| `channel.py`, `input_lease.py` | messages to the app, and its keys |

Nothing is ever recognized from a picture. All of it comes from the variables of the original, at addresses that were read in its code and compared with what it does. Only one version of the program is known, and any other is refused.

## Steps

A step of the game takes 30 ms. Then the original waits in a few instructions, always the same ones, and there the engine hands over all wanted pieces of its memory at once. So nothing in a message is half old and half new. Who called the wait tells a menu from a race.

While something loads, or the game is in its pause, no step is finished. A few words of the memory then tell the two apart.

## The beginning of a race

With the first step of a race the bridge lets the emulated computer stand still (`/api/v1/rally/hold`) and looks through its memory once: which cars there are, their parts, the effects. The message with this race says `held`. As soon as three pictures of it are finished, the app answers with the race's number in `painted`, and the clock goes on. The whole countdown can be seen. If no answer comes, the race starts by itself after 12 seconds.

When the clock of a race goes back, because it is started again or shown once more, that is a new race with a number of its own. A pause is not.

## Messages

Each is a JSON object after its length in four bytes, through a Unix socket on which the app listens. The same objects are also kept in `state.json` and `input.json` in the folder of the session, about once a second, for tools and for the moment before the socket is there.

To the app (`screamer-rally/1`):

| Field | |
| --- | --- |
| `epoch`, `seq` | one number for each run, and one for each message |
| `sample_monotonic_ns`, `published_monotonic_ns` | when the step was finished and when this was sent, on the clock that all three programs share |
| `running`, `error` | whether the original is there, or why not |
| `library` | the folder of the library, or `null` as long as the course is not ready |
| `track`, `night` | the course, also for the menus |
| `menu` | the page: `screen`, `title`, rows, choices, a table, facts, keys |
| `race` | `id`, `clock`, `light`, `camera`, `camera_mode`, `hidden`, `mirror` or `second` (the camera of the other half), `things` (cars with their parts, dust, shadows, marks), `animation_clock`, `huds` |
| `held` | the race waits for the app |

From the app (`screamer-rally-input/1`): `epoch`, `seq`, `focused`, `painted`, `language`, `pressed_keys` and `press_counts`. The counts make sure that a short tap is not lost. When the app falls silent for half a second, or its window is in the background, all keys go up.

## Tests

`python3 -B -m unittest discover -s NativeRenderer/bridge` uses made-up memories and engines. `Tools/Engine/check_engine.py` checks the other end.
