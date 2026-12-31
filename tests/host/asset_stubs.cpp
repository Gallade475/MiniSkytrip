// Inert libctru definitions for tests/host/asset_test.cpp.
//
// asset_test.cpp compiles the whole of source/main.cpp against the host stubs
// in tests/host, so every libctru entry point that main.cpp references needs a
// definition at link time even though the asset test never drives the app
// loop, audio output or display.  linearAlloc maps to malloc so the test can
// release buffers with free().
#include <3ds.h>
#include <stdlib.h>
#include "game.h"

// Video / console / input stubs: every query reports "no button held", "no
// 3D slider", "no main loop" and "zero time", which keeps the unused main
// loop in soaring_app_main() from ever running a frame if it were called.
void gfxInitDefault(void) {}
void gfxExit(void) {}
int  consoleInit(int gfx, void* config) { (void)gfx; (void)config; return 0; }
void consoleClear(void) {}
PrintConsole* consoleGetDefault(void) { return NULL; }
void hidScanInput(void) {}
u32  hidKeysDown(void) { return 0; }
u32  hidKeysHeld(void) { return 0; }
void hidCircleRead(circlePosition* pos) { if (pos) { pos->dx = 0; pos->dy = 0; } }
void gspWaitForVBlank(void) {}
bool aptMainLoop(void) { return false; }
u64  osGetTime(void) { return 0; }
s64  svcGetSystemTick(void) { return 0; }
float osGet3DSliderState(void) { return 0.0f; }
void gfxSet3D(bool enable) { (void)enable; }
void* linearAlloc(size_t size) { return malloc(size); }
void  linearFree(void* ptr) { free(ptr); }

// NDSP audio stubs.  ndspInit() fails on purpose (returns -1), so the audio
// code paths inside main.cpp stay inactive and the test never touches sound.
Result ndspInit(void) { return -1; }
void   ndspExit(void) {}
void   ndspSetOutputMode(ndspOutputMode mode) { (void)mode; }
void   ndspSetOutputCount(int count) { (void)count; }
void   ndspChnReset(int id) { (void)id; }
void   ndspChnSetInterp(int id, ndspInterpType type) { (void)id; (void)type; }
void   ndspChnSetRate(int id, float rate) { (void)id; (void)rate; }
void   ndspChnSetFormat(int id, u16 format) { (void)id; (void)format; }
void   ndspChnSetMix(int id, float mix[12]) { (void)id; (void)mix; }
void   ndspChnSetAdpcmCoefs(int id, u16 coefs[16]) { (void)id; (void)coefs; }
void   ndspChnWaveBufClear(int id) { (void)id; }
void   ndspChnWaveBufAdd(int id, ndspWaveBuf* buf) { (void)id; (void)buf; }

// Game_* no-ops: main.cpp calls these from its unused main loop; asset_test
// exercises the game-flow logic through tests/host/sim.cpp instead.
void Game_Init(Game* g) { (void)g; }
void Game_ClearEvents(Game* g) { (void)g; }
void Game_HandleMenuInput(Game* g, u32 kDown) { (void)g; (void)kDown; }
bool Game_HandleFlightInput(Game* g, u32 kDown) { (void)g; (void)kDown; return false; }
void Game_UpdateFlight(Game* g, u32 kHeld, float circleX, float circleY, float dt) { (void)g; (void)kHeld; (void)circleX; (void)circleY; (void)dt; }
void Game_DrawMenu(const Game* g) { (void)g; }
int  Game_FormatFlight(const Game* g, char lines[][GAME_HUD_COLS + 1], int maxLines) {
    (void)g; (void)lines; (void)maxLines; return 0;
}
void Game_DrawFlight(const Game* g) { (void)g; }
