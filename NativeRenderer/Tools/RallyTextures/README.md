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

## Optional road and verge textures

Public Rally builds include independently generated ground detail maps.
To substitute your own maps, add `--rally-track-artwork /absolute/path/to/kit` to a personal Rally
build. This flag works independently of the car kit. Supply square grayscale
detail scans in RGB PNG format as `Art/gravel.png` and `Art/verge.png`
(512 to 2048 pixels per side). The builder copies only these two images
and writes the terrain manifest before signing.

In Upgraded, select **High-resolution road and verge textures**. The
renderer projects the detail onto nearby static ground in world space
and preserves the base textures, shading, painted markings and weather.
It estimates ground from orientation and area, and grass coverage from
the original color. Surface classification is approximate. The pass
excludes animated objects, alpha-tested trees, and other vertical scenery.
The first comparison captures cover China and Canada.
