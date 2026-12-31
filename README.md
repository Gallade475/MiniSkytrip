# MiniSkytrip

A homebrew attempt to recreate the "Soaring" minigame from Pokémon Omega Ruby
and Alpha Sapphire for the Nintendo 3DS. Built and tuned for the original
3DS/2DS hardware (no New 3DS-only clock or cache speedup is used).

## Current status

Version 1.0: the full loop is playable - setup menu, free flight over the
island with collision, loops, boosts, the four times of day with their
soundtracks, animated rider and Pokemon, and the game's own BCH vertex
colours. It is still a homebrew recreation, not the finished minigame.
The build tag reads `3D v1.0` (setup menu `World:` line and flight HUD
`Build:` line).

- Setup menu on the bottom screen: Brendan/May, Latios/Latias, and
  Morning/Day/Evening/Night. Select goes back while preserving earlier choices;
  Start exits the app.
- Top screen: the OBJ landmass (`models/ad45_rs_flight_lati_map_hiru.obj`) and
  the sky dome (`models/ad45_rs_flight_lati_map_hirusora.obj`) are rendered
  with Citro3D using the PNG textures from `gfx/`. Only the dome's opaque
  backdrop group is drawn; its cloud ring layers are stripped at load (v10),
  so no white rings appear in any time of day. In the menu the camera slowly
  orbits the map; in flight it follows the Pokemon along its path.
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
  seated pair reaches about 1.6 units - 30% of the tallest buildings (~5.4
  units) instead of the previous ~2.1 units (40%). The rider seat shrinks with
  them, so the rider stays planted on the same spot of the back.
- Consistent movement speeds (v12): every normal flight direction moves the
  Pokemon at the same world speed, `FLIGHT_CRUISE_SPEED` 8.8 units/s (40
  km/h) - forward, climb (X) and dive (Y) vertically, and steering (Circle
  Pad X: full lock turns at 1.1 rad/s, the cruise speed on an 8-unit
  radius). Reverse is only a little slower: 36 km/h (`FLIGHT_REVERSE_SPEED`
  7.92 units/s, 90% of forward; it used to be half speed, 20 km/h). The A/B
  boost stays the one faster move (90 km/h, 19.8 units/s for 1 s).
- Frame-rate work (v13), aimed at the ~11 fps seen on hardware: the land mesh
  is reordered once at load into per-material tiles of 24-unit cells with a
  bounding sphere each (306 chunks for the bundled island; the table holds
  384, and the cell size doubles if a land ever needs more), and every frame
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
  ocean grid (19x19 vertices, +-1800 units, `gfx/sea_b.png` tiled every 25
  units) follows the camera, snapped to a 200-unit grid (8 tiles per step) and
  reaching well toward the 2000-unit far plane so the sea meets the horizon
  without a visible edge or sliding. Its material is graded deep navy in v21
  (`drawOcean`: ambient 0.017/0.062/0.134, diffuse 0.075/0.260/0.476,
  emission 0.010/0.042/0.090), matching the reference ORAS sea (~13,74,133 on
  the 3DS) instead of the old bright azure (~42,146,248); the emission term
  still scales with the time-of-day theme so the sea stays visible at night.
  Since v22 the ocean material (`kWaterAmb/Dif/Spe/Emi`) is shared with the
  land's inland water. The land model's material-3 mesh is not only that flat
  sea sheet: it also holds the lakes, ponds and waterfall faces that rise
  above it. Since v23 `landDropSeaSheet` (called once after the land loads)
  drops only the 4371 flat sea-sheet faces from material 3 and keeps the 449
  inland water faces; the terrain mesh is left exactly as authored, so its
  211 river / waterfall faces render with the pale town-on-white strip of the
  atlas they are mapped to (x 296..331, y 198..249). The water group is
  therefore 449 faces, drawn by `drawLand` with the same navy material as the
  ocean. No mesh or UV data in the asset files is edited - this is an
  in-memory change at load.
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
  the terrain's river faces keep the static atlas strip. Host tests cover the
  offset at 0 s, 1 s, frame 200, frame 400 (loop) and after several loops.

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
  changed and a diagnostic line with the loaded state, e.g.
  `Land v13: s0 512x512 e09 w16 v35 raw, s2 512x256 e33 w57 v97, vcol ok sky ok`
  (slot 0/2 image size, edge detail in percent, wall share and day-row V
  share of the geometry drawn with that slot, and `rock`/`raw` telling
  whether the terrain atlas was patched - the repaint that v20-v22 applied
  and v23 removed; it now always reads `raw`; since v1.0 `vcol ok` / `vcol
  missing` / `vcol bad size` reports the land `.col` table and `sky ok` /
  `sky missing` the sky dome one, so a colour table that failed to copy to
  the SD card is visible at a glance); with the bundled files nothing else
  is changed. The `World:` line
  also carries the build tag `3D v1.0`, and the flight screen's bottom
  HUD prints a `Build: 3D v1.0   seat 0.62 (fixed)` line (`0.60` for
  Brendan) so you can confirm which build is running on the console. While
  the setup menu is
  shown, two small check squares sit in the top screen's upper corners (the
  bottom screen's `World:` line reads `top corners: L=slot0 R=slot2`): the
  left square samples texture slot 0 (terrain atlas) and the right square
  slot 2 (facade atlas) through the same shader, lighting and draw path as the
  land, with plain 0..1 coordinates (`buildAtlasCheck` in `source/main.cpp`).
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
  slots but patches nothing; `g_landEraseDone` stays false and the Land
  diagnostic line reads `raw`. The 3D building facades still come from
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
  Ocean, lava, effects, atlas-check squares and characters are all white, so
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
  simply loads with white vertices (no tint), and the bottom-screen Land
  line then reads `vcol missing` / `vcol bad size` instead of `vcol ok`.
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
  six texture slots (slots 0/1 for the model's cloud layers, which are never
  drawn, + Day/Morning/Evening/Night backdrop slots 2..5); the backdrop
  textures are clamped to edge because their u
  coordinate is 0 everywhere (with REPEAT the gradient blended with the wrong
  atlas column). Texture V: on hardware the 3DS GPU samples v=0 at the last
  texture row (the bottom row of the uploaded PNG data), the same bottom-up
  convention as OBJ v. The two menu check squares, drawn with plain 0..1
  coordinates, showed both atlases vertically mirrored on real hardware,
  which confirms it. The land model and the whole sky dome (cloud layers and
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
- Movement speed model (v12): `source/game.h` defines one base world speed,
  `FLIGHT_CRUISE_SPEED` (40 km/h x `FLIGHT_WORLD_PER_KMH` 0.22 = 8.8 world
  units/s), and derives the rest from it. Forward throttle flies at 8.8
  units/s, reverse at 7.92 (36 km/h, 90% of forward), X climb and Y dive at
  8.8 units/s vertically (8.8 / `FLIGHT_ALTITUDE_STEP` 5 = 1.76 altitude
  levels per second, both ways), and full steering turns at
  `FLIGHT_TURN_RATE` 1.1 rad/s (`FLIGHT_CRUISE_SPEED` /
  `FLIGHT_TURN_RADIUS` 8.0), so a full-lock cruise turn traces its arc at the
  same 8.8 units/s. Throttle eases toward its target speed; climb/dive and
  steering respond immediately.
- Altitude and collision: the HUD altitude is a level from 0 to 10, mapped
  to world Y as `FLIGHT_MIN_Y + level * FLIGHT_ALTITUDE_STEP` (6 + level * 5
  in `source/game.h`). Level 0 puts the Pokemon just above the tallest
  buildings on the land (about 5.4 units), so the town can be skimmed at
  low altitude. A collision height field (`source/collision.cpp`) is built
  at startup from the land model: every triangle of the ground, volcano,
  ridges, buildings and islands (the hidden sea sheet is skipped) is
  rasterised into a 192x192 grid covering +-192 world units, and
  `World_FlightFloor(x, z)` returns at least `FLIGHT_MIN_Y` and at least
  `FLIGHT_CLEARANCE` (1.5) above the tallest triangle in the surrounding 3x3
  cells. The flight clamps its world Y to that floor every frame (the HUD
  shows the level actually flown), and the loop-down path in `flightRig` is
  clamped to the same floor, so the Pokemon is pushed up over the volcano
  (floor ~16.9 at the summit), the western ridge (~8.9) and tall buildings
  (~6.8) instead of passing through them. Over flat ground and the sea the
  floor is `FLIGHT_MIN_Y` (6.0), so the minimum altitude is unchanged there.
- Flight boundary: the landmass spans about +-190 x +-160 world units, and an
  invisible soft border sits 320 units from the map centre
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
  so their idle uses `pmwait02`. The deformed positions and creased smooth
  normals are written back into the VBO and flushed to the GPU.
- Clip changes crossfade: `animPoseIfChanged` freezes the currently displayed
  VBO pose into `Character::blendFrom` when the clip changes, then blends it
  with the incoming clip (sampled at the continuous frame) using a smoothstep
  curve over `ANIM_BLEND_TIME` (0.18 s), re-skinning and recomputing normals
  every display frame while the fade lasts. The last blend frame lands exactly
  on the incoming clip's quantised pose, after which the 30 fps pose cache
  resumes. Switching again mid-fade snapshots the blended pose and starts a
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
  deformed result to model space with `(deformed - centre) * scale`. Feeding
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
- Every theme shows only the sky dome's opaque backdrop group (mat2): Day
  uses `gfx/sky.png` untouched, and Morning, Evening and Night use their
  generated gradients (Night adds sparse stars). There are no cloud rings in
  any theme.
- v10 removes the cloud ring layers structurally. v8 tried a per-theme
  `Theme::clouds` guard and v9 kept that Night guard, but white rings still
  appeared on hardware even though the compiled guard was correct and Night's
  flag was false. So at load `sceneInit` now calls `stripSkyCloudLayers`: every
  dome group except the mat2 backdrop (mat0/mat1, the cloud rings textured
  with `gfx/kumo_yoko_a1.png` / `kumo_yoko_a2.png`) has its vertex count set
  to `0` and is marked overlay-only. `renderScene` no longer has a cloud pass
  at all, so those triangles cannot reach the GPU in any theme or draw path.
  The flight HUD's `Build:` line and the setup menu's `World:` tag (both read
  `3D v1.0` in this build; `3D v25` in the pre-1.0 builds) tell this build apart
  from an older `.3dsx` left on the SD card.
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
- The sky dome model and cloud textures are still loaded from the SD card as
  before; the cloud groups are simply stripped before the first frame.
- The cloud rings were never the land border: the border around the land and
  water stays invisible in every theme.

## Performance

The main loop is paced by `C3D_FrameBegin(C3D_FRAME_SYNCDRAW)`, which waits
for the next vblank and for the GPU to finish the previous frame. The flight
HUD (since v17) prints a smoothed timing readout on three lines, refreshed
ten times a second (so the numbers lag a change by a second or two):

```
  17fps cpu 51.4 wait  9.5 draw  3.0
 logic 12.0 pose 35.1 hud  4.3 ms
  nrm 10.4 vbo  2.1 flush  1.2
```

(example values; the numbers printed are the measured ones, `ms` on the
second line applies to every timing on all three lines):

- `fps` - whole loop period, so it includes every wait.
- `cpu` ms - input, game logic, animation, skinning, normals and HUD before
  `C3D_FrameBegin`, split on the second line into:
  - `logic` - input, game state, sound/music start and clip advance.
  - `pose` - animation sampling, skinning, creased normals, VBO write and
    cache flush for the Pokemon and rider.
  - `hud` - drawing the bottom-screen text.
- `nrm`, `vbo`, `flush` - the parts of `pose` (summed over both characters):
  `nrm` = creased normals, `vbo` = writing the posed vertices into the VBOs,
  `flush` = `GSPGPU_FlushDataCache` of those VBOs.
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
  24-unit cells within each material group; each tile gets a bounding sphere,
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
  ocean plane (one `sea_b.png` tile every 25 world units out to 1800) and
  the land atlas at the horizon were sampled with LINEAR at extreme
  minification: every pixel fetched up to four texels sitting in different
  memory tiles, a texel-cache miss per pixel. The smaller mip levels are a
  few KB and stay in the texture cache. The generated sky gradients, lava
  and effect masks keep the non-mipmapped path (they are magnified, never
  minified).
- Ocean after the opaque land (`renderScene`). The opaque land chunks are
  drawn first (depth GEQUAL, depth write), then the ocean, so sea pixels
  hidden under the island are rejected before they are textured. The land's
  own flat sea sheet is dropped at load (`landDropSeaSheet`, v22; terrain left as authored in v23), so
  nothing coplanar with the ocean is left in the land pass; the inland water
  kept in that group is drawn with the land pass in the navy water material;
  sea in front of the sunken coastal skirt still
  passes the depth test, so the picture is the same. The sky dome is still
  drawn first with depth func ALWAYS and no depth write, exactly as before:
  its vertices sit 426-1991 units from the eye, while a camera at the
  flight border can be over 320 units from the map centre with the far
  island edge another ~192 beyond, so drawing the dome last with a depth
  test would let its near part paint sky over the far terrain. The blended
  land overlays, lava, menu check squares, characters and effects keep
  their previous order.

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

If the frame rate is still low with the 3D slider at 0, the three `Perf:`
lines say where the time goes: a large `wait` with a small `cpu` means the
GPU is the limit (vertex load or fill rate), while a large `cpu` points at
`logic`, `pose` or `hud`, and inside `pose` at `nrm`, `vbo` or `flush`.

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
   loop pitch and the boost roll, and that `stripSkyCloudLayers` zeroes the
   cloud ring groups (mat0/mat1) while keeping only the mat2 backdrop, for
   every theme.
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
