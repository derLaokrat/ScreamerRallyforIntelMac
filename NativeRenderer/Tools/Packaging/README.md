# Private macOS runtime packaging

For game-free distribution builds use the [public signing and notarization workflow](../../../docs/PUBLISHING.md#signing-and-notarizing-on-a-mac). The runtime helper below handles only one part of the signing process.

## Self-contained personal copies

`build_personal.py` creates a separate private app from a local, unstapled
`build_public.py` candidate and a completed game import. Classic and Upgraded
read the same game and disc files inside the app. Saves and settings stay on
each Mac in Application Support. Keep these copies out of releases and source
control because they contain the original games.

Run from the repository root, with `$build` pointing to the original candidate
directory. Use a fresh destination inside the ignored build tree.

```sh
python3 NativeRenderer/Tools/Packaging/build_personal.py \
  --build "$build" --game screamer \
  --content "$HOME/Library/Application Support/Screamer Metal/Content" \
  --output NativeRenderer/build-personal/apps --version 0.6.7 --build-number 24 \
  --icon "$icon" --developer-id
```

For `screamer2` and `screamerrally`, use the corresponding `Screamer 2 Metal`
and `Screamer Rally Metal` support folders. The local `.icns` icon is optional.
Omit `--developer-id` for ad hoc signing. Developer ID signing requires a
Developer ID candidate signed by the same team. This command never submits
the app for notarization. A transferred app may require macOS approval.
The notarized game-free app can also import from a personal copy by selecting
the personal `.app` in **Choose game files**.

## Screamer Rally for Intel Macs

`build_intel_rally.py --output /path/to/fresh-build` builds the engine and the
game-free Rally app for Intel Macs with macOS 12 or later, tries the result when
it runs on an Intel Mac, and packs `Screamer-Rally-Intel.dmg`. It needs Xcode
command line tools, CMake, Ninja, pkg-config and Python 3.14 from python.org.
The manual **Screamer Rally for Intel Macs** workflow does the same on a hosted
Intel Mac. The other two games stay on Apple Silicon: smoke in the first
Screamer needs a shader feature that only Apple GPUs have.

## Runtime packaging

`bundle_runtime.py` embeds an ARM64 DOSBox engine and Homebrew framework
Python 3.14 into a freshly staged `.app`. Run this on macOS with Xcode command
line tools; the Homebrew installation is a **build-time** input only.

```sh
python3 bundle_runtime.py --app /path/to/Staged.app \
  --engine /path/to/custom/dosbox \
  --python-prefix /path/to/homebrew/opt/python@3.14
```

The custom engine must implement the Rally bridge endpoints. This helper
does not build DOSBox, copy game assets, copy the frontend, or sign the outer
app. It copies the engine's sibling `Resources` directory automatically;
`--engine-resources` overrides that directory. A nonempty existing Python
runtime is refused, so rebuild into a fresh app.

Runtime paths, relative to the app:

- `Contents/MacOS/dosbox`
- `Contents/MacOS/lib/`: all recursively imported non-system libraries,
  including SDL3 loaded dynamically by SDL2-compat.
- `Contents/Resources/Python/bin/python3.14`: the actual interpreter, rather
  than Homebrew's small Python.app launcher.
- `Contents/Resources/Python/lib`: relative link to the private standard
  library, allowing `PYTHONHOME=Contents/Resources/Python`.
- `Contents/Resources/runtime-manifest.json`: resolved runtime inventory.

The frontend starts the private interpreter with its normal executable path
and sets the following environment values using absolute paths derived from
its own bundle:

```text
PYTHONHOME=<app>/Contents/Resources/Python
PYTHONNOUSERSITE=1
PYTHONDONTWRITEBYTECODE=1
```

Remove inherited `PYTHONPATH` and `__PYVENV_LAUNCHER__`. Do not pass Python
`-E` or `-I`: these ignore `PYTHONHOME`. The session script can then launch
children through `sys.executable`; they inherit the same private runtime.

The packager thins imported code to ARM64, rewrites non-system dependencies
to bundle-relative `@loader_path` paths, removes build-time rpaths, signs
individual Mach-O files and the private Python framework, and verifies the
signatures. The engine receives `com.apple.security.cs.allow-jit`. Use
`--identity` for a signing identity; the default is ad-hoc. The frontend
packager must sign the **outer app last**, after copying all remaining
resources, and verify it with `codesign --verify --deep --strict`.

Validation completed in an isolated fixture: 120 Mach-O files packaged;
the engine's `--version` exited successfully; the private Python imported
JSON, SSL, hashing, ctypes, fcntl, SQLite, compression, readline, urllib,
and subprocess modules and spawned its own interpreter with only
`/usr/bin:/bin` on PATH. A bounded game launch is recorded separately in the
execution test report. These checks validate local loading, not notarization
or distribution on a different Mac. HTTPS certificate stores are not
packaged; the current bridge uses loopback HTTP only.

Redistributors must retain and comply with DOSBox's GPL license and source
obligations, Python's license, and the licenses of bundled dependencies.
The helper writes no game data or engine binaries into the source tree.

Public and private builds require macOS 27.2 or later. Before signing,
the packager checks the ARM64 load commands of all bundled binaries and
raises the app’s minimum if any binary requires a newer release. The
per-binary report preserves each binary’s actual deployment target. Private
builds preserve the existing signature of the embedded Classic app.
