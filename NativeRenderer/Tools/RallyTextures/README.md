# Optional Rally car artwork

Build a private copy with the usual `build_personal.py` arguments for
`--game screamerrally` and add `--rally-car-artwork /absolute/path/to/kit`.
The builder needs a Metal device. It bakes materials before signing.
Choose **Upgraded** and enable **High-resolution car textures** to try it.
Public builds omit all private car artwork. Keep game data, kits, captures, generated
packs and personal apps out of version control.

The kit has a top-level `layout.json` object and an `Art` directory containing
local PNGs, including `impact.png` (grayscale dent detail) and
`cloud-detail.png` (sky detail). For each exported car texture digest
(`sha256` in the car scene), provide a recipe such as

```json
{
  "art": "paint",
  "rect": [0.05, 0.1, 0.95, 0.55],
  "mode": "normal",
  "flip": false,
  "reference": "digest-of-intact-panel"
}
```

Use the filename stem under `Art` and normalized left, top, right, bottom
coordinates. Flip mirrors the panel horizontally. Use the same digest for
the reference except for a lit or damaged frame, where the compiler needs
the matching unlit or undamaged panel. Modes include `normal`, `lit`,
`damage`, `wheel`, `spin`, `trim`, `glass`, `hatch`, `frontStrip` and `redStrip`.
Trim can use an empty art name. The compiler reads environment frames from
each original track bank and preserves the game's selection and scroll.
It skips additive lights. A kit must cover both car banks for AUTO1 through AUTO5. Shared materials
use one recipe. The two hatchback models split their panes across both
body slots. The renderer only combines hatch glass with the main reflection
mesh when the same vehicle supplies every matching vertex.

For standalone development use `compile_pack.py --game-root /path/to/SR
--artwork /path/to/kit --output /fresh/path/RallyCarsHD`. See the
[renderer notes](../../NativePreview/README-live.md) for the output format.

## Panel matching

The compiler pairs body edges by their original 3D endpoints, orders the UV
endpoints consistently, and samples the intact panel on each side. It brings
opaque paint together over a narrow band, leaving transparent pixels, damaged
metal and active lamps alone. It never changes the model, motion or UVs.
The logged gap measures mean absolute RGB channel difference in the private
pack along corresponding opaque intact edges at full resolution. Mirrored
edges are sampled in both directions. Mipmaps, damage and intentional
material changes can still produce differences in play.

### Wheels and tires

The private compiler adds the disc pattern behind dark spoke openings
and raised molding on the tire sidewall, including the spinning variant.
These are painted details. The renderer pairs each inner tire by part
name with its own rotating face. It draws the tread from the relative
rotation, so steering the wheel does not spin the tread. Missing wheel
replacements retain the original shading.

## Optional track textures

Select **Upgraded** and enable **HD scenery, interface and anti-aliasing**.
This switch starts off and works independently of the personal car kit.
Classic always uses the original game artwork. Public Rally builds include
[independently generated images](../../RallyArtwork/PROMPTS.md).
Game data still comes from your local import.

### Presentation

The renderer uses 8× anisotropic filtering for road materials and detail.
It smooths edges in the scene and rear view before drawing instruments.
A separate pass reconstructs the live 2D artwork at the output resolution.
This includes the game’s menus, track previews, loading artwork, dashboard,
steering wheel, direction arrows and readouts whenever the original game
draws them. A matching analog HUD gains a vector tachometer with machined
trim and a new redline. The needle and digital readouts stay live. Dashboard
and steering trim use grained vinyl and woven carbon on dark opaque regions.
Wide menus and loading screens use a carbon and harness surround. Menu
illustrations, text, symbols and changing values retain their game artwork.
Unrecognized dials keep the reconstructed source layer.

The AA pass needs an additional four bytes per pixel, up to 64 MiB.
The renderer skips it if that budget is exceeded or allocation fails.
The launcher and any pre-game import screens use the native macOS interface.

### China

The renderer prepares larger textures from the local scene at load time.
It matches known surface images by digest, so texture order can change.
The China test scene has 190 matching world images and nine smoke and
dust frames. These counts include multiple uses of the same source art.
The pack replaces tree and spectator silhouettes, adds detail to masonry,
roofs, wood and hillsides, and sharpens local sign lettering. Existing
geometry, particle animation and weather controls still come from the game.
Day and night have separate panoramas. Fog keeps the game's sky suppression.
The mirror uses the same artwork when a rear camera is available.

Changes to the source images in other editions can prevent a match.
Unknown surfaces use their original images. No resulting game textures
are written to disk by this pass.

### Other courses and effects

Each course selects a dedicated panorama and materials. The five other
outdoor tracks have paired day and night paintings. Stadium has one
floodlit grandstand and retains the original day and fog options.
The sky and the reflected sky use the same bank. Fog suppresses both.

| Local course | Scenery | Surface artwork |
| --- | --- | --- |
| 0 | Rolling hills | Heather and dry stone |
| 1 | Swedish forest hills | Snow and granite |
| 2 | Karst peaks | Courtyard, forest, trees and spectators |
| 3 | Canadian Rockies | Spruce and grey cliffs |
| 4 | Tuscan hills | Hedges and stucco |
| 5 | Desert mesas | Sand and layered sandstone |
| 6 | Stadium | Asphalt and galvanized steel |

The material pass preserves local signs, silhouettes and seams. It uses
surface type and color to distribute material detail within larger images.
The track geometry and original object placement remain intact.

Across all courses, the renderer smooths the original shadow and headlight
masks, adds directional tire mark detail and reconstructs soft particle
coverage. The original effect poses, frame selection and blend equations
remain in use. Unsupported sizes fall back to the original images.
The material pass budgets 256 MiB of texture data including mipmaps.
These in-memory results remain local to the player’s device.

### Contact shadows and reflected scenery

Tire contact shading follows the visible cars’ four interpolated wheel
centers and fades as the suspension lifts away from the ground. The game
still controls its shadow masks. With both the personal glass kit and HD
scenery enabled, the primary view can reflect the current opaque terrain
and buildings in outdoor panes. This uses a half-width, half-height copy
of the current scene with depth, capped at 32 MiB. Off-screen scenery,
other vehicles, fog, mirrors and unsupported materials use the existing
environment and sky paths. No previous frame or HUD is sampled.

### Ground detail on all tracks

To substitute your own maps, add `--rally-track-artwork /absolute/path/to/kit` to a personal Rally
build. This flag works independently of the car kit. Supply square grayscale
detail scans in RGB PNG format as `Art/gravel.png` and `Art/verge.png`
(512 to 2048 pixels per side). The builder copies only these two images
and writes the terrain manifest before signing.

The renderer projects the detail onto nearby static ground in world space
and preserves the base textures, shading, painted markings and weather.
It estimates ground from orientation and area, and grass coverage from
the original color. Surface classification is approximate. The pass
excludes animated objects, alpha-tested trees, and other vertical scenery.
The first comparison captures cover China and Canada.
