// Platform-independent game logic: the setup-menu state machine, the flight
// controls (loops, boost, throttle, steering, soft boundary), flight
// integration over the collision floor, and the console text for the bottom
// screen.  Nothing here renders or plays audio: main.cpp turns the state and
// the one-frame event flags into 3D, sound effects and music, which is what
// lets tests/host/sim.cpp drive this file directly on a PC.
#include "game.h"
#include <cmath>
#include <cstdio>
#include <cstring>

// Setup-menu pages and display names, indexed by the choice enums in game.h.
const ScreenDef GAME_SCREENS[GAME_SCREEN_COUNT] = {
    { "Who will you soar with?",      { "Brendan", "May" },          2 },
    { "Which Pokemon will you ride?", { "Latios",  "Latias" },       2 },
    { "What time of day?",            { "Morning", "Day", "Evening", "Night" }, 4 },
};
const char* const GAME_PLAYER_NAMES[PLAYER_COUNT]   = { "Brendan", "May" };
const char* const GAME_POKEMON_NAMES[POKEMON_COUNT] = { "Latios", "Latias" };
const char* const GAME_TIME_NAMES[TIME_COUNT]       = { "Morning", "Day", "Evening", "Night" };

// Clears every one-frame event flag; main.cpp calls this before stepping the
// game logic each frame so the flags describe only that frame.
void Game_ClearEvents(Game* g) {
    g->evtMove = g->evtConfirm = g->evtBack = false;
    g->evtStartFlight = g->evtRestartFlight = false;
    g->evtBoostStart = g->evtBoostStop = false;
    g->evtLoopUp = g->evtLoopDown = g->evtClimb = g->evtDive = false;
}

// Puts the game in its initial state: setup menu on the first page with every
// cursor at row 0, the default selection Brendan / Latios / Day, and a zeroed
// flight state (5 units of altitude, at the origin, heading +Z).  Asks for one
// HUD redraw and clears the event flags.
void Game_Init(Game* g) {
    g->state = APP_MENU;
    g->screenIdx = 0;
    for (int i = 0; i < GAME_SCREEN_COUNT; ++i) g->cursor[i] = 0;
    g->playerSel = PLAYER_BRENDAN;
    g->pokemonSel = POKEMON_LATIOS;
    g->timeSel = TIME_DAY;
    g->needsRedraw = true;
    g->flight.altitude = 5.0f;
    g->flight.loopAngle = 0.0f;
    g->flight.bank = 0.0f;
    g->flight.boostRoll = 0.0f;
    g->flight.loopTimer = 0.0f;
    g->flight.boostTimer = 0.0f;
    g->flight.boostFxTimer = 0.0f;
    g->flight.loopFxTimer = 0.0f;
    g->flight.loopDir = 0;
    g->flight.prevHeld = 0;
    g->flight.speed = 0.0f;
    g->flight.distance = 0.0f;
    g->flight.x = g->flight.y = g->flight.z = 0.0f;
    g->flight.yaw = 0.0f;
    g->flight.pathTime = 0.0f;
    g->flight.boosting = false;
    Game_ClearEvents(g);
}

// File names for the chosen options: Night has its own soundtrack while
// Morning, Day and Evening share the day track; the model names are the OBJ
// file names without the folder.
const char* Game_MusicForTime(TimeChoice time) {
    return time == TIME_NIGHT ? "bgm_sg_sky2.dspadpcm.bcstm"
                              : "bgm_sg_sky.dspadpcm.bcstm";
}

const char* Game_ModelForPlayer(PlayerChoice player) {
    return player == PLAYER_MAY ? "may.obj" : "brendan.obj";
}

const char* Game_ModelForPokemon(PokemonChoice pokemon) {
    return pokemon == POKEMON_LATIAS ? "latias.obj" : "latios.obj";
}

// Starts a flight from the last setup page: switches to APP_FLYING, resets
// every maneuver/steering field, hovers (speed 0) at altitude level 5 at
// (0, FLIGHT_MIN_Y + 5 steps, -30 * LAND_SCALE) heading +Z, asks for a HUD
// redraw and raises evtStartFlight (the launch sound effect).
static void startFlight(Game* g) {
    g->state = APP_FLYING;
    g->flight.altitude = 5.0f;
    g->flight.loopAngle = 0.0f;
    g->flight.bank = 0.0f;
    g->flight.boostRoll = 0.0f;
    g->flight.loopTimer = 0.0f;
    g->flight.boostTimer = 0.0f;
    g->flight.boostFxTimer = 0.0f;
    g->flight.loopFxTimer = 0.0f;
    g->flight.loopDir = 0;
    g->flight.prevHeld = 0;
    g->flight.speed = 0.0f;     // hovering until the Circle Pad is pushed
    g->flight.distance = 0.0f;
    g->flight.x = 0.0f;
    g->flight.y = FLIGHT_MIN_Y + g->flight.altitude * FLIGHT_ALTITUDE_STEP;
    g->flight.z = -30.0f * LAND_SCALE;   // the same spot south of the island
    g->flight.yaw = 0.0f;
    g->flight.pathTime = 0.0f;
    g->flight.boosting = false;
    g->needsRedraw = true;
    g->evtStartFlight = true;
}

// One frame of setup-menu input (kDown = buttons pressed this frame).  Up and
// down wrap the cursor on the current page; Select (pages 1 and 2) steps back
// and restores the earlier page's cursor to the confirmed choice; A confirms
// the highlighted row: pages 0 and 1 store the trainer/Pokemon, move on and
// put the next cursor on its current selection, page 2 stores the time of day
// and calls startFlight().  Every change sets needsRedraw and an event flag.
void Game_HandleMenuInput(Game* g, u32 kDown) {
    if (g->state != APP_MENU) return;
    const ScreenDef& s = GAME_SCREENS[g->screenIdx];

    if (kDown & KEY_UP) {
        g->cursor[g->screenIdx] = (g->cursor[g->screenIdx] - 1 + s.count) % s.count;
        g->needsRedraw = true;
        g->evtMove = true;
    }
    if (kDown & KEY_DOWN) {
        g->cursor[g->screenIdx] = (g->cursor[g->screenIdx] + 1) % s.count;
        g->needsRedraw = true;
        g->evtMove = true;
    }

    if ((kDown & KEY_SELECT) && g->screenIdx > 0) {
        g->screenIdx--;
        // Return to the previously confirmed choice on the earlier screen.
        if (g->screenIdx == 0)      g->cursor[0] = (int)g->playerSel;
        else if (g->screenIdx == 1) g->cursor[1] = (int)g->pokemonSel;
        g->needsRedraw = true;
        g->evtBack = true;
    }

    if (kDown & KEY_A) {
        if (g->screenIdx == 0) {
            g->playerSel = (g->cursor[0] == 0) ? PLAYER_BRENDAN : PLAYER_MAY;
            g->screenIdx = 1;
            g->cursor[1] = (int)g->pokemonSel;
            g->needsRedraw = true;
            g->evtConfirm = true;
        } else if (g->screenIdx == 1) {
            g->pokemonSel = (g->cursor[1] == 0) ? POKEMON_LATIOS : POKEMON_LATIAS;
            g->screenIdx = 2;
            g->cursor[2] = (int)g->timeSel;
            g->needsRedraw = true;
            g->evtConfirm = true;
        } else {
            g->timeSel = (TimeChoice)g->cursor[2];
            startFlight(g);
        }
    }
}

// Select during flight abandons the flight and returns to the setup menu:
// each page's cursor is placed on the current selection, any boost or loop is
// cancelled (raising evtBoostStop if a boost was active), and
// evtRestartFlight is raised so the launch sound plays again later.  Returns
// true when Select was pressed so the caller skips Game_UpdateFlight.
bool Game_HandleFlightInput(Game* g, u32 kDown) {
    if (kDown & KEY_SELECT) {
        g->state = APP_MENU;
        g->screenIdx = 0;
        g->cursor[0] = (int)g->playerSel;
        g->cursor[1] = (int)g->pokemonSel;
        g->cursor[2] = (int)g->timeSel;
        g->needsRedraw = true;
        g->evtRestartFlight = true;
        g->evtBoostStop = g->flight.boosting;
        g->flight.boosting = false;
        g->flight.bank = 0.0f;
        g->flight.boostRoll = 0.0f;
        g->flight.loopAngle = 0.0f;
        g->flight.loopTimer = 0.0f;
        g->flight.boostTimer = 0.0f;
        g->flight.boostFxTimer = 0.0f;
        g->flight.loopFxTimer = 0.0f;
        g->flight.loopDir = 0;
        g->flight.prevHeld = 0;
        return true;
    }
    return false;
}

// One frame of flight simulation (dt seconds, kHeld = buttons held, circle pad
// in [-1, 1] on both axes).  In order: X/Y move the altitude level; R/L start
// a 3 s loop (loopDir +1 up / -1 down) on a fresh tap and advance loopAngle;
// A/B start a 1 s boost on a fresh tap and advance the barrel-roll angle;
// Circle Pad Y is the throttle (hover at centre, forward, reverse) and X
// steers with banking; past FLIGHT_BORDER_RADIUS an autopilot U-turn toward
// the origin replaces the player's steering; finally the horizontal position
// is integrated and world Y set from the altitude, pushed up to the collision
// floor where needed.  Sets this frame's event flags (climb/dive while held,
// loop/boost start and stop on edges) and stores kHeld in prevHeld.
void Game_UpdateFlight(Game* g, u32 kHeld, float circleX, float circleY, float dt) {
    FlightState& f = g->flight;
    f.pathTime += dt;

    // The two visual-effect windows run on their own timers so the renderer
    // can keep drawing for a moment after a maneuver has ended (wind tail,
    // ring burst).  They are decremented before the start/stop logic below,
    // which re-arms them with their full duration on a fresh tap.
    if (f.boostFxTimer > 0.0f) {
        f.boostFxTimer -= dt;
        if (f.boostFxTimer < 0.0f) f.boostFxTimer = 0.0f;
    }
    if (f.loopFxTimer > 0.0f) {
        f.loopFxTimer -= dt;
        if (f.loopFxTimer < 0.0f) f.loopFxTimer = 0.0f;
    }

    // X/Y climb and dive at FLIGHT_CLIMB_RATE levels per second, which is
    // FLIGHT_CRUISE_SPEED world units per second vertically - the same world
    // speed as forward cruise (see the speed block in game.h).
    bool climbing = (kHeld & KEY_X) != 0;
    bool diving = (kHeld & KEY_Y) != 0;
    if (climbing) {
        f.altitude += FLIGHT_CLIMB_RATE * dt;
        g->evtClimb = true;
    }
    if (diving) {
        f.altitude -= FLIGHT_CLIMB_RATE * dt;
        g->evtDive = true;
    }
    if (f.altitude < 0.0f) f.altitude = 0.0f;
    if (f.altitude > (float)FLIGHT_ALTITUDE_MAX) f.altitude = (float)FLIGHT_ALTITUDE_MAX;

    // R / L: one full loop per tap.  Holding the button does not repeat the
    // maneuver: after FLIGHT_LOOP_TIME the loop completes and a new one needs
    // a fresh press (release, then press again).  As in the original game,
    // R starts the upward loop and L starts the downward loop.
    bool loopUp = (kHeld & KEY_R) != 0;
    bool loopDown = (kHeld & KEY_L) != 0;
    bool loopUpTap = loopUp && !(f.prevHeld & KEY_R);
    bool loopDownTap = loopDown && !(f.prevHeld & KEY_L);
    if (f.loopTimer <= 0.0f) {
        if (loopUpTap) {
            f.loopTimer = FLIGHT_LOOP_TIME;
            f.loopFxTimer = FLIGHT_LOOP_TIME + LOOP_FX_LINGER;
            f.loopDir = 1;
            f.loopAngle = 0.0f;
            g->evtLoopUp = true;
        } else if (loopDownTap) {
            f.loopTimer = FLIGHT_LOOP_TIME;
            f.loopFxTimer = FLIGHT_LOOP_TIME + LOOP_FX_LINGER;
            f.loopDir = -1;
            f.loopAngle = 0.0f;
            g->evtLoopDown = true;
        }
    }
    if (f.loopTimer > 0.0f) {
        f.loopTimer -= dt;
        // The small tolerance absorbs float drift from summing frame times, so
        // a loop started at 60 fps ends on the 180th frame (FLIGHT_LOOP_TIME,
        // 3.0 s), not one frame later with a fraction of a degree left over.
        if (f.loopTimer <= 1e-4f) {
            // Loop finished: back to level flight.  Re-arm the visual window
            // with exactly the ring's linger time, so the burst is continuous
            // even when the 1e-4 tolerance ended the loop a little early.
            f.loopTimer = 0.0f;
            f.loopFxTimer = LOOP_FX_LINGER;
            f.loopDir = 0;
            f.loopAngle = 0.0f;
        } else {
            f.loopAngle = (float)f.loopDir * 360.0f * (1.0f - f.loopTimer / FLIGHT_LOOP_TIME);
        }
    }

    // A / B: one short boost burst per tap.  Holding the button does not keep
    // boosting past FLIGHT_BOOST_TIME; a new burst needs a fresh press.
    bool boostHeld = (kHeld & (KEY_A | KEY_B)) != 0;
    bool boostTap = boostHeld && !(f.prevHeld & (KEY_A | KEY_B));
    bool wasBoosting = f.boosting;
    if (boostTap) {
        f.boostTimer = FLIGHT_BOOST_TIME;
        f.boostFxTimer = FLIGHT_BOOST_TIME + BOOST_FX_TAIL;
    }
    if (f.boostTimer > 0.0f) {
        f.boostTimer -= dt;
        if (f.boostTimer <= 0.0f) f.boostTimer = 0.0f;
    }
    f.boosting = f.boostTimer > 0.0f;
    if (f.boosting && !wasBoosting) g->evtBoostStart = true;
    if (!f.boosting && wasBoosting) g->evtBoostStop = true;
    // A boost makes the Pokemon and its rider loop sideways around their
    // forward axis (a full 360-degree barrel roll over the burst), as in the
    // original minigame.  The angle follows the timer, so it runs 0..2pi and
    // lands back on 0 when the burst ends.  The camera ignores it.
    f.boostRoll = f.boosting
                ? 6.28318531f * (1.0f - f.boostTimer / FLIGHT_BOOST_TIME)
                : 0.0f;

    // Circle Pad Y is the throttle.  Centred means a hover: with no input the
    // Pokemon holds its position instead of drifting forward.  Pushing up
    // flies forward (up to FLIGHT_SPEED_FORWARD, 40 km/h), pushing down
    // brakes and then flies backwards (up to FLIGHT_SPEED_REVERSE, 36 km/h -
    // only a little slower than forward); A/B stays a one-second forward
    // boost burst (FLIGHT_SPEED_BOOST, 90 km/h) that ends in a hover when
    // released.
    float throttle = circleY;
    if (throttle > 1.0f)  throttle = 1.0f;
    if (throttle < -1.0f) throttle = -1.0f;
    if (throttle > -0.08f && throttle < 0.08f) throttle = 0.0f;
    float targetSpeed;
    if (f.boosting)           targetSpeed = FLIGHT_SPEED_BOOST;
    else if (throttle > 0.0f) targetSpeed = FLIGHT_SPEED_FORWARD * throttle;
    else                      targetSpeed = FLIGHT_SPEED_REVERSE * throttle;  // negative = reverse
    f.speed += (targetSpeed - f.speed) * 5.0f * dt;
    // Settle exactly to a hover: the exponential approach above otherwise
    // leaves a small residual drift forever with the stick centred.
    if (targetSpeed == 0.0f && fabsf(f.speed) < 0.5f) f.speed = 0.0f;
    f.distance += fabsf(f.speed) / 3.6f * dt;

    // Circle Pad X steers left/right.  With the stick centred the Pokemon
    // flies straight ahead; nothing turns the camera on its own any more.
    // Steering also banks the Pokemon and the camera into the turn.  Full
    // deflection turns at FLIGHT_TURN_RATE (1.1 rad/s = cruise speed over the
    // FLIGHT_TURN_RADIUS circle), so a full-lock turn at cruise sweeps its
    // arc at the same world speed as straight flight.
    float steer = circleX;
    if (steer < -1.0f) steer = -1.0f;
    if (steer > 1.0f)  steer = 1.0f;
    if (steer > -0.08f && steer < 0.08f) steer = 0.0f;
    f.yaw -= steer * FLIGHT_TURN_RATE * dt;
    float targetBank = steer * 0.45f;

    // Flight boundary: past FLIGHT_BORDER_RADIUS the player's steering is
    // overridden and the Pokemon banks round toward the map centre at a fixed
    // turn rate (a U-turn back to the island, like the real Soaring game).
    // A loop in progress keeps its path; the turn resumes when it ends.
    if (f.loopTimer <= 0.0f && (f.x * f.x + f.z * f.z) > FLIGHT_BORDER_RADIUS * FLIGHT_BORDER_RADIUS) {
        float homeYaw = atan2f(-f.x, -f.z);       // heading that points at the origin
        float dyaw = homeYaw - f.yaw;
        while (dyaw >  3.14159265f) dyaw -= 6.28318531f;
        while (dyaw < -3.14159265f) dyaw += 6.28318531f;
        float maxTurn = FLIGHT_BORDER_TURN_RATE * dt; // radians per frame at this dt
        float turn = dyaw;
        if (turn > maxTurn)  turn = maxTurn;
        if (turn < -maxTurn) turn = -maxTurn;
        f.yaw += turn;
        // Bank into the automatic turn (yaw increasing = left turn = -bank).
        if (maxTurn > 1e-7f) targetBank = -(turn / maxTurn) * 0.45f;
    }
    float bankStep = dt * 6.0f;
    if (bankStep > 1.0f) bankStep = 1.0f;
    f.bank += (targetBank - f.bank) * bankStep;

    // The world position is kept here so the 3DS renderer and a host test see
    // the same integration.  World Y follows the altitude level, but never
    // drops below the collision floor at the new position: over the volcano,
    // ridges and buildings the Pokemon is pushed up instead of passing
    // through them (over water and flat land the floor is FLIGHT_MIN_Y).
    // HUD km/h -> world units per second (FLIGHT_WORLD_PER_KMH, which follows
    // LAND_SCALE): 40 km/h of forward cruise is FLIGHT_CRUISE_SPEED (26.4
    // units/s at scale 3), 36 km/h of reverse is FLIGHT_REVERSE_SPEED (23.76
    // units/s), a 90 km/h boost is 59.4 units/s.
    float horizontalSpeed = f.speed * FLIGHT_WORLD_PER_KMH;
    f.x += sinf(f.yaw) * horizontalSpeed * dt;
    f.z += cosf(f.yaw) * horizontalSpeed * dt;
    f.y = FLIGHT_MIN_Y + f.altitude * FLIGHT_ALTITUDE_STEP;
    float floorY = World_FlightFloor(f.x, f.z);
    if (f.y < floorY) f.y = floorY;

    f.prevHeld = kHeld;
}

// Draws the current setup page on the bottom screen: page number, prompt, the
// choices with '>' on the highlighted row and the button hints (Select: back
// only from page 2 onwards).
void Game_DrawMenu(const Game* g) {
    consoleClear();
    printf("\n  SOARING - setup %d/%d\n\n", g->screenIdx + 1, GAME_SCREEN_COUNT);
    printf("  %s\n\n", GAME_SCREENS[g->screenIdx].prompt);
    for (int i = 0; i < GAME_SCREENS[g->screenIdx].count; ++i) {
        printf("  %c %s\n", g->cursor[g->screenIdx] == i ? '>' : ' ',
               GAME_SCREENS[g->screenIdx].choices[i]);
    }
    printf("\n  D-Pad: move    A: confirm\n");
    if (g->screenIdx > 0) {
        printf("  Select: back   Start: quit\n");
    } else {
        printf("                 Start: quit\n");
    }
}

// Formats the flight HUD: trainer/Pokemon/time, the altitude level computed
// from the world Y actually flown (so collision lift is visible), the signed
// loop angle in -180..+179 degrees, speed, boost state, distance, a warning
// while the autopilot is returning to the island, the controls and the
// soundtrack file name.  The text, the blank rows and the order are exactly
// what Game_DrawFlight used to printf (line 0 is the first screen row).
int Game_FormatFlight(const Game* g, char lines[][GAME_HUD_COLS + 1], int maxLines) {
    const FlightState& f = g->flight;
    // Show the altitude level actually flown (world Y above FLIGHT_MIN_Y), so
    // being lifted over the volcano or a tall building is visible on the HUD.
    float altLevel = (f.y - FLIGHT_MIN_Y) / FLIGHT_ALTITUDE_STEP;
    if (altLevel < 0.0f) altLevel = 0.0f;
    if (altLevel > (float)FLIGHT_ALTITUDE_MAX) altLevel = (float)FLIGHT_ALTITUDE_MAX;
    int altitude = (int)(altLevel + 0.5f);
    // Round to nearest whole degree (symmetric for the signed loop angle) and
    // show it in the -180..+179 range.
    int loop     = (int)(f.loopAngle >= 0.0f ? f.loopAngle + 0.5f : f.loopAngle - 0.5f);
    if (loop >= 180) loop -= 360;
    if (loop < -180) loop += 360;
    int speed    = (int)(f.speed >= 0.0f ? f.speed + 0.5f : f.speed - 0.5f);
    int distance = (int)f.distance;

    int n = 0;
    // One formatted line; trailing lines beyond maxLines are dropped (the
    // flight HUD uses 18 or 19 of the 26 available lines).
    // (Format into a roomy scratch line first, then copy at most GAME_HUD_COLS
    // characters: the values are bounded, but this keeps the compiler from
    // warning about a %d that could in theory be wider than the line.)
#define HUD_LINE(...) \
    do { \
        if (n < maxLines) { \
            char tmp[96]; \
            snprintf(tmp, sizeof(tmp), __VA_ARGS__); \
            size_t len = strlen(tmp); \
            if (len > (size_t)GAME_HUD_COLS) len = (size_t)GAME_HUD_COLS; \
            memcpy(lines[n], tmp, len); \
            lines[n][len] = '\0'; \
        } \
        ++n; \
    } while (0)
    HUD_LINE("%s", "");
    HUD_LINE("  SOARING - flight");
    HUD_LINE("%s", "");
    HUD_LINE("  Trainer: %s    Pokemon: %s", GAME_PLAYER_NAMES[g->playerSel],
             GAME_POKEMON_NAMES[g->pokemonSel]);
    HUD_LINE("  Time:    %s", GAME_TIME_NAMES[g->timeSel]);
    HUD_LINE("%s", "");
    HUD_LINE("  Altitude: %2d / 10    Loop: %+4d deg", altitude, loop);
    HUD_LINE("  Speed:    %3d km/h   Boost: %s", speed, f.boosting ? "ON" : "off");
    HUD_LINE("  Distance: %d m", distance);
    if (f.x * f.x + f.z * f.z > FLIGHT_BORDER_RADIUS * FLIGHT_BORDER_RADIUS)
        HUD_LINE("  Returning to the island...");
    HUD_LINE("%s", "");
    HUD_LINE("  X / Y: climb / dive");
    HUD_LINE("  R / L: loop up / loop down (tap)");
    HUD_LINE("  A / B: boost (tap)");
    HUD_LINE("  Circle Pad: steer");
    HUD_LINE("  Select: setup   Start: quit");
    HUD_LINE("%s", "");
    HUD_LINE("  Music: %s", Game_MusicForTime(g->timeSel));
#undef HUD_LINE
    return (n < maxLines) ? n : maxLines;
}

// Prints the same lines with the printf console (host simulation and the
// fallback path when the console framebuffer is not available).
void Game_DrawFlight(const Game* g) {
    char lines[GAME_HUD_MAX_LINES][GAME_HUD_COLS + 1];
    int n = Game_FormatFlight(g, lines, GAME_HUD_MAX_LINES);
    consoleClear();
    for (int i = 0; i < n; ++i) printf("%s\n", lines[i]);
}
