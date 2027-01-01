#pragma once
#include <3ds.h>

// Platform-independent menu and flight logic. The 3DS front end in main.cpp
// renders the 3D scene and audio from this state; the host simulation drives
// the same functions directly.

// World scale (v1.5).  The landmass model, the sky dome, the lava lake, the
// ocean tiling and every distance measured in the world (flight border,
// altitude, speed, turn radius, chunks, collision grid, menu orbit, volcano
// smoke) are built at this multiple of the v1.4 world, while the characters
// (CHAR_SCALE) and the chase camera stay as they were: the island is
// LAND_SCALE times larger relative to the Pokemon and rider, so its towns,
// trees, cliffs and volcano are realistically proportioned to them.  World
// units stay roughly player-sized (the rider is about 1.1 units tall).
#define LAND_SCALE 3.0f

// Choice enums: index the name tables below, the menu order of game.cpp and
// the theme / character tables in main.cpp (TIME_* also indexes kThemes).
enum PlayerChoice  { PLAYER_BRENDAN = 0, PLAYER_MAY = 1, PLAYER_COUNT = 2 };
enum PokemonChoice { POKEMON_LATIOS = 0, POKEMON_LATIAS = 1, POKEMON_COUNT = 2 };
enum TimeChoice    { TIME_MORNING = 0, TIME_DAY = 1, TIME_EVENING = 2, TIME_NIGHT = 3, TIME_COUNT = 4 };
// Top-level state: picking options in the setup menu, or flying.
enum AppState      { APP_MENU = 0, APP_FLYING = 1 };

// One setup-menu page: the prompt printed at the top, the choice labels and
// how many of the four choice slots are in use (2 or 4).
struct ScreenDef {
    const char* prompt;
    const char* choices[4];
    int count;
};

enum { GAME_SCREEN_COUNT = 3 };

// Setup pages in the order shown (trainer, Pokemon, time of day) and the
// display names indexed by the choice enums above.
extern const ScreenDef GAME_SCREENS[GAME_SCREEN_COUNT];
extern const char* const GAME_PLAYER_NAMES[PLAYER_COUNT];
extern const char* const GAME_POKEMON_NAMES[POKEMON_COUNT];
extern const char* const GAME_TIME_NAMES[TIME_COUNT];

// One loop maneuver (tap R for up, L for down) lasts FLIGHT_LOOP_TIME seconds and turns the
// camera a full 360 degrees; one boost burst (tap A or B) lasts
// FLIGHT_BOOST_TIME seconds.  Both are triggered by a fresh press, never by
// holding the button.  Both durations equal the game's own clip lengths
// (pmflip01 = 90 frames and speedup01 = 30 frames at 30 fps), so the clips
// play at their authored speed instead of being time-stretched.
#define FLIGHT_LOOP_TIME  3.0f
#define FLIGHT_BOOST_TIME 1.0f

// Visual effect windows (v14), in seconds, driven by Game_UpdateFlight through
// FlightState::boostFxTimer and loopFxTimer so the renderer can fade the
// effects in and out around the maneuvers:
//   BOOST_FX_TAIL  - the boost wind keeps blowing for this long after the
//                    one-second burst has ended (boostFxTimer starts at
//                    FLIGHT_BOOST_TIME + BOOST_FX_TAIL).
//   LOOP_FX_PRE    - the sparkle ring burst starts this long before the loop
//                    completes (loopFxTimer starts at FLIGHT_LOOP_TIME +
//                    LOOP_FX_LINGER).
//   LOOP_FX_LINGER - the ring keeps expanding and fading for this long after
//                    the loop has completed.
#define BOOST_FX_TAIL   0.28f
#define LOOP_FX_PRE     0.55f
#define LOOP_FX_LINGER  0.60f

// Soft flight boundary (world units from the map centre = origin).  At
// LAND_SCALE 3 the island spans roughly -225..366 in x and -132..219 in z
// (it was +-190 x +-160 at scale 1); the boundary sits just outside it and
// is invisible (the water is left undisturbed).  Crossing it hands steering
// to the autopilot, which banks the Pokemon round in a U-turn toward the
// island; the HUD prints "Returning to the island...".
#define FLIGHT_BORDER_RADIUS (320.0f * LAND_SCALE)
#define FLIGHT_BORDER_TURN_RATE 2.4f   // rad/s of the automatic U-turn

// Speed in km/h: full Circle Pad up = forward cruise, full down = reverse,
// centred = hover (0).  A/B boost is a 1 s forward burst at FLIGHT_SPEED_BOOST.
// Reverse is only a little slower than forward (v12: 36 vs 40 km/h; it used
// to be half speed, 20 km/h).
#define FLIGHT_SPEED_FORWARD 40.0f
#define FLIGHT_SPEED_REVERSE 36.0f
#define FLIGHT_SPEED_BOOST   90.0f

// Altitude: the HUD shows levels 0..FLIGHT_ALTITUDE_MAX; world Y is
// FLIGHT_MIN_Y + altitude * FLIGHT_ALTITUDE_STEP.  Level 0 sits just above the
// tallest buildings on the land, so the Pokemon can skim the town at
// FLIGHT_MIN_Y but is pushed up by the collision floor over the volcano,
// ridges and buildings (see World_FlightFloor below).  The steps follow
// LAND_SCALE, so the altitude scale reads the same against the island.
#define FLIGHT_ALTITUDE_MAX   10
#define FLIGHT_ALTITUDE_STEP  (5.0f * LAND_SCALE)    // 15 world units
#define FLIGHT_MIN_Y          (6.0f * LAND_SCALE)    // 18 world units
#define FLIGHT_CLEARANCE      (1.5f * LAND_SCALE)    // gap kept above terrain, volcano and roofs

// Consistent movement speeds (v12).  Every normal direction moves the Pokemon
// at the same world speed, FLIGHT_CRUISE_SPEED, so up, down, left, right and
// forward all feel alike; only reverse is a little slower (36/40 = 0.9 of it).
// The HUD keeps showing km/h, converted to world units per second with
// FLIGHT_WORLD_PER_KMH (0.22 at scale 1, 0.66 at LAND_SCALE 3, so the HUD
// readings and the time to cross the island stay as they were in v1.4; the
// km/h figure is the minigame's own speed label, not a true ground speed):
//   forward (Circle Pad up) : 40 km/h  -> 26.40 world units/s
//   reverse (Circle Pad dn) : 36 km/h  -> 23.76 world units/s (0.9 x cruise)
//   climb / dive (X / Y)    : 26.40 world units/s vertically = 26.40 / 15 =
//                             1.76 altitude levels per second, both ways
//   steering (Circle Pad X) : full stick turns the heading at FLIGHT_TURN_RATE
//                             = 26.40 / 24 = 1.10 rad/s, so a full-lock turn
//                             at cruise flies a 24-unit-radius circle at the
//                             same 26.40 world units/s along its arc (63 deg/s)
// A/B boost is the one deliberately faster move: a 1 s burst at 90 km/h
// (59.40 world units/s).  Throttle eases toward its target speed (game.cpp),
// while climb/dive and steering respond immediately.
#define FLIGHT_WORLD_PER_KMH (0.22f * LAND_SCALE)
#define FLIGHT_CRUISE_SPEED  (FLIGHT_SPEED_FORWARD * FLIGHT_WORLD_PER_KMH)   // 26.4 units/s
#define FLIGHT_REVERSE_SPEED (FLIGHT_SPEED_REVERSE * FLIGHT_WORLD_PER_KMH)   // 23.76 units/s
#define FLIGHT_CLIMB_RATE    (FLIGHT_CRUISE_SPEED / FLIGHT_ALTITUDE_STEP)    // 1.76 levels/s
#define FLIGHT_TURN_RADIUS   (8.0f * LAND_SCALE)                             // 24 world units
#define FLIGHT_TURN_RATE     (FLIGHT_CRUISE_SPEED / FLIGHT_TURN_RADIUS)      // 1.1 rad/s

// Collision height field built from the land model: a square grid covering
// +-WORLD_HALF_EXTENT (576 at LAND_SCALE 3) on x and z, each cell storing the
// highest triangle that touches it.  The grid grows with the land (same
// 2-unit cells, 576 x 576 cells), so the collision precision is unchanged.
// Over water and outside the grid the height is 0.
#define WORLD_GRID         (192 * (int)LAND_SCALE)
#define WORLD_HALF_EXTENT  (192.0f * LAND_SCALE)

// Collision world queries (source/collision.cpp).  Platform-independent so
// the host simulation and the 3DS renderer use the same terrain data.
void  World_ClearCollision(void);
void  World_AddCollisionTriangle(float x0, float y0, float z0,
                                 float x1, float y1, float z1,
                                 float x2, float y2, float z2);
// Tallest land/volcano/building triangle at or next to (x, z).  A 3x3 cell
// neighbourhood is used so the smooth flight path cannot clip a building
// corner or ridge between cell centres.  0 over water or outside the grid.
float World_TerrainHeight(float x, float z);
// Lowest world Y a flight may occupy at (x, z): at least FLIGHT_MIN_Y and
// FLIGHT_CLEARANCE above World_TerrainHeight.
float World_FlightFloor(float x, float z);

struct FlightState {
    float altitude;   // 0..10
    float loopAngle;  // degrees, signed; non-zero only while looping (R +, L -)
    float bank;       // radians, + = banking right (smoothed from steering)
    float boostRoll;  // radians, 0..2pi: sideways loop (barrel roll) of a boost
    float loopTimer;  // seconds left in the current loop maneuver (0 = none)
    float boostTimer; // seconds left in the current boost burst (0 = none)
    float boostFxTimer; // seconds left of the boost wind effect window (see BOOST_FX_TAIL)
    float loopFxTimer;  // seconds left of the loop sparkle window (see LOOP_FX_PRE/LINGER)
    int   loopDir;    // +1 = R (loop up), -1 = L (loop down), 0 = none
    u32   prevHeld;   // buttons held on the previous update (tap detection)
    float speed;      // km/h shown on the HUD; negative = flying backwards
    float distance;   // metres
    float x, y, z;    // world position (set from altitude by the 3DS front end)
    float yaw;        // radians, 0 looks along +Z
    float pathTime;   // seconds spent in the current flight
    bool  boosting;   // true while a boost burst is running
};

// Whole game state: which screen is active, the setup-menu cursors and
// selections, and the flight state while flying.
struct Game {
    AppState state;
    int screenIdx;                   // current setup page (0..GAME_SCREEN_COUNT-1)
    int cursor[GAME_SCREEN_COUNT];   // highlighted row on each setup page
    PlayerChoice playerSel;
    PokemonChoice pokemonSel;
    TimeChoice timeSel;
    bool needsRedraw;                // bottom-screen text must be redrawn
    FlightState flight;

    // One-frame events consumed by main.cpp for sound effects and transitions.
    bool evtMove;
    bool evtConfirm;
    bool evtBack;
    bool evtStartFlight;
    bool evtRestartFlight;
    bool evtBoostStart;
    bool evtBoostStop;
    bool evtLoopUp;
    bool evtLoopDown;
    bool evtClimb;
    bool evtDive;
};

// Resets to the setup menu with the default choices (Brendan, Latios, Day) and
// a fresh flight state, and asks for one HUD redraw.
void Game_Init(Game* g);
// Clears the one-frame event flags; call once before stepping input each frame.
void Game_ClearEvents(Game* g);
// Handles one frame of setup-menu input.  D-Pad up/down moves the cursor
// (wrapping), A confirms the highlighted row and advances to the next page
// (on the last page it starts the flight), Select goes back one page and puts
// the cursor on the previously confirmed choice.  Raises evtMove / evtConfirm
// / evtBack, or evtStartFlight via startFlight().
void Game_HandleMenuInput(Game* g, u32 kDown);
// One-frame flight input check: Select sends the player back to the setup menu
// (first page, each cursor on the current selection), cancels any boost or
// loop in progress and raises evtRestartFlight (plus evtBoostStop if a boost
// was running).  Returns true when Select was pressed, in which case the
// caller skips Game_UpdateFlight for that frame.
bool Game_HandleFlightInput(Game* g, u32 kDown);
// Advances one frame of flight by dt seconds.  X/Y move the altitude level,
// R/L start a one-shot loop on a fresh tap, A/B start a one-shot boost burst on
// a fresh tap, the Circle Pad Y axis is the throttle and X steers (banking
// into the turn), the soft boundary takes over steering past
// FLIGHT_BORDER_RADIUS, and the position is integrated and clamped to the
// collision floor.  Sets the frame's events (evtClimb/evtDive every held
// frame, evtLoopUp/evtLoopDown/evtBoostStart/evtBoostStop on transitions) and
// remembers kHeld for the next frame's tap detection.
// circleX/circleY are the Circle Pad values in [-1, 1]: X steers left/right,
// Y is the throttle (up = forward, down = brake then reverse, centred = hover).
void Game_UpdateFlight(Game* g, u32 kHeld, float circleX, float circleY, float dt);
// Draws the setup page on the bottom screen (console text): page number,
// prompt, the choices with a '>' marker on the cursor row and the button hints.
void Game_DrawMenu(const Game* g);
// Bottom-screen text HUD geometry: the 3DS bottom screen's libctru console is
// 40 columns x 30 rows (8x8 font on 320x240).  The flight HUD is built as
// plain text lines of at most GAME_HUD_COLS characters, so the 3DS front end
// can draw them straight into the bottom framebuffer (see drawFlightHud in
// main.cpp, which skips libctru's printf console during flight) while
// Game_DrawFlight prints the very same lines through printf for the menu
// fallback and the host simulation.
#define GAME_HUD_COLS 40
#define GAME_HUD_MAX_LINES 26
// Formats the flight HUD into `lines` (index 0 = top row of the bottom-screen
// HUD, blank rows
// included) and returns the number of lines used (at most maxLines):
// selections, altitude level, loop angle, speed, boost state, distance, the
// boundary warning, the controls and the music file name.
int Game_FormatFlight(const Game* g, char lines[][GAME_HUD_COLS + 1], int maxLines);
// Draws the flight HUD on the bottom screen with the printf console.
void Game_DrawFlight(const Game* g);

// Human-readable labels used by both the HUD and the audio layer.  The music
// and model names are the asset file names inside MiniSkytrip-SD.zip.
const char* Game_MusicForTime(TimeChoice time);
const char* Game_ModelForPlayer(PlayerChoice player);
const char* Game_ModelForPokemon(PokemonChoice pokemon);
