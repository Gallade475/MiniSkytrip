#include <ft2build.h>
#include FT_FREETYPE_H
#include <string.h>
#include "font.h"

// --- glyph storage ---
// freetype's bitmap buffer is only valid until the next FT_Load_Char call,
// so we must copy each glyph out into our own pool.
static u8  glyphPool[128 * 1024];
static u32 poolUsed = 0;

#define MAX_GLYPHS 256
static Glyph cache[MAX_GLYPHS];
static bool  cached[MAX_GLYPHS];

static FT_Library library;
static FT_Face    face;

bool Font_Init(const void* ttfData, u32 size, u16 pixelHeight) {
    if (FT_Init_FreeType(&library)) return false;

    if (FT_New_Memory_Face(library, (const FT_Byte*)ttfData,
                           (FT_Long)size, 0, &face)) {
        FT_Done_FreeType(library);
        return false;
    }

    if (FT_Set_Pixel_Sizes(face, 0, pixelHeight)) {
        FT_Done_Face(face);
        FT_Done_FreeType(library);
        return false;
    }

    return true;
}

const Glyph* Font_GetGlyph(u32 cp) {
    if (cp >= MAX_GLYPHS) return 0;
    if (cached[cp])       return &cache[cp];

    if (FT_Load_Char(face, cp, FT_LOAD_RENDER)) return 0;

    FT_GlyphSlot slot = face->glyph;
    FT_Bitmap&   bm   = slot->bitmap;

    u32 sz = (u32)bm.width * (u32)bm.rows;
    if (poolUsed + sz > sizeof(glyphPool)) return 0;

    u8* dst = glyphPool + poolUsed;
    memcpy(dst, bm.buffer, sz);
    poolUsed += sz;

    Glyph& g    = cache[cp];
    g.width     = bm.width;
    g.height    = bm.rows;
    g.advance   = slot->advance.x >> 6;   // 26.6 fixed point -> pixels
    g.bearingX  = slot->bitmap_left;
    g.bearingY  = slot->bitmap_top;
    g.pixels    = dst;
    cached[cp]  = true;
    return &g;
}

void Font_Exit(void) {
    FT_Done_Face(face);
    FT_Done_FreeType(library);
}
