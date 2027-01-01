// Host-side flow test for the game logic (source/game.cpp and
// source/collision.cpp).  It drives the platform-independent code through the
// setup menu and every flight control the way the 3DS would, using scripted
// button presses at 60 fps with no real console, and checks both the state
// fields and the bottom-screen text.  The text the game prints is captured
// into a temporary file (stdout is redirected for the whole run): each
// consoleClear() writes a "@@CLEAR@@\n" marker, so the capture splits into one
// string per drawn screen, and every `want(...)` expectation is checked
// against the screen of the draw it belongs to.  State assertions go through
// expectTrue; both failure kinds are counted in `failures` and make main()
// return 1.  Ends with "FLOW TEST PASSED" on stderr (tests/run_host_tests.sh
// looks for that line).
#include <3ds.h>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>
#include "game.h"

static std::string output;    // whole captured stdout once the run is over
static int failures = 0;      // total failed expectations

// Replacement for the 3DS consoleClear(): emits a marker line that separates
// one drawn bottom-screen frame from the next in the captured output.
void consoleClear(void) { std::fputs("\n@@CLEAR@@\n", stdout); }

// Fails unless `needle` appears somewhere in one captured screen (prints the
// whole screen on failure so a wrong HUD layout is easy to read).
static void expectFrame(const std::string& screen, const char* needle) {
    if (screen.find(needle) == std::string::npos) {
        std::cerr << "FAIL: expected [" << needle << "]\n--- screen ---\n"
                  << screen << "\n";
        ++failures;
    }
}

// Fails (and counts it) when a state assertion `cond` is false; `what`
// describes what the game was expected to do.
static void expectTrue(bool cond, const char* what) {
    if (!cond) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

int main() {
    // Redirect stdout into a temporary file for the whole test; the real
    // stdout is restored after the final press so failures/results go to stderr
    // and the captured game text can be split into screens afterwards.
    std::fflush(stdout);
    FILE* capture = std::tmpfile();
    if (!capture) {
        std::cerr << "FAIL: could not create capture file\n";
        return 1;
    }
    int savedStdout = dup(fileno(stdout));
    dup2(fileno(capture), fileno(stdout));

    // One Game driven through the whole scripted session, frame by frame.
    Game g;
    Game_Init(&g);
    int draws = 0;   // bottom-screen draws so far (menu redraws + flight frames)
    // Event tallies: the one-frame flags raised by Game_UpdateFlight are
    // counted here so the test can check that boosts and loops fire once.
    int boostStarts = 0, boostStops = 0, loopUps = 0, loopDowns = 0;
    const float dt = 1.0f / 60.0f;   // one frame = 1/60 s

    // Expected HUD lines, attached to the draw index they belong to and
    // checked once the captured screens have been split apart.
    std::vector<std::pair<int, std::string>> wants;
    // Records that the most recently drawn screen (draws - 1) must contain
    // `needle`; every draw call in step() increments `draws` first.
    auto want = [&](const char* needle) { wants.push_back(std::make_pair(draws - 1, std::string(needle))); };

    // Runs one 60 fps frame the way main.cpp's loop does: clear the event
    // flags, then either feed the press mask to the menu (redrawing the HUD
    // only when the menu asks for it) or run the flight input check and, when
    // Select did not leave flight, step the flight by dt, tally the event
    // flags and draw the flight HUD.  A flight frame that returns to the menu
    // draws nothing here; the menu draws on its next step.
    auto step = [&](u32 down, u32 held, float cx, float cy) {
        Game_ClearEvents(&g);
        if (g.state == APP_MENU) {
            Game_HandleMenuInput(&g, down);
            if (g.needsRedraw && g.state == APP_MENU) {
                Game_DrawMenu(&g);
                g.needsRedraw = false;
                ++draws;
            }
        } else {
            if (!Game_HandleFlightInput(&g, down)) {
                Game_UpdateFlight(&g, held, cx, cy, dt);
                // Events are one-frame flags set by the update above.
                if (g.evtBoostStart) ++boostStarts;
                if (g.evtBoostStop)  ++boostStops;
                if (g.evtLoopUp)     ++loopUps;
                if (g.evtLoopDown)   ++loopDowns;
                Game_DrawFlight(&g);
                ++draws;
            }
        }
    };
    // Button tap (pressed this frame and counted as held), a fresh press that
    // is not held (e.g. the A that confirms the time screen), and "button
    // still held from before" with nothing newly pressed.
    auto press = [&](u32 k) { step(k, k, 0.0f, 0.0f); };
    auto startFlight = [&](u32 k) { step(k, 0, 0.0f, 0.0f); };
    auto hold = [&](u32 k) { step(0, k, 0.0f, 0.0f); };

    // ------------------------------------------------------------------
    // Setup menu: May, Latias, Night, then confirm to enter flight.
    // Each want() here refers to the screen drawn by the press just before it.
    // ------------------------------------------------------------------
    press(0);            // setup 1/3, cursor on Brendan (default)
    want("SOARING - setup 1/3"); want("> Brendan");
    press(KEY_DOWN);     // > May
    want("> May");
    press(KEY_A);        // setup 2/3
    want("SOARING - setup 2/3"); want("> Latios");
    press(KEY_DOWN);     // > Latias
    want("> Latias");
    press(KEY_A);        // setup 3/3, cursor starts on Day
    want("SOARING - setup 3/3"); want("> Day");
    press(KEY_DOWN);     // > Evening
    want("> Evening");
    press(KEY_DOWN);     // > Night
    want("> Night");
    startFlight(KEY_A);  // confirms the time screen; the state becomes APP_FLYING
    expectTrue(g.state == APP_FLYING, "flight should be active after confirming the time");
    press(0);            // first flight frame (drawn and updated with dt)
    want("SOARING - flight");
    want("Trainer: May    Pokemon: Latias");
    want("Time:    Night");
    want("Music: bgm_sg_sky2.dspadpcm.bcstm");
    want("Altitude:  5 / 10");
    want("Loop:   +0 deg");
    want("R / L: loop up / loop down (tap)");
    want("A / B: boost (tap)");
    expectTrue(g.flight.speed == 0.0f, "a new flight starts hovering (speed 0)");
    expectTrue(fabsf(g.flight.y - (FLIGHT_MIN_Y + 5.0f * FLIGHT_ALTITUDE_STEP)) < 1e-3f,
               "altitude level 5 starts at world Y FLIGHT_MIN_Y + 5 steps");

    // ------------------------------------------------------------------
    // No input: hover in place.  The Pokemon must not drift forward on its
    // own, and neutral must not turn or boost.
    // ------------------------------------------------------------------
    float yaw0 = g.flight.yaw;
    float x0 = g.flight.x, z0 = g.flight.z;
    for (int i = 0; i < 30; ++i) hold(0);
    expectTrue(g.flight.yaw == yaw0, "neutral flight must not change yaw on its own");
    expectTrue(g.flight.x == x0 && g.flight.z == z0, "with no input the Pokemon hovers in place");
    expectTrue(fabsf(g.flight.speed) < 1e-4f, "with no input the speed settles at 0");
    want("Speed:      0 km/h   Boost: off");
    expectTrue(!g.flight.boosting && boostStarts == 0 && loopUps == 0 && loopDowns == 0,
               "no boost or loop without input");

    // ------------------------------------------------------------------
    // Circle Pad up: fly forward at up to 40 km/h; releasing slows to a hover.
    // ------------------------------------------------------------------
    for (int i = 0; i < 60; ++i) step(0, 0, 0.0f, 1.0f);       // full throttle up, 1 s
    expectTrue(g.flight.speed > 38.0f && g.flight.speed <= 40.01f,
               "holding the stick up accelerates to the 40 km/h forward speed");
    expectTrue(fabsf(g.flight.x - x0) < 1e-3f && g.flight.z > z0 + 6.0f * LAND_SCALE,
               "holding the stick up flies forward along the heading");
    want("Speed:     40 km/h   Boost: off");
    float zCruise = g.flight.z;
    for (int i = 0; i < 60; ++i) hold(0);                      // release: 1 s to stop
    expectTrue(fabsf(g.flight.speed) < 1.0f, "releasing the stick slows the Pokemon to a hover");
    expectTrue(g.flight.z - zCruise < 3.0f * LAND_SCALE && g.flight.z - zCruise > 1.0f * LAND_SCALE,
               "the Pokemon coasts to a stop instead of carrying on at cruise speed");
    float zStopped = g.flight.z;
    for (int i = 0; i < 30; ++i) hold(0);
    expectTrue(g.flight.z == zStopped, "once stopped it stays put with no input");

    // ------------------------------------------------------------------
    // Circle Pad down: brake and fly backwards (negative speed), at up to
    // FLIGHT_SPEED_REVERSE = 36 km/h - only a little slower than forward.
    // ------------------------------------------------------------------
    float zBeforeBack = g.flight.z;
    for (int i = 0; i < 60; ++i) step(0, 0, 0.0f, -1.0f);      // full throttle down, 1 s
    expectTrue(g.flight.speed < -35.0f && g.flight.speed >= -36.01f,
               "holding the stick down reverses at up to 36 km/h backwards");
    expectTrue(FLIGHT_SPEED_REVERSE > FLIGHT_SPEED_FORWARD * 0.85f &&
               FLIGHT_SPEED_REVERSE < FLIGHT_SPEED_FORWARD &&
               g.flight.speed > -FLIGHT_SPEED_FORWARD - 0.01f,
               "reverse is only a little slower than forward (36 vs 40 km/h)");
    expectTrue(g.flight.z < zBeforeBack - 5.0f, "reversing moves the Pokemon backwards at nearly cruise speed");
    expectTrue(g.flight.distance > 0.0f, "the distance counter keeps counting while reversing");
    for (int i = 0; i < 60; ++i) hold(0);
    float zBackStopped = g.flight.z;
    for (int i = 0; i < 30; ++i) hold(0);
    expectTrue(fabsf(g.flight.speed) < 1.0f && fabsf(g.flight.z - zBackStopped) < 1e-4f,
               "releasing the stick after reversing settles back into a hover");

    // ------------------------------------------------------------------
    // Boost: tap A -> one forward burst lasting about FLIGHT_BOOST_TIME,
    // back to a hover when it ends (stick centred).
    // ------------------------------------------------------------------
    press(KEY_A);
    expectTrue(g.flight.boosting && boostStarts == 1, "tapping A starts one boost");
    expectTrue(fabsf(g.flight.boostFxTimer - (FLIGHT_BOOST_TIME + BOOST_FX_TAIL)) < 1e-4f,
               "tapping A arms the boost effect window for the burst plus its tail");
    want("Boost: ON");
    float zBoostStart = g.flight.z;
    float rollStart = g.flight.boostRoll;
    expectTrue(rollStart > 0.0f && rollStart < 0.5f,
               "a boost starts the sideways loop near 0 degrees");
    float rollPrev = rollStart;
    for (int i = 0; i < 57; ++i) {
        hold(0);                                // 58 frames (0.97 s) into the boost
        expectTrue(g.flight.boostRoll > rollPrev, "boost barrel roll keeps turning through the burst");
        rollPrev = g.flight.boostRoll;
    }
    expectTrue(g.flight.boosting, "boost should still be active just under 1 s after the tap");
    want("Boost: ON");
    expectTrue(g.flight.boostRoll > 5.5f && g.flight.boostRoll < 6.28318531f,
               "the boost barrel roll is nearly a full 360-degree loop at 0.97 s");
    float speedPeak = g.flight.speed;
    expectTrue(speedPeak > 80.0f, "boost should raise speed toward 90 km/h");
    expectTrue(g.flight.z > zBoostStart + 10.0f, "the boost drives the Pokemon forward");
    for (int i = 0; i < 4; ++i) hold(0);       // past 1 s
    expectTrue(!g.flight.boosting && boostStops == 1, "boost ends by itself after about 1 s");
    expectTrue(g.flight.boostRoll == 0.0f, "the barrel roll lands back level when the boost ends");
    // The visual wind layer outlives the burst by BOOST_FX_TAIL (v14): the
    // effect timer is still running right after the boost stops, and reaches
    // zero by the time the speed has settled back to a hover.
    expectTrue(g.flight.boostFxTimer > 0.0f && g.flight.boostFxTimer < BOOST_FX_TAIL,
               "boost wind effect lingers briefly after the boost ends");
    want("Boost: off");
    for (int i = 0; i < 60; ++i) hold(0);
    expectTrue(g.flight.boostFxTimer == 0.0f, "boost wind effect expires into a zero timer");
    expectTrue(g.flight.speed < speedPeak && fabsf(g.flight.speed) < 1.0f,
               "with the stick centred the speed settles back to a hover after the boost");

    // Holding A must not keep boosting: press and hold A for 70 frames.
    press(KEY_A);
    expectTrue(g.flight.boosting && boostStarts == 2, "second tap starts a second boost");
    for (int i = 0; i < 69; ++i) step(0, KEY_A, 0.0f, 0.0f);
    expectTrue(!g.flight.boosting && boostStops == 2, "holding A does not extend the boost past 1 s");
    want("Boost: off");
    for (int i = 0; i < 30; ++i) step(0, KEY_A, 0.0f, 0.0f);
    expectTrue(!g.flight.boosting && boostStarts == 2, "a held A never re-triggers the boost");
    hold(0); // release A

    // ------------------------------------------------------------------
    // Loop: tap R -> one upward loop (3 s, +360 deg), then level again, as in
    // the original game.  3 s matches the game's pmflip01 clip (90 frames at
    // 30 fps), so the clip plays at its authored speed.  Holding R does not
    // repeat it.
    // ------------------------------------------------------------------
    press(KEY_R);                                             // 1 frame in
    expectTrue(g.flight.loopTimer > 0.0f && g.flight.loopDir == 1 && loopUps == 1,
               "tapping R starts one loop-up maneuver");
    expectTrue(fabsf(g.flight.loopFxTimer - (FLIGHT_LOOP_TIME + LOOP_FX_LINGER)) < 1e-4f,
               "tapping R arms the loop effect window for the loop plus its linger");
    want("Loop:   +2 deg");
    for (int i = 0; i < 9; ++i) step(0, KEY_R, 0.0f, 0.0f);   // 10 frames in
    want("Loop:  +20 deg");
    for (int i = 0; i < 80; ++i) step(0, KEY_R, 0.0f, 0.0f);  // 90 frames in (1.5 s)
    expectTrue(g.flight.loopTimer > 0.0f, "the loop should still be running at 1.5 s");
    // Ring burst starts LOOP_FX_PRE (0.55 s) before the loop completes: at
    // 1.5 s (elapsed 1.5 s, 1.15 s before completion) the burst is not active,
    // i.e. boostFx-style check: elapsed < FLIGHT_LOOP_TIME - LOOP_FX_PRE.
    expectTrue((FLIGHT_LOOP_TIME + LOOP_FX_LINGER - g.flight.loopFxTimer) <
               (FLIGHT_LOOP_TIME - LOOP_FX_PRE),
               "no ring burst yet in the middle of the loop");
    want("Loop: -180 deg");
    for (int i = 0; i < 89; ++i) step(0, KEY_R, 0.0f, 0.0f);  // 179 frames in
    expectTrue((FLIGHT_LOOP_TIME + LOOP_FX_LINGER - g.flight.loopFxTimer) >
               (FLIGHT_LOOP_TIME - LOOP_FX_PRE),
               "ring burst window is open just before the loop completes");
    expectTrue(g.flight.loopFxTimer > LOOP_FX_LINGER,
               "loop effect timer still covers the loop itself at 179 frames");
    want("Loop:   -2 deg");
    step(0, KEY_R, 0.0f, 0.0f);                               // 180 frames = 3 s
    expectTrue(g.flight.loopTimer == 0.0f && g.flight.loopAngle == 0.0f && g.flight.loopDir == 0,
               "the loop finishes after 3 s and resets level");
    expectTrue(fabsf(g.flight.loopFxTimer - LOOP_FX_LINGER) < 1e-3f,
               "loop effect timer restarts its linger when the loop completes");
    expectTrue(loopUps == 1, "the loop fires exactly once");
    want("Loop:   +0 deg");
    for (int i = 0; i < 30; ++i) step(0, KEY_R, 0.0f, 0.0f); // still holding R
    expectTrue(g.flight.loopTimer == 0.0f && g.flight.loopAngle == 0.0f && loopUps == 1,
               "holding R does not start another loop");
    expectTrue(g.flight.loopFxTimer > 0.0f && g.flight.loopFxTimer < 0.15f,
               "ring linger is nearly over 0.5 s after the loop completed");
    hold(0); // release R
    for (int i = 0; i < 10; ++i) hold(0);
    expectTrue(g.flight.loopFxTimer == 0.0f, "loop effect timer expires after the linger");

    // Tap L -> downward loop (negative angle), mirroring R.
    press(KEY_L);
    expectTrue(g.flight.loopTimer > 0.0f && g.flight.loopDir == -1 && loopDowns == 1,
               "tapping L starts one loop-down maneuver");
    for (int i = 0; i < 9; ++i) step(0, KEY_L, 0.0f, 0.0f);   // 10 frames
    want("Loop:  -20 deg");
    expectTrue(g.flight.loopAngle < -15.0f && g.flight.loopAngle > -25.0f, "L loops downward (-angle)");
    for (int i = 0; i < 80; ++i) step(0, KEY_L, 0.0f, 0.0f);  // 90 frames: 1.5 s
    want("Loop: -180 deg");
    for (int i = 0; i < 90; ++i) step(0, KEY_L, 0.0f, 0.0f);  // 180 frames: 3 s, finished
    expectTrue(g.flight.loopTimer == 0.0f && g.flight.loopAngle == 0.0f && loopDowns == 1,
               "the downward loop finishes after 3 s and fires once");
    expectTrue(fabsf(g.flight.loopFxTimer - LOOP_FX_LINGER) < 1e-3f,
               "the downward loop also restarts the effect linger on completion");
    hold(0);
    expectTrue(g.flight.loopFxTimer > 0.0f, "loop effect still lingering right after the loop ends");

    // ------------------------------------------------------------------
    // Circle Pad steering: turning banks the view, and neutral stays straight.
    // ------------------------------------------------------------------
    float yawBefore = g.flight.yaw;
    for (int i = 0; i < 30; ++i) step(0, 0, 1.0f, 0.0f);       // stick right
    expectTrue(g.flight.yaw < yawBefore - 0.3f, "stick right turns the heading right (yaw decreases)");
    expectTrue(g.flight.bank > 0.25f && g.flight.bank <= 0.5f, "steering right banks right (+bank)");
    float yawHeld = g.flight.yaw;
    for (int i = 0; i < 40; ++i) hold(0);
    expectTrue(g.flight.yaw == yawHeld, "releasing the stick stops the turn at once");
    expectTrue(fabsf(g.flight.bank) < 0.05f, "the bank levels out when steering stops");
    float yawMid = g.flight.yaw;
    for (int i = 0; i < 30; ++i) step(0, 0, -1.0f, 0.0f);      // stick left
    expectTrue(g.flight.yaw > yawMid + 0.3f, "stick left turns the heading left (yaw increases)");
    expectTrue(g.flight.bank < -0.25f, "steering left banks left (-bank)");
    hold(0);

    // ------------------------------------------------------------------
    // Flight boundary: past FLIGHT_BORDER_RADIUS the player's steering is
    // taken over and the Pokemon banks round in a U-turn back to the island.
    // ------------------------------------------------------------------
    g.flight.x = 0.0f;
    g.flight.z = FLIGHT_BORDER_RADIUS - 4.0f * LAND_SCALE;   // 4 * LAND_SCALE units inside the border
    g.flight.yaw = 0.0f;                        // aimed straight out to sea
    g.flight.bank = 0.0f;
    g.flight.speed = 40.0f;
    float rInside = sqrtf(g.flight.x * g.flight.x + g.flight.z * g.flight.z);
    expectTrue(rInside < FLIGHT_BORDER_RADIUS, "border test starts inside the boundary");
    // Hold the stick up (fly forward) the whole time: 4 * LAND_SCALE units to
    // the border at FLIGHT_CRUISE_SPEED (26.4 units/s) is about 27 frames,
    // leaving ~32 frames of automatic turn.
    for (int i = 0; i < 60; ++i) step(0, 0, 0.0f, 1.0f);
    expectTrue(g.flight.z > FLIGHT_BORDER_RADIUS, "the flight did cross the border");
    expectTrue(g.flight.yaw < -0.85f && g.flight.yaw > -1.45f,
               "past the border the heading turns back toward the island");
    // Heading out along +Z the autopilot turns right (yaw decreases), and the
    // steering convention is yaw decreasing = right turn = +bank.
    expectTrue(g.flight.bank > 0.30f && g.flight.bank < 0.5f,
               "the automatic turn banks the Pokemon into it");
    want("Returning to the island...");
    for (int i = 0; i < 240; ++i) step(0, 0, 0.0f, 1.0f);   // 4 s more: U-turn completes
    float rNow = sqrtf(g.flight.x * g.flight.x + g.flight.z * g.flight.z);
    float inward = (g.flight.x * sinf(g.flight.yaw) + g.flight.z * cosf(g.flight.yaw)) / rNow;
    expectTrue(inward < -0.9f, "autopilot now heads straight back at the island");
    expectTrue(rNow < FLIGHT_BORDER_RADIUS, "the Pokemon is heading back inside the border");
    float yawHome = g.flight.yaw;
    hold(0);                                    // first frame inside: control returns
    expectTrue(g.flight.yaw == yawHome, "once back inside the border the autopilot is released (no more turning)");
    for (int i = 0; i < 120; ++i) hold(0);

    // Climb and dive still work while held, at FLIGHT_CLIMB_RATE levels per
    // second, which is FLIGHT_CRUISE_SPEED world units per second vertically.
    float alt0 = g.flight.altitude;
    float yClimb0 = g.flight.y;
    for (int i = 0; i < 30; ++i) hold(KEY_X);              // 0.5 s
    expectTrue(fabsf((g.flight.altitude - alt0) - 0.5f * FLIGHT_CLIMB_RATE) < 1e-3f &&
               fabsf((g.flight.y - yClimb0) - 0.5f * FLIGHT_CRUISE_SPEED) < 1e-2f,
               "X climbs at the cruise speed (1.76 levels/s = 8.8 world units/s)");
    for (int i = 0; i < 30; ++i) hold(KEY_Y);
    expectTrue(fabsf(g.flight.altitude - alt0) < 1e-3f && fabsf(g.flight.y - yClimb0) < 1e-2f,
               "Y dives back down at the same speed");
    want("Altitude:  5 / 10");

    // ------------------------------------------------------------------
    // Altitude floor and collision: level 0 skims just above the buildings,
    // and terrain, volcano and buildings push the Pokemon up instead of
    // letting it pass through them.
    // ------------------------------------------------------------------
    World_ClearCollision();
    expectTrue(fabsf(World_FlightFloor(0.0f, -30.0f) - FLIGHT_MIN_Y) < 1e-4f,
               "over flat ground the collision floor is the minimum flight height");
    expectTrue(fabsf(World_FlightFloor(500.0f, 0.0f) - FLIGHT_MIN_Y) < 1e-4f,
               "over the sea the collision floor is the minimum flight height");
    expectTrue(fabsf(World_FlightFloor(-WORLD_HALF_EXTENT - 5.0f, 0.0f) - FLIGHT_MIN_Y) < 1e-4f,
               "outside the collision grid the floor is the minimum flight height");

    // Synthetic obstacle 12 high over x 18..22, z 18..22 (building/volcano).
    // v1.5: the obstacle and the flight heights follow LAND_SCALE.
    World_AddCollisionTriangle(18.0f * LAND_SCALE, 12.0f * LAND_SCALE, 18.0f * LAND_SCALE,
                               22.0f * LAND_SCALE, 12.0f * LAND_SCALE, 18.0f * LAND_SCALE,
                               21.0f * LAND_SCALE, 12.0f * LAND_SCALE, 22.0f * LAND_SCALE);
    expectTrue(World_TerrainHeight(20.0f * LAND_SCALE, 20.0f * LAND_SCALE) >= 12.0f * LAND_SCALE,
               "synthetic obstacle is recorded in the height grid");
    expectTrue(World_TerrainHeight(23.0f * LAND_SCALE, 20.0f * LAND_SCALE) >= 12.0f * LAND_SCALE,
               "neighbouring cells share the obstacle height");
    expectTrue(World_TerrainHeight(60.0f * LAND_SCALE, 60.0f * LAND_SCALE) == 0.0f,
               "far from the obstacle the terrain height is zero");
    expectTrue(fabsf(World_FlightFloor(20.0f * LAND_SCALE, 20.0f * LAND_SCALE) -
                     (12.0f * LAND_SCALE + FLIGHT_CLEARANCE)) < 1e-4f,
               "the collision floor is obstacle height plus clearance");
    // A low triangle (top 3) stays under the minimum flight height.
    World_AddCollisionTriangle(-20.0f, 3.0f, 60.0f, -16.0f, 3.0f, 60.0f, -18.0f, 3.0f, 63.0f);
    expectTrue(fabsf(World_FlightFloor(-18.0f, 61.0f) - FLIGHT_MIN_Y) < 1e-4f,
               "low terrain stays below the minimum flight height");
    // Triangles below sea level and overlapping edges do not break the grid.
    World_AddCollisionTriangle(-5.0f, -2.0f, -5.0f, 5.0f, -1.0f, -5.0f, 0.0f, -3.0f, 5.0f);
    World_AddCollisionTriangle(1000.0f, 9.0f, 1000.0f, 1001.0f, 9.0f, 1000.0f, 1000.0f, 9.0f, 1001.0f);
    World_AddCollisionTriangle(-220.0f, 9.0f, -20.0f, -200.0f, 9.0f, -20.0f, -210.0f, 9.0f, -30.0f);
    expectTrue(fabsf(World_FlightFloor(0.0f, 0.0f) - FLIGHT_MIN_Y) < 1e-4f &&
               fabsf(World_FlightFloor(-191.0f, -25.0f) - FLIGHT_MIN_Y) < 1e-4f &&
               fabsf(World_FlightFloor(150.0f, -150.0f) - FLIGHT_MIN_Y) < 1e-4f,
               "underground and out-of-grid triangles are ignored");

    // Fly at altitude level 0 in the open: the Pokemon settles at FLIGHT_MIN_Y.
    g.flight.x = 0.0f;
    g.flight.z = -30.0f * LAND_SCALE;
    g.flight.yaw = 0.0f;
    g.flight.speed = 0.0f;
    g.flight.altitude = 5.0f;
    g.flight.loopTimer = 0.0f; g.flight.loopAngle = 0.0f; g.flight.loopDir = 0;
    for (int i = 0; i < 190; ++i) hold(KEY_Y);          // dive to the bottom (5 levels at 1.76 levels/s = 171 frames)
    expectTrue(g.flight.altitude == 0.0f, "diving reaches altitude level 0");
    expectTrue(fabsf(g.flight.y - FLIGHT_MIN_Y) < 1e-3f,
               "level 0 flies at the minimum height above the buildings");
    want("Altitude:  0 / 10");

    // Move over the synthetic obstacle at level 0: pushed up to its floor.
    g.flight.x = 20.0f * LAND_SCALE;
    g.flight.z = 20.0f * LAND_SCALE;
    hold(0);
    expectTrue(fabsf(g.flight.y - (12.0f * LAND_SCALE + FLIGHT_CLEARANCE)) < 1e-3f,
               "an obstacle stops the Pokemon at its collision floor");
    want("Altitude:  2 / 10");
    // Climb above it: level 2 (16) clears the 13.5 floor.
    g.flight.altitude = 2.0f;
    hold(0);
    expectTrue(fabsf(g.flight.y - (FLIGHT_MIN_Y + 2.0f * FLIGHT_ALTITUDE_STEP)) < 1e-3f,
               "climbing above an obstacle clears it");
    want("Altitude:  2 / 10");
    // Diving back into it stops at the floor instead of passing through.
    g.flight.altitude = 0.5f;
    hold(0);
    expectTrue(fabsf(g.flight.y - (12.0f * LAND_SCALE + FLIGHT_CLEARANCE)) < 1e-3f,
               "descending over an obstacle stops at its floor");
    // Fly off the obstacle at level 0: back down to the minimum height.
    g.flight.x = 0.0f;
    g.flight.z = -30.0f * LAND_SCALE;
    g.flight.altitude = 0.0f;
    hold(0);
    expectTrue(fabsf(g.flight.y - FLIGHT_MIN_Y) < 1e-3f,
               "leaving the obstacle at level 0 returns to the minimum height");
    g.flight.altitude = 5.0f;
    hold(0);
    World_ClearCollision();

    // ------------------------------------------------------------------
    // Select leaves flight; the setup menu remembers May.
    // ------------------------------------------------------------------
    press(KEY_SELECT);
    expectTrue(g.state == APP_MENU && !g.flight.boosting && g.flight.loopTimer == 0.0f &&
               g.flight.bank == 0.0f && g.flight.boostRoll == 0.0f &&
               g.flight.boostTimer == 0.0f && g.flight.boostFxTimer == 0.0f &&
               g.flight.loopFxTimer == 0.0f,
               "leaving flight resets boost, barrel roll, loop, bank and both effect timers");
    press(0);            // the menu redraws on this frame
    want("SOARING - setup 1/3"); want("> May");

    // Forward/back navigation keeps confirmed choices.
    press(KEY_A);  want("SOARING - setup 2/3"); want("> Latias");
    press(KEY_SELECT);
    want("SOARING - setup 1/3"); want("> May");
    press(KEY_A);
    want("SOARING - setup 2/3"); want("> Latias");
    press(KEY_A);  want("SOARING - setup 3/3"); want("> Night");
    startFlight(KEY_A);
    expectTrue(g.state == APP_FLYING, "second flight should start");
    press(0);            // first flight frame of the second flight
    want("SOARING - flight");
    want("Trainer: May    Pokemon: Latias");
    want("Time:    Night");
    want("Altitude:  5 / 10");
    want("Loop:   +0 deg");
    want("Distance: 0 m");
    expectTrue(g.flight.speed == 0.0f && g.flight.distance == 0.0f &&
               g.flight.boostFxTimer == 0.0f && g.flight.loopFxTimer == 0.0f,
               "a new flight starts clean, hovering, with no leftover loop, boost or effects");
    // Select leaves flight again, then Start quits from the setup menu.
    press(KEY_SELECT);
    press(0);
    want("SOARING - setup 1/3"); want("> May");
    press(KEY_START);

    // End of the scripted session: put the real stdout back, read the capture
    // file into `output`, and split it at every "@@CLEAR@@\n" marker so that
    // screens[i] is the text of draw i (the text between marker i and i+1).
    std::fflush(stdout);
    dup2(savedStdout, fileno(stdout));
    close(savedStdout);
    std::rewind(capture);
    char buf[4096];
    size_t got;
    while ((got = std::fread(buf, 1, sizeof(buf), capture)) > 0) output.append(buf, got);
    std::fclose(capture);

    // One substring per consoleClear(); a marker at the very end leaves no
    // extra screen because the substring only starts after the marker.
    std::vector<std::string> screens;
    const std::string mark = "@@CLEAR@@\n";
    size_t pos = 0;
    while ((pos = output.find(mark, pos)) != std::string::npos) {
        pos += mark.size();
        size_t end = output.find(mark, pos);
        screens.push_back(output.substr(pos, end == std::string::npos ? end : end - pos));
    }

    // The number of captured screens must equal the number of draw calls, and
    // every recorded HUD expectation is looked up in its own draw's screen.
    if ((int)screens.size() != draws) {
        std::cerr << "FAIL: expected " << draws << " draws, captured " << screens.size() << "\n";
        ++failures;
    }
    for (size_t k = 0; k < wants.size(); ++k) {
        int idx = wants[k].first;
        if (idx < 0 || idx >= (int)screens.size()) {
            std::cerr << "FAIL: draw " << idx << " missing for [" << wants[k].second << "]\n";
            ++failures;
            continue;
        }
        expectFrame(screens[(size_t)idx], wants[k].second.c_str());
    }

    // Morning, Day and Evening must select the daytime soundtrack; Night uses the other.
    if (std::string(Game_MusicForTime(TIME_MORNING)) != "bgm_sg_sky.dspadpcm.bcstm" ||
        std::string(Game_MusicForTime(TIME_DAY)) != "bgm_sg_sky.dspadpcm.bcstm" ||
        std::string(Game_MusicForTime(TIME_EVENING)) != "bgm_sg_sky.dspadpcm.bcstm" ||
        std::string(Game_MusicForTime(TIME_NIGHT)) != "bgm_sg_sky2.dspadpcm.bcstm") {
        std::cerr << "FAIL: soundtrack mapping is wrong\n";
        ++failures;
    }

    // The time screen offers four options: Morning, Day, Evening, Night.
    if (GAME_SCREENS[2].count != 4 ||
        std::string(GAME_TIME_NAMES[TIME_MORNING]) != "Morning" ||
        std::string(GAME_TIME_NAMES[TIME_DAY]) != "Day" ||
        std::string(GAME_TIME_NAMES[TIME_EVENING]) != "Evening" ||
        std::string(GAME_TIME_NAMES[TIME_NIGHT]) != "Night") {
        std::cerr << "FAIL: time-of-day choices are wrong\n";
        ++failures;
    }

    // A fresh game can pick Morning: the cursor starts on Day, and one Up
    // moves it to Morning.  This uses a second, independent Game so the main
    // scripted session above stays untouched; inputs are fed directly to the
    // handlers without drawing the HUD.
    {
        Game m;
        Game_Init(&m);
        Game_HandleMenuInput(&m, KEY_A);    // confirm Brendan
        Game_HandleMenuInput(&m, KEY_A);    // confirm Latios -> time screen
        if (m.cursor[2] != (int)TIME_DAY) {
            std::cerr << "FAIL: time cursor should start on Day\n";
            ++failures;
        }
        Game_HandleMenuInput(&m, KEY_UP);
        Game_HandleMenuInput(&m, KEY_A);    // confirm Morning -> flight starts
        if (m.state != APP_FLYING || m.timeSel != TIME_MORNING ||
            std::string(GAME_TIME_NAMES[m.timeSel]) != "Morning") {
            std::cerr << "FAIL: selecting Morning did not start a morning flight\n";
            ++failures;
        }
    }

    // ------------------------------------------------------------------
    // Consistent movement speeds (v12).  Forward cruise, climb, dive and the
    // steering arc all move the Pokemon's position at FLIGHT_CRUISE_SPEED
    // (40 km/h = 8.8 world units/s); reverse is a little slower
    // (FLIGHT_REVERSE_SPEED = 36 km/h = 7.92 units/s, 90% of forward); a
    // boost stays the one faster move.  Full steering turns at
    // FLIGHT_TURN_RATE = cruise / FLIGHT_TURN_RADIUS = 1.1 rad/s.  A fresh
    // Game is driven directly at 60 fps, out over the sea so the collision
    // floor cannot interfere.
    {
        Game m;
        Game_Init(&m);
        Game_HandleMenuInput(&m, KEY_A);    // Brendan
        Game_HandleMenuInput(&m, KEY_A);    // Latios -> time screen
        Game_HandleMenuInput(&m, KEY_A);    // Day -> start flight
        const float fdt = 1.0f / 60.0f;
        const int frames = 30;              // 0.5 s measurement window
        const float span = (float)frames * fdt;
        m.flight.x = 0.0f;
        m.flight.z = -300.0f;               // sea, inside the 320-unit boundary
        m.flight.yaw = 0.0f;
        m.flight.altitude = 5.0f;

        // Forward: settle on full throttle up, then measure the world speed.
        for (int i = 0; i < 180; ++i) Game_UpdateFlight(&m, 0, 0.0f, 1.0f, fdt);
        float xBefore = m.flight.x, z0 = m.flight.z;
        for (int i = 0; i < frames; ++i) Game_UpdateFlight(&m, 0, 0.0f, 1.0f, fdt);
        float vFwd = (m.flight.z - z0) / span;
        if (!(fabsf(m.flight.speed - FLIGHT_SPEED_FORWARD) < 0.05f &&
              fabsf(vFwd - FLIGHT_CRUISE_SPEED) < 0.02f && fabsf(vFwd - 26.4f) < 0.02f &&
              fabsf(m.flight.x - xBefore) < 1e-4f)) {
            std::cerr << "FAIL: forward cruise should move at FLIGHT_CRUISE_SPEED 26.4 units/s (got "
                      << vFwd << " units/s at " << m.flight.speed << " km/h)\n";
            ++failures;
        }

        // Brake to a hover, then reverse: a little slower than forward.
        for (int i = 0; i < 180; ++i) Game_UpdateFlight(&m, 0, 0.0f, 0.0f, fdt);
        if (m.flight.speed != 0.0f) { std::cerr << "FAIL: hover before reverse\n"; ++failures; }
        for (int i = 0; i < 150; ++i) Game_UpdateFlight(&m, 0, 0.0f, -1.0f, fdt);
        z0 = m.flight.z;
        for (int i = 0; i < frames; ++i) Game_UpdateFlight(&m, 0, 0.0f, -1.0f, fdt);
        float vRev = (z0 - m.flight.z) / span;              // backwards, as a magnitude
        if (!(fabsf(m.flight.speed + FLIGHT_SPEED_REVERSE) < 0.05f &&
              fabsf(vRev - FLIGHT_REVERSE_SPEED) < 0.02f &&
              vRev > vFwd * 0.85f && vRev < vFwd * 0.95f)) {
            std::cerr << "FAIL: reverse should move at FLIGHT_REVERSE_SPEED 23.76 units/s = 90% of forward (got "
                      << vRev << " units/s = " << (100.0f * vRev / vFwd) << "% of forward at "
                      << m.flight.speed << " km/h)\n";
            ++failures;
        }

        // Brake to a hover, then climb (X) and dive (Y): the vertical world
        // speed must equal the forward cruise speed, both ways.
        for (int i = 0; i < 180; ++i) Game_UpdateFlight(&m, 0, 0.0f, 0.0f, fdt);
        m.flight.altitude = 2.0f;
        Game_UpdateFlight(&m, 0, 0.0f, 0.0f, fdt);
        float yBase = m.flight.y, altBase = m.flight.altitude;
        for (int i = 0; i < frames; ++i) Game_UpdateFlight(&m, KEY_X, 0.0f, 0.0f, fdt);
        float vUp = (m.flight.y - yBase) / span;
        float altUp = (m.flight.altitude - altBase) / span;
        if (!(fabsf(vUp - vFwd) < 0.02f && fabsf(vUp - FLIGHT_CRUISE_SPEED) < 0.02f &&
              fabsf(altUp - FLIGHT_CLIMB_RATE) < 1e-3f && fabsf(altUp - 1.76f) < 1e-3f)) {
            std::cerr << "FAIL: climb should move at the forward cruise speed 26.4 units/s (got "
                      << vUp << " units/s = " << altUp << " levels/s)\n";
            ++failures;
        }
        float yTop = m.flight.y, altTop = m.flight.altitude;
        for (int i = 0; i < frames; ++i) Game_UpdateFlight(&m, KEY_Y, 0.0f, 0.0f, fdt);
        float vDown = (yTop - m.flight.y) / span;
        if (!(fabsf(vDown - vFwd) < 0.02f && fabsf(vDown - FLIGHT_CRUISE_SPEED) < 0.02f &&
              fabsf(m.flight.altitude - altBase) < 1e-3f)) {
            std::cerr << "FAIL: dive should move at the forward cruise speed 26.4 units/s (got "
                      << vDown << " units/s, altitude " << altBase << " -> " << m.flight.altitude << ")\n";
            ++failures;
        }
        (void)altTop;

        // Steering at cruise: full right stick turns at FLIGHT_TURN_RATE
        // (1.1 rad/s = cruise speed around the FLIGHT_TURN_RADIUS 24-unit
        // circle at LAND_SCALE 3) while the Pokemon keeps flying its arc at
        // the same 26.4 units/s.
        for (int i = 0; i < 180; ++i) Game_UpdateFlight(&m, 0, 0.0f, 1.0f, fdt);
        float yawStart = m.flight.yaw, px = m.flight.x, pz = m.flight.z, path = 0.0f;
        for (int i = 0; i < frames; ++i) {
            Game_UpdateFlight(&m, 0, 1.0f, 1.0f, fdt);
            float dx = m.flight.x - px, dz = m.flight.z - pz;
            path += sqrtf(dx * dx + dz * dz);
            px = m.flight.x;
            pz = m.flight.z;
        }
        float vArc = path / span;
        float yawRate = (yawStart - m.flight.yaw) / span;   // right turn: yaw decreases
        float radius = vArc / yawRate;
        if (!(fabsf(vArc - vFwd) < 0.02f && fabsf(yawRate - FLIGHT_TURN_RATE) < 1e-3f &&
              fabsf(yawRate - 1.1f) < 1e-3f && fabsf(radius - FLIGHT_TURN_RADIUS) < 0.05f)) {
            std::cerr << "FAIL: steering at cruise should turn at 1.1 rad/s on the FLIGHT_TURN_RADIUS circle at 26.4 units/s (got "
                      << yawRate << " rad/s, radius " << radius << ", arc speed " << vArc << ")\n";
            ++failures;
        }

        // For the record: a boost is still the one faster move (90 km/h).
        // Brake to a hover and point back along +Z so the z distance is the
        // whole path length.
        for (int i = 0; i < 180; ++i) Game_UpdateFlight(&m, 0, 0.0f, 0.0f, fdt);
        m.flight.yaw = 0.0f;
        Game_UpdateFlight(&m, KEY_A, 0.0f, 0.0f, fdt);
        float zB = m.flight.z;
        for (int i = 0; i < 50; ++i) Game_UpdateFlight(&m, KEY_A, 0.0f, 0.0f, fdt);
        float vBoost = (m.flight.z - zB) / (50.0f * fdt);
        if (!(vBoost > vFwd * 1.3f)) {
            std::cerr << "FAIL: a boost should stay faster than cruise (got " << vBoost << " units/s)\n";
            ++failures;
        }
    }

    std::cerr << (failures ? "FLOW TEST FAILED\n" : "FLOW TEST PASSED\n");
    return failures ? 1 : 0;
}
