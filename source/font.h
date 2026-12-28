#pragma once
#include <3ds/types.h>

extern "C" {
    extern const unsigned char source_font_ttf[];
    extern const unsigned int  source_font_ttf_len;
}

typedef struct {
    u16 width;        // bitmap width in pixels
    u16 height;       // bitmap height in pixels
    int advance;      // pen advance after this glyph, in pixels
    int bearingX;     // left edge offset from pen position
    int bearingY;     // top edge offset from baseline
    const u8* pixels; // width*height bytes of alpha coverage (0-255)
} Glyph;

bool Font_Init(const void* ttfData, u32 size, u16 pixelHeight);
const Glyph* Font_GetGlyph(u32 codepoint);
void Font_Exit(void);
