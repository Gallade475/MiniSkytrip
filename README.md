# MiniSkytrip

A homebrew attempt to recreate the "Soaring" minigame from Pokémon Omega Ruby
and Alpha Sapphire for the Nintendo 3DS. Built and tuned for the original
3DS/2DS hardware (no New 3DS-only clock or cache speedup is used).

## Current status

Version 1.4: the full loop is playable - setup menu, free flight over the
island with collision, loops, boosts, the four times of day with their
soundtracks, animated rider and Pokemon, and the game's own BCH vertex
colours. v1.7 is a one-bug texture fix on top of the v1.6 visual bug-fix
release (see "Performance" below; v1.1-v1.3 were CPU rounds on top of v1.0,
and v1.2 also removed the setup-menu debug overlay): v1.7 draws the island's
rivers with the water texture (`sea_b.png`) instead of the pale-green atlas
strip, like the lakes. v1.6 dropped the raised coastal triangles of the ocean
mesh that stood in the sea as dark navy wedges (the one on the south-east
island's coast first of all). The v1.5 changes listed here still apply:
- Clouds are back in every time of day. The sky dome's two cloud ring layers
  (mat0/mat1, `gfx/kumo_yoko_a2.png` / `gfx/kumo_yoko_a1.png`) had been
  stripped at load since v10, which left every sky cloudless; v1.5 loads them
  intact and `drawSkyClouds` draws them right after the backdrop as an
  alpha-blended, unlit pass with a per-theme tint (white by day, warm at
  morning and evening, dim blue at night).
- The flat navy patches and wedges that showed over the open sea near some
  coasts are gone: the land's material-3 water mesh still held 113 sheet faces
  that sloped down from the sea sheet, including 19 large flat triangles at
  the coastline, because `landDropSeaSheet` only dropped faces lying wholly
  inside -0.05..+0.10 units of the sheet. A face now counts as sheet when its
  highest corner is at or below sheet height + 0.10 (`landFaceIsSeaSheet`), so
  the 4484 sheet faces and their low bevels are dropped and the 336 genuine
  inland water faces (lakes, ponds, waterfalls) remain.
The gameplay, geometry and layout are unchanged. It is still a homebrew
recreation, not the finished minigame.
The build tag reads `3D v1.7` (setup menu `World:` line and flight HUD
`Build:` line).

- Setup menu on the bottom screen: Brendan/May, Latios/Latias, and
  Morning/Day/Evening/Night. Select goes back while preserving earlier choices;
  Start exits the app.
- Top screen: the OBJ landmass (`models/ad45_rs_flight_lati_map_hiru.obj`) and
  the sky dome (`models/ad45_rs_flight_lati_map_hirusora.obj`) are rendered
  with Citro3D using the PNG textures from `gfx/`. The dome's opaque backdrop
  group is drawn first and its two cloud ring layers are alpha-blended over
  it with a per-theme tint (stripped in v10-v1.3, restored in v1.5; see "Sky
  and time of day"). In the menu the camera slowly orbits the map; in flight
  it follows the Pokemon along its path.
- Models use creased smooth normals (v11): the OBJ loader and the skinned
  character poses average neighbouring face normals within a 60-degree crease
  angle, weighted by face area, so terrain, rock and the Pokemon/trainers
  shade smoothly while building corners and other sharp edges stay hard.
- Volcano lava (v11, v19): the bundled assets have no lava texture or
  material, so the crater gets a separate glowing lake generated at startup.
  v11 drew a fixed 1.32-radius disc over the crater floor; v19 builds the
  lake from the crater's own floor triangles instead. `buildLava` scans the
  loaded land VBO for triangles whose vertices all lie within
  `LAVA_FLOOR_RADIUS` (3.0) of the crater centre (world `(-21.85, -25.27)`)
  and at or below `LAVA_FLOOR_Y` (9.045). With the bundled island that is the
  flat 18-triangle fan at world y 9.042 (area 7.95 world², reaching 1.4-2.5
  units from the centre - the ring the old disc left empty). Those triangles
  are copied at `LAVA_Y` 9.08, pushed 6% outwards (`LAVA_EDGE_EXPAND`) so
  their edges tuck into the surrounding wall, and drawn with 54 vertices
  instead of 108; if a different land model has no such triangles the old
  36-segment disc is generated as a fallback. The 128x128 tileable lava
  texture (v19) is a cooled crust with glowing cracks: periodic Worley cells
  (`LAVA_CELLS` 6) give dark plates, a wide red-orange halo and a yellow core
  where the heat field is high, with two fbm layers for the hot/cold regions
  and mottling. It tiles seamlessly every `LAVA_TILE` 2.40 world units and
  drifts slowly (`LAVA_SCROLL_U/V` 0.070/0.045 tiles per second); its emission
  pulses and stays bright in every time of day. The land mesh and collision
  grid are unchanged.
- Volcano smoke and embers (v19): 22 smoke puffs and 20 embers rise from the
  crater lava lake. They are spawned on random points of the crater floor
  triangles recorded by `buildLava` (`g_lavaTris`) with a seeded generator
  (same plume every run), prewarmed to staggered ages in `volcanoFxInit` so
  the plume is full on the first frame, simulated on the CPU once per frame
  (`volcanoFxUpdate`, dt capped at 0.05 s) and recycled at the lava when their
  life ends. Smoke (`SmokePuff`, 5.0-7.5 s life) is buoyant, drifts with a
  light wind and wobble, grows as it rises, cools from warm orange-grey to
  grey and reaches well above the crater rim (y ~13-15.4), so it comes out of
  the top of the volcano. Embers (`EmberSpark`, 1.1-2.4 s life) are small
  additive sparks thrown up 2.4-4.8 units/s, slowed by drag and gravity,
  flickering from yellow to deep red. `drawVolcanoFx` draws them as upright
  cylindrical billboards (world up, facing the camera horizontally) after the
  characters and flight effects: smoke back to front with alpha blending,
  embers additive, both depth-tested without depth writes so the crater rim
  hides them until they rise out of it. They share one 252-vertex buffer
  (`g_volcanoVbo`) and one 64x64 soft smoke mask (`fxMakeSmokeTexture`); the
  embers reuse the generated spark mask.
- Character size (v12): the Pokemon and rider are about a quarter smaller
  (shared `CHAR_SCALE` 0.034 instead of 0.045, 76% linear). The Pokemon is
  0.85 world units tall, the rider about 1.1 (May 1.14, Brendan 1.12), and the
  seated pair reaches about 1.6 world units. Since v1.5 the land is built at
  `LAND_SCALE` 3, so the tallest buildings stand about 16.2 units tall and the
  seated pair is about 10% of that (before v1.5 the characters were 30% of a
  ~5.4-unit building). The rider seat shrinks with them, so the rider stays
  planted on the same spot of the back.
- Consistent movement speeds (v12): every normal flight direction moves the
  Pokemon at the same world speed, `FLIGHT_CRUISE_SPEED` 26.4 units/s (40
  km/h at v1.5's `LAND_SCALE` 3; 8.8 units/s before) - forward, climb (X)
  and dive (Y) vertically, and steering (Circle Pad X: full lock turns at
  1.1 rad/s, the cruise speed on a 24-unit radius). Reverse is only a little
  slower: 36 km/h (`FLIGHT_REVERSE_SPEED` 23.76 units/s, 90% of forward).
  The A/B boost stays the one faster move (90 km/h, 59.4 units/s for 1 s).
- Frame-rate work (v13), aimed at the ~11 fps seen on hardware: the land mesh
  is reordered once at load into per-material tiles of 24 * `LAND_SCALE`
  (72)-unit cells with a bounding sphere each (145 chunks for the bundled
  island at v1.5; the table holds 384, and the cell size doubles if a land
  ever needs more - buildLandChunks counts the real buckets with the same
  key function before reordering), and every frame
  only the chunks whose sphere meets the view frustum are drawn. In the host
  tests a flight camera draws 22-45% of the land vertices instead of all of
  them; the setup-menu orbit still draws 98%. The vertex shader is trimmed
  from ~35 to 27 instructions (material rows are premultiplied by the theme
  light colour on the CPU and normals are not renormalised, because every
  model matrix is a rigid transform so unit normals stay unit), and the
  creased-normal recomputation stores unit face normals, so its inner loop
  has no square root. See "Performance" below.
- Maneuver effects (v14): boost (A/B) and loops (R/L) now draw visual
  effects modelled on the ORAS Soaring effect packages in the `a/2/5/3`
  archive (`sky_trip_speedup` wind streaks; `sky_trip_pointA` sparkle trail
  and completion ring/flash). They are self-contained additive layers, so no
  new SD card files are required:
  - Boost: 26 soft wind streaks form a tunnel around the flight axis while the
    burst runs (`boostFxTimer`, 1.0 s plus a 0.28 s tail); each streak slides
    backward, swirls, converges toward the front and fades in at the start and
    out at the end. The tunnel starts 0.45 units behind the Pokemon and runs
    back to just before the chase camera (v15), so no streak is spawned in
    front of the player; the slide rate was raised to keep the same ~7.7
    units/s of relative wind over the shorter travel.
  - Loop: up to 18 camera-facing sparkles trace the loop circle behind the
    Pokemon while it loops, and an expanding 8-lobed ring with a central flash
    bursts open 0.55 s before the loop completes and expands/fades over the
    0.60 s after it (`loopFxTimer`).
  The effect layers are unlit (they ignore the time-of-day light colour),
  blended additively (`src alpha, one`) with depth testing and depth writes
  off, and drawn after the land, sky, lava and characters (the volcano smoke
  and embers of v19 are drawn after these effects). The three masks
  are generated in code at startup (64x64); the original textures can be
  dropped in later as optional overrides — `gfx/fx_wind.png` (4 stacked
  horizontal streak bands, alpha mask), `gfx/fx_spark.png` and
  `gfx/fx_ring.png` (centred alpha masks). When absent the generated masks are
  used silently and no `Missing asset` line appears.
- Sea: the land model's own sea patch (material 3) is hidden. Instead a flat
  ocean grid (17x17 vertices, +-2400 units, `gfx/sea_b.png` tiled every 75
  world units = 25 * `LAND_SCALE`) follows the camera, snapped to a 300-unit
  grid (4 tiles per step) and reaching past the 2000-unit far plane from
  anywhere on the island (1800/200/25 at v1.4) so the sea meets the horizon
  without a visible edge or sliding. Its material is graded deep navy in v21
  (`drawOcean`: ambient 0.017/0.062/0.134, diffuse 0.075/0.260/0.476,
  emission 0.010/0.042/0.090), matching the reference ORAS sea (~13,74,133 on
  the 3DS) instead of the old bright azure (~42,146,248); the emission term
  still scales with the time-of-day theme so the sea stays visible at night.
  Since v22 the ocean material (`kWaterAmb/Dif/Spe/Emi`) is shared with the
  land's inland water. The land model's material-3 mesh is not only that flat
  sea sheet: it also holds the lakes, ponds and waterfall faces that rise
  above it. Since v23 `landDropSeaSheet` (called once after the land loads)
  compacts material 3 to the faces that rise above the flat sea sheet; since
  v1.5 a face is sheet when its highest corner is at or below sheet height +
  0.10 (`landFaceIsSeaSheet`), so the 4484 sheet faces are dropped (including
  113 low bevels/skirts that dip up to 0.11 below the sheet - until v1.3 they
  survived and 19 large flat ones showed over the open sea as navy patches and
  wedges) and the 336 inland water faces (lakes, ponds, waterfall faces) are
  kept. Since v1.6 a second rule comes on top of the height test: the sea
  sheet and every triangle connected to it in the material-3 mesh are one
  component, and any component containing a sheet-level face is dropped whole.
  That removes the 12 raised triangles that bent up off the ocean sheet along
  the coasts (two of them off the south-east island, drawn navy in the water)
  and the 38 raised faces of a small south-west coastal material-3 piece that
  is attached to the sheet: 4534 faces dropped, 286 inland water faces kept
  (858 vertices, y 2.48..7.08). Real lakes, ponds and waterfall faces are
  separate components with no sheet-level face and are untouched. Until v1.3 the group was 449 faces (4371 dropped).
  Rivers (v1.7): the OBJ draws its rivers as terrain triangles (mat0) that
  sample the speckled light-green strip of `ground.png` (all three corners
  u 0.285..0.615, v 0.724..0.812), so they showed as pale green ribbons.
  `landMoveRiversToWater` (called right after `landDropSeaSheet`) finds those
  375 faces (9 ribbons: the 64-face main river x 24.5..138.8, z 14.4..36.7
  plus 8 smaller rivers across the island), moves them out of the terrain
  group and appends them to the water group with flat up normals, world-tiled
  UVs (u = x * 0.13, v = z * 0.13, the same 0.13 repeats per world unit as
  the lakes) and the mean baked colour of the kept lake water. Nothing is
  added or dropped: the terrain group shrinks by 1125 vertices, the grass and
  house groups shift down to close the gap and the river vertices are written
  after the lakes (the overlay groups after water keep their offsets), so the
  group total stays 121779 vertices. The rivers are therefore drawn by
  `drawLand` with the same navy water material as the lakes and the ocean and
  scroll with `waterScrollUpdate`, while collision ignores them like the lakes
  (`buildLandCollision` skips texture slot 3). The water group is 661 faces
  (1983 vertices: 286 lake + 375 river faces, y 1.73..7.99), within the
  4096-vertex scroll table. The 211 faces on the pale town-on-white strip
  (x 296..331, y 198..249) stay in the terrain group as authored. No mesh or
  UV data in the asset files is edited - this is an in-memory change at load.
- Water animation (v24): the game's own material animation, taken from the
  small material-animation BCH files exported beside the day and night maps
  (`DAY/file_00319.bch` and `NIGHT/file_00322.bch`, 876 bytes each, named
  `ad45_rs_flight_lati_map_yoru` + `sea_b_yoru` / `sea_b`, byte-identical
  except for the texture name; the evening folder only holds a skeletal
  animation, no separate material animation). Each has one element: name
  `sea_b`, target `MaterialTexCoord0Trans`, primitive Vector2D, 400 frames,
  and two linear keys per axis - (frame 0, value 0) to (frame 400, value 1),
  slope 1/400. So `sea_b.png` scrolls by one full repeat in both u and v
  (a diagonal drift) every 400 frames and loops. Evaluating at H3D's default
  30 frames per second gives 400 / 30 = 13.33 s per repeat, i.e. 0.075
  repeats per second (`WATER_SCROLL_FRAMES`, `WATER_SCROLL_FPS`,
  `WATER_SCROLL_PER_SEC` in `source/main.cpp`). `waterScrollUV` turns the
  scene time into an offset; `waterScrollUpdate` (called once per frame from
  `renderScene` before the land and ocean draw, and skipped when the offset
  did not change so the second stereo eye costs nothing) rewrites the ocean
  grid's UVs to `x / OCEAN_TILE + off`, `z / OCEAN_TILE + off` and the land's
  water group to `base + off`, where `waterCaptureLandUVs` saved the base UVs
  after `buildLandChunks` (the tiling permutes the group, so the saved order
  has to be the final draw order). Only texture coordinates change - the
  camera-snapped ocean grid stays put and the pattern drifts across it - and
  since v1.7 the rivers are part of that water group, so they scroll too.
  Host tests cover the offset at 0 s, 1 s, frame 200, frame 400 (loop) and
  after several loops.

- Land texture slots: the land OBJ's `mat0` is the terrain and `mat2` the
  buildings. Slot 0 takes the 512x512 terrain atlas (`gfx/ground.png`) and
  slot 2 the 512x256 facade atlas (`gfx/house.png`). Both are checked after
  loading (`landTexDimsNeedSwap`, `landTexContentNeedSwap`, `landSlotsNeedSwap`,
  `landUvNeedSwap` in `source/main.cpp`): if the two PNGs hold each other's
  atlas the terrain is moved into slot 0 by its size, or, when the sizes do
  not give it away (renamed or re-saved copies), by image content
  (`Tex::detail`, the share of pixels that differ sharply from their
  neighbour: ~9% for the smooth terrain atlas, ~33% for the dense facade
  atlas); if the OBJ numbers `mat0`/`mat2` the other way round (the building
  group is the one that is mostly vertical walls) the two groups are pointed
  at the other slot; and if the UVs themselves belong to the other atlas (the
  building group's UVs cluster on the facade atlas's top-row day band, ~97% of
  vertices with PNG row (1 - V) in the top 30%, i.e. V in (0.70, 1.0], while
  the terrain group's tiled UVs spread evenly, ~35%) the two groups are
  pointed at the other slot as well. The
  bottom screen shows a `Land: corrected (...)` line when something was
  changed; with the bundled files nothing is changed. Up to v1.1 the setup
  menu also printed a land/atlas diagnostic line (`Land v13: s0 ...`) and
  drew two texture check squares in the top screen's corners, labelled
  `top corners: L=slot0 R=slot2` on the `World:` line; both were debug
  overlays and are removed in v1.2. The `World:` line carries the build tag
  `3D v1.2` (it reads `World: 3D v1.2   Audio: on`), and the flight screen's
  bottom HUD prints a `Build: 3D v1.2   seat 0.62 (fixed)` line (`0.60` for
  Brendan) so you can confirm which build is running on the console.
  The terrain atlas `ground.png` is a 512x512 tile atlas and is used exactly
  as authored. Its town collage (x 72..156, y 0..56) is what the raised
  Mossdeep platform, pillars, wharf and pad sample; the brown rock fill
  (x 0..266, y 247..512) is what the volcano / Mt. Pyre mountain, its mesas
  and the east rock sample; and the pale town-on-white strip (x 296..352,
  y 198..250) is what the 211 river / waterfall faces sample. v20/v21
  repainted the collage and rock with mirrored atlas tiles and v22 replaced
  those with generated stone / rock noise; v23 removes all of that. The
  trigger was a comparison with the user's own ripped reference FBX
  (`Hoenn Landmass + Water.fbx`) and its textures: every one of its 44,997
  triangles matches the bundled OBJ by position, material and UVs (0 diffs
  over 134,991 corners), and `ground.png`, `ground_grass.png`, `house.png`
  and `sea_b.png` are pixel-identical to the SD copies. The bundled model and
  atlas are the game's own data, and the reference render shows the same
  collage, brown rock and pale rivers, so the authored atlas is the correct
  look. `loadPngTexture` still accepts the `eraseFacades` flag on the land
  slots but patches nothing. The 3D building facades still come from
  `house.png` (slot 2), which is never modified.
  Vertex colours (v25): the game's BCH models also store a per-vertex colour
  attribute in their vertex data (it shows up in CTR Studio when textures are
  turned off: brown volcano rock, red lava glow, green grass, pale blue
  water). The OBJ format has no colour channel, so the colours live in two
  companion tables next to the OBJs:
  `models/ad45_rs_flight_lati_map_hiru.col` (185,764 bytes = 46,441 x RGBA)
  and `models/ad45_rs_flight_lati_map_hirusora.col` (1,596 bytes = 399 x
  RGBA). Each `.col` is raw RGBA8, 4 bytes per OBJ `v` line in file order,
  with no header. They are generated from a CTR Studio glTF export (which
  carries the colours as COLOR_0) with
  `python3 tools/bch_vertex_colors.py <model.obj> <export.gltf> <out.col>`,
  which matches every OBJ face corner to the glTF vertex with the same
  material, position and UV (glTF v = 1 - OBJ v): all 135,381 land corners
  and 1,587 sky dome corners match, and every OBJ vertex gets exactly one
  colour (0 conflicts, 0 unmatched). `loadObjModel` reads the table when it
  sits next to the OBJ and its length is exactly `vertexCount * 4`; missing
  tables (characters) or a wrong length leave the vertices white. The colour
  goes to the GPU as vertex attribute 3 (`v3`, UBYTE4; `Vertex` is now 36
  bytes, `BufInfo_Add(..., 4, 0x3210)`), and the vertex shader
  (`data/vshader.pica`) multiplies the lit colour's RGB by it (alpha is left
  alone): final colour = texture x (lit colour x vertex colour / 255). v25
  assumed the PICA normalises byte attributes to 0..1; it does not (the
  shader reads raw 0..255, as Azahar's `vertex_loader.cpp` shows), so v25's
  multiply clamped every terrain colour to white and looked like v24. v1.0
  divides by 255 in the shader (`inv255` constant) and boosts the colours on
  the CPU (next paragraph).
  Ocean, lava, effects and characters are all white, so
  only the land and the sky dome change. The land is tinted by its own baked
  colours (terrain averages about 0.67, 0.69, 0.67 and ground_grass 0.59,
  0.70, 0.77, so it is somewhat darker and more varied than v24); the sky
  backdrop (mat2) and cloud layer mat0 are white while cloud layer mat1
  carries a faint blue-white tint (84 corners). The kept inland water faces
  carry a baked blue (mean 0.472, 0.622, 0.744), so `drawLand` scales the
  water material `kWater*` by `g_waterLandGain` = 1 / mean baked colour
  (2.117, 1.608, 1.344) for the land water group only: the lakes keep the
  tuned ORAS navy while the baked colour still modulates around it; the
  ocean grid stays white and unscaled. The meshes and UVs are untouched -
  the colours are only read at load, and the `.col` files on the SD card are
  never modified. A missing or mismatched `.col` is not an error: the model
  simply loads with white vertices (no tint).
  Vertex colour boost (v1.0): the raw baked colours are low-contrast pastel
  tints (mean saturation 0.06 on buildings, 0.24-0.29 on ground and grass,
  most of them bright), so even with the normalisation fix they changed the
  picture only slightly. `vcolBoost` in `source/main.cpp` now pushes each
  table's RGB through one transform in memory as the `.col` loads (alpha is
  untouched):
  `x = clamp((lum + (rgb - lum) * 2.4) * 1.25, 0, 1)`, then `x = x^1.35`,
  then `x *= lum / luma(x)` so every vertex keeps its original brightness
  while saturation and the contrast between crevices and open ground go up.
  The constants are `VCOL_SAT` (2.4; 1 = off), `VCOL_GAIN` (1.25) and
  `VCOL_GAMMA` (1.35) at the top of the loader and can be retuned in small
  steps (raise `VCOL_SAT` for stronger colour, lower `VCOL_GAIN` if the
  white buildings and beaches start clipping). White corners stay white, so
  ocean, lava, effects and characters are unaffected. With the boost the
  land group means (bytes) become ground 167/177/155, grass 114/189/211,
  buildings 197/209/214, kept water 90/165/214 and overlay alpha_a
  201/215/155; the kept water mean (0.353, 0.648, 0.838) lowers the inland
  water gain to 2.833/1.544/1.193, which still holds the lakes at the tuned
  navy. The sky dome's cloud tint goes from 170,226,255 to 101,247,247.

- Sky colour: Day uses `gfx/sky.png` untouched (no tint) with the clear colour
  RGB 90,119,147, the colour at the horizon row of the PNG. Morning, Evening
  and Night each use a generated 64x128 gradient sky (zenith, mid, horizon,
  darker haze below the horizon, and sparse stars at Night) on the same dome
  group, and the clear colour always equals that theme's horizon colour so the
  uncovered part of the screen continues the sky. The sky dome is loaded with
  six texture slots (slots 0/1 for the model's cloud ring layers, drawn by
  `drawSkyClouds` since v1.5 with REPEAT wrap, + Day/Morning/Evening/Night
  backdrop slots 2..5); the backdrop
  textures are clamped to edge because their u
  coordinate is 0 everywhere (with REPEAT the gradient blended with the wrong
  atlas column). Texture V: on hardware the 3DS GPU samples v=0 at the last
  texture row (the bottom row of the uploaded PNG data), the same bottom-up
  convention as OBJ v. The two menu check squares of the older builds
  (removed in v1.2), drawn with plain 0..1 coordinates, showed both atlases
  vertically mirrored on real hardware, which confirms it. The land model and
  the whole sky dome (cloud layers and
  the gradient backdrop, as loaded) therefore keep the OBJ's own V (`loadObjModel`'s
  `noVFlipMask`); flipping the land mirrored its UV map and scattered atlas
  tiles over the island, and flipping the backdrop drew the below-horizon
  haze rows of sky.png / the generated gradients up in the sky. The
  characters keep the loader's default 1 - v flip: their OBJs come from the
  DS exporter with v outside 0..1 (e.g. -0.5 or 1.4) and REPEAT wrap, where
  1 - v equals the original -v modulo 1.
- Characters: Latios or Latias with Brendan or May riding on its back is drawn
  in flight only (the setup menu is a plain 2D menu on the bottom screen over
  the orbiting scenery). The models are skinned on the CPU at most once per
  authored 30 fps animation frame during steady play, with a 0.18 s
  smoothstep crossfade whenever the clip changes (see "Performance" below),
  and play clips converted from the Skytrip packages (see "Characters"
  below).
- Flight controls: X/Y climb/dive (hold; the camera drops and pans the view
  up when climbing, and rises and pans the view down when diving), R loop up
  and L loop down (tap: one 3 s loop, holding does not repeat it, as in the
  original game), A/B boost (tap: one 1 s forward burst at 90 km/h with one
  sideways 360-degree barrel roll of the Pokemon and rider, holding does not
  extend or repeat it), Circle Pad steers and banks the Pokemon and camera
  into the turn. On a New 3DS the C-stick (v18) orbits the camera around the
  Pokemon without changing the flight: left/right circles it around the
  player, up/down raises or lowers it (about 49 degrees either way), and 2
  seconds after the C-stick is released the view eases back to the normal
  chase camera; the camera keeps following the Pokemon throughout and on an
  original 3DS (no C-stick) nothing changes. The Circle Pad's vertical axis is the
  throttle: up flies forward (up to 40 km/h, scaled by how far it is pushed),
  down brakes and then flies backwards (up to 36 km/h - only a little slower
  than forward - shown as a negative speed on the HUD), and centred slows to
  a hover at 0 km/h (`FLIGHT_SPEED_*` in `source/game.h`). With no input the
  Pokemon therefore hovers in place instead of drifting forward, and nothing
  turns the camera on its own. Select returns to setup, Start exits.
- Movement speed model (v12, rescaled in v1.5): `source/game.h` defines one
  base world speed, `FLIGHT_CRUISE_SPEED` (40 km/h x `FLIGHT_WORLD_PER_KMH`
  0.66 = 26.4 world units/s at `LAND_SCALE` 3; 8.8 at scale 1), and derives
  the rest from it. Forward throttle flies at 26.4 units/s, reverse at 23.76
  (36 km/h, 90% of forward), X climb and Y dive at 26.4 units/s vertically
  (26.4 / `FLIGHT_ALTITUDE_STEP` 15 = 1.76 altitude levels per second, both
  ways), and full steering turns at `FLIGHT_TURN_RATE` 1.1 rad/s
  (`FLIGHT_CRUISE_SPEED` / `FLIGHT_TURN_RADIUS` 24), so a full-lock cruise
  turn traces its arc at the same 26.4 units/s. The HUD speed labels and the
  time to cross the island are unchanged from v1.4. Throttle eases toward its
  target speed; climb/dive and steering respond immediately.
- Altitude and collision: the HUD altitude is a level from 0 to 10, mapped
  to world Y as `FLIGHT_MIN_Y + level * FLIGHT_ALTITUDE_STEP` (18 + level * 15
  at v1.5's `LAND_SCALE` 3 in `source/game.h`; 6 + level * 5 before).
  A flight starts hovering at (0, 18 + 5 * 15, -90) = (0, 93, -90). Level 0
  puts the Pokemon just above the tallest
  buildings on the land (about 5.4 units), so the town can be skimmed at
  low altitude. A collision height field (`source/collision.cpp`) is built
  at startup from the land model: every triangle of the ground, volcano,
  ridges, buildings and islands (the hidden sea sheet is skipped) is
  rasterised into a 576x576 grid (192 x `LAND_SCALE`) of 2-unit cells
  covering +-576 world units (static memory stays 1.33 MB; before v1.5 it
  was 192x192 over +-192), and `World_FlightFloor(x, z)` returns at least
  `FLIGHT_MIN_Y` and at least `FLIGHT_CLEARANCE` (4.5) above the tallest
  triangle in the surrounding 3x3 cells. The flight clamps its world Y to
  that floor every frame (the HUD shows the level actually flown), and the
  loop-down path in `flightRig` is clamped to the same floor, so the Pokemon
  is pushed up over the volcano (floor ~50.7 at the summit), the western
  ridge (~26.7) and tall buildings (~20.4) instead of passing through them.
  Over flat ground and the sea the floor is `FLIGHT_MIN_Y` (18.0), so the
  minimum altitude is unchanged there relative to the scaled island.
- Flight boundary: at v1.5 the landmass spans about -225..366 in x and
  -132..219 in z (+-190 x +-160 at v1.4's scale 1), and an invisible soft
  border sits 960 units (320 x `LAND_SCALE`) from the map centre
  (`FLIGHT_BORDER_RADIUS` in `source/game.h`). Nothing is drawn on the water:
  the ocean stays undisturbed, and the boundary only shows itself through the
  autopilot and the HUD. Past it the player's steering is overridden: the
  autopilot banks the Pokemon round at 2.4 rad/s in a U-turn aimed at the
  island, the HUD shows `Returning to the island...` and the bottom screen
  prints it, and once the Pokemon is back inside the radius control returns
  to the player. An active loop keeps its path; the turn resumes when it
  ends. The autopilot only steers, so past the border the player still needs
  the throttle up to fly back.
- Chase camera: close enough that the Pokemon and rider are readable on the
  small top screen (`CAM_*` in `source/main.cpp`): boom 5.4 units at rest,
  shortening by 0.012 per km/h to 4.92 at cruise and 4.32 at boost (minimum
  4.0), 1.9 units above the Pokemon along the path up vector, aiming 4.5 units
  ahead and 0.30 units up.
- Stereoscopic 3D (top screen): a second render target draws the right eye
  with `Mtx_PerspStereoTilt` (interocular distance 0.18, focal screen 6.0
  units, near the chase boom) scaled by the 3D slider. At slider 0 the right
  eye is skipped entirely and the normal 2D projection is used. Depth strength
  is a starting value and may need tuning on real hardware.
- Loop camera: a loop is a real circle in the vertical plane of the current
  heading (`flightRig`/`flightCamera` in `source/main.cpp`): the Pokemon climbs
  forward over the top and comes back level, and the chase camera rides along
  the same path (behind and above along the path tangent/up vectors), turning
  upside down at the top instead of rolling the view around the view axis.
  Steering bank is the only camera roll.
- Climb/dive camera pan: holding X (nose up) pitches the model nose up and
  lowers the camera, panning the view up onto the Pokemon from below; holding
  Y (nose down) pitches the nose down and raises the camera, panning the view
  down from above, as in the original Soaring game. The pan rotates the whole
  chase frame (boom, lift, look-ahead and up vector) around the path's right
  axis by `-attPitch * CAM_PAN_GAIN` (gain 1.0, so about 20 degrees at full
  deflection; negative because the +pan direction came out reversed on
  hardware), so the horizon stays level and the same pan also applies while
  looping through a loop.
- Boost barrel roll: tapping A or B does more than the 1 s forward burst: the
  Pokemon and its rider loop sideways once around their forward axis
  (`FlightState::boostRoll` in `source/game.cpp`, 0..360 degrees over
  `FLIGHT_BOOST_TIME`, landing back level). The roll is added to the steering
  bank for the character draws and the rider seat (`charPointWorld`), while
  the camera keeps the steering bank only and does not roll with it.
- Audio: `audio/bgm_sg_sky.dspadpcm.bcstm` plays for Morning/Day/Evening and
  `audio/bgm_sg_sky2.dspadpcm.bcstm` for Night. The setup menu is silent: the
  soundtrack starts only once the trainer, Pokemon and time of day are chosen
  and the flight begins, and stops again when Select returns to the menu. The stereo BCSTM blocks are
  de-interleaved into contiguous channel buffers on load and the intro/loop
  lengths are rounded to whole ADPCM frames. Menu/flight sound effects are
  short synthesised tones generated in code (no SFX files required).
- Textures: if a PNG is missing or fails to decode, the affected parts are
  still drawn with a plain white fallback texture instead of disappearing.
- Not converted: CGFX camera animations and recorded sound effects. The
  Skytrip packages only contain skeletal character clips (no camera/intro
  CGFX animations), so the camera is a hand-tuned chase rig rather than the
  original game's scripted camera moves.
- Performance: built for original 3DS/2DS hardware, so no New 3DS clock/L2
  speedup is requested. Each frame's command list is submitted with
  `C3D_FrameEnd(GX_CMDLIST_FLUSH)` so only the command list is flushed: every
  VBO, texture and audio buffer is flushed where it is written, whereas
  `C3D_FrameEnd(0)` flushes the entire linear heap (all textures, models and
  audio, many megabytes) every frame. Skinning and the VBO rewrite normally
  run only when the displayed 30 fps animation frame or clip changes (at
  60 fps that is every other display frame); while a 0.18 s clip crossfade
  is active they run every display frame. Stereoscopic 3D draws the whole scene twice,
  so moving the 3D slider to 0 is the biggest renderer saving if the frame
  rate is still low. See "Performance" below for the bottom-screen timing
  readout.
- The bottom screen shows a short status block in addition to the game HUD:
  `World:` (3D, or which setup stage failed: GPU init, render target, shader,
  land model, sky dome missing), `Audio:` on/off, `Music:` playing/not
  playing, the character and clip names, and, when files are missing,
  `Missing asset:` (first missing file) and `Looked in:` (the folder that was
  searched first). While flying it also shows a `Perf:` line
  (`fps`, `cpu` ms, `wait` ms, `draw` ms). The bottom screen uses libctru's
  console text.

## SD card layout

`MiniSkytrip-SD.zip` holds the ready-to-copy SD card folder `MiniSkytrip/`
with the `.3dsx` and every runtime asset listed below (the loose copies of those
assets live inside that archive in this workspace). Unzip it and copy the
`MiniSkytrip/` folder to the SD card (for example `sdmc:/3ds/`). To rebuild
the project or run the host tests against the real assets, unzip it into the
project root first.

Copy `MiniSkytrip.3dsx` to the SD card with the asset folders beside it
(for example `sdmc:/3ds/MiniSkytrip/`):

```
MiniSkytrip.3dsx
models/ad45_rs_flight_lati_map_hiru.obj
models/ad45_rs_flight_lati_map_hirusora.obj
models/latios.obj   models/latios.mtl   models/latios.skin
models/latias.obj   models/latias.mtl   models/latias.skin
models/may.obj      models/may.mtl      models/may.skin
models/brendan.obj  models/brendan.mtl  models/brendan.skin
skytrip/anim/latios.json
skytrip/anim/latias.json
skytrip/anim/may.json
skytrip/anim/brendan.json
gfx/*.png
audio/bgm_sg_sky.dspadpcm.bcstm
audio/bgm_sg_sky2.dspadpcm.bcstm
```

The boost and loop effects need no extra files: their masks are generated in
code. Optional texture overrides can be added to `gfx/` and replace the
generated masks when present: `gfx/fx_wind.png` (64x64 or larger, four stacked
horizontal streak bands, alpha = brightness), `gfx/fx_spark.png` and
`gfx/fx_ring.png` (centred sparkle / ring masks, alpha = brightness).

The app looks next to the `.3dsx`, then in `sdmc:/3ds/MiniSkytrip/`,
`sdmc:/MiniSkytrip/` and `romfs:/`. Missing files are listed on the bottom
screen (`Missing asset:` and `Looked in:`); missing PNGs fall back to a white
texture so the geometry is still drawn.

## Characters, skinning and animation

- `models/<name>.skin` is a small little-endian "SKN1" sidecar exported from
  the Skytrip BCH models (skeleton parent indices, rest TRS, inverse-bind
  matrices, and up to four bone indices/weights per vertex in the same order
  as the OBJ vertices).
- `skytrip/anim/<name>.json` holds the skeletal clips converted from the
  packages in `skytrip/` by `tools/skytrip_convert_anim.py` (standard library
  only): `python3 tools/skytrip_convert_anim.py skytrip/0000000*.bin
  --names 00000000=latios,00000001=latias,00000002=may,00000003=brendan`.
  Clip names keep their original prefix (`pm0380a_...`, `rstr0001_...`).
- Rider Go-Goggles (v19): the dumped Soaring models of May and Brendan carry
  the ORAS Go-Goggles as their own material slot `mat3` (608 triangles covering
  the eyes, with the strap around the head). That mesh is what looked like a
  "scuba mask" on the riders' faces in earlier builds; it is part of the
  models, not a rendering fault. `CharDef::skipSlotMask` is `1u << 3` for both
  riders in `kCharDefs`, so `loadObjModel` leaves slot 3 out of the VBO and
  the faces show; body, hair, face and shoes (`mat4`) are kept unchanged and
  the Pokemon use 0. To show the goggles again, set the last field of the two
  rider entries in `kCharDefs` to `0u`.
- `source/anim.h` parses the JSON and evaluates tracks (step/linear/hermite
  scalar curves for "transform" bones, per-frame vector/quaternion samples for
  "transformQuaternion" bones). `source/skin.h` loads SKN1, poses the skeleton
  and blends vertices. Neither header uses 3DS APIs, so both are host-tested.
- `source/main.cpp` picks a clip from the current state and plays it at 30
  frames/s. Priority: menu `pmwait01`; flight: an active loop `pmflip01`, an
  active boost `speedup01`, X `pmup01`, Y `pmdown01`, Circle Pad right/left
  `pmturnR01`/`pmturnL01`, else `pmwait01`. The loop and boost clips follow
  the maneuver timers, not the buttons, and finish with the maneuver. The
  loop lasts 3 s (`FLIGHT_LOOP_TIME`) because that is `pmflip01`'s own length
  (90 frames at 30 fps), and the boost lasts 1 s (`speedup01`, 30 frames), so
  the game's own clips play at their authored speed instead of being
  time-stretched. Non-looping clips hold their last frame. Latios/Latias have no `pmwait01`,
  so their idle uses `pmwait02`. The deformed positions and skinned normals
  (v1.3) are written back into the VBO and flushed to the GPU.
- Clip changes crossfade: `animPoseIfChanged` freezes the currently displayed
  VBO pose into `Character::blendFrom` when the clip changes, then blends it
  with the incoming clip (sampled at the continuous frame) using a smoothstep
  curve over `ANIM_BLEND_TIME` (0.18 s), re-skinning every display frame while
  the fade lasts. The last blend frame lands exactly on the incoming clip's
  quantised pose, after which the 30 fps pose cache resumes. The crossfade
  blends positions only; normals are always those of the incoming pose (v1.3
  skins them, v1.2 rebuilt them from the blended triangles). Switching again mid-fade snapshots the blended pose and starts a
  fresh fade, so rapid input changes never pop.
- Data quirks handled in `source/skin.h`: the Waist bone's translation and
  rotation are root motion (the flip clip moves it ~830 BCH units away and
  back and pitches it over, ending turned 180 degrees), so it keeps its rest
  orientation and the clip's frame-0 position; the game's own flight state and
  loop camera supply that motion. Euler rotation keys near gimbal lock
  (Y = +-90 deg) are converted to quaternions and slerped between keys.
- Skinning units: the `.skin` inverse-bind matrices, rest pose and animation
  channels are in raw BCH units (the same units as the OBJ). `loadObjModel`
  therefore hands raw positions to `skinLoad`; `characterPose` converts the
  skinned result to model space with `(p - centre) * scale`, which since v1.1
  is fused straight into `skinDeformEx`. Feeding
  scaled positions to the skin made animated bones orbit pivots far from the
  mesh, throwing the Pokemon out of the camera view.
- The rider sits on the Pokemon's back, with no rider scaling and no sideways
  offset. All four characters use the same `CHAR_SCALE` (raw units to world
  units): 0.034 since v12, 0.045 in v9-v11. Each model is centred on its own
  bounding box (`loadObjModel` with `centerY`), so at 0.034 the Pokemon spans
  -0.43..+0.43 world units (0.85 tall) and the trainer (33.0-33.5 raw units
  tall) about -0.57..+0.57 (May 1.14, Brendan 1.12). The Pokemon's
  bounding-box top is its horn tips (Latios/Latias raw y 11.95 at the head),
  so seating the rider at `poke->model.maxY + rider->model.maxY` left it
  hovering ~0.24 world units above the back (at v11's 0.045 scale), and a
  scan of the whole central column of the posed mesh picked the animated
  chest and neck and still hovered up to ~0.22 above the surface under the
  rider's feet in some clips. Until v8 the seat was re-measured from the
  posed meshes every frame (lowest rider vertex, then the Pokemon's back
  under it), which made the seat value itself change with the clip and frame
  (about 0.81 in wait, 0.91 in climb, 0.79 in dive); on a clip change such
  as starting a loop or a dive the rider hopped up or down relative to the
  Pokemon. Since v9 the seat is one FIXED constant per rider in Pokemon model
  space (`CharDef::seatY`, returned by `riderSeatHeight`): the rider is
  rigidly attached at (0, seatY, 0) and keeps the exact same spot on the back
  in every animation - no clip or frame ever changes it. The constants are
  stored in raw BCH units times `CHAR_SCALE`, so rider, Pokemon and seat keep
  their proportions: `RIDER_SEAT_Y_MAY` (18.222 * `CHAR_SCALE` = 0.620 world)
  and `RIDER_SEAT_Y_BRENDAN` (17.778 * `CHAR_SCALE` = 0.604 world); they were
  0.82 and 0.80 at the old 0.045 scale. They were measured on the posed
  Latios mesh (sole on the rear back, pressed `RIDER_SEAT_SINK` 1.111 raw
  units in, averaged over 11 phases of each clip), so with the fixed seat the
  sole sits about 0.3..2.1 raw units (0.01..0.07 world at 0.034) inside the
  back in wait, flip, speed-up and the turns, up to ~3.3 raw (0.11 world)
  deeper during the climb clip (the animated back rises under the rider) and
  at most +1.03 raw (0.035 world) above it in Brendan's right turn (the back
  dips there) - the rider stays planted while the back surface moves slightly
  beneath it.
  The seat point (0, seat, 0) lives in Pokemon model space (`charPointWorld`),
  so the rider follows yaw, loop pitch, steering bank and the boost barrel
  roll.
  Each rider OBJ has five material groups
  (body, head, hair, and the two `*_sw_parts` overlay groups), and all five
  are mapped to their PNG textures.

## Sky and time of day
- Every theme shows the sky dome's opaque backdrop group (mat2) with the two
  cloud ring layers alpha-blended over it (v1.5). The backdrop is Day =
  `gfx/sky.png` untouched, and Morning, Evening and Night = their generated
  gradients (Night adds sparse stars).
- Clouds (v1.5): the dome's mat0 group (texture slot 0, `gfx/kumo_yoko_a2.png`,
  104 faces, the upper ring) and mat1 group (slot 1, `gfx/kumo_yoko_a1.png`,
  128 faces, the lower ring, u from -2.985 to -1.970 so REPEAT wraps it once
  around the ring) are RGBA textures whose alpha carries the cloud shape; the
  RGB of transparent texels is plain white. `drawSkyClouds` (called from
  `renderScene` right after `drawModel` draws the backdrop, before the land
  and ocean) re-centres the dome on the camera and draws every dome group
  except the backdrop with `GPU_SRC_ALPHA` / `GPU_ONE_MINUS_SRC_ALPHA`
  blending, `GPU_ALWAYS` depth without depth writes and no alpha test, so the
  cloud edges stay soft and the land, ocean and overlays drawn afterwards
  cover whatever part of the rings hangs behind or below the horizon. The
  pass sets its blend state explicitly on every call (it cannot inherit the
  opaque blend of `drawModel` pass 0).
- Cloud tint: each theme has a `cloudTint` which, like `skyTint`,
  `setMaterial` multiplies by the theme's `lightClr`. Effective cloud colour
  (cloudTint x lightClr): Morning 1.00/0.90/0.78 (warm white), Day
  1.00/0.98/0.92, Evening 1.00/0.53/0.28 (orange-pink sunset), Night
  0.24/0.31/0.70 (dim moonlit blue, so the clouds never turn white at night).
  The model's own vertex colours modulate the cloud RGB as authored (white,
  except 20 corners of mat1 at 101,247,247 after the v1.0 boost).
- History: v8 tried a per-theme `Theme::clouds` guard and v9 kept a Night
  guard, but the rings showed up as white bands on hardware; v10 removed them
  structurally (`stripSkyCloudLayers` in `sceneInit` zeroed the mat0/mat1
  vertex counts and marked them overlay-only, and `renderScene` had no cloud
  pass), which left every theme without clouds (the complaint that led to
  v1.5). v1.5 removes `stripSkyCloudLayers`: `findSkyBackdropGroup` only
  locates the mat2 group, the cloud groups keep all their triangles, and the
  blended pass above draws them in all four themes.
  The flight HUD's `Build:` line and the setup menu's `World:` tag (both read
  `3D v1.7` in this build; `3D v1.6` / `3D v1.5` / `3D v1.3` / `3D v1.2` / `3D v1.1` / `3D v1.0` in
  the earlier 1.x releases and `3D v25` in the pre-1.0 builds) tell this build
  apart from an older `.3dsx` left on the SD card.
- v11 adds the crater lava pool, creased smooth normals (land and posed
  characters) and the 0.18 s animation crossfade described above.
- v12 shrinks the characters (`CHAR_SCALE` 0.034, seats and sink scaled with
  them) and unifies the normal flight speeds on one cruise speed: forward,
  climb, dive and the steering arc at 8.8 world units/s, reverse at 90% of it
  (36 km/h), boost unchanged at 90 km/h.
- v13 goes after the frame rate: the land is tiled into 24-unit per-material
  chunks with bounding spheres and frustum-culled per frame (`buildLandChunks`,
  `landChunkVisible`, `drawLand` in `source/main.cpp`; 306 chunks on the
  bundled island, flight cameras draw 22-45% of the land vertices instead of
  all 135,381), the vertex shader drops from ~35 to 27 instructions
  (`data/vshader.pica`), and `computeCreasedNormals` averages unit face
  normals without a square root in the inner loop. Gameplay, speeds and
  visuals are unchanged.
- v14 adds the boost and loop visual effects described under "Current
  status": the boost wind tunnel (`fxBuildBoost`), the loop sparkle trail
  (`fxBuildLoopTrail`) and the loop completion ring/flash (`fxBuildLoopRing`),
  all drawn by `drawFlightFx` in `source/main.cpp` from two small dynamic
  vertex buffers. The effect windows are separate timers in `FlightState`
  (`boostFxTimer`, `loopFxTimer`) set by `Game_UpdateFlight`, so the renderer
  keeps drawing for a moment after a maneuver ends (the boost tail and the
  ring linger) without changing the gameplay timers. Gameplay is unchanged.
- v15 moves the boost wind tunnel behind the Pokemon: it used to spawn 5.2
  units ahead of the player and slide back past them; it now starts 0.45
  units behind the Pokemon and ends at the same point before the chase camera
  (`fxBuildBoost` in `source/main.cpp`). The slide rate rose from 0.92 to 2.9
  tunnel lengths per second so the wind still moves at ~7.7 world units/s.
  The loop effects, gameplay and timers are unchanged.
- v16 goes after the frame rate again, this time on the GPU fill path
  (see "Performance" below): every PNG texture is now mipmapped and
  sampled trilinearly (`loadPngTexture` uses `C3D_TexInitMipmap` /
  `C3D_TexGenerateMipmap` / `C3D_TexSetFilterMipmap`), and the ocean is
  drawn after the opaque land so the sea hidden under the island is
  rejected by the depth test before it is textured. Geometry, colours,
  gameplay and timers are unchanged.
- v17 is a CPU round (see "Performance" below) after the measured v16 `Perf:`
  lines showed the frame is bound by the ARM core, not the GPU: the creased
  normals of the posed characters use a prebuilt corner-to-source adjacency
  (`ShadeAdj`, `shadeAdjBuild`, `computeCreasedNormalsAdj`) with one
  reciprocal instead of three divisions per normal; the flight HUD draws
  straight into the bottom framebuffer with one cache flush per redraw
  (`drawFlightHud`, `hudInit`/`hudClear`/`hudGlyph`/`hudText` in
  `source/main.cpp`) instead of libctru's printf console, which flushes both
  framebuffers on every newline and in `consoleClear`; the flight text is
  built by `Game_FormatFlight` in `source/game.cpp`. The `Perf:` readout is
  now three lines (fps/cpu/wait/draw, logic/pose/hud, nrm/vbo/flush) so every
  line fits the 40-column bottom screen. The flight `Build:` line is now
  `Build: 3D v17   seat 0.62 (fixed)` (`0.62` May, `0.60` Brendan) and the
  Pokemon status line reads `Pokemon: drawing   Rider: drawing`. Gameplay,
  geometry and visuals are unchanged.
- v18 adds the New 3DS C-stick camera orbit (see "Flight controls" above):
  `CameraOrbit`, `cameraOrbitUpdate`, `cameraOrbitApply` and
  `flightCameraOrbit` in `source/main.cpp`. The orbit is a rotation about the
  Pokemon (yaw about world +Y, then pitch about the camera's right axis with
  `orbitRotateVec`) applied on top of the chase camera the renderer rebuilds
  from the flight state every frame, so the camera keeps tracking the Pokemon
  while orbited and after the 2 s delay's ease-back reaches zero. The flight
  `Build:` line and setup menu `World:` tag now read `3D v18`.
- v19 reworks the volcano and the riders' faces (see the bullets near the top
  and "Characters, skinning and animation"): the lava surface is built from the
  crater's own 18 floor triangles (54 vertices, 6% expansion into the walls)
  instead of the fixed 1.32-radius disc, with a new 128x128 crust-plate/crack
  texture drifting slowly at `LAVA_TILE` 2.40; 22 smoke puffs and 20 embers now
  rise from the lava, come out of the top of the volcano and are drawn as
  depth-tested billboards after the flight effects; and the riders' own
  Go-Goggles mesh (`mat3`, 608 triangles) is skipped so the faces show
  (`CharDef::skipSlotMask`, `1u << 3`, `0u` brings the goggles back). The
  flight `Build:` line and setup menu `World:` tag now read `3D v19`.
- v1.0 makes the BCH vertex colours actually show, and stronger: the PICA
  passes UBYTE vertex attributes to the shader as raw 0..255, not 0..1, so
  v25's `mul r1.xyz, r1, incol` was clamped to white and looked identical to
  v24. `data/vshader.pica` now multiplies by `inv255` (1/255, folded into
  the existing `myconst` bank because the PICA takes a constant only in
  source1, hence the `mov r2.xyz, inv255` first), and the `.col` RGB is
  boosted in memory at load (`VCOL_SAT` 2.4, `VCOL_GAIN` 1.25, `VCOL_GAMMA`
  1.35, brightness restored; see the Vertex colours paragraph). The
  bottom-screen Land line now ends `, vcol ok sky ok` (or `missing` / `bad
  size`) so a `.col` that did not reach the SD card is visible. Host tests:
  336 checks, 0 failed (colour means, spot values, water gain and the sky
  tint updated to the boosted values). `MiniSkytrip.3dsx` (390,748 bytes)
  carries the tag `3D v1.0` three times; the SD zip and
  `MiniSkytrip-v1.0-project.zip` carry this build. The `.col` tables and
  `tools/bch_vertex_colors.py` are unchanged from v25 (the tool still writes
  the unboosted BCH colours; the boost is applied at load).
- v1.1 is a CPU performance pass on top of v1.0 with no gameplay, geometry or
  layout changes (see "Performance" below): character skinning caches the
  clip-to-bone map per clip (`Character::clipBone`, `skinPoseLocalMapped`)
  instead of calling `animFindBone` (a `strcmp` scan of the clip) for every
  bone on every pose; only source vertices referenced by a kept VBO corner are
  skinned (`Character::usedVerts`; with the Go-Goggles hidden the trainer has
  about 27% unused vertices) and each vertex visits only its stored non-zero
  influences (`Skin::vInfl`, about 1.4 per Pokemon vertex and 1.2 per rider
  vertex instead of always four), with the centre/scale conversion fused into
  the same pass (the raw `deformed` buffer is gone); the 10 Hz flight HUD
  redraw clears only the text rows it uses instead of the whole 153,600-byte
  bottom framebuffer (one full clear after the setup menu); the volcano smoke
  and embers drop their per-particle-per-eye `powf`/`expf`/`sinf` calls in
  favour of two `sqrtf` (`vocPow07`), one `expf` per frame
  (`SmokePuff::warm`) and one `sinf` per particle per frame
  (`EmberSpark::flick`); and the Makefile builds with `-O3 -fno-math-errno`.
  Host tests: 336 checks, 0 failed (`asset_test`), and `char_test` / `sim`
  pass. `MiniSkytrip.3dsx` (422,932 bytes; larger than v1.0's 390,748 because
  `-O3` inlines and unrolls more code) carries the tag `3D v1.1` three times;
  the SD zip and `MiniSkytrip-v1.1-project.zip` carry this build. The frame
  rate on real hardware has not been measured for this build here; the
  `Perf:` lines show the effect on the console.
- v1.2 removes the setup-menu debug overlay: the two texture check squares
  in the top screen's corners (`buildAtlasCheck`, `g_atlasCheck`, no longer
  built or drawn) and the bottom-screen `Land v13: ...` diagnostic line
  (`g_landDiag`, plus the `vcol` state tracking that only fed it) are gone,
  as is the `top corners: L=slot0 R=slot2` label on the `World:` line, which
  now reads `World: 3D v1.2   Audio: on`. `Land: corrected (...)` and
  `Missing asset:` still appear on the bottom screen when relevant. Gameplay,
  geometry and visuals are otherwise unchanged. Host tests: 335 checks, 0
  failed (the atlas-check vertex-colour check is removed; the erase-flag
  check now compares the three `ground.png` loads texel for texel), and
  `char_test` / `sim` pass. `MiniSkytrip.3dsx` (421,476 bytes) carries the
  tag `3D v1.2` three times; the SD zip and `MiniSkytrip-v1.2-project.zip`
  carry this build.
- v1.3 is a CPU performance pass on top of v1.2 (see the v1.3 bullets in
  "Performance" above): character normals are skinned from the rest-pose
  creased normals (new `Character::restNrm` / `worldNrm`; `Skin` deformation
  of normals in `skinDeformEx`) instead of rebuilt every pose, the VBO write
  happens in one pass, and the flight HUD diffs rows and uses packed 64-bit
  glyph stores. The Perf readout's third line now reads `skin` (animation
  sampling + skinning) instead of `nrm`. Gameplay, geometry and layout are
  unchanged; lighting on strongly bent joints and crossfade normals can differ
  slightly. Host tests: 336 checks, 0 failed (the posed-normal check now
  verifies unit skinned normals that match `worldNrm` and stay within the
  crease of the rest-pose smoothing), and `char_test` / `sim` pass.
  `MiniSkytrip.3dsx` (422,936 bytes) carries the tag `3D v1.3` three times;
  the SD zip and `MiniSkytrip-v1.3-project.zip` carry this build.
- v1.5 is a visual bug-fix release on top of v1.3 (see "Sky and time of day"
  and the water paragraph above). Clouds: `stripSkyCloudLayers` is removed
  (`findSkyBackdropGroup` only locates the mat2 backdrop); the two cloud ring
  groups (mat0/mat1, slots 0/1) keep all 104 + 128 triangles, each theme gets
  a `cloudTint`, and new `drawSkyClouds` draws the rings alpha-blended over
  the backdrop from `renderScene` before the land and ocean. Ocean: the land's
  material-3 water group is now filtered by `landFaceIsSeaSheet` ("highest
  corner at or below sheet height + 0.10"), dropping 113 low sheet bevels and
  skirts that the v23 band test (-0.05..+0.10 on every corner) kept - 19 of
  them large flat navy triangles at the coast that showed over the open sea.
  The water group is 4484 sheet faces dropped / 336 inland faces kept (was
  4371 / 449), 1008 kept vertices, baked mean 95.485/176.076/212.705, gain
  2.671/1.448/1.199. Host tests: 329 checks, 0 failed (colour means,
  the water counts, the gain range and the chunk vertex total 121929 updated;
  new checks for "no large flat sheet triangle survives", the kept cloud
  groups/backdrop lookup and the per-theme cloud tints), and `char_test` /
  `sim` pass. `MiniSkytrip.3dsx` (422,940 bytes) carries the tag `3D v1.5`
  three times; the SD zip and `MiniSkytrip-v1.5-project.zip` carry this
  build.
- v1.6 is a single-bug texture fix on top of v1.5 (see the water paragraph
  above and "v1.6 changes" at the end): the south-east island showed a dark
  navy wedge in the water. Cause: the ocean mesh (`mat3`, `gfx/sea_b.png`) is
  one connected sheet whose coastal triangles bend up to follow the shore;
  the height rule of `landFaceIsSeaSheet` kept the raised ones (2 triangles
  off the south-east island at world x 192..207, z 141..147, and 10 off the
  south coast), and they were drawn with the water material as navy wedges.
  Fix: `landDropSeaSheet` now unions the water triangles by shared corner
  (positions quantised to 1/256 world unit, 3 corners per triangle sorted
  with `qsort`), marks every component that contains a sheet-level face and
  drops all its faces; components without one (inland lakes, ponds, waterfall
  faces) are kept. 4534 faces dropped / 286 kept (was 4484 / 336), 858 kept
  vertices (was 1008), baked water mean 84.810/172.295/217.231 (gain
  3.007/1.480/1.174), land after the drop 121779 vertices (was 121929). Host
  tests: 335 checks, 0 failed (water/chunk/colour literals and gain range
  updated; new check that no water face survives on the south-east island
  coast, x 184..214, z 134..154), and `char_test` / `sim` pass.
  `MiniSkytrip.3dsx` (434,556 bytes) carries the tag `3D v1.6` three times;
  the SD zip and `MiniSkytrip-v1.6-project.zip` carry this build.
- v1.7 is a one-bug texture fix on top of v1.6 (see the water paragraph above
  and "v1.7 changes" at the end): the rivers were pale-green ribbons because
  they were terrain triangles mapped to the light-green strip of `ground.png`.
  Fix: `landMoveRiversToWater` moves the 375 river faces (1125 vertices) into
  the water group (texture slot 3, `sea_b.png`) with flat up normals,
  world-tiled UVs (u = x * 0.13, v = z * 0.13) and the lake mean baked colour
  (85/172/217), so `drawLand` and `waterScrollUpdate` treat them as water.
  Water group 661 faces / 1983 vertices (was 286 / 858), water mean with the
  rivers 84.918/172.128/217.100 (gain 3.003/1.481/1.175), terrain group
  50007 vertices (was 51132), group total still 121779. Host tests: 348 checks,
  0 failed (new river-move checks: 375 river faces found and moved, terrain
  /water counts, groups between terrain and water shift down by 1125, overlay
  groups byte-identical, all 121779 vertices kept, tile UVs/normals/colour,
  main river 64 faces, second call is a no-op, scroll capture and gain with
  the rivers in place), and `char_test` / `sim` pass. `MiniSkytrip.3dsx`
  (436,736 bytes) carries the tag `3D v1.7` three times; the SD zip and
  `MiniSkytrip-v1.7-project.zip` carry this build.
- v25 adds the game's BCH vertex colours (see the Vertex colours paragraph
  above): `.col` tables for the land and the sky dome, loaded by
  `loadObjModel` into a new 36-byte `Vertex` colour attribute (v3, UBYTE4),
  multiplied into the lit colour by the vertex shader, and the inland water
  material gain `g_waterLandGain` that keeps the lakes at the tuned navy.
  `tools/bch_vertex_colors.py` regenerates the tables from a CTR Studio
  glTF export. Host tests: 336 checks, 0 failed (15 new colour checks).
  `MiniSkytrip.3dsx` (389,800 bytes) carries the tag `3D v25` three times;
  the SD zip and `MiniSkytrip-v25-project.zip` carry this build.
- v24 adds the game's own water material animation (see the Water animation
  bullet above). The material-animation BCH exported with the day and night
  maps animates the `sea_b` texture with a Vector2D `MaterialTexCoord0Trans`
  element: 400 frames, (0,0) to (1,1) linear on both axes. `waterScrollUV` /
  `waterScrollUpdate` now advance the UVs of the open ocean grid and of the
  land's water group by 1/400 of a repeat per frame at 30 fps (0.075
  repeats/s, looping every 13.33 s) before the scene is drawn; the land's
  river faces on the terrain atlas stay static. Host tests: 321 checks, 0
  failed, including the new scroll-offset checks. `MiniSkytrip.3dsx`
  (388,776 bytes) carries the tag `3D v24` three times; the SD zip and
  `MiniSkytrip-v24-project.zip` carry this build. The BCH vertex colours are
  explained in the vertex colours paragraph; v25 adds them.
- v23 restores the authored terrain atlas and rivers after comparing the
  user's ripped reference FBX and textures with the bundled data (see the
  atlas paragraph above). The v20/v21 mirrored-tile repaint and the v22
  generated stone / rock and river-to-`sea_b` remap are removed:
  `loadPngTexture(..., eraseFacades=true)` patches nothing, `ground.png` is
  uploaded texel for texel as authored (town collage, brown rock fill and
  pale river strip included), and `landKeepInlandWater` is replaced by
  `landDropSeaSheet`, which only compacts material 3 to its 449 inland water
  faces (4371 sea-sheet faces dropped) and leaves the terrain group
  byte-identical. `drawLand` still draws that water group with the v22 navy
  material. Host tests: 315 checks, 0 failed, including "all 65536 sampled
  atlas texels equal the raw PNG", "brown rock fill mean 156,124,97",
  "211 river faces on the authored pale strip", "terrain group byte-identical
  after the drop", "water group stable after a second pass" (the sheet height
  is measured once) and "chunks cover all 122268 vertices". `MiniSkytrip.3dsx`
  (388,332 bytes) carries the tag `3D v23` three times; the SD zip and
  `MiniSkytrip-v23-project.zip` carry this build.
- v22 (superseded by v23) had remapped the 211 white-atlas river faces of the
  terrain mesh onto `sea_b.png` inside the water group and repainted the
  collage / dirt regions with generated stone and rock noise. Those changes
  deviated from the game's own atlas and are reverted in v23; what v22 got
  right and v23 keeps is dropping the flat sea sheet, the 449 kept inland
  water faces drawn with the navy ocean material, and `landSeaSheetY` /
  `landFaceInSeaSheet`.

- v21 colour-matches the rocky landforms and the sea to the ORAS Soaring
  reference screenshots. The repainted rock tiles are graded as they are
  painted in (`repaintLandAtlasDirt`, `LAND_GRADE_*`): the pale rock tile
  becomes grey stone (Mossdeep platform renders ~105,106,97 vs ORAS 105,104,94)
  and the red-brown rock tile becomes dark brown (mesas and volcano slopes
  render ~86,64,46 vs ORAS 87,65,46). The ocean material in `drawOcean` is
  graded from bright azure (~42,146,248) to the ORAS deep navy (~14,76,139
  against ORAS's ~13,74,133); the emission term still keeps the sea visible at
  night. No atlas texel outside the two repainted regions is changed, the
  source rock tiles stay as authored, no mesh or UV changes, and the 3D
  building atlas (`house.png`, slot 2) is untouched. The flight `Build:` line
  and setup menu `World:` tag now read `3D v21`.
- v20 fixes the texture bug seen on hardware where rocky landforms showed flat
  dirt or house-facade pictures (see the terrain-atlas paragraph above):
  `repaintLandAtlasDirt` repaints the house-facade block with the pale
  blue-grey rock tile and the two flat dirt fills (the big square and the
  bottom-right patch) with the red-brown rock tile, both mirrored as they
  repeat; the dirt fills only where the pixel is dirt coloured. Mossdeep's
  raised platform, pillars and wharf now show pale rock instead of the facade
  collage, and the volcano / Mt. Pyre mountain, its shoulder mesas, the east
  rock and the NE outcrops show red-brown faceted rock instead of flat dirt.
  No other atlas tile, no mesh UV and no 3D building (slot 2, `house.png`) is
  changed. The bottom-screen Land line now ends in `rock` instead of `dirt`,
  and the flight `Build:` line and setup menu `World:` tag read `3D v20`.
- The sky dome model and cloud textures are loaded from the SD card as
  before (in v10-v1.3 the cloud groups were stripped before the first frame;
  since v1.5 they are drawn, see "Sky and time of day").
- The cloud rings were never the land border: the border around the land and
  water stays invisible in every theme.

## Performance

The main loop is paced by `C3D_FrameBegin(C3D_FRAME_SYNCDRAW)`, which waits
for the next vblank and for the GPU to finish the previous frame. The flight
HUD (since v17) prints a smoothed timing readout on three lines, refreshed
ten times a second (so the numbers lag a change by a second or two):

```
  20fps cpu 41.2 wait 13.6 draw  6.5
 logic  0.2 pose 36.2 hud  6.3 ms
 skin 21.4 vbo  8.3 flush  0.5
```

(that block is the measured v1.2 readout on an original 3DS with the 3D
slider at 0 - up to v1.2 the third line was labelled `nrm` and timed the
per-pose creased-normal rebuild; from v1.3 it is labelled `skin` and times
the animation sampling plus skinning of positions and normals)

(example values; the numbers printed are the measured ones, `ms` on the
second line applies to every timing on all three lines):

- `fps` - whole loop period, so it includes every wait.
- `cpu` ms - input, game logic, animation, skinning and HUD before
  `C3D_FrameBegin`, split on the second line into:
  - `logic` - input, game state, sound/music start and clip advance.
  - `pose` - animation sampling, skinning (positions and normals), VBO write
    and cache flush for the Pokemon and rider.
  - `hud` - drawing the bottom-screen text.
- `skin`, `vbo`, `flush` - the parts of `pose` (v1.3 line; up to v1.2 the
  first figure was `nrm`, the per-pose normal rebuild): `skin` = animation
  sampling plus skinning of positions and normals in `characterEvaluate`,
  `vbo` = writing the posed positions and normals into the VBOs, `flush` =
  `GSPGPU_FlushDataCache` of those VBOs.
- `wait` ms - time spent blocked inside `C3D_FrameBegin`: the vblank wait plus
  any time the GPU is still busy with the previous frame.
- `draw` ms - recording the command list and submitting it in `C3D_FrameEnd`.

A large `cpu` means the main processor is the limit; a large `wait` with a
small `cpu` means the renderer/GPU is the limit (most often with the 3D
slider turned up, since both eyes draw the whole scene). The measured v16
readout on an original 3DS with the 3D slider at 0 was `17-19 fps cpu 48-51
wait 9 draw 2-3 ms` (3D on: `17 fps cpu 51.4 wait 9.5 draw 3.0`; 3D off:
`19 fps cpu 48.1 wait 8.7 draw 2.3`), i.e. the ARM CPU is the limit, which
is what v17 works on. Timing uses `svcGetSystemTick` at its fixed 268.111856 MHz rate and
is only meaningful on a real 3DS (or a cycle-accurate emulator), not in the
host tests, which stub the clock.

Optimisations in place for the original 3DS/2DS: in steady play skinning runs
at the clips' authored 30 fps rather than on every 60 Hz display frame (the
0.18 s clip crossfade is the one exception), and
`C3D_FrameEnd(GX_CMDLIST_FLUSH)` flushes only the command list instead of the
whole linear heap. No New 3DS speedup is requested. The 45k-triangle land
mass, sky dome and ocean are static VBOs and are not rebuilt per frame; only
the 54-vertex lava lake rewrites its UVs per frame (a 1.7 KB flush). The v19
volcano plume is 22 smoke + 20 ember quads (252 vertices, 8 KB) written and
flushed once per scene pass (twice per frame with stereoscopic 3D on, like
the flight effects); its simulation is 42 particles of simple float maths per
frame, negligible next to the skinning work. The
v14 effect buffers are only written and flushed while their effect is active
(at most 156 boost vertices plus 120 loop vertices, 32 bytes each, and nothing
at all when neither effect is running). The
collision grid is built once at startup.

v13 adds three renderer changes for the frame rate, none of which change the
gameplay or the look:

- Land chunk culling. At load `buildLandChunks` reorders the land VBO (without
  changing a single vertex or triangle, just their order) into tiles of
  72-unit cells (24 * `LAND_SCALE` at v1.5) within each material group; each
  tile gets a bounding sphere,
  stored in `g_landChunks`. `drawLand` tests every chunk against the six
  frustum planes (extracted once per frame from the projection and view
  matrices by `frustumFromPV`) and skips chunks whose sphere is fully behind
  any plane, then binds a texture only when the chunk needs a different one.
  With the bundled island this gives 306 chunks (the table holds
  `MAX_LAND_CHUNKS` 384; if a land ever needs more, the cell size doubles
  until everything fits, so triangles are never dropped, and if allocation
  fails it falls back to drawing whole material groups). Typical flight
  cameras draw 22-45% of the 135,381 land vertices instead of 100%; the
  setup-menu orbit camera still draws ~98% because it sees the whole island.
  The host tests verify the tiling is a pure permutation, the spheres contain
  their vertices, the planes agree with clip-space `w +- x/y/z`, and that
  nothing visible is ever culled.
- Trimmed vertex shader. `data/vshader.pica` now takes `projection`,
  `modelView`, `lightVec`, `lightHalfVec` and `material` (four rows, already
  premultiplied by the theme light colour in `setMaterial`). It no longer
  renormalises the normal (every model matrix is a rotation plus translation,
  so unit normals stay unit) and no longer multiplies the lit colour by a
  separate light-colour uniform, bringing it from ~35 to 27 instructions.
- Cheaper creased normals. `computeCreasedNormals` stores unit face normals
  and compares `dot >= cos(crease)` directly, so the inner loop over
  neighbouring faces has no `sqrtf`; the averaged normal is normalised once
  at the end.

v16 adds two GPU fill-rate changes for the ~18 fps seen on hardware with the
3D slider at 0. Neither touches gameplay, geometry or the timers:

- Mipmapped, trilinear textures. `loadPngTexture` now allocates the full
  mip chain (`C3D_TexInitMipmap`), builds it in place from the swizzled
  level-0 texels (`C3D_TexGenerateMipmap`, same 8x8 Morton layout), flushes
  it (`C3D_TexFlush`) and selects trilinear filtering (`C3D_TexSetFilter`
  LINEAR/LINEAR plus `C3D_TexSetFilterMipmap` LINEAR). Without mipmaps the
  ocean plane (one `sea_b.png` tile every 75 world units out to 2400) and
  the land atlas at the horizon were sampled with LINEAR at extreme
  minification: every pixel fetched up to four texels sitting in different
  memory tiles, a texel-cache miss per pixel. The smaller mip levels are a
  few KB and stay in the texture cache. The generated sky gradients, lava
  and effect masks keep the non-mipmapped path (they are magnified, never
  minified).
- Ocean after the opaque land (`renderScene`). The opaque land chunks are
  drawn first (depth GEQUAL, depth write), then the ocean, so sea pixels
  hidden under the island are rejected before they are textured. The land's
  own flat sea sheet and every face that does not rise above it are dropped
  at load (`landDropSeaSheet`, v22; terrain left as authored in v23; the low
  sheet bevels go too since v1.5), so nothing at or below sea-sheet level is
  left in the land pass to float over the ocean; the inland water kept in
  that group (336 faces since v1.5) is drawn with the land pass in the navy
  water material;
  sea in front of the sunken coastal skirt still
  passes the depth test, so the picture is the same. The sky dome is still
  drawn first with depth func ALWAYS and no depth write, exactly as before:
  its vertices sit 42-942 units from the eye at v1.5 (the dome is scaled by
  0.008 * `LAND_SCALE` = 0.024 and keeps its authored origin, see the v1.5
  section at the end), while a camera at the flight border can be over 960
  units from the map centre with the far island edge another ~535 beyond, so
  drawing the dome last with a depth
  test would let its near part paint sky over the far terrain. The blended
  land overlays, lava, characters and effects keep their previous order.

v17 adds two CPU-side changes, aimed at the `cpu` window the v16 numbers put
the frame in (about 50 ms of a 59 ms frame at 17 fps):

- Prebuilt normal adjacency. `characterWritePose` re-runs the creased normal
  pass on every pose of the Pokemon and the rider (30 times a second, or more
  during a crossfade), and the old `computeCreasedNormals` rebuilt a
  linked-list adjacency (one `head` fill plus one `next` per VBO corner) on
  every call just to walk the faces sharing each source vertex. The VBO
  topology never changes, so `loadCharacter` now builds a `ShadeAdj` once
  (`shadeAdjBuild` in `source/main.cpp`): corners grouped per source vertex
  in the same descending-corner order the linked list used, plus a scratch
  face-normal array. `computeCreasedNormalsAdj` walks that and normalises
  with one reciprocal multiply instead of three divisions (`vdiv` on the
  ARM11 is slow), and a degenerate face stores a zero normal instead of
  taking a separate branch. On the bundled models the host asset test
  confirms the normals match the old pass (270/270 checks).
- Direct bottom-screen HUD. libctru's printf console calls `gfxFlushBuffers()`
  (two synchronous `GSPGPU_FlushDataCache` IPCs: top 192 KB and bottom
  153.6 KB) after every newline and in `consoleClear`, so the ~20-line
  flight HUD, redrawn ten times a second, issued roughly 18 of them per
  redraw, each stalling the CPU on the ARM11's write-back cache. In flight
  the HUD is now drawn straight into the bottom framebuffer with the
  console's own 8x8 font (`hudInit`/`hudClear`/`hudGlyph`/`hudText`/
  `drawFlightHud`), pixel-for-pixel the same glyphs and colours, and flushed
  once per redraw. The setup menu, which only redraws on input, and the
  host tests still use the printf path.

v1.1 is another CPU round, aimed at the `pose` and `hud` windows and at the
volcano's share of `logic`. The picture is unchanged apart from the HUD clear
area and the smoke/ember curves being computed in a slightly cheaper but
visually equivalent form:

- Cached clip-bone map. Every pose used to call `animFindBone` for every skin
  bone, a linear `strcmp` scan over the clip's tracks (50 bones x up to 50
  tracks per character per pose). `characterEvaluate` now resolves the map
  once per clip change into `Character::clipBone`, and `skinPoseLocalMapped`
  indexes it directly (`-1` = no track, use the rest pose).
- Only drawn vertices, compact influences, fused transform. The riders' hidden
  Go-Goggles leave a share of the trainer OBJ vertices unused by the VBO, so
  `loadCharacter` builds `Character::usedVerts`, the compact list of source
  vertices some kept VBO corner references, and `skinDeformEx` walks only that
  list (about 27% of trainer vertices are skipped; Latios/Latias use all of
  theirs). Each vertex also stores its non-zero influence count (`Skin::vInfl`;
  most vertices have one or two instead of four slots to test) and the
  `(p - centre) * scale` conversion to model space happens inside the same
  loop, so the separate `deformed` buffer and its extra pass are gone. The
  result is the same model-space position for every drawn vertex; the host
  asset test still checks the rest pose against the OBJ VBO, and `char_test`
  still shows all 14 clips moving each character as before.
- Row-only HUD clear. The flight HUD redraws ten times a second; it used to
  `memset` the whole 320x240 bottom framebuffer (153,600 bytes) each time
  before drawing about 20 text rows of 8 pixels each. `hudClearRows` now clears
  only the rows used now or on the previous redraw (one `memset` per 8-pixel
  text column, because the framebuffer is column-major), and the setup menu
  requests one full clear so no menu text survives underneath the flight
  HUD. The cache flush per redraw is unchanged.
- Cheaper volcano particles. `drawVolcanoFx` runs once per eye, so its
  per-particle `expf(-age * 1.1)` (smoke warm glow) and
  `sinf(age * 37 + phase)` (ember flicker) were computed twice per particle
  per frame, and `vocSmokeStep`/`drawVolcanoFx` called `powf(x, 0.7f)` for
  smoke growth and ember fade. Now `vocPow07` (x^0.75 via two `sqrtf`),
  `vocSmokeStep` keeps `SmokePuff::warm` updated from one `expf` per frame
  and `vocEmberStep` keeps `EmberSpark::flick` updated once per particle per
  frame; drawing only reads the stored values.
- `-O3 -fno-math-errno` in the Makefile: GCC inlines the hot skinning and
  normal helpers and unrolls the fixed-size matrix loops, and `sqrtf`
  compiles to the VFP instruction without the libm errno branch.

v1.3 is a CPU round driven by the v1.2 readout on hardware: `20 fps cpu 41.2
wait 13.6 draw 6.5 / logic 0.2 pose 36.2 hud 6.3 ms / nrm 21.4 vbo 8.3 flush
0.5` (3D slider at 0). `wait` 13.6 and `draw` 6.5 were not the limit; `pose`
(36.2 ms, of which 21.4 was the per-pose creased-normal rebuild) and `hud`
(6.3 ms smoothed, a redraw every tenth of a second costing roughly 12 ms) were.
The frame was CPU-bound at a 20 fps (50 ms) period, and the aim is `cpu` low
enough that `cpu + draw` fits inside two vblanks (33.3 ms, 30 fps):

- Skinned normals. Up to v1.2, every pose of the Pokemon and the rider ran
  `computeCreasedNormalsAdj` over the whole VBO (about 1,000 and 2,000+
  vertices): face normals for every triangle, then per corner an average of the
  neighbouring faces within the 60 degree crease. Since v1.3 each character
  keeps `Character::restNrm`, the creased smooth normals `loadObjModel`
  already computed for the rest pose, copied once per source vertex, and
  `skinDeformEx` (now `skinDeformImpl<WITH_NRM>` with the normals as an
  optional template parameter) transforms them with the weighted upper-left
  3x3 of the same skin matrices it applies to the positions and normalises
  the result - standard linear-blend-skinning of normals. The per-pose pass,
  `ShadeAdj`, `shadeAdjBuild`, `shadeAdjFree`, `computeCreasedNormalsAdj` and
  `Character::shade` are gone; the new buffers `restNrm` / `worldNrm` are
  allocated in `loadCharacter` and freed with the other scratch buffers. The
  lighting is the same kind of smooth shading, but on strongly bent joints
  (a 60-90 degree bend within one vertex's bone blend) a skinned normal can
  differ slightly from the v1.2 rebuild, and during a clip crossfade the
  normals are those of the incoming pose while the positions are still
  blended.
- Single VBO pass. `characterWritePose` writes each corner's position and
  normal in one loop (the crossfade still blends positions from
  `Character::blendFrom`) and then flushes the buffer once, so the old
  position write plus separate normal rebuild collapse into one pass over
  the VBO. The Perf breakdown's third line now reads `skin` (the timed
  `characterEvaluate`: bone pose sampling plus skinning) instead of `nrm`.
- Cheaper flight HUD redraws. `drawFlightHud` keeps the text of the last
  redraw (`g_hudPrevText`) and only clears and redraws rows whose text changed
  or that are no longer used - the character lines and the `Build:` row are
  static, and the Perf lines only change at their 10 Hz readout. Changed rows
  are cleared across the full 320-pixel width (`hudClearRow`; the v1.1
  `hudClearRows` only zeroed one framebuffer column of each 8-pixel text cell,
  leaving the rest to be overwritten), and `hudInit` prebuilds a packed
  bitmap per glyph (`g_hudGlyphBits`), so each glyph is 8 aligned 64-bit
  stores instead of 64 conditional 16-bit stores. The single full-framebuffer
  `GSPGPU_FlushDataCache` per redraw and the 10 Hz cadence are unchanged.

If the frame rate is still low with the 3D slider at 0, the three `Perf:`
lines say where the time goes: a large `wait` with a small `cpu` means the
GPU is the limit (vertex load or fill rate), while a large `cpu` points at
`logic`, `pose` or `hud`, and inside `pose` at `skin`, `vbo` or `flush`.

## Building

Platform-by-platform setup instructions (Arch, Debian/Ubuntu, Windows 10/11,
Windows 7 and macOS) with direct download links are in
[BUILDING.md](BUILDING.md).

Install devkitARM with the 3DS packages (`libctru`, `citro3d`, and libpng,
plus its bzip2/zlib dependencies). With `DEVKITPRO`
pointing at the installation (default `/opt/devkitpro`), run either:

```sh
make
```

or:

```sh
bash build3dsx.sh
```

Both produce `MiniSkytrip.3dsx` in the project root. Copy it to the 3DS SD
card and launch it through the Homebrew Launcher.

If `DEVKITPRO` is somewhere else:

```sh
DEVKITPRO=/path/to/devkitpro make
```

## Host-side checks

`bash tests/run_host_tests.sh` runs three steps:

1. Compiles the menu/flight logic and the collision module against a small
   libctru stub and simulates button presses, including the four time-of-day
   choices and soundtrack mapping, the altitude floor and collision clamping
   over synthetic obstacles.
2. Runs `tests/host/char_test.cpp`, which parses the four animation JSON files
   and `.skin` files and checks track evaluation, rest pose, and deformation
   bounds for every clip.
3. Tests the real asset files through the loaders in `source/main.cpp`
   (BCSTM soundtrack parsing, OBJ land/sky models, PNG textures). This needs
   libpng development files (`PNG_CFLAGS`/`PNG_LIBS`) and the generated
   `build/vshader_shbin.h` from a real build, and is skipped otherwise. The
   libctru/3DS stubs it links against live in `tests/host/asset_stubs.cpp`.
   Besides the asset loaders it checks the loop flight rig and chase camera
   (level, quarter, top, loop-down, bank, yaw, boom length and speed
   shortening, climb/dive pan in level flight and through a loop) and poses
   the skinned Latios through several clips to confirm the mesh stays in
   model space and the rest pose matches the loader VBO, that posing is
   skipped while the quantised 30 fps frame and clip are unchanged, and that
   a clip change starts a smoothstep crossfade from the displayed pose, runs
   every display frame, ends exactly on the incoming pose and resumes the
   pose cache. It also checks that land and posed character normals are
   unit-length creased-smooth normals within the 60-degree crease (not flat
   per face), builds the crater lava lake and texture and checks that the
   lake is the land's own 18 floor triangles (54 vertices, flat, normals up),
   reaches 2.60 from the centre (floor 2.45 x 1.06; the old disc covered only
   1.32), has area 7.95 x 1.06² and covers every sampled point of the floor
   including the ring beyond the old disc, sits 0.038 above the crater floor,
   and that the texture has dark crust and glowing cracks in all four
   quadrants, mean red ~123, seamless edges and time-scrolled UVs. It also
   checks the v19 volcano plume: the smoke mask fades to zero at the border,
   300 sampled spawn points all lie on lava, the plume is deterministic, all
   particles start at or above the lava, smoke rises above y 18 (rim ~15.4),
   puffs and embers recycle at the lava, embers jump ~4.5 above the lava and
   never fall below it, and the drawn smoke quads are upright billboards
   facing the camera; and that the rider VBOs contain no `mat3` (Go-Goggles)
   vertices while every other material's triangles are present. It also
   checks that Pokemon and riders share one scale, that it is `CHAR_SCALE`
   0.034 (smaller than v11's 0.045, 76% linear), that the seated pair is
   1.40..1.75 world units from the Pokemon's belly to the rider's head and
   under 32% of the ~5.4-unit tallest buildings (measured ~1.62 May, ~1.59
   Brendan), that each rider's seat is its fixed constant (`CharDef::seatY`:
   0.620 May, 0.604 Brendan, straight above the Pokemon with no X/Z offset,
   not the horn-tip bounding-box top), that the seat value never changes
   across all 11 sampled phases of all seven rider clips for both May and
   Brendan (drift 0.0000), that the rider's lowest posed vertex (sole) stays
   on or slightly inside the back under it in every sampled frame (measured
   world units at 0.034: -0.112..-0.011 May, -0.085..+0.035 Brendan; checked
   within -0.16..+0.06 scaled by 0.034/0.045), that the seat follows yaw,
   loop pitch and the boost roll, that `findSkyBackdropGroup` picks the mat2
   backdrop while the cloud ring groups (mat0/mat1) keep all their triangles
   on slots 0/1 (v1.5: `stripSkyCloudLayers` no longer exists), and that
   every theme has a cloud tint (Night's effective cloud colour stays dim).
   It also builds the flight collision grid from the real land model and
   checks the resulting floors (start/town/sea at the 6.0 minimum, volcano
   summit ~16.9, flank ~9.6, western ridge ~8.9, tallest east buildings
   ~6.8, hidden sea sheet ignored) and the loop-down rig clamp.
   The flight simulation checks
   hovering with no input, forward throttle, braking to a stop, reversing at
   36 km/h (checked as 85-100% of forward), X climb and Y dive at 1.76 levels
   per second (8.8 world units/s), a fresh flight measuring the consistent
   speeds directly (forward 8.8 units/s, reverse 7.92 = 90% of forward,
   climb and dive 8.8 units/s both ways, full-lock steering at 1.1 rad/s on
   an 8-unit radius while the arc is flown at 8.8 units/s, and a boost still
   over 1.3x cruise),
   the boost returning to a hover (with its 360-degree barrel roll turning
   through the burst and landing level), a 3 s loop, crossing the flight border
   (automatic U-turn, its bank, the HUD hint, control returning once back
   inside), and the altitude floor: diving to level 0, being pushed up over
   an obstacle, climbing clear and descending back onto it without passing
   through.
   For v13 it also checks the land tiling and frustum culling: the land is
   split into 306 chunks (`MAX_LAND_CHUNKS` 384), every chunk is whole
   triangles with the texture and overlay flag of its material group, the
   chunks partition every group contiguously and cover all 135,381 vertices,
   every vertex lies inside its chunk's bounding sphere, tiling is a pure
   permutation (a commutative hash per group matches before and after) and
   re-tiling an already tiled land gives the identical table; the frustum
   planes are unit length and their sides match direct clip-space transforms
   `w +- x/y/z` at 27 world points, and for flight-like, side and menu
   cameras no visible triangle lies in a culled chunk and the culled count
   stays within a per-triangle oracle bound (the flight poses draw 22% and
   45% of the land, the menu orbit 98%).
   For v14 the asset test builds the effect masks and dynamic buffers and
   checks the three 64x64 masks (four transparent-ended wind bands bright in
   the middle and dark between bands, sparkle core with clear corners, bright
   ring at 0.74 of the half-width with a dimmer centre), the shared flight
   frame (`flightRig` matches `flightLoopPosition`, the loop apex is twice
   `LOOP_RADIUS_UP` above the flight position, camera billboard axes are
   orthonormal), the boost geometry (26 streaks = 156 vertices, one wind band
   per streak, full alpha 0.66 mid-burst, fading in over 0.10 s and out at the
   end), the loop trail (nothing without a loop, 15 sparkles at +-120 deg,
   1 just after starting, newest sparkle on the loop circle) and the ring
   burst (off before `LOOP_FX_PRE` before completion, 12 vertices, radius
   1.93 at completion, alpha 0.95 / flash 0.85, fading out over the linger to
   zero), plus one `drawFlightFx` call with both layers active and idle.
   The flight simulation additionally checks the effect timers: tapping A/B
   arms `boostFxTimer` for the burst plus `BOOST_FX_TAIL` (1.28 s), the timer
   is still running after the boost ends and reaches zero; tapping R/L arms
   `loopFxTimer` for the loop plus `LOOP_FX_LINGER` (3.6 s), the ring window
   is closed mid-loop and open before completion, completion restarts the
   timer at 0.60 s, it expires after the linger, and Select / a new flight
   reset both timers to zero.

These checks do not replace building and running the `.3dsx` on a 3DS or
emulator; rendering, audio playback, CPU skinning on hardware, stereoscopic
depth, frame rate and the `Perf:` readout, and animation timing have not been
verified on a real console. In particular, how the lava lake, crust texture and
smoke/embers look and move (density, size, speed, how high the plume reads
against the rim), the riders' faces with the goggles hidden, smooth shading,
crossfade, the smaller character size and the new flight speeds look and feel
on the 3DS screen still need a hardware check, and so do the v14 boost wind
and loop sparkle/ring effects (their look, timing and frame cost). The
asset step additionally checks the BCSTM de-interleaving against the raw
files, the sky dome's V coordinates (backdrop and cloud layers keeping the
OBJ's V as loaded, compared against the raw OBJ `vt` values), the land's unflipped UV
ranges, the climb/dive pan directions, the ocean grid layout,
and the generated time-of-day sky rows.

## v1.5 changes
- Cliff UVs: 40 terrain (mat0) panels on the south-west coast carried whole-atlas UVs (u/v spanning 0..1 across each small panel), which drew the entire `ground.png` squashed into a few pixels - the rainbow smear along the cliff edge. `landFixCliffUVs` (source/main.cpp) finds them in the loaded VBO by their UV span (>= 0.5, no other terrain face comes close), works out the principal horizontal direction of the 40 panels, and remaps every corner in place onto the same rock-strata band and tiling as the coast cliffs around them: `u = 0.0442 * (bx*dx + bz*dz)`, `v = clamp(0.6147 + 0.0482 * by, 0.615, 0.745)` with b = vertex / `LAND_SCALE` (pre-scale OBJ units). The OBJ on disk is untouched; the count is kept in `g_landCliffFixCount` (expected 40).
- Clouds: the sky dome now loads with `keepOrigin` (new trailing flag on `loadObjModel`), so its authored origin is kept instead of the bounding box being centred. The baked horizon glow of `sky.png` sits at raw y = 0 and the lower cloud ring starts just above it; the old centring dropped the dome by half its height (~50.7 units) and pushed the lower ring below the horizon, which is what cut the clouds off at the sea line. The dome also scales with the world (`0.008 * LAND_SCALE` = 0.024), giving a lower ring (mat1) at 627..827 units radius, elevation -0.36..+14.0 degrees, and an upper ring (mat0) at 442..714 units, +7.5..+22.4 degrees, with the backdrop (mat2) from -49.9 to 354 units.
- Scale: `LAND_SCALE` 3.0 in `source/game.h`. The land, sky, lava lake, ocean tiling and every world-space distance are built at 3x, while the characters (`CHAR_SCALE`), the rider seats, the chase camera boom/target/floor, loop radius and stereo settings stay as they were - the island, towns, trees, cliffs and volcano are three times larger relative to the player models.
  - land loaded at `0.005 * LAND_SCALE`; island spans about -225..366 in x, -132..219 in z, max radius ~426, tallest terrain ~46.3 units;
  - `FLIGHT_BORDER_RADIUS` 960, `FLIGHT_ALTITUDE_STEP` 15, `FLIGHT_MIN_Y` 18, `FLIGHT_CLEARANCE` 4.5, `FLIGHT_WORLD_PER_KMH` 0.66 (cruise 26.4 units/s, reverse 23.76, boost 59.4, climb 1.76 levels/s, turn 1.10 rad/s), `FLIGHT_TURN_RADIUS` 24;
  - collision grid 576x576 2-unit cells over +-576 (`WORLD_GRID` / `WORLD_HALF_EXTENT`), static table still 1.33 MB;
  - ocean grid 17x17 vertices over +-2400, step 300, `OCEAN_TILE` 75 (4 tiles per step), 1536 vertices; `OCEAN_Y` 0.10 and `CAMERA_FAR` 2000 unchanged;
  - land chunks of 72 units (`LAND_CHUNK_CELL`); `buildLandChunks` now counts the actual buckets with the same key function as the packing pass before choosing the cell size. The old bounding-box estimate was a little low at the new scale, the 384-chunk table filled up and the last tiles were silently dropped (host test: 121836 of 121929 vertices); with the exact count the island packs into 145 chunks and every vertex is covered again;
  - `SEA_SHEET_ABOVE` 0.30; lava lake `LAVA_X/Z/Y/FLOOR_Y/FLOOR_RADIUS/FALLBACK_RADIUS/TILE` all x3 (lake around (-65.55, 27.24, -75.82), tile 7.2 units; edge expand, triangle count, segments and crust scroll unchanged);
  - menu orbit camera radius 450, height 216 +- 30 (target y 18); flight start (0, 93, -90);
  - volcano smoke and embers: spawn offsets, velocities, sizes, gravity and drag all x3.
- Host tests: `tests/host/asset_test.cpp` loads the land at `0.005 * LAND_SCALE`, runs `landFixCliffUVs`, and checks the remap (40 panels found and rewritten, no terrain triangle left with a UV span >= 0.5, every remapped corner's V in 0.615..0.745 and tiling U) as well as the sky origin (dome from -49.94 to 354.01, lower ring -4.4..157.3 units, upper ring 90.6..231.8). The land, water sheet, chunk, collision-floor, culling-pose, ocean, lava, smoke/ember, sim speed, border and obstacle expectations are rescaled to `LAND_SCALE`, and `sim.cpp` checks the synthetic obstacle at scaled coordinates. Result: asset_test 334 checks, 0 failed; sim FLOW TEST PASSED; char_test CHARACTER TEST PASSED. (All three still need the user's hardware check for look and frame rate; the per-vertex land UV min/max table, facade row share and a few v1.4-era narrative numbers in this README describe the scale-1 land and were left as history.)

## v1.6 changes
- Bug: a dark navy wedge in the sea next to the south-east island (reported from a top-screen screenshot). The wedge was not a terrain or atlas problem: the island's own rock, grass and building faces sample the right parts of `ground.png` / `ground_grass.png` / `house.png`. It was two triangles of the land model's water material (`mat3`, `gfx/sea_b.png`, 4820 faces in the OBJ) that belong to the ocean sheet mesh. The sheet lies at world y 1.730 but its coastal triangles bend up to the shore; those two triangles have an apex at y 3.88 (raw OBJ y 223.4 against sheet y 80) and corners at (191.91, 141.20), (199.59, 147.13), (199.06, 145.71), (207.38, 145.86). The height rule in `landFaceIsSeaSheet` (a face is sheet when its highest corner is at or below sheet height + 0.30 at `LAND_SCALE` 3) kept them, because a raised coastal triangle rises above that band, so they were drawn with the water material as a navy wedge in the sea.
- Fix (`source/main.cpp`, `landDropSeaSheet`): besides the height rule, the filter now looks at which water triangles are connected. Every corner of every `mat3` triangle is quantised to 1/256 world unit and sorted (`SeaVert`, `seaVertCmp`, `qsort`), triangles that share a corner are joined with a union-find (`seaSetFind`, `par`), and every connected component that contains at least one sheet-level triangle is treated as ocean and dropped whole (`compSheet`). Components with no sheet-level face - genuine inland water - are kept as before. Workspace for the sort/union is allocated for the call and freed again; if allocation fails the old height-only rule is used.
- Effect on this island model: of the 13 `mat3` components, the ocean sheet (4447 faces, 4421 flat at the sheet and 12 raised - the 2 south-east triangles above and 10 more off the south coast at x -25..0, z -113..-104) is dropped whole; a separate 87-face coastal `mat3` piece in the south-west (x -156..-129, z -97..-72; 49 flat faces and 38 raised that used to survive) is also dropped, since it lies on the sheet; the 11 remaining components (lakes, ponds, waterfall faces, 0..96 faces each) have no sheet-level face and are kept. Totals: 4534 sheet faces dropped, 286 inland water faces kept (858 vertices, y 2.48..7.08), land after the drop 121779 vertices (was 121929). The 113 low bevels of v1.4/v1.5 are part of the same ocean component and stay dropped.
- Host checks (`tests/host/asset_test.cpp`): water counts (4534 dropped, 286 kept, 858 scroll vertices, 286 x 3), the water colour mean 84.810/172.295/217.231 with gain 3.007/1.480/1.174, the non-white corner threshold and the post-drop vertex total 121779 are updated; a new check confirms no kept water face touches the south-east island coast (x 184..214, z 134..154). Result: 335 checks, 0 failed; `sim` FLOW TEST PASSED; `char_test` CHARACTER TEST PASSED.
- Build: `MiniSkytrip.3dsx` 434,556 bytes, tag `3D v1.6`; zips `MiniSkytrip-SD.zip` and `MiniSkytrip-v1.6-project.zip` repacked.
- Not verified on hardware: the sandbox has no 3DS, so the wedge removal itself needs a look on the device (fly to the south-east island; the lakes on the main island should still show water).

## v1.7 changes
- Bug: the rivers showed no water - they rendered as pale-green ribbons (reported from top-screen screenshots near Route 120 / Fortree and around the town with the bridge and the big lake). The lakes, ponds and the ocean were already fine: those come from the material-3 water group (`sea_b.png`) or the ocean plane. The rivers are not part of the water mesh at all: the land OBJ draws them as flat terrain triangles (`mat0`, `ground.png`) whose three corners all map the speckled light-green strip of the atlas (u 0.285..0.615, v 0.724..0.812; the screenshot's ribbon colour 121,211,113 matches that strip). So the coast, plains and hills showed the river courses painted like grass instead of water.
- Fix (`source/main.cpp`, `landMoveRiversToWater`, `landFaceIsRiver`): called once from `sceneInit` after `landDropSeaSheet` and before `buildLandChunks`. Every terrain face whose three corners fall in the river UV band is moved out of the terrain group and appended to the water group (texture slot 3, `sea_b.png`, not overlay). The VBO is only rearranged in place: the terrain group is compacted in place (rivers copied to a temporary buffer), the grass and house groups between terrain and water shift down by the moved vertex count with `memmove`, the river vertices are written into the freed space at the end of the water group, and the overlay groups after water keep their offsets. The new river vertices get the original positions and y, a flat up normal (0,1,0), world-tiled UVs `u = x * 0.13`, `v = z * 0.13` (texture repeats per world unit, the same density as the lake faces) so the v24 `sea_b` scroll flows along them, and the rounded mean baked colour of the kept lake water (85,172,217) so the water material gain `g_waterLandGain` is almost unchanged. If memory runs out, or the groups are missing, the model is left untouched.
- Effect on this island model: 375 river faces in 9 separate ribbons (total area 776 square world units): main river 64 faces, x 24.5..138.8, z 14.4..36.7, y 1.73..7.99 (the long river through the centre seen in the screenshots); 72 faces, x -120.5..-93.9, z 76.2..86.6; 66 faces, x -92.8..-89.5, z 90.3..118.1; 41 faces, x -148.9..-133.6, z 62.4..73.1; 37 faces, x 91.5..166.5, z -32.2..-17.2; 36 faces, x -90.8..-74.1, z 72.0..81.6; 22 faces, x -36.4..-10.7, z -107.4..-78.3; 20 faces, x -159.5..-116.3, z -42.1..-33.1; 17 faces, x -173.9..-160.8, z 32.6..50.7. The steep dark-green/rock-strata faces next to the strip (v mod 1 near 0.70..0.72) are left in the terrain group. Totals: terrain group 50007 vertices (16669 faces, was 51132), grass 27798 and house 14991 (offsets moved down by 1125), water group 92796..94779 with 1983 vertices (661 faces: 286 lake + 375 river, was 858), overlay groups unchanged at 108381 and 135339, group total still 121779 vertices. Baked water mean with the rivers 84.918/172.128/217.100, gain 3.003/1.481/1.175. Rivers no longer take part in the flight collision field (texture slot 3 is skipped by `buildLandCollision`), the same as the lakes.
- Host checks (`tests/host/asset_test.cpp`): new "Rivers (v1.7)" block - 375 river faces found in the terrain group, `landMoveRiversToWater` returns 1125, terrain group 50007 vertices with no river face left, water group first 92796 / count 1983 / 661 faces, grass and house ranges shift down by 1125 and stay byte-identical, overlay ranges stay at 108381 and 135339 and stay byte-identical, all 121779 vertices kept, the 375 moved faces have world-tiled UVs, up normals and lake-mean colour, the 64-face main river is among them, a second call is a no-op, and `waterCaptureLandUVs` captures 1983 vertices within the 4096-vertex table with gain 3.003/1.481/1.175. Result: 348 checks, 0 failed; `sim` FLOW TEST PASSED; `char_test` CHARACTER TEST PASSED.
- Build: `MiniSkytrip.3dsx` 436,736 bytes, tag `3D v1.7`; zips `MiniSkytrip-SD.zip` and `MiniSkytrip-v1.7-project.zip` repacked.
- Not verified on hardware: the sandbox has no 3DS, so the river water look needs a look on the device (fly over the long river near the town with the bridge and around Route 120 / Fortree; the lakes and ponds should still look as they did).

## v2.0 (release, tag `3D v2.0`)

- **Blue pathways fixed**: the terrain mesh's 394 ribbon faces that sample the
  light-green grass-lane strip of `gfx/ground.png` (u 0.285..0.615,
  v 0.724..0.812: a grass path with darker zigzag borders; 8 ribbons winding
  between the towns, two of them flat at a single height) are the map's grass
  paths.  v1.7 had moved those faces into the water group (slot 3,
  `sea_b.png`, navy water material) as "rivers", which made the paths render
  as blue ocean ribbons (reported from the device).  v2.0 no longer moves
  them: `landMoveRiversToWater`, `landFaceIsRiver` and the `RIVER_*`
  constants are removed, and the faces stay in the terrain group with their
  original atlas UVs, normals and vertex colours, drawn with `ground.png`.
  The water group still holds the real inland water kept by
  `landDropSeaSheet` (783 faces, 2349 vertices: lakes, ponds, waterfalls),
  drawn and scrolled with `sea_b.png` as before (gain 3.636/1.551/1.193 from
  the lake mean).
- **Cirrus edge softened (reverted to the authored cap)**: the full-sky
  stretch of the high wispy layer (slot 2, kumo_top,
  `gfx/hare_kumo_ue.png`) looked like a disc of wispy lines, so
  `tools/v19_gltf_sky.py` again outputs the authored zenith cap (raw y
  9598..13669, radius 0..20448, face count 220, positions and UVs
  untouched).  Instead of adding geometry, the converter now writes a radial
  fade into the `.col` alpha of the slot 2 vertices: full alpha inside
  0.55 x rim radius, smoothstep down to 0 at 0.98 x rim radius, so the
  outer cloud rings dissolve into the sky and the circular rim is gone.
  The vertex shader (`data/vshader.pica`) now multiplies the output alpha by
  the vertex alpha (v3.w / 255) as well as the RGB; every other `.col` table
  (land, ship, the other sky layers) keeps alpha 255, so only the cirrus
  layer changes.
- **Ocean reaches the horizon**: the camera-centred sea grid spans +-2400,
  but the far clip plane (2000) cut the flat sea ~5 degrees below the true
  horizon, leaving a band of clear colour ("blue void") between sea and sky
  from flight altitude.  `drawOceanHorizon` (called after the sky and before
  land/ocean/ferry) projects two sea-plane directions at infinity through the
  current view and projection and fills the NDC region below that vanishing
  line down to -3 with one quad in the far ocean's colour: white texture,
  water material (kWater*) scaled by the mean of `gfx/sea_b.png`
  (145/228/252), normal = world up in view space, depth test and write off.
  The land, sea grid, ferry and characters drawn afterwards cover it where
  they exist, so it only fills the band the grid cannot reach.  The quad's
  corners are found in citro3d's top-screen rotated clip space (display up =
  clip x, display right = -clip y) and then converted to world-space
  vertices at a fixed view depth (50), so the pass draws with the ordinary
  view matrix and the scene's own projection and follows pitch, banking and
  both stereo eyes.  (The first v2.0rc attempt drew the quad in raw NDC with
  a swapped-in identity projection; that left no pixels on the device - its
  clip-space z sat at +0.5, outside the -1..0 depth range citro3d's
  PerspTilt maps near..far into - so the fill now never touches the
  projection uniform.)
- **Fill diagnostic removed**: the temporary fourth Perf line (`Sea fill:
  active, top row N` / `SKIPPED (...)`) and the `g_seaFillState` /
  `g_seaFillRow` plumbing behind it are gone now that the device test
  confirmed the horizon fill works; the Perf block is back to three lines.
- Host tests: `asset_test` 366 checks, 0 failed.  The old v1.7 river-move
  checks are replaced by path-ribbon checks: the terrain group (slot 0,
  `ground.png`) keeps all 18,364 faces including the 394 path faces on the
  light-green strip with atlas UVs (world-tiled 0, lake-coloured 0) and their
  authored bright grass colours (mean 0.885/0.948/0.950); the water group
  holds only the 783 inland water faces; `waterCaptureLandUVs` captures the
  2349 water vertices with gain 3.636/1.551/1.193 from the lake mean.  The
  horizon-fill checks remain: cirrus back at the authored cap height with rim
  alpha 0, inner alpha 255 and mid-level fade vertices, other sky layers
  opaque; horizon fill buffer, vanishing-line edge, quad extents, far-ocean
  edge below the line, world-up normal, clip-space depth range -1..0,
  realistic flight camera (fill top row ~76 above the sea edge row ~98) and
  the stereo eye projection.
- Build: `MiniSkytrip.3dsx` 433,756 bytes, tag `3D v2.0` (string present 3
  times); zips `MiniSkytrip-SD.zip` (embedded 3DSX + regenerated sky dome)
  and `MiniSkytrip-v2.0-project.zip`.
- Device status: the release candidate was tested on hardware by the project
  owner (the v2.0rc horizon fill and the path-ribbon fix were confirmed, and
  the temporary `Sea fill:` diagnostic was removed before release) and
  approved for release as v2.0.  The sandbox has no 3DS and no emulator, so
  frame rate and visuals are verified on the device only.  Copy
  `MiniSkytrip-SD.zip`'s `MiniSkytrip/` folder to the SD card; the build line
  reads `3D v2.0`.

## v1.9

- **Sky gradient from the game's own file**: every time of day now builds its
  sky dome texture from one strip of `gfx/sky.png` (the sky gradient file):
  Day col 4, Morning col 20, Evening col 32 (the sepia dusk strip shown in the
  reference Evening screenshot), Night col 56.  The framebuffer clear colour is
  that strip's horizon row.
- **Full sky dome from `sky_trip_map.gltf`** (`models/skytrip_sky.obj`, built by
  `tools/v19_gltf_sky.py`): six groups - kumo_yoko_a2, kumo_yoko_a1, kumo_top
  (high wisps, `gfx/hare_kumo_ue.png`), horizon glow band (`gfx/horizon.png`),
  the star field (`gfx/star.png`) and the opaque gradient backdrop.  The stars
  and all three cloud layers are drawn in every theme (stars first, then
  clouds, then horizon glow), so clouds and stars stay visible at Night.
- **Light animation in every theme**: the light curves of the game's light
  file (`3 - maybe sky gradient.bcres`, CANM LightAnimation, sampled by
  `sampleLightAnimation`) are applied by `setMaterial` to ambient, diffuse,
  specular and emissive for Morning, Day, Evening and Night.  Each theme's
  base colours are stored pre-divided by its curve key so the keyframe result
  is the tuned brightness; Night stays moonlit and the town facade atlas
  (`gfx/house.png`) gets a warm emission (`bldgEmi`, `setMaterialLamps`) so
  towns stay lit after dark.  Water, lava and effects bypass the curve
  (`setMaterialUnmapped`) and sky passes use raw tints (`setMaterialRaw`).
- **Ferry wake**: fixed the scroll direction of the `Comb3` wake plane
  (ship.json Y 0 -> 1 is +glTF v; OBJ vt = 1 - v, so the engine scrolls
  `base - scroll`).
- New SD files: `gfx/hare_kumo_ue.png`, `gfx/horizon.png`, `gfx/star.png`,
  `models/skytrip_sky.obj`, `models/skytrip_sky.col`; the old
  `models/ad45_rs_flight_lati_map_hirusora.*` dome is no longer used.

## v1.8 changes
- Land rebuilt from the converted `sky_trip_map.gltf` via `tools/v18_gltf_land.py`: 48,989 faces in the same 6 material slots (18,364 / 9,653 / 5,593 / 5,926 / 9,131 / 322), 53,254 OBJ vertices, vertex colours from `COLOR_0` written into the `.col`, `vt = 1 - glTF v`. This restores the objects the old OBJ lacked (including Mossdeep Space Center's tower at its in-map position). `loadObjModel` gained a trailing `const float* centre` argument and `sceneInit` passes `kLandCentre` (raw 2394.35, -35.3077, -441.7, the old export's bounding-box centre) so the wider far-sea sheet in the glTF does not shift the island against the LAND_SCALE constants. All loose textures in `models.zip` are pixel-identical to the ones already in `gfx/` (only the ship textures are new). With the glTF UVs `landFixCliffUVs` finds 0 whole-atlas panels (the old 40-panel remap is no longer needed), the ocean sheet is 5133 faces, 793 inland water faces are kept, 394 river faces are moved to the water group by `landMoveRiversToWater` (1182 vertices), and the colour/totals checks are updated to the new model (water mean with rivers 70/164/214) - see `tests/host/asset_test.cpp`.
- Ferry (new): `models/ship.obj` (+ `.col`) converted by `tools/v18_gltf_ship.py` from `ship.gltf` (122 vertices, hull + cabin in slots 0/1, 16-triangle wake plane in the overlay group), with `gfx/ship_01.png` and `gfx/ship_a_01.png` (flat colour + binary-alpha wake, as in the source textures). In `source/main.cpp`: `g_ship`, `g_texShip`, `shipPose`, `shipWakeUpdate`, `drawShip`; the ferry loops every 46 s between the small dock on the west mainland's south coast (raw -8550, 4380) and the water north of Dewford's north shore (raw -8700, 10080), easing across, dwelling at both ends, turning around and bobbing on the sea (y = OCEAN_Y + 0.06 + 0.10 sin(1.1 t)); the wake's V is scrolled 0->1 per 3.33 s (`ship.json`, Comb3 V scroll over 100 frames) from the saved base V (`SHIP_WAKE_SCROLL` 0.30/s). Pass 0 draws the opaque hull after `drawOcean`, pass 1 draws the blended wake after the land overlays. If `models/ship.obj` is missing the scene still runs (like a missing sky dome).
- Lower-screen map strip: `incoming/a255/00000000.bin` is `skytrip_lower.bclyt`, the original Soaring 2D layout archive. It holds two CGFX/BCLYT layouts: the lower screen (320x240 RootPane, picture `map` 320x240, picture `hero` 30x30 centred at 0,0, textures `hero.bclim`/`map.bclim`) and the upper HUD (400x240, message window `wnd1` 400x60 at the bottom, `a_button` prompt, text panes, font `cbf_std_kujira.bcfnt`), plus CLIM entries for the images. The engine has no BFLYT/CGFX renderer and the embedded map bitmap is not stored in a form that decodes to an image, so the layout is used as the specification of the lower screen: `formatMapLines` (called from `drawFlightHud` with `sceneTime`) draws a 40x4 glyph map in the four console rows the text HUD leaves free, centred on the player ('@' always at column 20, row 2, like the layout's centred hero marker), 28 world units per cell (+-560 in X, +-56 in Z around the player, inside the +-576 collision grid), sampling `World_TerrainHeight`: space = sea, '.' = land, '^' = high ground (>= 60), 'F' = the ferry while it is inside the strip. North (+Z) is up. The strip is rebuilt with the 10 Hz HUD redraw and row-diffed like the text lines.
- The three bcres files are not a sky gradient: `1 - scene light.bcres` is a zeroed H3D scene-light env, `2 - fog.bcres` is a CFOG fog (white, ~0.744 density, 168/712), `3 - maybe sky gradient.bcres` is a CGFX light lookup-table set with two 120-frame animations. The sky stays the real `gfx/sky.png` (Day) plus the built-in Morning/Evening/Night gradients (`makeSkyGradientTexture`), and the cloud rings keep being drawn by `drawSkyClouds` in every theme.
- Host tests: `asset_test` 360 checks, 0 failed (including three new map-strip checks: 4x40 rows, single centred '@', 41 land cells near the start, north-up); `sim` FLOW TEST PASSED; `char_test` CHARACTER TEST PASSED.
- Build: `MiniSkytrip.3dsx` 438,912 bytes, tag `3D v1.8` (string present 3 times); zips `MiniSkytrip-SD.zip` and `MiniSkytrip-v1.8-project.zip` repacked (the SD zip now carries `models/ship.obj`, `models/ship.col`, `gfx/ship_01.png`, `gfx/ship_a_01.png` and the rebuilt land). The v1.7 project zip was removed.
- Not verified on hardware: the sandbox has no 3DS and no emulator, so the ferry's route/scale, its wake, the rebuilt land and the map strip still need a look on the device. The ship/land assets must be copied from the new `MiniSkytrip-SD.zip` (the old SD card contents do not contain the ship files); the build line on the settings screen should read `3D v1.8`.
