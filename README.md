# Screamer Rally for Intel Macs

Play **Screamer Rally**, the 1997 racing game by Milestone, on **Intel Macs** with **macOS 12 or later**, using your own copy of the game.

This is a fork of [ScreamerTrilogy](https://github.com/ronaldmannak/ScreamerTrilogy) by Ronald Mannak. The original project covers three games on Apple Silicon. This one is about a single game and a single processor: Screamer Rally on x86-64.

**No game files are included.** The app asks for your own CD or installed copy when you first open it.

## An old game, drawn anew

Metal draws the races at the full resolution of your display, in 16:9, with the whole track visible and 60 FPS as the target. The original game keeps running in the background and still decides everything about driving, opponents and timing, at its own pace of 33 steps per second. A clock between the two turns these steps into even motion.

The game starts at once. To change the language or to turn off the HD scenery, hold **⌥** while you open the app.

What is new:

- **HD scenery, interface and anti-aliasing:**
  - new landscapes behind all seven tracks, painted to match the country they stand for
  - walls and grounds with a finer grain: asphalt, gravel, grass, snow, masonry, rock and wood are lit by the sun, and it gets darker where a wall meets the ground
  - instruments, race messages, menus and results in one plain look, set in [Manrope](https://github.com/sharanda/manrope), over the whole width of the screen and with the colored arrows of the original
  - menus without the entries that lead nowhere on a Mac: the CD player, the detail level, network games and serial cables
  - a wreath for whoever is first, as in the original
  - instruments of their own for both halves of the split screen in a game for two, with the time between the two cars
  - cars with round wheels, wheel wells and softer sheet metal
  - smoother edges
- **Conditions**, a menu during a race: Day (⌘1), Night (⌘2) and Fog (⌘3). They only change the look, not the handling.
- **Instruments**, a menu that switches between the new display (⌘4) and the original one (⌘5).

The app speaks English and German, in the game's menus too. It follows the language of your Mac.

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

- **Your CD as an image:** the folder that contains `srally.cue` and `srally.img`. The app reads the disc directly and sets the game up for the emulated 3dfx card and sound card. The original installer is not needed.
- **An installed copy:** the installation folder, or a supported macOS download from GOG (`.app`, `.pkg` or `.dmg`).

Only known editions work, because the renderer depends on the exact game version. For the CD, `srally.img` must have this SHA-256 checksum:

```text
d27bc54aee4627087fb06b631a80f96460b0f42ea04e1831423a3b9b340488d1
```

Your files stay untouched. The imported copy, your saves and your settings live in `~/Library/Application Support/Screamer Rally Metal/`.

## What this fork changes

- **Engine for Intel:** DOSBox Staging with its fast Intel recompiler and the same frame synchronization the renderer relies on. See the [engine notes](NativeRenderer/Tools/Engine/README.md#intel-macs).
- **Less work, more reserve:** the original's own picture rests while Metal draws a race, the emulated processor sleeps between two steps, and the emulated 3dfx card draws faster when it is needed. See [Rally speed](NativeRenderer/Tools/Engine/README.md#rally-speed). Courses are loaded and prepared before their first picture, and a course that asks too much of the graphics card gets fewer pixels, while the instruments stay sharp.
- **Metal on Intel and AMD graphics:** textures and shaders that also work without an Apple GPU.
- **A new look:** the landscapes, walls, grounds, menus, instruments and car bodies described above. The artwork in this repository contains no pictures from the game, see the [artwork notes](NativeRenderer/RallyArtwork/PROMPTS.md).
- **Wide pictures without gaps:** walls right beside the camera reach the edge of the screen, where the original cuts them off.
- **Import straight from the CD image:** see the [importer notes](NativeRenderer/Importer/README.md).
- **One command from source to disk image**, also used by the GitHub workflow.

## Status

Experimental. GitHub builds every version on an Intel Mac and tests it there without any game files: the renderer draws a made-up race in a window, by day, at night, in fog and in split screen, followed by the menus and the results, and the pictures of the emulated 3dfx card are compared pixel by pixel. That Mac only has a virtual graphics card, so a real one can still behave differently.

Real races have been run with the Intel engine and the app's background services on Linux, at all of the 33 steps per second. The engine takes about a third of a processor core, and the services an eighth.

The first version crashed with AMD graphics as soon as the game showed its first picture. That is fixed. Should a graphics driver crash again on a Mac with two graphics cards, the next start uses the integrated one, until you install another version. The window title then shows its name.

## Build it yourself

You need a Mac with the Xcode command line tools, CMake, Ninja, pkg-config and Python 3.14 from [python.org](https://www.python.org/downloads/macos/). The script downloads and compiles everything else:

```sh
python3 NativeRenderer/Tools/Packaging/build_intel_rally.py --output build-intel-rally
```

The output folder must not exist yet. Afterwards it contains `Screamer-Rally-Intel.dmg`. The first build compiles all libraries and takes about 20 minutes on GitHub's Intel Macs.

You can also build in your own fork: open **Actions → Screamer Rally for Intel Macs → Run workflow**.

## The rest of the repository

The code for Screamer, Screamer 2 and Apple Silicon is still here so that updates from the original project can be merged. This fork does not build it. For those games, use [ScreamerTrilogy](https://github.com/ronaldmannak/ScreamerTrilogy).

More about the inner workings: [renderer](NativeRenderer/README.md), [live connection to the game](NativeRenderer/bridge/README.md), [packaging](NativeRenderer/Tools/Packaging/README.md).

## Credits and license

- [Ronald Mannak](https://github.com/ronaldmannak/ScreamerTrilogy) created the renderer, the launcher and nearly everything else this fork builds on.
- [Rick Barber's ScreamerRally-Recomp](https://github.com/Rick-Barber/ScreamerRally-Recomp) is the basis of the scene extraction and material work.
- [AkitaOnRails/rea-screamer-trilogy](https://github.com/akitaonrails/rea-screamer-trilogy) contributed the enhancement recipes.
- [DOSBox Staging](https://github.com/dosbox-staging/dosbox-staging) runs the original game.

The project's own source is licensed under **GPL-3.0-only**. The DOSBox changes are GPL-2.0-or-later, and other parts keep their own licenses. See [LICENSE](LICENSE), [license scope](LICENSING.md) and [third-party notices](NativeRenderer/THIRD_PARTY_NOTICES.md).

Screamer Rally, its graphics, music and logo belong to their rights holders. This project is not affiliated with them.
