#include <3ds.h>
#include <cstdio>

// ---------------------------------------------------------------------------
// Screen descriptors — one entry per menu screen
// ---------------------------------------------------------------------------
struct Screen {
    const char* prompt;
    const char* choices[3];
    int count;
};

static const Screen screens[] = {
    { "Who will you soar with?",       { "Brendan", "May" },          2 },
    { "Which Pokemon will you ride?",  { "Latios",  "Latias" },       2 },
    { "What time of day?",             { "Day", "Evening", "Night" }, 3 },
};
static const int SCREEN_COUNT = 3;

// ---------------------------------------------------------------------------
// Selection state
// ---------------------------------------------------------------------------
typedef enum { PLAYER_BRENDAN, PLAYER_MAY }           PlayerChoice;
typedef enum { POKEMON_LATIOS, POKEMON_LATIAS }       PokemonChoice;
typedef enum { TIME_DAY, TIME_EVENING, TIME_NIGHT }   TimeChoice;
typedef enum { APP_MENU, APP_FLYING }                 AppState;

static AppState  appState = APP_MENU;
static int       screenIdx = 0;
static int       cursor[SCREEN_COUNT] = { 0, 0, 0 };

static PlayerChoice  playerSel  = PLAYER_BRENDAN;
static PokemonChoice pokemonSel = POKEMON_LATIOS;
static TimeChoice    timeSel    = TIME_DAY;

// ---------------------------------------------------------------------------
// Rendering (placeholder — replace with freetype/citro3d later)
// ---------------------------------------------------------------------------
static bool needsRedraw = true;

static void drawMenu() {
    consoleClear();
    printf("\n  %s\n\n", screens[screenIdx].prompt);
    for (int i = 0; i < screens[screenIdx].count; ++i) {
        printf("  %s %s\n", cursor[screenIdx] == i ? ">" : " ",
               screens[screenIdx].choices[i]);
    }
    printf("\n  D-Pad: move    A: confirm\n");
    printf("  Select: back    Start: quit\n");
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
static void handleMenuInput(u32 kDown) {
    const Screen& s = screens[screenIdx];

    if (kDown & KEY_UP) {
        cursor[screenIdx] = (cursor[screenIdx] - 1 + s.count) % s.count;
        needsRedraw = true;
    }
    if (kDown & KEY_DOWN) {
        cursor[screenIdx] = (cursor[screenIdx] + 1) % s.count;
        needsRedraw = true;
    }

    if (kDown & KEY_A) {
        if (screenIdx == 0) {
            playerSel   = (cursor[0] == 0) ? PLAYER_BRENDAN : PLAYER_MAY;
            screenIdx   = 1;
            cursor[1]   = 0;
        } else if (screenIdx == 1) {
            pokemonSel  = (cursor[1] == 0) ? POKEMON_LATIOS : POKEMON_LATIAS;
            screenIdx   = 2;
            cursor[2]   = 0;
        } else {
            timeSel     = (TimeChoice)cursor[2];
            appState    = APP_FLYING;
        }
        needsRedraw = true;
    }

    if (kDown & KEY_SELECT && screenIdx > 0) {
        screenIdx--;
        cursor[screenIdx] = 0;
        needsRedraw = true;
    }
}

static void handleFlyingInput(u32 kDown) {
    // X/Y altitude, L/R loops, A/B boost go here once 3D is wired up.
    if (kDown & KEY_SELECT) {
        appState  = APP_MENU;
        screenIdx = 0;
        cursor[0] = 0;
        needsRedraw = true;
    }
}

// ---------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);

    while (aptMainLoop()) {
        hidScanInput();
        u32 kDown = hidKeysDown();

        if (kDown & KEY_START) break;

        if (appState == APP_MENU) {
            handleMenuInput(kDown);
            if (needsRedraw) { drawMenu(); needsRedraw = false; }
        } else {
            handleFlyingInput(kDown);
        }
    }

    gfxExit();
    return 0;
}
