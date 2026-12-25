# The emulated computer

The original runs in [DOSBox Staging 0.83.1](https://github.com/dosbox-staging/dosbox-staging/tree/v0.83.1). `rally.patch` adds the connection to the app: one new file, `rally.cpp`, and a few lines where the recompiler, the main loop and the web server of DOSBox have to call it. `build_engine.py` pins the archive of the source and the patch by their checksums.

```sh
python3 NativeRenderer/Tools/Engine/build_engine.py --output /path/to/a/new/folder
```

builds it for Intel Macs with macOS 12 or later. As in the releases of DOSBox Staging, the libraries come from the commit of vcpkg that the source pins, and become part of the program. It needs Xcode's command line tools, CMake, Ninja and pkg-config.

## What the patch does

Between two steps, the game waits for its clock in a few instructions, always the same ones. The recompiler calls `RallyObserve()` right before the comparison in this wait. There

- **a reader gets the memory of a finished step** (`/api/v1/rally/read`): several places at one moment, with the time at which they were read, on the clock of the app. A reader that names the step it knows already gets the next one, so it misses none and sees none twice. When the game stands still by itself, as in its pause, the same step comes again after 45 ms.
- **the emulated computer can stand still** (`/api/v1/rally/hold`): no time passes in it, not even for its interrupts, until the app lets it go on or the given time is up. Nothing is made up for afterwards.
- **the rest of the waiting is skipped**, as for a `HLT` instruction. The interrupt that counts still comes when it always did, so the game cannot tell. A race takes about a third of a processor core instead of nine tenths.

`/api/v1/rally/keys` presses keys and lets go of them. If nobody says so again within 600 ms, they come up by themselves.

The connection only listens on this computer (`webserver_bind_address`), and writes nothing into the memory of the game.

## Checking it

`check_engine.py --engine /path/to/dosbox` runs a tiny DOS program of our own (`check_engine.asm.txt`) that waits like the game. It publishes a pair of numbers that only agree during the wait, so a reading from any other moment is recognized. It also checks that every step arrives once, that nothing changes while the computer stands still, and that it then goes on at its usual pace. On a Mac, all of this runs a second time as if the computer had slept for hours, because only one of the Mac's clocks stops during sleep, and the app reads that one.

## License

GPL-2.0-or-later, like DOSBox Staging: `LICENSE-DOSBOX`.
