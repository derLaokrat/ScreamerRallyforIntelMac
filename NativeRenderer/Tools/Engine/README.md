# ARM64 live engine

This directory retains the local bridge patches against official DOSBox Staging 0.83.1, plus three upstream CMake/system-library fixes. The unified patch observes original Rally HUD writes and exposes bounded original texture reads. It also supplies an explicitly installed S1 graphics replacement with a short renderer-ready lease.

The bridge is disabled unless `SCREAMER_METAL_BRIDGE=1`. The launcher binds the HTTP API to loopback. The extension provides cached original framebuffer pixels, normal guest keyboard transitions with a 600 ms release watchdog, and bounded atomic memory reads at a validated guest wait helper. The read endpoint never writes guest memory. `launch_engine.py` separately makes the documented guarded three-tick change to a private Rally executable.

### Camera synchronization

`frame-sync.patch` adds a read-only observer to the normal interpreter and ARM64 dynamic recompiler. An opted-in read captures the CPU state, stack and requested memory together immediately before the original tick comparison at helper offset +6. The game reaches this instruction even when drawing has already consumed the entire frame period. The observer checks the flat address space, relocated counter and helper bytes. For translated blocks it adds the instruction offset to the reported EIP only. Guest instructions, cycle accounting and timers stay intact. Screamer and Screamer 2 keep their two-tick waits and Rally keeps its configured three ticks.

Only one HTTP worker per emulator can have a capture pending. It waits up to 65 ms. The emulation thread uses a nonblocking lock to service a matching request and never waits for the client. A timeout or busy slot returns HTTP 409 without a sample. Unconditional boot reads and older clients keep the original immediate path. Rebuild the engine along with the Python adapters to enable synchronized reads.

### Rally speed

`rally-speed.patch` lowers the cost of the emulated 3dfx card, which draws in software and largely on the same thread as the game. Every change keeps the pictures the app uses identical:

- The eight drawing modes Rally races are made of get their own copy of the pixel code, with the mode as a compile-time constant. The code itself is unchanged, and other modes keep using the generic one.
- The published frame is converted in vectorizable loops and reuses its memory.
- While the app draws a race itself, the engine leaves out the scenery that nobody sees. The HUD and the rear-view mirror are still drawn: Rally uses no depth buffer, paints both over the finished scenery and never reads the picture back. The bridge renews this permission with every frame it fetches (`scenery=hidden&mirror=left,top,right,bottom`). It ends with the first ordinary request or after 250 ms, and each buffer still gets a complete picture twice a second. Menus, pause, demonstrations, split screen and the original view therefore always show the complete original picture.

On a two-core x86-64 test machine the start of a China race went from about 11 to 32 game updates per second, which is Rally's own limit of 33 Hz apart from timer jitter.

`rally-pace.patch` makes the steps of the game come on time, and lets the computer rest between them:

- Between two steps Rally reads its tick counter over and over. The rest of such a slice of emulated time is skipped, as for a `HLT` instruction. The interrupt that counts still comes when it always did, so the game cannot tell.
- A synchronized read can name the step the app has already (`after`). It then waits for the next one, instead of returning the same step again or missing one. After 45 ms it answers with what there is, because a paused race stands still.
- Pictures are converted only while somebody asks for them, all requests share one connection without Nagle's delay, and on macOS the thread of the game runs at the priority of an app in use.

On the same machine a race now takes a third of a processor core instead of nine tenths. Of 1000 steps none came more than 9 ms late; before, one in fourteen was at least 15 ms late.

`check_rally_card.py --engine /path/to/dosbox` compares the special pixel code of a finished engine with the generic one, pixel by pixel, and checks when the scenery is left out. It plays random triangles on the emulated card with an authored DOS program and needs no game files.

Build dependencies on Apple Silicon: Xcode command line tools, CMake, Ninja, pkgconf, SDL2/SDL3, SDL2_image, asio, opusfile, iir1, speexdsp, mt32emu, fluid-synth, libslirp and framework Python 3.14 for application packaging. The tested Homebrew SDL2 is SDL2-compat, which dynamically loads SDL3. Required dependencies are build inputs; the packaged app loads private ARM64 copies.

```sh
python3 NativeRenderer/Tools/Engine/build_engine.py \
  --output /path/to/fresh-engine-build
```

### Intel Macs

`SCREAMER_ARCH=x86_64` builds the engine for Intel Macs with macOS 12 or later, on any Mac. It follows the official DOSBox Staging releases: the libraries come from their pinned vcpkg commit and are linked statically, so Homebrew libraries are not needed. `frame-sync-intel.patch` adds the same read-only observer to DOSBox's Intel recompiler, which would otherwise never answer a synchronized read. Forcing the portable recompiler (`OPT_FORCE_DYNREC`) also answers them, but its floating-point code was more than ten times slower in our x86-64 comparison.

`check_frame_sync.py --engine /path/to/dosbox` verifies the synchronized reads of a finished engine with a tiny authored DOS program. It needs no game files. The engine has to stamp its pictures and readings with the clock that the app reads, which stands still while a Mac sleeps (`shared-clock.patch`). With `steady_clock`, the HD view would stay away after the first sleep until the computer was restarted. On a Mac, the check therefore runs a second time with that clock three hours ahead.

`--archive /path/to/dosbox-v0.83.1.tar.gz` avoids downloading an already available archive. `--prepare-only` verifies and patches source without configuring or compiling. The archive and every patch have mandatory SHA-256 guards. The order in `PATCH_HASHES` in `build_engine.py` is the application order. S1 graphics callbacks remain inactive until the game-specific runtime validates the owned executable and loaded mappings.

Source: [official v0.83.1](https://github.com/dosbox-staging/dosbox-staging/tree/v0.83.1). Upstream fixes: [system libraries](https://github.com/dosbox-staging/dosbox-staging/commit/e97e927c198960c809d18fae53280554ed0c975f), [zlib discovery](https://github.com/dosbox-staging/dosbox-staging/commit/d12e88ced5ae5b94c48bde4c2809b53da6f6ecae), [zlib linkage](https://github.com/dosbox-staging/dosbox-staging/commit/482477a6f48ba30520920c0a09732371ba1cd772).

The engine and local engine changes use GPL-2.0-or-later; `LICENSE-DOSBOX` is retained. No game binary, RAM capture or compiled dependency is included here.

The conventional-framebuffer patch accepts the original S1 framebuffer in validated ordinary conventional RAM, with flat DS/ES, paging off and A20 enabled. It retains range, ROM/code and write-handler guards. Passive tests verified these conditions; actual main-race HUD capture and native activation remain pending validation.
