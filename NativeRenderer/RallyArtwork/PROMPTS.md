# Where the artwork comes from

Nothing in `Art` is taken from the game. No file, picture or model of it was used for these pictures.

## Skies

`sky-*.jpg` go around the courses three times, the stadium five times. They began as paintings: `karst`, `downs`, `rockies`, `mesas` and `floodlights` were generated from the text prompts below, while `taiga` and `tuscany` were painted by a program with NumPy and cairo. The owner of this fork then had five of them refined by an image model (Gemini) from these paintings. All were made seamless and enlarged with [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN).

### karst

Use case: entirely new seamless horizontal wrapping sky panorama game texture. One SQUARE image, a rich blue sky and distant atmospheric South China karst hills, diffuse warm late morning sunshine. Airy romantic mountain landscape with a painterly realistic 1990s rally postcard feel. All upper 68 percent of the canvas is azure-blue sky with scattered small tufts and bands of fluffy white cumulus, richer ultramarine high above, pale blue at the horizon. Bottom 32 percent a continuous band of layered lush green Guilin karst limestone peaks. Highest summits reach only to 61 percent down the canvas. Warm illuminated rock faces on the right, deep emerald forest shadows, softened by atmospheric mist. Sparse varied rounded hills with steep cliffs, some peaks in bluish distance, rolling dark foothills fill entire bottom edge. Left and right edges must join seamlessly at equal heights with equal tones. No buildings, words, airbrush grain, signs, birds, people, scenery in front of hills, ground, vehicles or water. No sun disk. A crisp, original hand-painted landscape racing background in daylight, full bleed to edges, no frame.

### moonlight

Edit the newly created karst painting into a night version for the same panorama. Precisely preserve every mountain, cloud contour, viewpoint, vegetation silhouette, horizon line, placement, and image aspect. Relight the whole landscape for deep dark blue night with a few small dim stars and subtle silver blue illumination of clouds and mountain tops from a moon above the frame. Rich midnight ultramarine at the top, slightly luminous pale indigo at horizon, deep navy and dark cool teal and black shadows in the valleys. The mountains at the bottom are almost silhouettes. No new landmarks. Do not add a moon disc, bright sunset, sunlight, buildings, lights, logos, type or borders. Left and right edges must meet at the same elevation and tone for a seamless panorama. Preserve the exact composition and the same square frame.

### downs

Original landscape painting for a wraparound racing game panorama texture asset. One SQUARE texture atlas, precisely TWO wide cinematic panoramic horizontal strips of equal height stacked directly on top of each other, touching without a line at the EXACT vertical midpoint. Each half is 2:1. Upper half daytime, lower half the EXACT SAME panoramic composition and skyline at night under dim navy blue moonlight and a few scattered stars. Distant rolling green upland moors and isolated dark trees and tiny meadows broken by winding gray dry stone walls, pale sun breaks through a rich dramatic wall of broken silvery clouds. Skyline at 53 percent from the top in each strip. Detailed, naturalistic hand-painted 1990s racing postcard style in rich color with subtle atmospheric depth. Crisp distant details. Camera completely level, looking toward the distant landscape only. Each half seamless horizontally, the left and right edges meet, with similar heights, color and light. No foreground objects, roads, sun or moon discs, lettering, logos, people, vehicles, frames, borders, margins, dividers or gradients between the two strips. Fill the whole image.

### taiga

Painted by a program for the Swedish course, day bank above night bank. Low forested hills in several layers of blue haze, made of ridged noise and thousands of small drawn spruces, pines and birches with snow on them; a frozen lake; red wooden houses with white corners and lit windows; calm small clouds. The night has the same land under stars and a faint northern light.

### rockies

The ochre rock of this painting was recoloured to the grey of the real Canadian Rockies afterwards, in both banks. Its shapes, forest and sky are unchanged.

Original landscape painting for a wraparound racing game panorama texture asset. One SQUARE texture atlas, precisely TWO wide cinematic panoramic horizontal strips of equal height stacked directly on top of each other, touching without a line at the EXACT vertical midpoint. Each half is 2:1. Upper half daytime, lower half the EXACT SAME panoramic composition and skyline at night under dim navy blue moonlight and a few scattered stars. Canadian Rockies, sun-drenched ochre granite spires, massive golden stone peaks and rugged crags over a dense dark emerald spruce forest at the base, high wispy cirrus streaks in a blue sky. The highest tips reach to 18 percent from the top within each strip. Detailed, naturalistic hand-painted 1990s racing postcard style in rich color with subtle atmospheric depth. Crisp distant details. Camera completely level, looking toward the distant landscape only. Each half seamless horizontally, the left and right edges meet, with similar heights, color and light. No foreground objects, roads, sun or moon discs, lettering, logos, people, vehicles, frames, borders, margins, dividers or gradients between the two strips. Fill the whole image.

### tuscany

Painted by a program for the Italian course, day bank above night bank. Soft hills as height fields with fields, ploughed earth, vineyards and olive groves in rows that follow the slope; white roads lined with cypresses; stone pines, farmhouses with tiled roofs, and a walled hill town with towers; a hazy mountain behind. The night has the same land under stars, with lit windows.

### mesas

Original landscape painting for a wraparound racing game panorama texture asset. One SQUARE texture atlas, precisely TWO wide cinematic panoramic horizontal strips of equal height stacked directly on top of each other, touching without a line at the EXACT vertical midpoint. Each half is 2:1. Upper half daytime, lower half the EXACT SAME panoramic composition and skyline at night under dim navy blue moonlight and a few scattered stars. Distant rusty-red Navajo sandstone flat-top desert mesas and naturally eroded buttes with many vertical striations, dense layers of warm orange geology, dark sagebrush on a dry ochre plain. Sparse pale cirrus clouds across a blue sky. Skyline at 45 percent down each strip. Detailed, naturalistic hand-painted 1990s racing postcard style in rich color with subtle atmospheric depth. Crisp distant details. Camera completely level, looking toward the distant landscape only. Each half seamless horizontally, the left and right edges meet, with similar heights, color and light. No foreground objects, roads, sun or moon discs, lettering, logos, people, vehicles, frames, borders, margins, dividers or gradients between the two strips. Fill the whole image.

### floodlights

Original 2:1 wide horizontal game texture, a completely frontal orthographic panoramic view of the opposite spectator stands at a night motorsports stadium. A continuous massive wall of deep charcoal steel roof trusses and corrugated dark roofing fills the top 40 percent, bright white arrays of stadium floodlights and steel supports over the middle, a densely packed grandstand with an expanse of thousands of tiny colorful seated fans below in the bottom 45 percent. Subtle warm amber and navy highlights. Punchy sophisticated hand-painted 1990s racing game realism with very fine details. Tiling horizontally with matching edges. No sky, track, ground, field, cars, advertising, logos, banners, words, frames or margins.

## The stadium

`hall-*` build the hall around the stadium (`RallyHall.hpp`). The owner of this fork had them made by an image model (ChatGPT) from flat templates that a program of this project had drawn: two stands with all their rows, a roof, a wall. A program then cut them apart.

- `hall-people-1` and `hall-people-2`: the rows of both stands, seventeen each, a strip for every row with its people cut out of the picture. The renderer shuffles the strips, so that no two stands look alike.
- `hall-ribs`, `hall-truss`, `hall-lamps`, `hall-flood`: the inside of the roof, its girders, and the lamps.
- `hall-panels`, `hall-concrete`, `hall-boxes`, `hall-band`, `hall-screen`, `hall-rail`: walls, boxes, the band of light, the screens and the railings.

## Dust and snow

`dust-*` fly behind the wheels (`RallyDust.hpp`). They come from four sheets of the same kind, made by the same model from templates of this project: clouds of dust and of powder snow on black, where bright means dense, clods of earth on green, and lumps of snow on black.

- `dust-clouds`: nine clouds of dust, then nine of snow, each centered and without an edge.
- `dust-clods`: sixteen clods of earth, then sixteen lumps of snow, cut out. The game gives all of them the color of the ground they come from.

## Charts

The materials of some surfaces and the finer pictures of the Chinese course are made from these at the start (`RallyScenery.inc`). All of them were generated from the text prompts below.

### courtyard

Use case: original architectural texture atlas for a 3D game. Square image divided into a PRECISE equal 2 by 2 grid of FOUR different edge-to-edge modular surface textures on the theme of traditional Chinese courtyard architecture. Perfectly flat orthographic front elevations, wall planes perfectly parallel to camera, without perspective or angled views. Warm realistic hand painted material finish, sunlit earth tones, good fine texture definition, muted and weathered. No gap, labels, borders, padding or enclosing frame, each tile fills its square. Upper LEFT square entirely filled with closely spaced vertical columns of overlapping cylindrical burnt gold terracotta glazed roof tiles viewed straight down from above, 16 tile columns, subtly weathered, no eaves. Upper RIGHT square is filled to edges by a facade of muted oxblood red timber pillars and four Chinese walnut lattice casement windows in a row, dark recesses, carved transoms above, solid faded vermilion wooden panels below, no roof or surroundings, strictly ONE storey of windows. Lower LEFT square is a wall of large ancient beige limestone blocks, ten horizontal masonry courses with offset joins, weathered light stone without moss, full bleed. Lower RIGHT square is filled by a red traditional courtyard wall with a centered deep open round-topped archway in the lower half, dark interior opening reaches bottom of tile, carved stone arch frame, elaborate painted dark jade crossbeam and shallow intricate eaves across top. No words, characters, writing, figures, plants, logos, signs, light fixtures, sky, people, shadows on ground or modern elements anywhere.

### hillside

Use case: seamless game material for distant woodland in southern China. Make a single, square full bleed, high definition tile of a dense dark broadleaf evergreen forest hillside as seen straight on from across the valley. The entire frame is filled with masses of textured overlapping small trees of varying heights and rounded canopies on an almost vertical slope. Fifty to a hundred small crowns across the image, visible tiny branches breaking up the dense leafy canopies. Hues of muted jade green, deep cool pine green, sage and olive foliage mixed throughout, shadows, hints of moss and sparse earth. Clear natural daylight from above. Layered depth and gentle relief in a painterly realistic landscape style. Detailed and cohesive, moderate contrast, no lighting gradient, seamless repeat horizontally and vertically. No path, buildings, text, sky, horizon, or ground. Edge to edge trees, uniform scale.

### outdoors

Original square photorealistic game material atlas consisting of exactly FOUR flat seamless material samples in equal squares touching edge to edge, strict 2 by 2 grid, one different SCAN in each quadrant. TOP LEFT square: dark umber hard-packed dry clay road and fine sandy wheel scuffs mixed with small pebbles viewed directly overhead, subtle organic variation, no distinct tracks. TOP RIGHT: a light grey limestone cliff face with narrow dark fractures and layered striations, no horizon or vegetation. BOTTOM LEFT: reddish-brown aged timber with a subtle natural straight horizontal wood grain and a few knots, no frame, no gaps or hardware. BOTTOM RIGHT: worn gray-brown historic mottled brick masonry of small roughly rectangular stone bricks with light fine mortar, twelve neat horizontal courses. Flat indirect daylight, good microcontrast. Four material tiles evenly lit with constant average brightness across each square, no harsh shadows, no highlights. No separators or border, no gap, no text or labels. No logos, no human figures, no brands or objects.

### spectators

Create a single TRANSPARENT game sprite of a small crowd of 14 adult race spectators at an outdoor rally stage in China during 1996. Landscape wide 2:1 aspect image. Seen head-on standing ALL full length SIDE BY SIDE in one slightly staggered compact row, touching shoulders, shoes near bottom and heads near top of image. Adults of varying heights in colorful casual 1990s red, off-white, yellow, blue jeans, varsity jackets and faded denim. Several wear baseball caps and two are holding little cameras, one raises a hand. Warmly sunlit from camera right, clear directional shadows, painterly realistic video game style with well resolved details, looking ahead across a road. Every person fully in the picture, from head to feet. Group spans almost entire width, isolated on alpha transparent background. Clean hard alpha cutouts. No ground, no cast shadows, no signage or text, no branding, no barriers, no racing vehicles or flags, no scenery, no borders, no logos. All generic fictional faces.

### woodland

Use case: original transparent game foliage sprites. A 1536x1024 landscape sprite sheet, exactly THREE separate different full-height single trees from rural southern China, realistic digitally painted nature cutouts in rich deep olive and leafy emerald greens under soft afternoon light. Each tree centered within its own vertical third, completely separated with transparent padding, their feet at identical height just above the bottom. All three reach near the top. Left tree is a narrow tall pointed Chinese fir, with rough thin trunk and layered irregular sprays of deep evergreen needles down almost to the ground. Center tree is a tall slim deciduous elm with a finely branched airy rounded crown, 1/3 bare thin trunk. Right tree is a slender tall poplar with an irregular oval yellow green crown, visible pale trunk. Naturalistic volumes and exceptionally crisp leafy silhouettes and tiny transparent gaps between branches. View level orthographic like botanical specimens for a real time renderer. Entire trees visible with space around all crowns, no overlap. Pure transparent alpha background all around them. No sky, no text, no white outline, no shadows on ground, no ground of any kind, no objects, no branding.

### hinterland

Original material atlas for real-time 3D rally environments. One square canvas divided into an exact 2x2 grid of four independent photographic, densely detailed tileable surface textures, meeting precisely at the midpoint without any gaps, lines or borders. Each fills its quadrant. Even diffuse lighting, no perspective, no horizon, each material seamless and full bleed. No signage, text, vehicles or people. Top LEFT British uplands rough grass and densely interwoven dark green and tawny heather with tiny purple specks seen straight down. Top RIGHT a wall of traditional rustic dry stone made of long stacked slabs of irregular gray slate with lichen and deep horizontal joints, viewed straight on. Bottom LEFT small ripples of powder snow covering compressed crunchy white granules and patches of tiny glinting ice crystals, subtle cool blue tones. Bottom RIGHT an Alpine gray granite crag with weathered cracks and patches of snow clinging to the ledges.

### woodlands

Original material atlas for real-time 3D rally environments. One square canvas divided into an exact 2x2 grid of four independent photographic, densely detailed tileable surface textures, meeting precisely at the midpoint without any gaps, lines or borders. Each fills its quadrant. Even diffuse lighting, no perspective, no horizon, each material seamless and full bleed. No signage, text, vehicles or people. Top LEFT dense western Canadian spruce boughs, tiny dark green and blue green evergreen needles. Top RIGHT a wall of massive golden granite crags fractured and layered, warm tones, steep vertical striations. Bottom LEFT lush summer hedge, hundreds of distinct tiny glossy bright green deciduous leaves filling the frame. Bottom RIGHT aged pale cream battered stucco wall with exposed clusters of earthy terracotta red bricks.

### badlands

Original material atlas for real-time 3D rally environments. One square canvas divided into an exact 2x2 grid of four independent photographic, densely detailed tileable surface textures, meeting precisely at the midpoint without any gaps, lines or borders. Each fills its quadrant. Even diffuse lighting, no perspective, no horizon, each material seamless and full bleed. No signage, text, vehicles or people. Top LEFT fine parched desert floor, muted orange ochre fine sand, small reddish sandstone fragments, subtle cracks and pale tiny stones, straight overhead. Top RIGHT rugged eroded gorgeous weathered warm red Navajo sandstone bluff geological layers, deep vertical cracks and finer horizontal striations, straight elevation. Bottom LEFT densely packed dark compacted fine asphalt granules evenly distributed flecks. Bottom RIGHT dull gray galvanized corrugated steel, 34 narrow vertical ridges perfectly perpendicular, weathered steel and rivets.

## Grains

The ten `grain-*` tiles are not pictures but slopes and shades for walls and grounds up close. `grain.py` computes them from the charts: asphalt, sand and sandstone from `badlands`, dirt, stone and wood from `outdoors`, heath and snow from `hinterland`, gravel from `gravel`, grass from `verge`. The last two charts serve only this program and are in the history of this repository.

### gravel

Use case: material texture for a rally game. Create one seamless tileable grayscale surface texture of a hard-packed rally road made of gray aggregate and gritty fine dusty compacted gravel, 5 meters square. Camera perfectly overhead orthographic, no perspective, no sun shadows. Subtle range of mid greys with tiny angular stones, very fine irregular pebbles 1 to 3 cm scattered densely, occasional larger fragmented sharp chips, crumbly silt, faint irregular compression, realistic rough detail with a few bits of small grit. No tire tracks, no cracks, no vegetation, no markings, even average value 50 percent gray. No vignetting, no directional lighting, no center of interest, even detail all the way out to edges, seamless repeat in both axes, photographic scanned game material. Single square 1024x1024 edge-to-edge texture.

### verge

Use case: tileable 3D game terrain material. Make one seamless photographic texture of a dense grassy roadside verge, grayscale, 5 meter square area seen orthographically directly overhead under diffuse overcast lighting. Small slender interwoven wild grass blades, cut meadow, mixed soft moss and tiny leaf clusters, few tiny straw fragments. Naturalistic detail with no big pattern. A fine-scale texture with texture detail present uniformly over the whole image. No ground plane edges, no path, no flowers, no objects, no dirt patches, no pronounced shadows and no lighting gradient. Moderate contrast grayscale 50 percent gray average. Seamless repetition in both axes like a professional material scan. Perfectly square, one 1024px tile covering the whole canvas.
