#pragma once
// Minimal libctru surface used by the host-side tests (flow simulation and
// asset-loader checks).  Nothing here is used by the real 3DS build.

#include <3ds/types.h>
#include <stddef.h>
#include <stdlib.h>

#define KEY_A      (1u << 0)
#define KEY_B      (1u << 1)
#define KEY_SELECT (1u << 2)
#define KEY_START  (1u << 3)
#define KEY_DOWN   (1u << 4)
#define KEY_UP     (1u << 5)
#define KEY_R      (1u << 6)
#define KEY_L      (1u << 7)
#define KEY_X      (1u << 8)
#define KEY_Y      (1u << 9)
// New 3DS C-stick bits (same positions as libctru's hid.h).
#define KEY_CSTICK_RIGHT (1u << 24)
#define KEY_CSTICK_LEFT  (1u << 25)
#define KEY_CSTICK_UP    (1u << 26)
#define KEY_CSTICK_DOWN  (1u << 27)

#define GFX_TOP    0
#define GFX_BOTTOM 1
#define GFX_LEFT   0
#define GFX_RIGHT  1

typedef s32 Result;
#define R_FAILED(res) ((res) < 0)

#define GX_TRANSFER_FLIP_VERT(x)        (x)
#define GX_TRANSFER_OUT_TILED(x)        (x)
#define GX_TRANSFER_RAW_COPY(x)         (x)
#define GX_TRANSFER_IN_FORMAT(x)        (x)
#define GX_TRANSFER_OUT_FORMAT(x)       (x)
#define GX_TRANSFER_SCALING(x)          (x)
#define GX_TRANSFER_FMT_RGBA8           0
#define GX_TRANSFER_FMT_RGB8            1
#define GX_TRANSFER_SCALE_NO            0

typedef struct { s16 dx, dy; } circlePosition;

void gfxInitDefault(void);
void gfxExit(void);
int  consoleInit(int gfx, void* config);
void consoleClear(void);

/* Minimal libctru console surface for the direct flight HUD in main.cpp.
   consoleGetDefault() returns NULL on the host, so main.cpp keeps using its
   printf path there. */
typedef struct ConsoleFont { unsigned char* gfx; int asciiOffset; int numChars; } ConsoleFont;
typedef struct PrintConsole {
    ConsoleFont font;
    u16* frameBuffer;
    int cursorX, cursorY, prevCursorX, prevCursorY;
    int consoleWidth, consoleHeight, windowX, windowY, windowWidth, windowHeight;
    int tabSize;
    u16 fg, bg;
    int flags;
    void* PrintChar;
    bool consoleInitialised;
} PrintConsole;
PrintConsole* consoleGetDefault(void);
void hidScanInput(void);
u32  hidKeysDown(void);
u32  hidKeysHeld(void);
void hidCircleRead(circlePosition* pos);
void gspWaitForVBlank(void);
bool aptMainLoop(void);
u64  osGetTime(void);
s64  svcGetSystemTick(void);
float osGet3DSliderState(void);
void gfxSet3D(bool enable);
void* linearAlloc(size_t size);
void  linearFree(void* ptr);
static inline void GSPGPU_FlushDataCache(const void* addr, u32 size) { (void)addr; (void)size; }
static inline void DSP_FlushDataCache(const void* addr, u32 size) { (void)addr; (void)size; }

/* NDSP */
typedef enum { NDSP_OUTPUT_MONO = 0, NDSP_OUTPUT_STEREO = 1 } ndspOutputMode;
typedef enum { NDSP_INTERP_POLYPHASE = 0, NDSP_INTERP_LINEAR = 1, NDSP_INTERP_NONE = 2 } ndspInterpType;

#define NDSP_FORMAT_MONO_PCM16   1
#define NDSP_FORMAT_MONO_ADPCM   3

typedef struct { u16 index; s16 history0; s16 history1; } ndspAdpcmData;

typedef struct tag_ndspWaveBuf {
    union {
        void* data_pcm8;
        s16*  data_pcm16;
        u8*   data_adpcm;
        void* data;
    };
    u32 nsamples;
    ndspAdpcmData* adpcm_data;
    bool looping;
    u8   status;
    u16  sequence_id;
    struct tag_ndspWaveBuf* next;
} ndspWaveBuf;

Result ndspInit(void);
void   ndspExit(void);
void   ndspSetOutputMode(ndspOutputMode mode);
void   ndspSetOutputCount(int count);
void   ndspChnReset(int id);
void   ndspChnSetInterp(int id, ndspInterpType type);
void   ndspChnSetRate(int id, float rate);
void   ndspChnSetFormat(int id, u16 format);
void   ndspChnSetMix(int id, float mix[12]);
void   ndspChnSetAdpcmCoefs(int id, u16 coefs[16]);
void   ndspChnWaveBufClear(int id);
void   ndspChnWaveBufAdd(int id, ndspWaveBuf* buf);
