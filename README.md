# Screamer Rally for Intel Macs

Play **Screamer Rally**, the 1997 racing game by Milestone, on **Intel Macs** with **macOS 12 or later**, using your own copy of the game.

This began as a fork of [ScreamerTrilogy](https://github.com/ronaldmannak/ScreamerTrilogy) by Ronald Mannak, which covers three games on Apple Silicon. This one is about a single game and a single processor: Screamer Rally on x86-64.

**No game files are included.** The app asks for your own CD or installed copy when you first open it.

## What the app does itself

Everything you see, and most of what you drive. It is a Mac app written in Objective-C++, C++ and Metal, with its own start, menus, instruments, results, courses and cars, at the full resolution of the display and up to 60 pictures per second.

- **A game core of its own** for arcade races against five opponents, the race against the clock and the free run: engine, tires, suspension, walls, collisions, damage, opponents, cameras, times, ghost, settings and best times. The formulas are those of 1997, translated function by function into new code and compared with the original call by call, so the cars handle as they always did. The original program is not even started for them.
- **New sounds** for this core. Each of the five cars has the engine of a real rally car, cut out of a recording cycle by cycle, and you hear your opponents come closer. There are new crashes, skids and grounds, too. The music stays the one on your CD.

- **Courses and cars** are read once from your game files, right after the import, and turned into scenes of the app. Walls and grounds have a finer grain, wheels are round, and the sheet metal is softer than in 1997.
- **New skies** behind all seven courses, by day and by night, painted to match the country they stand for.
- **Menus and instruments** in one plain look, set in [Manrope](https://github.com/sharanda/manrope), over the whole width of the screen and with the colored arrows of the original. Entries that lead nowhere on a Mac are gone: the CD player, the detail level, network games and serial cables.
- **Two players** on one Mac, each with instruments of their own.
- **Names, settings and best times** are kept as soon as they change.

The app speaks English and German. It follows the language of your Mac, and the **Language** menu changes it. **Conditions** shows a race by day (⌘1), at night (⌘2), in fog (⌘3) or as the game has it (⌘0). That only changes the look, not the handling.

## What the original still does

Championship and two players. Only when you choose one of them does the original program start, in an emulated computer, in the background and without a picture: it has no window, and none of its pictures ever appear on the screen. There it still does the driving, the opponents, the rules and the sounds. After each of its 33 steps per second it says where everything is, and the app draws that, smoothly in between. Back in the main menu it ends again.

These modes will move to the new core one after the other, until nothing of the old program is left.

## Get the app

There is no release yet. GitHub builds the app from this source and keeps it for 90 days:

1. Sign in to GitHub and open the latest successful run of [Screamer Rally for Intel Macs](../../actions/workflows/intel-rally.yml).
2. Download **Screamer-Rally-Intel** under Artifacts and unpack it.
3. Open the disk image and drag **Screamer Rally** to Applications.

The app is not notarized by Apple, so macOS blocks it at first. Open it once, then go to System Settings → Privacy & Security and click **Open Anyway**. In Terminal, this does the same:

```sh
xattr -dr com.apple.quarantine "/Applications/Screamer Rally.app"
```

## Import your game

On first launch, choose one of these:

- **Your CD as an image:** the folder that contains `srally.cue` and `srally.img`. The app reads the disc directly. The original installer is not needed.
- **An installed copy:** the folder of the installation, or another app that contains the game.

Only one edition is known, because the app depends on the exact version of the game. For the CD, `srally.img` must have this SHA-256 checksum:

```text
d27bc54aee4627087fb06b631a80f96460b0f42ea04e1831423a3b9b340488d1
```

Your files stay untouched. The imported copy, names, times and settings live in `~/Library/Application Support/Screamer Rally Metal/`.

## Status

Experimental. GitHub builds every version on an Intel Mac and tests it there without any game files: the app plays through its menus, drives a race of its own, and shows races by day, at night, in fog and with two players, all of them made up for the test, and nothing may be missing in a picture. That Mac only has a virtual graphics card, so a real one can still behave differently. The new core and the connection to the original are tested with the real game on Linux, from the start to the results.

Should a graphics driver crash on a Mac with two graphics cards, the next start uses the integrated one, until you install another version. The window title then shows its name.

## Build it yourself

You need a Mac with the Xcode command line tools, CMake, Ninja, pkg-config and Python 3.14 from [python.org](https://www.python.org/downloads/macos/). The script downloads and compiles everything else:

```sh
python3 NativeRenderer/Tools/Packaging/build_app.py --output build-rally
```

The output folder must not exist yet. Afterwards it contains `Screamer-Rally-Intel.dmg`. The first build compiles all libraries and takes about 20 minutes on GitHub's Intel Macs.

You can also build in your own fork: open **Actions → Screamer Rally for Intel Macs → Run workflow**.

More about the inner workings: [overview](NativeRenderer/README.md), [game core](NativeRenderer/Rally/README.md), [connection to the original](NativeRenderer/bridge/README.md), [import](NativeRenderer/Importer/README.md), [engine](NativeRenderer/Tools/Engine/README.md), [tests](NativeRenderer/NativePreview/Tests/README.md), [artwork](NativeRenderer/RallyArtwork/PROMPTS.md).

## Credits and license

- [Ronald Mannak](https://github.com/ronaldmannak/ScreamerTrilogy) created ScreamerTrilogy, the renderer and the connection to the original that this app grew from.
- [Rick Barber's ScreamerRally-Recomp](https://github.com/Rick-Barber/ScreamerRally-Recomp) documents the files, the memory and the workings of the game. Reading courses, cars and materials is based on it, and it was the map for the new game core.
- The people who recorded real rally cars and gave their recordings away freely, first of all Edvvc. [All sounds and their makers](NativeRenderer/Rally/Sounds/CREDITS.md).
- [DOSBox Staging](https://github.com/dosbox-staging/dosbox-staging) is the emulated computer in which the original runs.

The project's own source is licensed under **GPL-3.0-only**. The changes to DOSBox are GPL-2.0-or-later, and other parts keep their own licenses. See [LICENSE](LICENSE), [license scope](LICENSING.md) and [third-party notices](NativeRenderer/THIRD_PARTY_NOTICES.md).

Screamer Rally, its graphics, music and logo belong to their rights holders. This project is not affiliated with them.
