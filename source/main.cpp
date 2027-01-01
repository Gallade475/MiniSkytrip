// ---------------------------------------------------------------------------
// MiniSkytrip - Nintendo 3DS front end
//
// Renders the landmass / sky dome OBJ models with the PNG textures from gfx/,
// tints them for the chosen time of day, plays the BCSTM soundtracks through
// NDSP and synthesises the interaction sound effects.  All menu and flight
// logic lives in game.h / game.cpp.
// ---------------------------------------------------------------------------
#include <3ds.h>
#include <citro3d.h>
#include <png.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <malloc.h>

#include "game.h"
#include "vshader_shbin.h"
#include "anim.h"
#include "skin.h"

#define SCREEN_W 400
#define SCREEN_H 240

#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
// Framebuffer clear value for GPU_RB_RGBA8.  The 3DS stores RGBA8 pixels as
// the bytes A,B,G,R in memory, so a little-endian u32 in 0xRRGGBBAA order
// (the same layout as the official C3D test's CLEAR_COLOR 0x777777FF).
static u32 RGBA32(u8 r, u8 g, u8 b, u8 a) {
    return ((u32)r << 24) | ((u32)g << 16) | ((u32)b << 8) | (u32)a;
}

// Little-endian integer readers for the binary formats parsed below (BCSTM
// section headers and INFO entries); the source pointer needs no alignment.
static u16 rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

// ---------------------------------------------------------------------------
// Asset lookup
// ---------------------------------------------------------------------------
// Files are looked up next to the .3dsx first, then in a few common folders.
static char g_baseDir[512] = "sdmc:/3ds/MiniSkytrip/";
static int  g_missingCount = 0;
static char g_firstMissing[64] = "";

static FILE* openAsset(const char* rel, char* usedPath, size_t usedN) {
    static const char* const kFallbacks[] = {
        "sdmc:/3ds/MiniSkytrip/",
        "sdmc:/MiniSkytrip/",
        "romfs:/",
    };
    char path[768];
    snprintf(path, sizeof(path), "%s%s", g_baseDir, rel);
    FILE* f = fopen(path, "rb");
    if (!f) {
        for (unsigned i = 0; i < sizeof(kFallbacks) / sizeof(kFallbacks[0]); ++i) {
            snprintf(path, sizeof(path), "%s%s", kFallbacks[i], rel);
            f = fopen(path, "rb");
            if (f) break;
        }
    }
    if (f && usedPath && usedN) snprintf(usedPath, usedN, "%s", path);
    return f;
}

// Records one failed asset load for the bottom-screen "Missing asset" line:
// the first missing file is remembered by name, later failures only bump the
// count (printStatusLine shows "+more" when it is above one).
static void noteMissing(const char* rel) {
    if (g_missingCount == 0) snprintf(g_firstMissing, sizeof(g_firstMissing), "%s", rel);
    ++g_missingCount;
}

// Loads a whole file.  linear=true puts the buffer in linear memory (needed
// for vertex buffers); the returned buffer has one extra NUL byte.
static void* loadAsset(const char* rel, bool linear, size_t* outSize) {
    char path[768];
    FILE* f = openAsset(rel, path, sizeof(path));
    if (!f) { noteMissing(rel); return NULL; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); noteMissing(rel); return NULL; }
    long len = ftell(f);
    if (len <= 0) { fclose(f); noteMissing(rel); return NULL; }
    rewind(f);
    void* buf = linear ? linearAlloc((u32)len + 1) : malloc((size_t)len + 1);
    if (!buf) { fclose(f); noteMissing(rel); return NULL; }
    size_t got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    if (got != (size_t)len) {
        if (linear) linearFree(buf); else free(buf);
        noteMissing(rel);
        return NULL;
    }
    ((char*)buf)[len] = '\0';
    if (outSize) *outSize = (size_t)len;
    return buf;
}

// ---------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------
struct Tex {
    C3D_Tex tex;
    bool ok;
    u8   detail;   // edge density in percent, see loadPngTexture (0 = solid/generated)
};

// 8x8 Morton (Z-order) index of texel (x, y) inside one texture tile: x bit 0,
// y bit 0, x bit 1, y bit 1, x bit 2, y bit 2 packed into bits 0..5 (0..63).
// This is the 3DS GPU's RGBA8 tile swizzle; the PNG loader, the sky gradient
// builder and the host tests all use it to address swizzled texels.
static inline u32 morton8(int x, int y) {
    return (u32)((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
                 ((x & 4) << 2) | ((y & 4) << 3));
}

// ground.png (the terrain atlas, land slot 0) is a 512x512 tile atlas used
// exactly as authored: no texel of it is modified.  The reference FBX of the
// ripped game files (Hoenn Landmass + Water.fbx) was compared triangle by
// triangle with the bundled OBJ and its ground.png with the bundled one, and
// both are the game's own data: every triangle has the same position,
// material and UVs, and the atlas is pixel-identical.  What looked like
// missing art in v20/v21 is the game's own map art, which the reference
// render confirms:
//   x  72..156, y   0.. 56  town collage (buildings, plaza) - the raised
//                           Mossdeep platform, pillars, wharf, pad and town
//                           ground
//   x   0..266, y 247..512  brown rock - the volcano / Mt. Pyre mountain, its
//                           mesas, the east rock and the NE outcrops
//   x 296..352, y 198..250  pale town-on-white strip - the rivers and
//                           waterfalls (211 faces of the terrain mesh)
// v20/v21 repainted the collage and the rock with mirrored atlas tiles and
// v22 replaced those with generated noise textures; v23 removes the repaint
// so the land is drawn with the authored atlas and UVs again, matching the
// reference render.  The 3D buildings still come from house.png (slot 2).
//
// Decodes a PNG with libpng and stores it as a swizzled GPU_RGBA8 texture.
// The 3DS texture memory order for RGBA8 is A, B, G, R per texel, in 8x8
// Morton-swizzled tiles.
static bool loadPngTexture(Tex* out, const char* rel, bool eraseFacades = false) {
    memset(out, 0, sizeof(*out));
    size_t size = 0;
    void* fileBuf = loadAsset(rel, false, &size);
    if (!fileBuf) return false;

    png_image img;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    bool ok = false;

    if (png_image_begin_read_from_memory(&img, fileBuf, size)) {
        img.format = PNG_FORMAT_RGBA;
        void* rgba = malloc(PNG_IMAGE_SIZE(img));
        if (rgba && png_image_finish_read(&img, NULL, rgba, 0, NULL)) {
            int w = (int)img.width, h = (int)img.height;
            // Content signature: share of pixels (sampled every second row and
            // column) that differ strongly from the pixel two to the right.
            // The facade atlas is dense with building rows (~33%), the
            // terrain atlas is mostly smooth patches (~9%); sceneInit uses
            // this to tell the two atlases apart even when their files are
            // renamed or re-saved at each other's size.
            int ediff = 0, etotal = 0;
            {
                const u8* sp = (const u8*)rgba;
                for (int y = 0; y < h; y += 2) {
                    const u8* row = sp + (size_t)y * (size_t)w * 4;
                    for (int x = 0; x + 2 < w; x += 2) {
                        const u8* a = row + (size_t)x * 4;
                        const u8* b = a + 8;
                        ++etotal;
                        int dr = (int)a[0] - (int)b[0]; if (dr < 0) dr = -dr;
                        int dg = (int)a[1] - (int)b[1]; if (dg < 0) dg = -dg;
                        int db = (int)a[2] - (int)b[2]; if (db < 0) db = -db;
                        if (dr > 24 || dg > 24 || db > 24) ++ediff;
                    }
                }
            }
            out->detail = (u8)(etotal ? (ediff * 100 + etotal / 2) / etotal : 0);
            // eraseFacades (the land slot's atlas call) is kept for the call
            // sites and the host tests but no longer patches anything: since
            // v23 the terrain atlas is uploaded exactly as authored (see the
            // note above).
            (void)eraseFacades;
            // Mipmapped (v16): every PNG texture gets the full mip chain.  The
            // land atlas, the alpha overlay and the sea tile are sampled at
            // extreme minification out to the horizon, where LINEAR/LINEAR
            // without mipmaps fetches up to four texels per pixel that sit in
            // tiles far apart in memory (a texel-cache miss on every pixel).
            // Trilinear filtering selects a small mip level instead, which is
            // the largest fill-rate saving in a flight frame.
            if (C3D_TexInitMipmap(&out->tex, (u16)w, (u16)h, GPU_RGBA8)) {
                u8* dst = (u8*)out->tex.data;
                const u8* src = (const u8*)rgba;
                size_t tilesW = (size_t)(w / 8);
                for (int ty = 0; ty < h; ty += 8) {
                    for (int tx = 0; tx < w; tx += 8) {
                        u8* tile = dst + (((size_t)(ty / 8) * tilesW) + (size_t)(tx / 8)) * 64 * 4;
                        for (int py = 0; py < 8; ++py) {
                            for (int px = 0; px < 8; ++px) {
                                const u8* s = src + ((size_t)(ty + py) * (size_t)w + (size_t)(tx + px)) * 4;
                                u8* d = tile + (size_t)morton8(px, py) * 4;
                                d[0] = s[3]; // alpha
                                d[1] = s[2]; // blue
                                d[2] = s[1]; // green
                                d[3] = s[0]; // red
                            }
                        }
                    }
                }
                // Build levels 1..maxLevel in place from the level-0 texels
                // just written (same 8x8 Morton swizzle, citro3d's RGBA8
                // downscaler), then flush level 0 and the chain so the GPU
                // sees them (TexInit memory is uncached on hardware).
                C3D_TexGenerateMipmap(&out->tex, GPU_TEXFACE_2D);
                C3D_TexFlush(&out->tex);
                C3D_TexSetWrap(&out->tex, GPU_REPEAT, GPU_REPEAT);
                C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
                C3D_TexSetFilterMipmap(&out->tex, GPU_LINEAR);
                out->ok = true;
                ok = true;
            }
        }
        free(rgba);
        png_image_free(&img);
    }
    free(fileBuf);
    return ok;
}

// 8x8 opaque white texture used when a model's PNG could not be loaded: the
// group is still drawn, textured only by its lit vertex colour, so a missing
// or unreadable image never hides the geometry itself.
static bool makeSolidTexture(Tex* out, u8 r, u8 g, u8 b, u8 a) {
    memset(out, 0, sizeof(*out));
    if (!C3D_TexInit(&out->tex, 8, 8, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    for (int i = 0; i < 64; ++i) {
        dst[i * 4 + 0] = a; // RGBA8 texel order on the 3DS is A, B, G, R
        dst[i * 4 + 1] = b;
        dst[i * 4 + 2] = g;
        dst[i * 4 + 3] = r;
    }
    GSPGPU_FlushDataCache(dst, 64u * 4u);
    C3D_TexSetWrap(&out->tex, GPU_REPEAT, GPU_REPEAT);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}

// Tileable procedural lava texture (LAVA_TEX_SIZE square, RGBA8 swizzled).
// The bundled assets contain no lava image or material, so the crater pool
// uses this generated texture.  v19 replaces the smooth noise blobs with a
// cooled-crust lava lake: periodic Worley cells (LAVA_CELLS x LAVA_CELLS
// hashed feature points per tile) form the plates of dark crust, and the
// distance between the two nearest feature points is zero on a cell border,
// so the crack network sits where (F2 - F1) is small.  Cracks glow deep red
// at the plate rims and yellow in their cores where the large-scale heat
// field is high; two periodic fbm layers add the hot/cold regions, the crust
// mottling and a gentle domain warp so the plates are not straight-edged.
// Every field wraps at its period, so the 128x128 tile repeats seamlessly,
// and LAVA_SCROLL_* in drawLava makes the pattern drift.
#define LAVA_TEX_SIZE 128
#define LAVA_CELLS    6

static float lavaLattice(int x, int y, int period) {
    x %= period; if (x < 0) x += period;
    y %= period; if (y < 0) y += period;
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + 0x9e3779b9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFFu) / 16777215.0f;
}

static float lavaValue(float u, float v, int period) {
    float x = u * (float)period, y = v * (float)period;
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - (float)x0, fy = y - (float)y0;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float a = lavaLattice(x0, y0, period), b = lavaLattice(x0 + 1, y0, period);
    float c = lavaLattice(x0, y0 + 1, period), d = lavaLattice(x0 + 1, y0 + 1, period);
    float top = a + (b - a) * fx, bot = c + (d - c) * fx;
    return top + (bot - top) * fy;
}

// Periodic value-noise fbm: `octaves` octaves starting at `base` cells per
// tile (each octave doubles the period, so the sum still wraps).
static float lavaFbm(float u, float v, int base, int octaves) {
    float sum = 0.0f, amp = 1.0f, norm = 0.0f;
    int period = base;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * lavaValue(u, v, period);
        norm += amp;
        amp *= 0.55f;
        period *= 2;
    }
    return sum / norm;
}

static float lavaSmooth(float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    return x * x * (3.0f - 2.0f * x);
}

static float lavaClamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

// Periodic Worley lookup at (u, v): distance to the nearest and second
// nearest hashed feature point (in cell units) and the nearest cell's id.
static void lavaWorley(float u, float v, float* f1, float* f2, float* cid) {
    const float x = u * (float)LAVA_CELLS, y = v * (float)LAVA_CELLS;
    const int ix = (int)floorf(x), iy = (int)floorf(y);
    float d1 = 9.0f, d2 = 9.0f, id = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int cx = ix + dx, cy = iy + dy;
            const float px = (float)cx + lavaLattice(cx, cy, LAVA_CELLS);
            const float py = (float)cy + lavaLattice(cx + 17, cy + 31, LAVA_CELLS);
            const float ex = x - px, ey = y - py;
            const float d = sqrtf(ex * ex + ey * ey);
            if (d < d1) {
                d2 = d1; d1 = d;
                id = lavaLattice(cx + 5, cy + 7, LAVA_CELLS);
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
    *f1 = d1; *f2 = d2; *cid = id;
}

static bool makeLavaTexture(Tex* out) {
    memset(out, 0, sizeof(*out));
    if (!C3D_TexInit(&out->tex, LAVA_TEX_SIZE, LAVA_TEX_SIZE, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    const int tilesW = LAVA_TEX_SIZE / 8;
    for (int y = 0; y < LAVA_TEX_SIZE; ++y) {
        for (int x = 0; x < LAVA_TEX_SIZE; ++x) {
            const float u = ((float)x + 0.5f) / (float)LAVA_TEX_SIZE;
            const float v = ((float)y + 0.5f) / (float)LAVA_TEX_SIZE;
            // Domain warp (periodic, so the tile stays seamless), then the
            // crust plates and the large-scale heat field.
            const float wu = lavaFbm(u + 0.17f, v + 0.43f, 4, 3) - 0.5f;
            const float wv = lavaFbm(u + 0.61f, v + 0.29f, 4, 3) - 0.5f;
            const float uu = u + wu * 0.22f, vv = v + wv * 0.22f;
            float f1, f2, cid;
            lavaWorley(uu, vv, &f1, &f2, &cid);
            const float heat = lavaFbm(u + 0.31f, v + 0.77f, 2, 2);
            const float mott = lavaFbm(uu + 0.05f, vv + 0.11f, 8, 2);
            const float edge = f2 - f1;                    // 0 on a crack
            const float glow = lavaSmooth(1.0f - edge / 0.30f);   // wide halo
            const float core = lavaSmooth(1.0f - edge / 0.10f);   // crack centre
            const float hot  = lavaSmooth((heat - 0.20f) / 0.42f);
            // Dark crust plate, tone varying by plate and mottling.
            const float pt = 0.06f + 0.11f * cid + 0.12f * mott;
            float r = pt, g = pt * 0.22f, b = pt * 0.16f;
            // Crack colour: deep red-orange halo, yellow core in hot areas.
            const float hr = lavaClamp01(0.55f + 0.55f * glow);
            const float hg = lavaClamp01((0.12f + 0.34f * hot) * glow + (0.38f + 0.60f * hot) * core);
            const float hb = (0.02f + 0.16f * hot * hot) * core + 0.03f * glow * hot;
            r = r + (hr - r) * glow;
            g = g + (hg - g) * core * 0.85f;
            b = b + (hb - b) * core;
            // Warm spill from the cracks onto the plate edges.
            r = lavaClamp01(r + 0.26f * glow * glow);
            g = lavaClamp01(g + 0.14f * glow * glow * hot);
            b = lavaClamp01(b + 0.03f * glow * glow);
            const size_t tile = ((size_t)(y / 8) * (size_t)tilesW + (size_t)(x / 8)) * 64u;
            u8* d = dst + (tile + (size_t)morton8(x & 7, y & 7)) * 4u;
            d[0] = 255;                                    // alpha
            d[1] = (u8)(b * 255.0f + 0.5f);                // blue
            d[2] = (u8)(g * 255.0f + 0.5f);                // green
            d[3] = (u8)(r * 255.0f + 0.5f);                // red
        }
    }
    GSPGPU_FlushDataCache(dst, (u32)LAVA_TEX_SIZE * (u32)LAVA_TEX_SIZE * 4u);
    C3D_TexSetWrap(&out->tex, GPU_REPEAT, GPU_REPEAT);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}


// ---------------------------------------------------------------------------
// OBJ loader (triangles grouped by material "matN", creased smooth normals)
// ---------------------------------------------------------------------------
struct Vertex {
    float x, y, z;
    float u, v;
    float nx, ny, nz;
    // v25: per-vertex colour, PICA attribute 3 -> v3, UBYTE4 normalised to
    // 0..1 by the GPU.  The land and sky dome carry the game's own BCH vertex
    // colour attribute (models/<name>.col, see loadObjModel); every other
    // mesh (ocean, lava, effects, characters) is white, so the shader's
    // multiply (data/vshader.pica) is a no-op there.
    u8 r, g, b, a;
};
typedef char VertexSizeCheck[(sizeof(Vertex) == 36) ? 1 : -1];

// White vertex colour = no tint for the shader multiply.
static inline void vertexSetWhite(Vertex* v) { v->r = 255; v->g = 255; v->b = 255; v->a = 255; }

struct Group {
    int  first;    // first vertex in the VBO
    int  count;    // vertex count
    int  tex;      // index into the model's texture array, -1 = none
    bool overlay;  // alpha-tested / blended layer
};

#define MAX_GROUPS 8

struct Model {
    Vertex* vbo;
    Group   groups[MAX_GROUPS];
    int     groupCount;
    int     texCount;
    Tex*    tex;
    float   maxY;      // highest point after scaling (terrain height)
    float   radius;    // horizontal half-extent after scaling
    bool    ok;
    int     vboVerts;  // total vertices in the VBO (3 per triangle)
    u16*    srcIndex;  // skinned models: VBO vertex -> source vertex (NULL otherwise)
};

// One parsed OBJ face (already fan-triangulated) waiting to be emitted: the
// indices into the loader's vertex array (p) and texcoord array (t), plus the
// material slot in effect when the face was read (slotCount = fallback).
// Faces are collected first because the VBO is laid out group by group: the
// slot counts and group start offsets are only known after the whole file has
// been parsed.
struct TriRef {
    int   p[3];
    int   t[3];
    short slot;
    short pad;   // padding to a 4-byte multiple
};

// Returns the next whitespace-separated token of an OBJ line, writing a NUL
// over the delimiter after it (so the line buffer is modified in place) and
// advancing *cur past it.  Returns NULL at the end of the line.
static char* objNextToken(char** cur) {
    char* s = *cur;
    while (*s == ' ' || *s == '\t' || *s == '\r') ++s;
    if (!*s) { *cur = s; return NULL; }
    char* start = s;
    while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') ++s;
    if (*s) *s++ = '\0';
    *cur = s;
    return start;
}

// Parses a decimal integer (optional + or - sign) at the start of *pp and
// advances *pp past its digits, leaving it on the next character (e.g. the
// '/' of an OBJ face entry "v/vt/vn").  Returns false if no digit follows the
// sign, in which case *out and *pp are unchanged.
static bool parseIntPrefix(const char** pp, int* out) {
    const char* p = *pp;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; } else if (*p == '+') ++p;
    if (*p < '0' || *p > '9') return false;
    int val = 0;
    while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); ++p; }
    *out = neg ? -val : val;
    *pp = p;
    return true;
}

// Crease angle (cosine) shared by the OBJ loader (land, sky and the
// characters' rest-pose normals, which v1.3 skins): adjacent faces whose
// normals are within 60 degrees of each other are smoothed together
// (area-weighted); sharper edges keep their hard crease.
#define SMOOTH_CREASE_COS 0.5f

// Recomputes smooth normals for a triangle VBO whose corners are in
// consecutive triples.  cornerSrc[i] is the source vertex of VBO corner i
// (raw OBJ vertex index for loaded models, u16 model.srcIndex for posed
// characters), so every copy of a shared vertex receives the same normal.
// A corner averages the unit normals of all faces around its source vertex
// whose normal is within acos(creaseCos) of the corner's own face; building
// corners and other sharp edges stay hard, while terrain, rock and character
// surfaces shade smoothly.  Averaging only faces that are themselves within
// the crease of the corner's own face keeps the result within that crease
// too (the sum of m unit vectors that each dot the face normal by at least
// creaseCos has length at most m, so its dot with the face normal is at
// least creaseCos).  faceNormals (cornerCount floats = 3 per face) stores
// the unit face normal of every face (zero for a degenerate face) once, so
// the adjacency inner loop only dots vectors and never takes a square root
// (v1.3: this now runs once at load; posed character normals are skinned).  faceNormals, head
// (srcCount ints) and next (cornerCount ints) are caller-provided scratch.
template <typename CornerSrc>
static void computeCreasedNormals(Vertex* vbo, int cornerCount, const CornerSrc* cornerSrc,
                                  int srcCount, float creaseCos, float* faceNormals,
                                  int* head, int* next) {
    const int faceCount = cornerCount / 3;
    for (int f = 0; f < faceCount; ++f) {
        const Vertex* a = &vbo[f * 3 + 0];
        const Vertex* b = &vbo[f * 3 + 1];
        const Vertex* c = &vbo[f * 3 + 2];
        float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
        float wx = c->x - a->x, wy = c->y - a->y, wz = c->z - a->z;
        float fx = uy * wz - uz * wy;
        float fy = uz * wx - ux * wz;
        float fz = ux * wy - uy * wx;
        float fl = sqrtf(fx * fx + fy * fy + fz * fz);
        if (fl > 1e-12f) { fx /= fl; fy /= fl; fz /= fl; }
        else { fx = 0.0f; fy = 0.0f; fz = 0.0f; }
        faceNormals[f * 3 + 0] = fx;
        faceNormals[f * 3 + 1] = fy;
        faceNormals[f * 3 + 2] = fz;
    }
    for (int i = 0; i < srcCount; ++i) head[i] = -1;
    for (int i = 0; i < cornerCount; ++i) {
        int s = (int)cornerSrc[i];
        next[i] = head[s];
        head[s] = i;
    }
    for (int i = 0; i < cornerCount; ++i) {
        const int f = i / 3;
        const float ax = faceNormals[f * 3 + 0], ay = faceNormals[f * 3 + 1], az = faceNormals[f * 3 + 2];
        // A degenerate own face has no direction; (0,1,0) is the historic
        // fallback and still selects horizontal neighbours as before.
        const bool own = (ax != 0.0f || ay != 0.0f || az != 0.0f);
        const float nx = own ? ax : 0.0f, ny = own ? ay : 1.0f, nz = own ? az : 0.0f;
        float sx = 0.0f, sy = 0.0f, sz = 0.0f;
        for (int j = head[(int)cornerSrc[i]]; j >= 0; j = next[j]) {
            const int g = j / 3;
            const float gx = faceNormals[g * 3 + 0], gy = faceNormals[g * 3 + 1], gz = faceNormals[g * 3 + 2];
            if (gx == 0.0f && gy == 0.0f && gz == 0.0f) continue;   // degenerate face
            if (nx * gx + ny * gy + nz * gz >= creaseCos) {
                sx += gx; sy += gy; sz += gz;
            }
        }
        float sl = sqrtf(sx * sx + sy * sy + sz * sz);
        if (sl > 1e-12f) { vbo[i].nx = sx / sl; vbo[i].ny = sy / sl; vbo[i].nz = sz / sl; }
        else { vbo[i].nx = nx; vbo[i].ny = ny; vbo[i].nz = nz; }
    }
}

// slotCount material slots (mat0..mat(slotCount-1)) plus one fallback slot.
// centerY=false puts the lowest point at y=0 (terrain); centerY=true centers
// the model vertically (sky dome, which is moved to the camera each frame).
// When outPos/outSrc are given (skinned characters), the RAW (unscaled,
// uncentred) OBJ vertex positions and the per-VBO-vertex source index are
// returned for skinning: the .skin skeleton, its inverse-bind matrices and
// every animation channel live in the same raw BCH units as the OBJ, so the
// skinning math has to see those units.  outCentre (optional, 3 floats)
// receives the centre (cx, yOff, cz) that was subtracted for the VBO, so the
// caller can bring the deformed vertices back into the same model space with
// (p - centre) * scale (since v1.1 fused straight into skinDeformEx).
// Vertex colour boost (v1.0).  The baked BCH colours are low-contrast pastel
// tints (mean saturation 0.06..0.30 on land); multiplied raw they barely
// change the picture.  When a .col table is loaded its RGB is pushed through
// this transform once, in memory (the file on the SD card is never touched):
//   x = (lum + (rgb - lum) * VCOL_SAT) * VCOL_GAIN, clamped to 0..1
//   x = x ^ VCOL_GAMMA
//   x *= lum / luma(x)            (restores the vertex's original brightness)
// so saturation and local contrast rise while the average brightness stays
// where the lighting put it.  Alpha is untouched.  Tune VCOL_SAT (strength,
// 1 = off), VCOL_GAIN (overall lift before the clamp) and VCOL_GAMMA
// (contrast inside the colour, 1 = linear) in small steps.
#define VCOL_SAT   2.4f
#define VCOL_GAIN  1.25f
#define VCOL_GAMMA 1.35f

static u8 vcolQuant(float x) {
    int i = (int)(x * 255.0f + 0.5f);
    return (u8)(i < 0 ? 0 : i > 255 ? 255 : i);
}

// Applies the boost above to n RGBA8 entries, in place (RGB only).
static void vcolBoost(u8* c, int n) {
    const float sat = VCOL_SAT, gain = VCOL_GAIN, gamma = VCOL_GAMMA;
    for (int i = 0; i < n; ++i, c += 4) {
        float r = c[0] * (1.0f / 255.0f), g = c[1] * (1.0f / 255.0f), b = c[2] * (1.0f / 255.0f);
        const float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        float xr = (lum + (r - lum) * sat) * gain;
        float xg = (lum + (g - lum) * sat) * gain;
        float xb = (lum + (b - lum) * sat) * gain;
        xr = xr < 0.0f ? 0.0f : xr > 1.0f ? 1.0f : xr;
        xg = xg < 0.0f ? 0.0f : xg > 1.0f ? 1.0f : xg;
        xb = xb < 0.0f ? 0.0f : xb > 1.0f ? 1.0f : xb;
        if (gamma != 1.0f) {
            xr = powf(xr, gamma); xg = powf(xg, gamma); xb = powf(xb, gamma);
        }
        const float l2 = 0.2126f * xr + 0.7152f * xg + 0.0722f * xb;
        if (l2 > 1e-4f) {
            const float k = lum / l2;
            xr *= k; xg *= k; xb *= k;
        }
        c[0] = vcolQuant(xr); c[1] = vcolQuant(xg); c[2] = vcolQuant(xb);
    }
}

static bool loadObjModel(Model* m, const char* rel, int slotCount, u32 overlayMask,
                         float scale, bool centerY, Tex* texArray,
                         float** outPos = NULL, int* outPosCount = NULL, u16** outSrc = NULL,
                         float* outCentre = NULL, u32 noVFlipMask = 0,
                         u32 skipSlotMask = 0, bool keepOrigin = false,
                         const float* centre = NULL) {
    memset(m, 0, sizeof(*m));
    m->tex = texArray;
    m->texCount = slotCount;
    if (slotCount + 1 > MAX_GROUPS) slotCount = MAX_GROUPS - 1;

    size_t len = 0;
    char* buf = (char*)loadAsset(rel, false, &len);
    if (!buf) return false;

    float* v = NULL;  int nv = 0,  capV = 0;
    float* t = NULL;  int nt = 0,  capT = 0;
    TriRef* tri = NULL; int ntri = 0, capTri = 0;
    int curSlot = slotCount; // faces before any usemtl use the fallback slot

    char* p = buf;
    while (p && *p) {
        char* nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        char* cur = p;
        char* tok = objNextToken(&cur);
        if (tok) {
            if (tok[0] == 'v' && tok[1] == '\0') {
                float x = 0, y = 0, z = 0;
                char* a = objNextToken(&cur); if (a) x = (float)atof(a);
                char* b = objNextToken(&cur); if (b) y = (float)atof(b);
                char* c = objNextToken(&cur); if (c) z = (float)atof(c);
                if (nv == capV) {
                    int nc = capV ? capV * 2 : 8192;
                    float* nvv = (float*)realloc(v, (size_t)nc * 3 * sizeof(float));
                    if (!nvv) break;
                    v = nvv; capV = nc;
                }
                v[nv * 3 + 0] = x; v[nv * 3 + 1] = y; v[nv * 3 + 2] = z;
                ++nv;
            } else if (tok[0] == 'v' && tok[1] == 't' && tok[2] == '\0') {
                float u = 0, vv = 0;
                char* a = objNextToken(&cur); if (a) u = (float)atof(a);
                char* b = objNextToken(&cur); if (b) vv = (float)atof(b);
                if (nt == capT) {
                    int nc = capT ? capT * 2 : 8192;
                    float* ntt = (float*)realloc(t, (size_t)nc * 2 * sizeof(float));
                    if (!ntt) break;
                    t = ntt; capT = nc;
                }
                t[nt * 2 + 0] = u; t[nt * 2 + 1] = vv;
                ++nt;
            } else if (tok[0] == 'f' && tok[1] == '\0') {
                int fvi[12], fti[12], nf = 0;
                bool bad = false;
                char* a;
                while (nf < 12 && (a = objNextToken(&cur)) != NULL) {
                    const char* q = a;
                    int vi = 0, ti = 0;
                    if (!parseIntPrefix(&q, &vi)) { bad = true; break; }
                    if (*q == '/') {
                        ++q;
                        if (*q && *q != '/') {
                            if (!parseIntPrefix(&q, &ti)) { bad = true; break; }
                        }
                        if (*q == '/') {
                            ++q;
                            int dummy = 0;
                            parseIntPrefix(&q, &dummy); // optional normal index
                        }
                    }
                    fvi[nf] = (vi < 0) ? nv + vi : vi - 1;
                    fti[nf] = (ti < 0) ? nt + ti : ti - 1;
                    if (fvi[nf] < 0 || fvi[nf] >= nv) bad = true;
                    if (fti[nf] < -1 || fti[nf] >= nt) fti[nf] = -1;
                    ++nf;
                }
                if (!bad && nf >= 3) {
                    for (int k = 1; k + 1 < nf; ++k) {
                        if (ntri == capTri) {
                            int nc = capTri ? capTri * 2 : 16384;
                            TriRef* ntr = (TriRef*)realloc(tri, (size_t)nc * sizeof(TriRef));
                            if (!ntr) { bad = true; break; }
                            tri = ntr; capTri = nc;
                        }
                        TriRef* tr = &tri[ntri++];
                        tr->p[0] = fvi[0];  tr->t[0] = fti[0];
                        tr->p[1] = fvi[k];  tr->t[1] = fti[k];
                        tr->p[2] = fvi[k + 1]; tr->t[2] = fti[k + 1];
                        tr->slot = (short)curSlot;
                        tr->pad = 0;
                    }
                }
            } else if (strcmp(tok, "usemtl") == 0) {
                char* name = objNextToken(&cur);
                int slot = slotCount;
                if (name && strncmp(name, "mat", 3) == 0) {
                    int idx = atoi(name + 3);
                    if (idx >= 0 && idx < slotCount) slot = idx;
                }
                curSlot = slot;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(buf);

    if (!v || ntri == 0) {
        free(v); free(t); free(tri);
        return false;
    }

    // Bounding box over the raw vertices.
    float mn[3] = { 1e30f, 1e30f, 1e30f };
    float mx[3] = { -1e30f, -1e30f, -1e30f };
    for (int i = 0; i < nv; ++i) {
        for (int k = 0; k < 3; ++k) {
            float c = v[i * 3 + k];
            if (c < mn[k]) mn[k] = c;
            if (c > mx[k]) mx[k] = c;
        }
    }
    float cx = (mn[0] + mx[0]) * 0.5f;
    float cz = (mn[2] + mx[2]) * 0.5f;
    float yOff = centerY ? (mn[1] + mx[1]) * 0.5f : mn[1];
    // keepOrigin (v1.5, sky dome): leave the OBJ's own origin alone instead of
    // centring the bounding box.  The sky dome is authored around raw
    // (0, 0, 0): its gradient's horizon glow (texture row ~112 of sky.png)
    // sits at raw y = 0, and the lower cloud ring starts just above it.
    // Centring Y (centerY) dropped the whole dome by half its height (~50.7
    // world units at scale 1), which pushed the lower cloud ring below the
    // horizon (clouds cut off at the sea line, reported in v1.4) and left
    // only a thin sliver of the upper ring in view.  With the origin kept the
    // dome is centred on the camera at eye level: the horizon glow sits on
    // the horizon and the clouds fill 0..22 degrees above it as authored.
    // v1.8: an explicit raw centre (x, yOff, z) overrides the bounding-box
    // recentring (the rebuilt land OBJ's bbox includes the far sea sheet, see
    // kLandCentre); keepOrigin still wins so the sky dome is unaffected.
    if (centre) { cx = centre[0]; yOff = centre[1]; cz = centre[2]; }
    if (keepOrigin) { cx = 0.0f; cz = 0.0f; yOff = 0.0f; }

    int slots = slotCount + 1;
    int counts[MAX_GROUPS];
    int firsts[MAX_GROUPS];
    memset(counts, 0, sizeof(counts));
    for (int i = 0; i < ntri; ++i) {
        int s = tri[i].slot;
        // Slots in skipSlotMask are dropped completely (the riders' Go-Goggles:
        // the dumped soaring models have the mask mesh over the face).  -1
        // marks the dropped triangles; the emit loop below skips them.
        if (s >= 0 && s < 32 && (skipSlotMask & (1u << s))) {
            tri[i].slot = -1;
            continue;
        }
        if (s < 0 || s >= slots) s = slotCount;
        tri[i].slot = (short)s;
        counts[s] += 3;
    }
    int total = 0;
    for (int s = 0; s < slots; ++s) { firsts[s] = total; total += counts[s]; }
    if (total == 0) { free(v); free(t); free(tri); return false; }

    Vertex* vb = (Vertex*)linearAlloc((u32)total * sizeof(Vertex));
    if (!vb) { free(v); free(t); free(tri); noteMissing(rel); return false; }

    u16* srcIdx = outSrc ? (u16*)malloc((size_t)total * sizeof(u16)) : NULL;
    if (outSrc && !srcIdx) { linearFree(vb); free(v); free(t); free(tri); noteMissing(rel); return false; }
    // Raw OBJ vertex index of every VBO corner, in VBO order: the adjacency
    // key for computeCreasedNormals below.
    int* cornerSrc = (int*)malloc((size_t)total * sizeof(int));
    if (!cornerSrc) {
        if (outSrc) free(srcIdx);
        linearFree(vb); free(v); free(t); free(tri); noteMissing(rel); return false;
    }

    int cursor[MAX_GROUPS];
    for (int s = 0; s < slots; ++s) cursor[s] = firsts[s];

    // v25: optional per-OBJ-vertex colour table next to the OBJ (<name>.col:
    // 4 bytes R,G,B,A for every OBJ `v` line, in file order).  It is the
    // game's BCH vertex colour attribute, exported from CTR Studio as glTF
    // COLOR_0 and matched to the OBJ vertices by position and UV (see
    // tools/bch_vertex_colors.py) - the OBJ format itself has no colour
    // channel.  v1.0: the RGB is boosted in memory by vcolBoost.  A missing
    // file, or one whose length does not match nv, leaves every vertex white
    // (the shader then multiplies by 1).
    u8* vcol = NULL;
    {
        const size_t rl = strlen(rel);
        if (rl > 4 && rl < 252 && strcmp(rel + rl - 4, ".obj") == 0) {
            char crel[256];
            memcpy(crel, rel, rl - 4);
            strcpy(crel + rl - 4, ".col");
            FILE* cf = openAsset(crel, NULL, 0);
            if (cf) {
                fclose(cf);
                size_t clen = 0;
                u8* cb = (u8*)loadAsset(crel, false, &clen);
                if (cb) {
                    if (clen == (size_t)nv * 4) {
                        vcolBoost(cb, nv);
                        vcol = cb;
                    } else {
                        free(cb);
                    }
                }
            }
        }
    }

    for (int i = 0; i < ntri; ++i) {
        const TriRef& tr = tri[i];
        int s = tr.slot;
        if (s < 0) continue;   // dropped by skipSlotMask
        float pa[3], pb[3], pc[3];
        for (int k = 0; k < 3; ++k) { pa[k] = v[tr.p[0] * 3 + k]; pb[k] = v[tr.p[1] * 3 + k]; pc[k] = v[tr.p[2] * 3 + k]; }

        // Face normal with the right-hand rule (fallback; corner normals are
        // replaced by the creased smooth normals after the VBO is filled).
        float ux = pb[0] - pa[0], uy = pb[1] - pa[1], uz = pb[2] - pa[2];
        float wx = pc[0] - pa[0], wy = pc[1] - pa[1], wz = pc[2] - pa[2];
        float nx = uy * wz - uz * wy;
        float ny = uz * wx - ux * wz;
        float nz = ux * wy - uy * wx;
        float nl = sqrtf(nx * nx + ny * ny + nz * nz);
        if (nl > 1e-12f) { nx /= nl; ny /= nl; nz /= nl; } else { nx = 0.0f; ny = 1.0f; nz = 0.0f; }

        int base = cursor[s];
        cursor[s] += 3;
        for (int k = 0; k < 3; ++k) {
            const float* pp = (k == 0) ? pa : (k == 1) ? pb : pc;
            int ti = tr.t[k];
            Vertex* out = &vb[base + k];
            cornerSrc[base + k] = tr.p[k];
            if (srcIdx) srcIdx[base + k] = (u16)tr.p[k];
            out->x = (pp[0] - cx) * scale;
            out->y = (pp[1] - yOff) * scale;
            out->z = (pp[2] - cz) * scale;
            if (ti >= 0) {
                out->u = t[ti * 2 + 0];
                // The 3DS GPU samples v=0 at the LAST row of the texture data
                // (the bottom PNG row), the same bottom-up convention as OBJ
                // v, so an OBJ vertex needs no flip: a plain 0..1 textured
                // quad (the setup-menu check squares of older builds) showed
                // both ground.png and house.png vertically mirrored, which is
                // exactly what a bottom-up sampler does to a PNG uploaded
                // row 0 first.  Flipping here (1 - v) mirrored the land's UV
                // map instead, scattering the atlas tiles across the island.
                // Slots in noVFlipMask keep the OBJ's own v: that is the
                // whole land model and the whole sky dome (clouds and the
                // gradient backdrop, whose textures are stored row 0 first
                // like a PNG).  The characters keep the 1 - v flip: their
                // OBJs come from the DS exporter with v outside 0..1 (e.g.
                // -0.5 or 1.4) and REPEAT wrap, and 1 - v is the same as
                // the original -v there (modulo 1).
                out->v = (noVFlipMask & (1u << s)) ? t[ti * 2 + 1] : (1.0f - t[ti * 2 + 1]);
            } else {
                out->u = 0.5f; out->v = 0.5f;
            }
            out->nx = nx; out->ny = ny; out->nz = nz;
            if (vcol) {
                const u8* c = vcol + tr.p[k] * 4;
                out->r = c[0]; out->g = c[1]; out->b = c[2]; out->a = c[3];
            } else {
                vertexSetWhite(out);
            }
        }
    }
    free(vcol);

    // Smooth the corner normals across shared source vertices, keeping a hard
    // crease wherever adjacent faces meet at more than 60 degrees.  If the
    // temporary scratch cannot be allocated the flat fallback normals above
    // are kept, so the model still draws.
    {
        float* faceNormals = (float*)malloc((size_t)total * sizeof(float));
        int* head = (int*)malloc((size_t)nv * sizeof(int));
        int* next = (int*)malloc((size_t)total * sizeof(int));
        if (faceNormals && head && next)
            computeCreasedNormals(vb, total, cornerSrc, nv, SMOOTH_CREASE_COS, faceNormals, head, next);
        free(faceNormals); free(head); free(next);
    }
    free(cornerSrc);

    // The VBO lives in uncached linear memory; flush the CPU writes so the GPU
    // reads the real vertices (characters re-flush theirs every frame).
    GSPGPU_FlushDataCache(vb, (u32)total * (u32)sizeof(Vertex));

    if (outCentre) { outCentre[0] = cx; outCentre[1] = yOff; outCentre[2] = cz; }
    if (outPos) {
        float* pos = (float*)malloc((size_t)nv * 3 * sizeof(float));
        if (pos) {
            // Raw OBJ/BCH positions, not the scaled VBO copies: see the note
            // on the declaration above.
            for (int i = 0; i < nv; ++i) {
                pos[i * 3 + 0] = v[i * 3 + 0];
                pos[i * 3 + 1] = v[i * 3 + 1];
                pos[i * 3 + 2] = v[i * 3 + 2];
            }
        }
        *outPos = pos;
        if (outPosCount) *outPosCount = pos ? nv : 0;
    }
    if (outSrc) *outSrc = srcIdx; else free(srcIdx);

    m->vbo = vb;
    m->vboVerts = total;
    m->groupCount = 0;
    for (int s = 0; s < slots; ++s) {
        if (counts[s] == 0) continue;
        Group& grp = m->groups[m->groupCount++];
        grp.first = firsts[s];
        grp.count = counts[s];
        grp.tex = (s < slotCount) ? s : -1;
        grp.overlay = (s < 32) && ((overlayMask >> s) & 1u) != 0;
    }
    m->maxY = (mx[1] - yOff) * scale;
    m->radius = ((mx[0] - mn[0]) > (mx[2] - mn[2]) ? (mx[0] - mn[0]) : (mx[2] - mn[2])) * 0.5f * scale;
    m->ok = true;

    free(v); free(t); free(tri);
    return true;
}

// ---------------------------------------------------------------------------
// Time-of-day themes
// ---------------------------------------------------------------------------
struct Theme {
    u32   clear;       // RGBA8 framebuffer clear colour (0xRRGGBBAA) = horizon haze
    float skyTint[4];  // multiplies the sky backdrop texture (v1.9: white for all
                       // themes - the strip of gfx/sky.png already carries the colours)
    float cloudTint[4];// multiplies the cloud layers drawn blended on the dome (v1.4)
    float starTint[4]; // v1.9: unlit tint of the star field layer (skytrip_hoshi)
    float horizonGlow[4]; // v1.9: unlit tint of the horizon glow band (Comb11)
    float bldgEmi[4];  // v1.9: town "light map" - extra emission on the facade atlas
                       // (land slot 2, gfx/house.png) so towns stay lit after dark
    float lightClr[4];
    float lx, ly, lz;  // direction to the light, view space
    float amb[4], dif[4], spe[4], emi[4];
    // v1.9: light animation keys from the game's own light file
    // ("3 - maybe sky gradient.bcres" -> CANM LightAnimation, 120 frames, six
    // float curves; kLightAnimKeys / sampleLightAnimation): ambient, diffuse,
    // specular and emissive multipliers at this theme's keyframe (frame 0
    // Morning, 30 Day, 60 Evening, 90 Night).  setMaterial multiplies
    // amb/dif/spe/emi by these keys for every time of day, so the amb, dif,
    // spe and emi values in the table below are stored pre-divided by the key
    // (base = intended keyframe brightness / key) and the rendered keyframe
    // brightness stays the tuned value in every theme.
    float lightMap[4];
    // Fallback gradient only used when gfx/sky.png cannot be read; normally
    // the dome textures are sampled straight from that file's strips.
    u8    skyTop[3], skyMid[3], skyHorizon[3];
    u8    skyCol;      // column of gfx/sky.png sampled for this theme's gradient
    bool  stars;       // Night carries the full starfield
};

// The view-space light direction is close to "above and in front", matching
// the overhead terrain normals so the land stays readable from every angle.
//
// v1.9 sky: every theme takes its backdrop from gfx/sky.png, the game's sky
// gradient file (64 columns x 128 rows of vertical strips: cols 4-11 Day,
// 20-27 Morning, 32-35 sepia dusk, 36-43 sunset, 52-59 Night, with blend
// columns between them).  makeSkyGradientTexture copies Theme::skyCol across
// a 64x128 texture: Day col 4, Morning col 20, Evening col 32 (the sepia
// strip, which is what the reference Evening screenshot shows), Night col 56.
// Row 0 of a strip is the zenith, row 64 the horizon, rows 64..127 the haze
// below it.  The clear colour is the strip's horizon colour (row 64).
//
// v1.9 lighting: amb/dif/spe/emi follow the light animation curves of the
// game's light file (Theme::lightMap, see above).  Night keeps a bright
// moonlit base plus a warm bldgEmi "light map" on the town facades so the
// island and its towns stay lit after dark instead of turning black.
// Order matches TimeChoice: Morning, Day, Evening, Night.
// Fields: clear, skyTint, cloudTint, starTint, horizonGlow, bldgEmi, lightClr,
// lx/ly/lz, amb, dif, spe, emi, lightMap, skyTop/Mid/Horizon, skyCol, stars.
static const Theme kThemes[TIME_COUNT] = {
    // Morning: deep-blue strip (sky.png col 20); cool light, pale clouds
    // (cloudTint * lightClr = 1.00, 0.90, 0.78), stars faintly visible.
    {
        RGBA32(8, 66, 198, 255),           // sky.png col 20, row 64
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 0.55f, 0.55f, 0.60f, 1.0f },
        { 0.55f, 0.70f, 0.95f, 1.0f },
        { 0.05f, 0.04f, 0.03f, 1.0f },
        { 1.00f, 0.90f, 0.78f, 1.0f },
        -0.55f, 0.55f, 0.62f,
        { 0.494f, 0.447f, 0.471f, 1.0f },   // target / 0.85 (lightMap A)
        { 0.944f, 0.778f, 0.622f, 1.0f },   // target / 0.90 (lightMap B)
        { 0.22f, 0.16f, 0.10f, 1.0f },      // target / 1.00 (lightMap C)
        { 0.10f, 0.078f, 0.067f, 1.0f },    // target / 0.90 (lightMap D)
        { 0.85f, 0.90f, 1.00f, 0.90f },
        {   0,  24, 123 }, {   8,  66, 198 }, {  90, 197, 247 }, 20, false,
    },
    // Day: sky.png col 4 strip, white sunlight, bright white clouds, a few
    // pale stars.
    {
        RGBA32(94, 201, 250, 255),         // sky.png col 4, row 64
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 0.40f, 0.40f, 0.42f, 1.0f },
        { 0.75f, 0.85f, 0.95f, 1.0f },
        { 0.00f, 0.00f, 0.00f, 1.0f },
        { 1.00f, 0.98f, 0.92f, 1.0f },
        -0.25f, 0.85f, 0.45f,
        { 0.40f, 0.42f, 0.46f, 1.0f },
        { 0.62f, 0.60f, 0.55f, 1.0f },
        { 0.12f, 0.12f, 0.12f, 1.0f },
        { 0.08f, 0.08f, 0.08f, 1.0f },
        { 1.00f, 1.00f, 1.00f, 1.00f },
        {  46, 169, 244 }, {  94, 201, 250 }, { 105, 146, 196 }, 4, false,
    },
    // Evening: sepia dusk strip (sky.png col 32, matching the reference
    // Evening screenshot); warm low sun, cream clouds (0.98, 0.71, 0.46).
    {
        RGBA32(158, 141, 90, 255),         // sky.png col 32, row 64
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 0.98f, 0.96f, 0.92f, 1.0f },
        { 0.55f, 0.52f, 0.45f, 1.0f },
        { 0.90f, 0.74f, 0.48f, 1.0f },
        { 0.18f, 0.11f, 0.06f, 1.0f },
        { 1.00f, 0.74f, 0.50f, 1.0f },
        -0.65f, 0.45f, 0.60f,
        { 0.40f, 0.295f, 0.337f, 1.0f },    // target / 0.95 (lightMap A)
        { 1.067f, 0.693f, 0.427f, 1.0f },   // target / 0.75 (lightMap B)
        { 0.282f, 0.165f, 0.071f, 1.0f },   // target / 0.85 (lightMap C)
        { 0.089f, 0.044f, 0.056f, 1.0f },   // target / 0.90 (lightMap D)
        { 0.95f, 0.75f, 0.85f, 0.90f },
        { 111, 103, 103 }, { 158, 141, 90 }, { 204, 113, 80 }, 32, false,
    },
    // Night: near-black strip (sky.png col 56); moonlit lighting bright enough
    // to keep the island readable, grey-white clouds (0.40, 0.41, 0.46),
    // full starfield and warm town lights on the facades (bldgEmi).
    {
        RGBA32(9, 17, 83, 255),            // sky.png col 56, row 64
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 0.51f, 0.50f, 0.46f, 1.0f },
        { 1.00f, 1.00f, 1.00f, 1.0f },
        { 0.20f, 0.26f, 0.46f, 1.0f },
        { 0.95f, 0.62f, 0.44f, 1.0f },
        { 0.78f, 0.82f, 1.00f, 1.0f },
        -0.35f, 0.70f, 0.60f,
        { 2.00f, 2.10f, 2.60f, 1.0f },      // target / 0.20 (lightMap A): moonlit base
        { 1.30f, 1.35f, 1.65f, 1.0f },      // target / 0.40 (lightMap B)
        { 0.229f, 0.257f, 0.343f, 1.0f },   // target / 0.70 (lightMap C)
        { 0.20f, 0.217f, 0.30f, 1.0f },     // target / 0.60 (lightMap D)
        { 0.20f, 0.40f, 0.70f, 0.60f },
        {   2,   2,  10 }, {   9,  17,  83 }, {  35,  59, 183 }, 56, true,
    },
};

// Linear interpolation between two 8-bit channel values (t clamped to 0..1),
// rounded to the nearest integer; used to blend the sky gradient rows.
static u8 lerpByte(u8 a, u8 b, float t) {
    float v = (float)a + ((float)b - (float)a) * t;
    if (v < 0.0f) v = 0.0f;
    if (v > 255.0f) v = 255.0f;
    return (u8)(v + 0.5f);
}

// Reads gfx/sky.png (the 64x128 sky gradient strip atlas) into a freshly
// malloc'd RGBA buffer: row 0 is the first PNG row (top/zenith colour of
// every strip), column x is strip x.  Returns NULL when the file is missing
// or undecodable; the caller then falls back to the stored theme colours.
static u8* loadSkyAtlasRgba(int* outW, int* outH) {
    size_t size = 0;
    void* fileBuf = loadAsset("gfx/sky.png", false, &size);
    if (!fileBuf) return NULL;
    png_image img;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    u8* rgba = NULL;
    if (png_image_begin_read_from_memory(&img, fileBuf, size)) {
        img.format = PNG_FORMAT_RGBA;
        rgba = (u8*)malloc(PNG_IMAGE_SIZE(img));
        if (rgba && png_image_finish_read(&img, NULL, rgba, 0, NULL)) {
            if (outW) *outW = (int)img.width;
            if (outH) *outH = (int)img.height;
        } else {
            free(rgba);
            rgba = NULL;
        }
        png_image_free(&img);
    }
    free(fileBuf);
    return rgba;
}

// Builds the 64x128 backdrop texture for a theme (same layout and swizzle as
// a PNG loaded through loadPngTexture: row 0 = zenith, row 64 = horizon,
// rows 64..127 = below-horizon haze).  v1.9: instead of invented colours the
// texture is one column (Theme::skyCol) of gfx/sky.png - the game's own sky
// gradient file - replicated across all 64 columns, so the dome's constant
// u = 0 (clamped) samples the chosen time-of-day strip exactly: Day col 4,
// Morning col 20, Evening col 32, Night col 56.  The star field is now its
// own mesh (skytrip_hoshi, slot 4), not baked into the gradient.
// Falls back to the stored skyTop/skyMid/skyHorizon gradient if sky.png
// cannot be read.  Returns false if the texture cannot be allocated.
static bool makeSkyGradientTexture(Tex* out, const Theme* th) {
    memset(out, 0, sizeof(*out));
    const int w = 64, h = 128;
    if (!C3D_TexInit(&out->tex, (u16)w, (u16)h, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    int aw = 0, ah = 0;
    u8* atlas = loadSkyAtlasRgba(&aw, &ah);
    int col = (int)th->skyCol;
    if (atlas && (aw < 1 || ah < 1 || col >= aw)) { free(atlas); atlas = NULL; }
    if (atlas && col < 0) col = 0;
    size_t tilesW = (size_t)(w / 8);
    for (int ty = 0; ty < h; ty += 8) {
        for (int tx = 0; tx < w; tx += 8) {
            u8* tile = dst + (((size_t)(ty / 8) * tilesW) + (size_t)(tx / 8)) * 64 * 4;
            for (int py = 0; py < 8; ++py) {
                int y = ty + py;
                u8 rowRgb[3];
                if (atlas) {
                    int sy = (y * ah) / h;   // 128 rows in the 64x128 atlas
                    const u8* s = atlas + ((size_t)sy * (size_t)aw + (size_t)col) * 4;
                    rowRgb[0] = s[0]; rowRgb[1] = s[1]; rowRgb[2] = s[2];
                } else if (y <= 64) {
                    float t = (float)y / 64.0f;             // 0 zenith .. 1 horizon
                    if (t <= 0.5f) {
                        float k = t * 2.0f;
                        for (int c = 0; c < 3; ++c) rowRgb[c] = lerpByte(th->skyTop[c], th->skyMid[c], k);
                    } else {
                        float k = (t - 0.5f) * 2.0f;
                        for (int c = 0; c < 3; ++c) rowRgb[c] = lerpByte(th->skyMid[c], th->skyHorizon[c], k);
                    }
                } else {
                    // Below the horizon the dome only shows as a thin strip
                    // past the edge of the ocean: settle toward a darker haze.
                    float k = (float)(y - 64) / 63.0f;
                    for (int c = 0; c < 3; ++c) rowRgb[c] = lerpByte(th->skyHorizon[c], (u8)(th->skyHorizon[c] * 3 / 5), k);
                }
                for (int px = 0; px < 8; ++px) {
                    u8* d = tile + (size_t)morton8(px, py) * 4;
                    d[0] = 255;            // alpha
                    d[1] = rowRgb[2];      // blue
                    d[2] = rowRgb[1];      // green
                    d[3] = rowRgb[0];      // red
                }
            }
        }
    }
    if (atlas) free(atlas);
    GSPGPU_FlushDataCache(dst, (u32)w * (u32)h * 4u);
    C3D_TexSetWrap(&out->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}

// ---------------------------------------------------------------------------
// 3D scene state
// ---------------------------------------------------------------------------
static DVLB_s*        g_dvlb = NULL;
static shaderProgram_s g_program;
static int  g_locProjection = -1, g_locModelView = -1;
static int  g_locLightVec = -1, g_locLightHalfVec = -1, g_locMaterial = -1;
static C3D_Mtx g_projection;
static C3D_RenderTarget* g_target = NULL;       // top-left output (2D, or the left eye in 3D)
static C3D_RenderTarget* g_targetRight = NULL;  // top-right eye output (stereoscopic 3D)
static bool g_stereoOk = false;
static bool g_c3dOk = false;

static Model g_land, g_sky, g_ocean, g_lava;
static Tex   g_texLand[6];
// v1.8: the Dewford ferry (models/ship.obj from the converted ship.gltf).
// Slot 0 = gfx/ship_01.png (hull/cabin, opaque), slot 1 = gfx/ship_a_01.png
// (the flat wake plane around the hull, alpha-tested overlay whose V is
// scrolled like the ship.json material animation does for Comb3).
static Model g_ship;
static Tex   g_texShip[2];
static const char* const kShipTexFiles[2] = { "gfx/ship_01.png", "gfx/ship_a_01.png" };
static char  g_landFixNote[64] = "";   // set when the land slots had to be corrected
static int   g_landCliffFixCount = 0;  // v1.5: cliff panels remapped by landFixCliffUVs
// v1.9 sky dome (models/skytrip_sky.obj, built by tools/v19_gltf_sky.py from
// the full sky set of sky_trip_map.gltf).  Six groups, one per material slot:
//   0 kumo_yoko_a2 (low side cloud puffs)   -> slot 0 gfx/kumo_yoko_a2.png
//   1 kumo_yoko_a1 (mid side cloud puffs)   -> slot 1 gfx/kumo_yoko_a1.png
//   2 kumo_top     (high wispy streaks)     -> slot 2 gfx/hare_kumo_ue.png
//   3 Comb11       (horizon glow band)      -> slot 3 gfx/horizon.png
//   4 skytrip_hoshi (star field)            -> slot 4 gfx/star.png
//   5 sky_test     (opaque gradient dome)   -> slots 5..8 = Day/Morning/Evening/Night
// Slots 0..4 are alpha-blended by drawSkyClouds (stars first, then clouds,
// then the horizon glow), slot 5 is the opaque backdrop drawn by drawModel
// pass 0 and repointed at kSkyTexSlot[time] in renderScene.  The model must
// be loaded with slotCount = SKY_SLOT_COUNT (9 slots, more than the 6
// material slots in the OBJ) so drawModel can pick slots 5..8.
#define SKY_SLOT_COUNT 9
#define SKY_BACKDROP_SLOT 5
static Tex   g_texSky[SKY_SLOT_COUNT];
static int   g_skyBackdropGroup = -1;   // mat5 group of g_sky (the sky gradient)
static const int kSkyTexSlot[TIME_COUNT] = { 6, 5, 7, 8 };
static Tex   g_whiteTex;   // fallback for groups whose PNG failed to load

// Camera-centred ocean plane: a finite sea mesh in the land model cannot
// reach the horizon, so the sea is a separate grid that follows the camera.
// The grid reaches past the far clip plane (2000) from anywhere inside one
// snap cell (OCEAN_HALF - OCEAN_STEP/2 = 2250), so the sea always fills the
// view down to the horizon instead of ending at a jagged edge where a smaller
// plane would be cut by the far plane against the sky dome.  v1.5: the tile
// and the snap step grow with LAND_SCALE (75 units per sea_b repeat, 4
// repeats per 300-unit step; the step stays a whole number of tiles so the
// texture cannot swim when the grid snaps), and the grid itself is enlarged
// so the scaled far-plane margin is kept.
#define OCEAN_HALF  2400.0f                 // half extent around the (grid-snapped) camera
#define OCEAN_STEP  (300.0f)                // vertex spacing and snap step
#define OCEAN_TILE  (25.0f * LAND_SCALE)    // world units per sea_b.png repeat (4 per step)
#define OCEAN_Y        0.10f                // just above the terrain base (y = 0)
#define CAMERA_FAR  2000.0f

// Water material shared by the ocean plane and (v22) the inland water drawn
// from the land model's water chunks (texture slot 3, gfx/sea_b.png).  Blue
// that still reads as water at every time of day: the diffuse and ambient
// terms scale with the theme light, the small emission keeps the far sea from
// turning black at night.  Since v21 the terms are graded to the ORAS
// minigame's deep navy (its sea measures ~13,74,133 on the 3DS, the old azure
// rendered ~42,146,248): amb/dif/emi are the old values scaled by 0.34, 0.52,
// 0.56 per channel, which renders ~14,76,139 in day.
static const float kWaterAmb[4] = { 0.017f, 0.062f, 0.134f, 1.0f };
static const float kWaterDif[4] = { 0.075f, 0.260f, 0.476f, 1.0f };
static const float kWaterSpe[4] = { 0.00f, 0.00f, 0.00f, 1.0f };
static const float kWaterEmi[4] = { 0.010f, 0.042f, 0.090f, 1.0f };

// Inland water (v22, corrected in v23): the land model's water mesh (mat3) is
// not only the flat sea sheet - it also carries the lakes, ponds and
// waterfall faces that rise above it (up to about 1.8 units above the sheet
// on the bundled island).  v20/v21 hid the whole group, so those surfaces
// disappeared and the terrain underneath showed through.  v22 also moved the
// terrain mesh's 211 river / waterfall faces (mat0, UVs on the atlas's pale
// town-on-white strip x 296..351, y 198..249) onto sea_b with world-planar
// UVs, but the reference FBX and render of the ripped game files show those
// faces keep the atlas art they are mapped to: pale strips, not navy ocean.
// So v23 only drops the flat sea sheet: landDropSeaSheet (called once after
// the land is loaded) compacts mat3 in place to the faces that are not part
// of the sheet.  v1.7 also moved the terrain's ribbon faces on the atlas's
// light-green strip (u 0.285..0.615, v 0.724..0.812 of ground.png) into the
// water group as "rivers", so they drew navy with sea_b.png.  That strip is
// not water: in the atlas it is a light-green grass lane with darker zigzag
// borders - the map's grass paths (the 394 faces form 8 ribbons, two of them
// flat at a single height, and they wind between the towns).  On the device
// the move showed up as "some of the pathways use a blue ocean texture", so
// v2.0 keeps those faces in the terrain group with their authored atlas UVs
// and colours, drawn with ground.png.  The water group (tex 3) now holds
// only the real inland water kept by landDropSeaSheet (lakes, ponds and
// waterfalls); water chunks are drawn by drawLand with kWater* and sea_b.png,
// exactly like the ocean.
// The sheet's height in the VBO is measured at load (landSeaSheetY: the most
// common vertex height of the water group, since the loader recentres Y).
// v1.4: a face is part of the sea sheet when its HIGHEST corner is at or
// below sheetY + 0.10 (SEA_SHEET_ABOVE).  Up to v1.3 a face was dropped only
// when all three corners lay within -0.05..+0.10 of the sheet, so 113 sheet
// faces that bevel/step DOWN from the sheet level (lowest corner 0.06..0.11
// below sheetY) survived the drop: 19 large, flat, navy triangles at the
// coastline (up to 31 square units each, e.g. at x -36 z -47 and x 91..108
// z 45..62) that floated 0.5 units above the ocean plane and showed through
// as flat navy wedges and patches over the open sea.  Inland water (lakes,
// ponds, waterfalls: 336 faces, 0.1..1.8 units above the sheet) always rises
// above the sheet, so "highest corner above sheetY + 0.10" keeps all of it
// and drops the sheet, its bevels and every low skirt below it.
#define SEA_SHEET_ABOVE  (0.10f * LAND_SCALE)

// Water texture scroll (v24): the game's own material animation.  The small
// material-animation BCH exported beside the day and night maps (DAY and
// NIGHT, 876 bytes each: ad45_rs_flight_lati_map_yoru / sea_b_yoru, same data
// in both; the evening folder holds a skeletal animation instead and has no
// separate material animation) contains one element:
//   name "sea_b", target MaterialTexCoord0Trans (0x15), primitive Vector2D,
//   400 frames, two linear keys per axis: (frame 0, value 0) -> (frame 400,
//   value 1) with slope 1/400.
// So the sea_b.png texture coordinates advance by one full repeat in BOTH u
// and v over 400 frames (a diagonal drift), then loop.  H3D animations are
// evaluated at 30 frames per second (SPICA's default), so one repeat takes
// 400 / 30 = 13.33 s = 0.075 repeats per second.  The element targets the
// material used by sea_b (the ocean and the land's material-3 water), so
// waterScrollUV below is applied every frame to both the open ocean grid and
// the land's water chunks (the inland water kept by landDropSeaSheet).  The
// texture coordinates are offset, not
// the geometry, so the camera-snapped ocean grid stays put and the pattern
// drifts across it.
#define WATER_SCROLL_FRAMES 400.0f
#define WATER_SCROLL_FPS     30.0f
#define WATER_SCROLL_PER_SEC (WATER_SCROLL_FPS / WATER_SCROLL_FRAMES)   // 0.075 / s
#define WATER_LAND_MAX_VERTS 4096

// UV offset (u and v, both in 0..1 texture repeats) of the sea_b scroll at
// `timeSec` seconds.  v24: the BCH TexCoord0Trans keys are (0,0) -> (1,1).
static void waterScrollUV(float timeSec, float* du, float* dv) {
    float t = timeSec * WATER_SCROLL_PER_SEC;
    t -= floorf(t);
    if (t < 0.0f) t += 1.0f;
    *du = t;
    *dv = t;
}

// Base UVs of the land's water group (material 3, texture sea_b.png), saved
// by waterCaptureLandUVs once the land has been tiled, so each frame can
// rewrite u = base + offset without accumulating drift.
static float g_waterBaseUV[WATER_LAND_MAX_VERTS * 2];
static int   g_waterFirst = 0;
static int   g_waterCount = 0;
static float g_waterOffApplied = -1.0f;
// v25: per-channel gain that keeps the land's inland water at the tuned navy
// although its vertices carry the game's baked water colour (avg ~0.47, 0.62,
// 0.74): kWater* is divided by that mean so the baked colour only modulates
// around the ocean look instead of darkening the lakes.  See drawLand.
static float g_waterLandGain[3] = { 1.0f, 1.0f, 1.0f };

// Volcano lava pool.  The bundled land model has no lava material or texture,
// so the crater gets a separate glowing surface generated at startup.
// Placement comes from the land OBJ: the crater floor is a flat fan of 18
// triangles (raw y = 1773.1) centred at raw (-1974.874, -5406.41); with the
// loader's 0.005 scale that is world (-21.85, -25.2744) at y = 9.042.  The
// floor is not circular: it reaches from 1.4 to 2.5 world units from the
// centre, and in v19 the lava surface is built from those same floor
// triangles (see buildLava), so the lake fills the whole bottom of the crater
// up to the walls instead of a fixed disc floating in the middle of it.
#define LAVA_X          (-21.85f * LAND_SCALE)
#define LAVA_Z          (-25.2744f * LAND_SCALE)
#define LAVA_Y           (9.08f * LAND_SCALE)     // lava surface, 0.038 above the crater floor (pre-scale)
#define LAVA_FLOOR_Y     (9.045f * LAND_SCALE)    // land height at or below which a crater
                                   // triangle counts as floor (floor = 9.042)
#define LAVA_FLOOR_RADIUS (3.0f * LAND_SCALE)   // horizontal search radius around the centre
#define LAVA_EDGE_EXPAND 1.06f     // push the lake edge slightly into the walls
#define LAVA_MAX_TRIS   96         // cap on floor triangles copied into the lake
#define LAVA_SEGMENTS   36         // fallback disc when no floor triangles exist
#define LAVA_FALLBACK_RADIUS (1.32f * LAND_SCALE)
#define LAVA_TILE        (2.40f * LAND_SCALE)   // world units per texture tile
#define LAVA_SCROLL_U    0.070f    // tiles per second (slow drift of the crust)
#define LAVA_SCROLL_V    0.045f
static Tex   g_lavaTex;
// Crater floor triangles in world space (x0,z0, x1,z1, x2,z2 per triangle):
// also the emission area for the volcano smoke and embers (volcanoFxSpawn).
static float g_lavaTris[LAVA_MAX_TRIS * 6];
static int   g_lavaTriCount = 0;

static const char* const kLandModelFile = "models/ad45_rs_flight_lati_map_hiru.obj";
static const char* const kSkyModelFile  = "models/skytrip_sky.obj";
static const char* const kLandTexFiles[6] = {
    "gfx/ground.png", "gfx/ground_grass.png", "gfx/house.png",
    "gfx/sea_b.png", "gfx/skytrip_alpha_a.png", "gfx/skytrip_alpha_b.png",
};
// v1.9: slots 0..4 of the sky dome.  Slots 5..8 (the backdrop) are built from
// gfx/sky.png strips by makeSkyGradientTexture.
static const char* const kSkyTexFiles[5] = {
    "gfx/kumo_yoko_a2.png", "gfx/kumo_yoko_a1.png", "gfx/hare_kumo_ue.png",
    "gfx/horizon.png", "gfx/star.png",
};

// Land slot 0 is the terrain atlas (gfx/ground.png, 512x512) and slot 2 the
// building facade atlas (gfx/house.png, 512x256); the land OBJ numbers them
// mat0 and mat2.  If the two PNGs on the SD card are swapped (an older
// package named them the other way round), the island shows building walls
// and the towns show terrain.  The atlas is recognised by its size, so the
// terrain always ends up in slot 0 and the facades in slot 2.
static bool landTexDimsNeedSwap(int w0, int h0, int w2, int h2) {
    const bool terrainIn0 = (w0 == 512 && h0 == 512);
    const bool terrainIn2 = (w2 == 512 && h2 == 512);
    return !terrainIn0 && terrainIn2;
}

// Second, content-based check for the same mix-up: slot 0 must hold the calm
// terrain atlas (~9% edge detail) and slot 2 the busy facade atlas (~33%).
// This also works when the two PNGs were renamed and/or re-saved at each
// other's size, which the size check above cannot see.
static bool landTexContentNeedSwap(const Tex* t0, const Tex* t2) {
    if (!t0->ok || !t2->ok) return false;
    const int d = (int)t0->detail - (int)t2->detail;
    if (d > 10) return true;    // slot 0 holds the busier image: facades on the land
    if (d < -10) return false;  // slot 0 holds the calmer image: correct
    // Nearly equal detail: fall back to the atlas sizes.
    return t0->tex.width == 512 && t0->tex.height == 256 &&
           t2->tex.width == 512 && t2->tex.height == 512;
}

// Fraction of a land group's vertices on vertical faces (|ny| < 0.3).  The
// building group is mostly walls (~0.6), the terrain mostly slopes and flat
// faces (~0.2), the grass is all upward-facing.  This notices an OBJ whose
// material numbers are the other way round from the slot table above.
static float landWallFraction(const Model* m, int texSlot) {
    const Group* grp = NULL;
    for (int g = 0; g < m->groupCount; ++g) {
        if (m->groups[g].tex == texSlot && m->groups[g].count > 0) { grp = &m->groups[g]; break; }
    }
    if (!grp) return 0.0f;
    int walls = 0;
    for (int i = 0; i < grp->count; ++i) {
        float ny = m->vbo[grp->first + i].ny;
        if (ny > -0.3f && ny < 0.3f) ++walls;
    }
    return (float)walls / (float)grp->count;
}

// True when the land OBJ numbers its materials the other way round: the
// geometry in slot 0 is mostly walls (>45% vertical faces) and slot 2 is not
// (see landWallFraction).
static bool landSlotsNeedSwap(const Model* m) {
    return landWallFraction(m, 0) > 0.45f && landWallFraction(m, 2) < 0.45f;
}

// Exchanges texture slots 0 and 2 on every group of the loaded land model,
// pointing the terrain and building geometry at the other atlas when a check
// (landSlotsNeedSwap or landUvNeedSwap) found them swapped.
static void landSwapSlots(Model* m) {
    for (int g = 0; g < m->groupCount; ++g) {
        if (m->groups[g].tex == 0) m->groups[g].tex = 2;
        else if (m->groups[g].tex == 2) m->groups[g].tex = 0;
    }
}

// Share of a land group's vertices whose texture row lands on the facade
// atlas's day row: the top 30% of house.png.  The VBO stores the OBJ's own v
// and the GPU samples v=0 at the bottom row, so the PNG row of a vertex is
// (1 - v) * height, i.e. the day row means v in (0.70, 1.0].  Building UVs
// cluster there (~97%), while the tiled terrain atlas covers the whole V
// range evenly (~30-40%).  Returns -1 when the group does not exist.
static float landFacadeRowShare(const Model* m, int texSlot) {
    const Group* grp = NULL;
    for (int g = 0; g < m->groupCount; ++g) {
        if (m->groups[g].tex == texSlot && m->groups[g].count > 0) { grp = &m->groups[g]; break; }
    }
    if (!grp) return -1.0f;
    int onRow = 0;
    for (int i = 0; i < grp->count; ++i) {
        float v = m->vbo[grp->first + i].v;
        v -= floorf(v);
        if (v > 0.70f) ++onRow;   // PNG row (1 - v) in the top 30%
    }
    return (float)onRow / (float)grp->count;
}

// Last line of defence for the land textures, independent of material names,
// file names and file sizes: the geometry drawn with the terrain atlas needs
// wide-open UVs, the geometry drawn with the facade atlas needs its UVs on the
// facade rows.  If the slot that clearly holds the calmer terrain image is
// bound to the facade-row geometry and the busy facade image to the tiled
// geometry (an OBJ from a package whose materials were numbered the other way
// round), point the two groups at the other slot.  Equal or ambiguous images
// leave everything alone.
static bool landUvNeedSwap(const Model* m, const Tex* tex) {
    if (!tex[0].ok || !tex[2].ok) return false;
    if ((int)tex[0].detail + 10 >= (int)tex[2].detail) return false;
    const float s0 = landFacadeRowShare(m, 0);
    const float s2 = landFacadeRowShare(m, 2);
    if (s0 < 0.0f || s2 < 0.0f) return false;
    return s2 < 0.55f && s0 > 0.65f;
}

// Appends `text` to the bottom-screen land correction note (g_landFixNote),
// separated by "; " when a note is already there.
static void appendLandNote(const char* text) {
    if (g_landFixNote[0])
        snprintf(g_landFixNote + strlen(g_landFixNote), sizeof(g_landFixNote) - strlen(g_landFixNote),
                 "; %s", text);
    else
        snprintf(g_landFixNote, sizeof(g_landFixNote), "%s", text);
}

// Uploads a material to the vertex shader: the 4x4 matrix rows are ambient,
// diffuse, specular and emission (RGBA each), read by the shader aliases
// mat_amb, mat_dif, mat_spe and mat_emi (data/vshader.pica).  The RGB terms
// are multiplied by the theme's light colour here, on the CPU, once per draw
// instead of once per vertex in the shader (v13); the shader only adds and
// mad's them together.  Alpha (the .w slot) is left unchanged.
// Light animation (v1.9): the six float curves of the game's own light file
// ("3 - maybe sky gradient.bcres", CANM LightAnimation, 120 frames, sampled
// at frames 0/30/60/90/120).  Curves 0..3 drive ambient, diffuse, specular
// and emissive.  They are stored per theme in Theme::lightMap; this table
// lets sampleLightAnimation() evaluate them at any frame (the host tests use
// it to check Theme::lightMap).
static const float kLightAnimKeys[5][6] = {
    //  A     B     C     D     E     F      frame
    { 0.85f, 0.90f, 1.00f, 0.90f, 0.90f, 0.90f },   // 0   Morning
    { 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f },   // 30  Day
    { 0.95f, 0.75f, 0.85f, 0.90f, 0.70f, 0.60f },   // 60  Evening
    { 0.20f, 0.40f, 0.70f, 0.60f, 0.70f, 0.70f },   // 90  Night
    { 0.85f, 0.90f, 1.00f, 0.90f, 0.90f, 0.90f },   // 120 = frame 0 (loop)
};

// Linearly interpolated curve values at an animation frame (0..120), the
// light animation's ambient/diffuse/specular/emissive in out[0..3].
static void sampleLightAnimation(float frame, float out[4]) {
    if (frame < 0.0f) frame = 0.0f;
    if (frame > 120.0f) frame = 120.0f;
    int k = 0;
    while (k < 3 && frame > (float)(k + 1) * 30.0f) ++k;
    float t = (frame - (float)k * 30.0f) / 30.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    for (int c = 0; c < 4; ++c)
        out[c] = kLightAnimKeys[k][c] + (kLightAnimKeys[k + 1][c] - kLightAnimKeys[k][c]) * t;
}

// Material setup.  applyLightMap = true (land, ferry, characters) multiplies
// ambient/diffuse/specular/emissive by the theme's light animation keys
// (Theme::lightMap) for every time of day; the theme tables store base
// colours that already compensate for the curve, so the keyframe result is
// the intended brightness.  Water, lava and effects pass false: they keep
// their own tuned colours and are only tinted by lightClr.
static void setMaterialEx(const Theme* th, const float amb[4], const float dif[4],
                          const float spe[4], const float emi[4], bool applyLightMap) {
    const float* lc = th->lightClr;
    const float* lm = applyLightMap ? th->lightMap : NULL;
    const float a = lm ? lm[0] : 1.0f, d = lm ? lm[1] : 1.0f;
    const float sp = lm ? lm[2] : 1.0f, e = lm ? lm[3] : 1.0f;
    C3D_Mtx m;
    m.r[0].x = amb[0] * lc[0] * a;  m.r[0].y = amb[1] * lc[1] * a;  m.r[0].z = amb[2] * lc[2] * a;  m.r[0].w = amb[3];
    m.r[1].x = dif[0] * lc[0] * d;  m.r[1].y = dif[1] * lc[1] * d;  m.r[1].z = dif[2] * lc[2] * d;  m.r[1].w = dif[3];
    m.r[2].x = spe[0] * lc[0] * sp; m.r[2].y = spe[1] * lc[1] * sp; m.r[2].z = spe[2] * lc[2] * sp; m.r[2].w = spe[3];
    m.r[3].x = emi[0] * lc[0] * e;  m.r[3].y = emi[1] * lc[1] * e;  m.r[3].z = emi[2] * lc[2] * e;  m.r[3].w = emi[3];
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locMaterial, &m);
}

static void setMaterial(const Theme* th, const float amb[4], const float dif[4],
                        const float spe[4], const float emi[4]) {
    setMaterialEx(th, amb, dif, spe, emi, true);
}

// Light-map-free variant for water, lava and effects.
static void setMaterialUnmapped(const Theme* th, const float amb[4], const float dif[4],
                                const float spe[4], const float emi[4]) {
    setMaterialEx(th, amb, dif, spe, emi, false);
}

// Town "light map" (v1.9): ambient/diffuse/specular follow the theme and the
// light animation, while the emission is the raw Theme::bldgEmi tinted only by
// lightClr (the emissive curve is divided back out), so lamps and windows stay
// lit at Night even though the night curve dims emission to 0.6.
static void setMaterialLamps(const Theme* th) {
    const float lm3 = th->lightMap[3] > 0.05f ? th->lightMap[3] : 0.05f;
    const float inv = 1.0f / lm3;
    const float emi[4] = { th->bldgEmi[0] * inv, th->bldgEmi[1] * inv, th->bldgEmi[2] * inv, th->bldgEmi[3] };
    setMaterialEx(th, th->amb, th->dif, th->spe, emi, true);
}

// Like setMaterial but for the unlit sky passes (v1.9): the emissive tint is
// used as-is, without the theme's lightClr, so the sky.png strip colours and
// the cloud/star/horizon tints are shown exactly as authored even when the
// land lighting is dimmed or coloured.
static void setMaterialRaw(const float emi[4]) {
    C3D_Mtx m;
    memset(&m, 0, sizeof(m));
    m.r[3].x = emi[0]; m.r[3].y = emi[1]; m.r[3].z = emi[2]; m.r[3].w = emi[3];
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locMaterial, &m);
}

// Sets the shader's directional light.  tx/ty/tz point from the scene toward
// the light in view space; the shader dots them straight with the view-space
// normal (diffuse = max(0, lightVec . n)) and with the half vector between
// the light and the view direction (0,0,1).
static void setLight(float tx, float ty, float tz) {
    float len = sqrtf(tx * tx + ty * ty + tz * tz);
    if (len < 1e-6f) { tx = 0.0f; ty = 1.0f; tz = 0.0f; len = 1.0f; }
    tx /= len; ty /= len; tz /= len;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, g_locLightVec, tx, ty, tz, 0.0f);
    float hx = tx, hy = ty, hz = tz + 1.0f;
    float hl = sqrtf(hx * hx + hy * hy + hz * hz);
    if (hl < 1e-6f) { hx = 0.0f; hy = 1.0f; hz = 0.0f; hl = 1.0f; }
    hx /= hl; hy /= hl; hz /= hl;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, g_locLightHalfVec, hx, hy, hz, 0.0f);
}

// pass 0 draws the opaque groups, pass 1 the alpha-tested/blended overlays.
static void drawModel(const Model* m, const C3D_Mtx* view, float tx, float ty, float tz,
                      const Theme* th, int pass, bool sky) {
    if (!m->ok) return;

    // Point the attribute loaders at this model's vertex buffer.
    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), m->vbo, sizeof(Vertex), 4, 0x3210);

    C3D_Mtx mv;
    Mtx_Copy(&mv, view);
    Mtx_Translate(&mv, tx, ty, tz, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, &mv);

    if (pass == 0) {
        // Opaque: the sky never writes depth and always passes; the land
        // depth-tests against whatever was drawn before it.  PICA200 depth
        // runs from 1 at the near plane down to 0 at the far plane (cleared
        // to 0), so nearer fragments have GREATER depth: use GEQUAL.
        //
        // The sky dome is deliberately NOT drawn last with a depth test
        // against the terrain: its vertices sit 426-1991 units from the eye
        // (authored scale 0.008), while a camera at the flight
        // border can be 320+ units from the map centre and the far edge of
        // the island another ~192 beyond that, so the nearest part of the
        // dome would pass the depth test in front of the far terrain and
        // paint sky over it.  It has to be drawn first, with GPU_ALWAYS.
        C3D_DepthTest(true, sky ? GPU_ALWAYS : GPU_GEQUAL, sky ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        // Transparent overlays: test against the scene but do not hide others.
        C3D_DepthTest(true, sky ? GPU_ALWAYS : GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(true, GPU_GREATER, 64);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
    }

    if (sky) {
        // Unlit: the texture is only multiplied by the time-of-day tint, which
        // is applied raw (v1.9: the sky.png strip colours are exact).
        setMaterialRaw(th->skyTint);
    } else {
        setMaterial(th, th->amb, th->dif, th->spe, th->emi);
    }

    for (int g = 0; g < m->groupCount; ++g) {
        const Group& grp = m->groups[g];
        if ((int)grp.overlay != pass) continue;
        if (grp.count <= 0) continue;
        Tex* t = (grp.tex >= 0 && grp.tex < m->texCount) ? &m->tex[grp.tex] : NULL;
        if (!t || !t->ok) t = &g_whiteTex;
        if (!t->ok) continue;
        C3D_TexBind(0, &t->tex);
        C3D_DrawArrays(GPU_TRIANGLES, grp.first, grp.count);
    }
}

// ---------------------------------------------------------------------------
// Land tiling and frustum culling (v13)
// ---------------------------------------------------------------------------
// The land is by far the largest model: 40,307 visible triangles, drawn as
// non-indexed ranges = 120,921 vertices, about 89% of every vertex sent to the
// GPU in a flight frame (sea group hidden).  In v12 the whole island went
// through the vertex shader every frame, including everything behind the
// camera.  buildLandChunks reorders the triangles of each material group into
// fixed 24x24-world-unit tiles (the land sits at the origin, so model space
// is world space) and records one bounding sphere per tile; drawLand skips
// every tile whose sphere is outside the view frustum.  The tiling is purely
// an ordering of the same triangles: no vertex is changed, dropped or
// duplicated, so everything drawn is pixel-identical to drawing whole groups.
#define LAND_CHUNK_CELL   (24.0f * LAND_SCALE)   // 72 at LAND_SCALE 3
#define LAND_CHUNK_PAD    0.25f   // covers both stereo eyes and rounding
#define MAX_LAND_CHUNKS   384     // 24-unit tiles need ~306 buckets on the island
#define LAND_KEY_N        32      // 32x32 cells of 24*LAND_SCALE units cover +-1152 units at scale 3

struct LandChunk {
    int   first;    // first vertex in g_land.vbo
    int   count;    // vertex count (3 per triangle)
    int   tex;      // texture slot (the group's grp.tex)
    bool  overlay;  // alpha-tested overlay group (pass 1)
    float cx, cy, cz, r;   // bounding sphere of the tile's vertices
};

static LandChunk g_landChunks[MAX_LAND_CHUNKS];
static int g_landChunkCount = 0;

// Six frustum planes in world space; a point is inside when n.p + d >= 0.
struct Frustum { float p[6][4]; };

// Tile a triangle by its centroid (clamped into the 32x32 key grid, so
// geometry outside the grid only ends up in coarser border tiles).
static int landTileKey(const Vertex* a, const Vertex* b, const Vertex* c, float cell) {
    const float inv3 = 1.0f / 3.0f;
    const float cx = (a->x + b->x + c->x) * inv3;
    const float cz = (a->z + b->z + c->z) * inv3;
    int tx = (int)floorf(cx / cell) + LAND_KEY_N / 2;
    int tz = (int)floorf(cz / cell) + LAND_KEY_N / 2;
    if (tx < 0) tx = 0; else if (tx >= LAND_KEY_N) tx = LAND_KEY_N - 1;
    if (tz < 0) tz = 0; else if (tz >= LAND_KEY_N) tz = LAND_KEY_N - 1;
    return tz * LAND_KEY_N + tx;
}

// Fits a sphere around v[0..count-1] (AABB centre and half-diagonal: every
// corner lies inside it).
static void landSphere(const Vertex* v, int count, float* cx, float* cy, float* cz, float* r) {
    float mnx = v[0].x, mxx = v[0].x, mny = v[0].y, mxy = v[0].y, mnz = v[0].z, mxz = v[0].z;
    for (int i = 1; i < count; ++i) {
        const Vertex* p = &v[i];
        if (p->x < mnx) mnx = p->x; else if (p->x > mxx) mxx = p->x;
        if (p->y < mny) mny = p->y; else if (p->y > mxy) mxy = p->y;
        if (p->z < mnz) mnz = p->z; else if (p->z > mxz) mxz = p->z;
    }
    const float ox = (mnx + mxx) * 0.5f, oy = (mny + mxy) * 0.5f, oz = (mnz + mxz) * 0.5f;
    const float ex = mxx - ox, ey = mxy - oy, ez = mxz - oz;
    *cx = ox; *cy = oy; *cz = oz;
    *r = sqrtf(ex * ex + ey * ey + ez * ez);
}

// Adds a chunk, or merges it into the previous one when the table is full and
// the ranges are adjacent (runs of one group are contiguous, so a merge is
// always valid).  buildLandChunks sizes the tiles so the table never fills
// on the bundled island; the merge is only a last-resort guard.
static void landAddChunk(const Model* m, int first, int count, int g) {
    const Group& grp = m->groups[g];
    if (g_landChunkCount >= MAX_LAND_CHUNKS) {
        LandChunk* last = &g_landChunks[g_landChunkCount - 1];
        if (last->first + last->count == first && last->tex == grp.tex && last->overlay == grp.overlay) {
            last->count += count;
            float cx, cy, cz, r;
            landSphere(m->vbo + last->first, last->count, &cx, &cy, &cz, &r);
            last->cx = cx; last->cy = cy; last->cz = cz; last->r = r;
        }
        return;
    }
    LandChunk* c = &g_landChunks[g_landChunkCount++];
    c->first = first;
    c->count = count;
    c->tex = grp.tex;
    c->overlay = grp.overlay;
    landSphere(m->vbo + first, count, &c->cx, &c->cy, &c->cz, &c->r);
}

// Reorders every non-empty material group of the land into tile order and
// fills g_landChunks.  Returns the number of chunks (0 leaves drawLand on the
// plain group path).  The temporary buffer is one group at a time (at most
// ~1.6 MB for mat0); if it cannot be allocated that group stays in file order
// and is drawn as one chunk, so a low-memory start still renders correctly.
static int buildLandChunks(Model* m) {
    g_landChunkCount = 0;
    if (!m || !m->ok || !m->vbo) return 0;
    // 24-unit tiles give about 306 buckets on the bundled island (table: 384).
    // If a land ever needs more than the table holds, coarsen the tiles
    // (doubling the cell until everything fits, at worst one chunk per
    // group) instead of dropping anything.
    float cell = LAND_CHUNK_CELL;
    // v1.5: count the buckets with the very key function used below (the
    // bounding-box estimate can be a little low once the scaled island makes
    // more triangles straddle a tile edge), so the chunk table never fills up
    // and silently drops the last tiles.
    static int counts[LAND_KEY_N * LAND_KEY_N];
    static int cursor[LAND_KEY_N * LAND_KEY_N];
    for (;;) {
        int buckets = 0;
        for (int g = 0; g < m->groupCount; ++g) {
            const Group& grp = m->groups[g];
            if (grp.count < 3) continue;
            const Vertex* base = m->vbo + grp.first;
            memset(counts, 0, sizeof(counts));
            for (int t = 0; t < grp.count / 3; ++t) {
                const Vertex* v = base + t * 3;
                if (counts[landTileKey(&v[0], &v[1], &v[2], cell)]++ == 0) ++buckets;
            }
        }
        if (buckets <= MAX_LAND_CHUNKS || cell >= 65536.0f) break;
        cell *= 2.0f;
    }
    for (int g = 0; g < m->groupCount; ++g) {
        const Group& grp = m->groups[g];
        if (grp.count < 3) continue;
        Vertex* base = m->vbo + grp.first;
        const int tris = grp.count / 3;
        Vertex* tmp = (Vertex*)malloc((size_t)grp.count * sizeof(Vertex));
        if (!tmp) {
            landAddChunk(m, grp.first, grp.count, g);
            continue;
        }
        memset(counts, 0, sizeof(counts));
        for (int t = 0; t < tris; ++t) {
            const Vertex* v = base + t * 3;
            counts[landTileKey(&v[0], &v[1], &v[2], cell)]++;
        }
        int running = 0;
        for (int k = 0; k < LAND_KEY_N * LAND_KEY_N; ++k) {
            cursor[k] = running;
            running += counts[k];
        }
        for (int t = 0; t < tris; ++t) {
            const Vertex* v = base + t * 3;
            int dst = cursor[landTileKey(&v[0], &v[1], &v[2], cell)]++;
            memcpy(&tmp[dst * 3], v, 3 * sizeof(Vertex));
        }
        memcpy(base, tmp, (size_t)grp.count * sizeof(Vertex));
        free(tmp);
        // The VBO lives in uncached linear memory: flush the rewritten rows.
        GSPGPU_FlushDataCache(base, (u32)grp.count * (u32)sizeof(Vertex));

        int start = 0;
        for (int k = 0; k < LAND_KEY_N * LAND_KEY_N; ++k) {
            if (!counts[k]) continue;
            landAddChunk(m, grp.first + start * 3, counts[k] * 3, g);
            start += counts[k];
        }
    }
    return g_landChunkCount;
}

// Extracts the six frustum planes from the combined matrix clip = proj *
// view * p (column vectors, the order data/vshader.pica applies them:
// clip.i = dot(proj row i, view * p)).  A world point p is inside the view
// volume when clip.w +- clip.x, clip.w +- clip.y and clip.w +- clip.z are all
// >= 0, so each plane's coefficients are row 3 of the product plus or minus
// row 0, 1 or 2.  The near plane is really clip.w + clip.z >= 0 (PICA depth
// is 0..w) and the far plane is really -clip.z >= 0; clip.w - clip.z >= 0 is
// looser than the latter, which only keeps extra chunks, never drops one.
static void frustumFromPV(Frustum* f, const C3D_Mtx* view, const C3D_Mtx* proj) {
    // m = proj * view with exactly the terms of citro3d's Mtx_Multiply:
    // column x of proj pairs with row 0 of view, y with row 1, and so on.
    // Output columns are indexed in PICA row order c[0..3] = (w, z, y, x);
    // the row combination below does not care about that order, and the
    // plane coefficients are unpacked to (x, y, z, constant) at the end.
    float m[4][4];
    for (int i = 0; i < 4; ++i) {
        const C3D_FVec prow = proj->r[i];
        for (int k = 0; k < 4; ++k)
            m[i][k] = prow.x * view->r[0].c[k] + prow.y * view->r[1].c[k]
                    + prow.z * view->r[2].c[k] + prow.w * view->r[3].c[k];
    }
    // Each plane is row3 +- rowK of the product.
    static const float s[6][3] = {
        { 1.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 1.0f },   // left, right
        { 0.0f, 1.0f, 1.0f }, { 0.0f, -1.0f, 1.0f },   // bottom, top
        { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f },   // near, far
    };
    for (int k = 0; k < 6; ++k) {
        float a[4];   // a[0]=w, a[1]=z, a[2]=y, a[3]=x coefficients
        for (int j = 0; j < 4; ++j)
            a[j] = m[3][j] + s[k][0] * m[0][j] + s[k][1] * m[1][j] + s[k][2] * m[2][j];
        const float l = sqrtf(a[1] * a[1] + a[2] * a[2] + a[3] * a[3]);
        const float il = (l > 1e-12f) ? 1.0f / l : 1.0f;
        // Stored as (normal.x, normal.y, normal.z, d) over world (x, y, z).
        f->p[k][0] = a[3] * il;
        f->p[k][1] = a[2] * il;
        f->p[k][2] = a[1] * il;
        f->p[k][3] = a[0] * il;
    }
}

// True when the chunk's bounding sphere touches the frustum.
static bool landChunkVisible(const Frustum* f, const LandChunk* c) {
    const float r = c->r + LAND_CHUNK_PAD;
    for (int k = 0; k < 6; ++k) {
        const float* p = f->p[k];
        if (p[0] * c->cx + p[1] * c->cy + p[2] * c->cz + p[3] < -r) return false;
    }
    return true;
}

// Draws one pass of the land through its tile chunks (see buildLandChunks),
// skipping every chunk outside the frustum.  Then draws the land exactly as
// drawModel does (same depth, alpha, material and buffer state); only the
// ranges drawn differ.  Water chunks (texture slot 3, the inland water kept by
// landDropSeaSheet) are the one exception: they are drawn with the ocean's
// kWater* material and sea_b.png.  (The chunk-less fallback below would draw
// them with the land material; it only runs if chunking failed.)
static void drawLand(const C3D_Mtx* view, const Frustum* fr, const Theme* th, int pass) {
    const Model* m = &g_land;
    if (!m->ok) return;
    if (g_landChunkCount <= 0) { drawModel(m, view, 0.0f, 0.0f, 0.0f, th, pass, false); return; }

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), m->vbo, sizeof(Vertex), 4, 0x3210);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, view);
    if (pass == 0) {
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(true, GPU_GREATER, 64);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
    }
    setMaterial(th, th->amb, th->dif, th->spe, th->emi);

    int boundTex = -2;
    int landMat = 0;   // 0 normal, 1 inland-water material, 2 lit town facade (v1.9)
    for (int i = 0; i < g_landChunkCount; ++i) {
        const LandChunk& c = g_landChunks[i];
        if ((int)c.overlay != pass) continue;
        if (!landChunkVisible(fr, &c)) continue;
        Tex* t = (c.tex >= 0 && c.tex < m->texCount) ? &m->tex[c.tex] : NULL;
        if (!t || !t->ok) t = &g_whiteTex;
        if (!t->ok) continue;
        // Inland water (v22, see landDropSeaSheet): the land's water chunks
        // keep the ocean's navy material, so the lakes and ponds match the
        // sea instead of being lit like terrain.
        // v1.9 town "light map": the facade atlas (slot 2, gfx/house.png) adds
        // the theme's bldgEmi to its emission, so town walls and windows stay
        // lit at Night (warm) and glow faintly at Evening instead of going
        // black with the rest of the dimmed land.
        const int matKind = (c.tex == 3) ? 1 : (c.tex == 2 ? 2 : 0);
        if (matKind != landMat) {
            if (matKind == 1) {
                // v25: the kept inland water vertices carry the game's baked
                // water colour, so kWater* is scaled by its inverse mean
                // (g_waterLandGain) here: the baked colour modulates around
                // the tuned navy instead of darkening the lakes.  The ocean
                // grid has white vertices and uses kWater* unscaled.
                const float* g3 = g_waterLandGain;
                const float amb[4] = { kWaterAmb[0] * g3[0], kWaterAmb[1] * g3[1], kWaterAmb[2] * g3[2], kWaterAmb[3] };
                const float dif[4] = { kWaterDif[0] * g3[0], kWaterDif[1] * g3[1], kWaterDif[2] * g3[2], kWaterDif[3] };
                const float spe[4] = { kWaterSpe[0] * g3[0], kWaterSpe[1] * g3[1], kWaterSpe[2] * g3[2], kWaterSpe[3] };
                const float emi[4] = { kWaterEmi[0] * g3[0], kWaterEmi[1] * g3[1], kWaterEmi[2] * g3[2], kWaterEmi[3] };
                setMaterialUnmapped(th, amb, dif, spe, emi);
            } else if (matKind == 2) {
                setMaterialLamps(th);
            } else {
                setMaterial(th, th->amb, th->dif, th->spe, th->emi);
            }
            landMat = matKind;
        }
        if (c.tex != boundTex) { C3D_TexBind(0, &t->tex); boundTex = c.tex; }
        C3D_DrawArrays(GPU_TRIANGLES, c.first, c.count);
    }
}

// Draws the sky dome's cloud ring layers centred on the camera, right after
// the opaque backdrop and before the land: mat0 (texture slot 0,
// gfx/kumo_yoko_a2.png, the upper ring) and mat1 (slot 1, gfx/kumo_yoko_a1.png,
// the lower ring) are the dome groups other than the backdrop.  Both are
// RGBA textures whose alpha carries the cloud shape (the RGB of transparent
// texels is plain white), so they are alpha-blended over the backdrop with no
// depth test and no depth write: the land, ocean and overlays drawn later
// cover the part of the rings that hangs behind or below the horizon.
//
// History: v8/v9 let the rings reach the GPU and they showed up as white
// bands (including on Night); v10-v1.3 then stripped them at load
// (stripSkyCloudLayers zeroed their vertex counts), which left every theme
// with no clouds at all.  The blended state is now set explicitly here on
// every call, so the pass cannot inherit the opaque blend of drawModel's
// pass 0.  The tint is th->cloudTint * th->lightClr (see setMaterial): white
// by day, warm at morning/evening, dim blue at night.
static void drawSkyClouds(const Model* m, const C3D_Mtx* view, float tx, float ty, float tz,
                          const Theme* th) {
    if (!m->ok) return;

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), m->vbo, sizeof(Vertex), 4, 0x3210);

    C3D_Mtx mv;
    Mtx_Copy(&mv, view);
    Mtx_Translate(&mv, tx, ty, tz, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, &mv);

    // Always passes and never writes depth (the dome is centred on the camera
    // and would otherwise be clipped by the island); alpha = texture alpha *
    // tint alpha, straight "src over dst" blending for colour and alpha, no
    // alpha test so the cloud edges stay soft.
    C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                   GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);

    // Unlit: each layer is only multiplied by its own theme tint, applied raw
    // (setMaterialRaw, v1.9) so the cloud, star and horizon-glow colours are
    // not dimmed or coloured a second time by the land lightClr.
    // Draw order: star field (slot 4) first so the clouds pass in front of
    // it, then the cloud layers (slots 0,1,2), then the horizon glow (slot 3).
    static const int kOrder[5] = { 4, 0, 1, 2, 3 };
    for (int oi = 0; oi < 5; ++oi) {
        const int slot = kOrder[oi];
        const float* tint = th->cloudTint;
        if (slot == 4) tint = th->starTint;
        else if (slot == 3) tint = th->horizonGlow;
        setMaterialRaw(tint);
        for (int g = 0; g < m->groupCount; ++g) {
            if (g == g_skyBackdropGroup) continue;   // opaque backdrop, drawn by drawModel pass 0
            const Group& grp = m->groups[g];
            if (grp.tex != slot || grp.count <= 0) continue;
            Tex* t = (grp.tex >= 0 && grp.tex < m->texCount) ? &m->tex[grp.tex] : NULL;
            if (!t || !t->ok) continue;              // missing PNG: skip, never draw a white layer
            C3D_TexBind(0, &t->tex);
            C3D_DrawArrays(GPU_TRIANGLES, grp.first, grp.count);
        }
    }
}

// ---------------------------------------------------------------------------
// Ferry (v1.8)
// ---------------------------------------------------------------------------
// The ship OBJ is in raw map units (same as the land OBJ before the engine
// recentres it).  loadObjModel centres the land on its bounding-box centre
// (2394.35, -441.7) and y-min -35.3077 and scales by 0.005 * LAND_SCALE, so
// a raw map point maps to world with the same constants; the ferry uses them
// to sit exactly at the dock and at Dewford's north shore.
#define LAND_RAW_CX   2394.35f
#define LAND_RAW_CY   (-35.3077f)
#define LAND_RAW_CZ   (-441.7f)
// v1.8: the rebuilt land OBJ (sky_trip_map.gltf) includes the far worldmap_sea
// sheet, so its bounding box is wider than the old export's and recentring on
// it would move the whole island by (-17.9, -6.6) world units against every
// LAND_SCALE constant (volcano, ocean, flight bounds).  sceneInit therefore
// passes the old export's centre explicitly (loadObjModel's `centre` argument)
// so all shared geometry lands on exactly the same world coordinates.
static const float kLandCentre[3] = { LAND_RAW_CX, LAND_RAW_CY, LAND_RAW_CZ };
static inline void landRawToWorldXZ(float rx, float rz, float* wx, float* wz) {
    const float s = 0.005f * LAND_SCALE;
    *wx = (rx - LAND_RAW_CX) * s;
    *wz = (rz - LAND_RAW_CZ) * s;
}
// Route ends in raw map coordinates: just south of the small dock on the
// west mainland's south coast (shore at z 4125, x -8300..-8700) and in the
// water just north of Dewford's north shore (shore at z 10125..10225).
#define SHIP_DOCK_X       (-8550.0f)
#define SHIP_DOCK_Z       4380.0f
#define SHIP_DEWFORD_X    (-8700.0f)
#define SHIP_DEWFORD_Z    10080.0f
#define SHIP_TRIP_PERIOD  46.0f   // one full dock -> Dewford -> dock round trip
#define SHIP_WAKE_SCROLL  0.30f   // ship.json: Comb3 V 0 -> 1 over 100 frames (30 fps)
#define SHIP_WAKE_MAX     256
static float g_shipWakeBaseV[SHIP_WAKE_MAX];
static int   g_shipWakeFirst = 0;
static int   g_shipWakeCount = 0;

// Appends the wake V scroll to the saved base V of the overlay group (same
// idea as waterScrollUpdate: base + offset, never accumulating).
static void shipWakeUpdate(float timeSec) {
    if (!g_ship.ok || g_shipWakeCount <= 0 || !g_ship.vbo) return;
    float scroll = fmodf(timeSec * SHIP_WAKE_SCROLL, 1.0f);
    Vertex* vb = g_ship.vbo + g_shipWakeFirst;
    // v1.9: ship.json scrolls Comb3's TexCoord0 V from 0 to 1 (glTF +v).  The
    // converter writes OBJ vt = 1 - glTF v (the engine samples textures
    // bottom-up), so +v moves the OBJ v DOWN: base - scroll, not + scroll.
    for (int i = 0; i < g_shipWakeCount; ++i) vb[i].v = g_shipWakeBaseV[i] - scroll;
    GSPGPU_FlushDataCache(vb, (u32)g_shipWakeCount * (u32)sizeof(Vertex));
}

// Ferry position and heading at timeSec: dwells at both ends, eases across
// the strait, turns around at each end, and bobs gently on the sea.
static void shipPose(float timeSec, float* px, float* py, float* pz, float* yaw) {
    float ax, az, bx, bz;
    landRawToWorldXZ(SHIP_DOCK_X, SHIP_DOCK_Z, &ax, &az);
    landRawToWorldXZ(SHIP_DEWFORD_X, SHIP_DEWFORD_Z, &bx, &bz);
    float t = fmodf(timeSec, SHIP_TRIP_PERIOD) / SHIP_TRIP_PERIOD;
    if (t < 0.0f) t += 1.0f;
    const float D = 0.08f, S = 0.34f;   // first dwell / one crossing
    float u; bool toB;
    if (t < D) { u = 0.0f; toB = true; }
    else if (t < D + S) { float k = (t - D) / S; u = k * k * (3.0f - 2.0f * k); toB = true; }
    else if (t < 2.0f * D + S) { u = 1.0f; toB = true; }
    else if (t < 2.0f * D + 2.0f * S) { float k = (t - 2.0f * D - S) / S; u = 1.0f - k * k * (3.0f - 2.0f * k); toB = false; }
    else { u = 0.0f; toB = false; }
    *px = ax + (bx - ax) * u;
    *pz = az + (bz - az) * u;
    float yawAB = atan2f(bx - ax, bz - az);   // model bow is +Z
    *yaw = toB ? yawAB : yawAB + 3.14159265f;
    *py = OCEAN_Y + 0.06f + 0.10f * sinf(timeSec * 1.1f);
}

// Draws one pass of the ferry at its current route position.  pass 0 = the
// opaque hull, pass 1 = the blended wake plane; the wake UVs come from
// shipWakeUpdate, which renderScene calls once per frame.
static void drawShip(const C3D_Mtx* view, float timeSec, const Theme* th, int pass) {
    if (!g_ship.ok) return;
    float px, py, pz, yaw;
    shipPose(timeSec, &px, &py, &pz, &yaw);

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), g_ship.vbo, sizeof(Vertex), 4, 0x3210);
    C3D_Mtx mv;
    Mtx_Copy(&mv, view);
    Mtx_Translate(&mv, px, py, pz, true);
    Mtx_RotateY(&mv, yaw, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, &mv);

    if (pass == 0) {
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(true, GPU_GREATER, 64);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
    }
    setMaterial(th, th->amb, th->dif, th->spe, th->emi);

    for (int g = 0; g < g_ship.groupCount; ++g) {
        const Group& grp = g_ship.groups[g];
        if ((int)grp.overlay != pass) continue;
        if (grp.count <= 0) continue;
        Tex* t = (grp.tex >= 0 && grp.tex < 2) ? &g_texShip[grp.tex] : NULL;
        if (!t || !t->ok) t = &g_whiteTex;
        if (!t->ok) continue;
        C3D_TexBind(0, &t->tex);
        C3D_DrawArrays(GPU_TRIANGLES, grp.first, grp.count);
    }
}

// Returns the index of the sky dome's opaque backdrop group (v1.9: texture
// slot SKY_BACKDROP_SLOT = 5, the only dome group loaded with overlay ==
// false) so renderScene can repoint it at the time-of-day gradient (slots
// 5..8).  Every other dome group is a cloud/star/horizon layer drawn by
// drawSkyClouds.  Returns -1 if no group uses the backdrop slot.
static int findSkyBackdropGroup(const Model* m) {
    if (!m || !m->ok) return -1;
    for (int g = 0; g < m->groupCount; ++g)
        if (m->groups[g].tex == SKY_BACKDROP_SLOT) return g;
    return -1;
}

// The flight boundary is invisible on purpose: the ocean stays undisturbed
// and the boundary only shows itself through the autopilot and the HUD line
// (`Returning to the island...`) set in source/game.cpp.

// v2.0: flat far-sea horizon fill (see drawOceanHorizon).  Six vertices
// rebuilt on the CPU every frame in world space.
static Vertex* g_oceanFillVbo = NULL;

// Builds the ocean grid once: a flat OCEAN_HALF-wide square of quads at
// local y = 0 (placed at world y = OCEAN_Y by drawOcean), UVs tiling
// gfx/sea_b.png every OCEAN_TILE units.
static bool buildOcean(void) {
    memset(&g_ocean, 0, sizeof(g_ocean));
    int n = (int)(2.0f * OCEAN_HALF / OCEAN_STEP) + 1;   // 17 x 17 vertices (v1.5)
    int tris = (n - 1) * (n - 1) * 2;
    Vertex* vb = (Vertex*)linearAlloc((u32)(tris * 3) * (u32)sizeof(Vertex));
    if (!vb) return false;
    int k = 0;
    static const int kQuad[6] = { 0, 1, 2, 0, 2, 3 };
    for (int iz = 0; iz < n - 1; ++iz) {
        for (int ix = 0; ix < n - 1; ++ix) {
            float qx[4], qz[4];
            qx[0] = -OCEAN_HALF + (float)ix * OCEAN_STEP;       qz[0] = -OCEAN_HALF + (float)iz * OCEAN_STEP;
            qx[1] = qx[0] + OCEAN_STEP;                         qz[1] = qz[0];
            qx[2] = qx[0] + OCEAN_STEP;                         qz[2] = qz[0] + OCEAN_STEP;
            qx[3] = qx[0];                                      qz[3] = qz[0] + OCEAN_STEP;
            for (int j = 0; j < 6; ++j) {
                int c = kQuad[j];
                Vertex* v = &vb[k++];
                v->x = qx[c]; v->y = 0.0f; v->z = qz[c];
                v->u = qx[c] / OCEAN_TILE; v->v = qz[c] / OCEAN_TILE;
                v->nx = 0.0f; v->ny = 1.0f; v->nz = 0.0f;
                vertexSetWhite(v);
            }
        }
    }
    GSPGPU_FlushDataCache(vb, (u32)(tris * 3) * (u32)sizeof(Vertex));
    if (!g_oceanFillVbo) g_oceanFillVbo = (Vertex*)linearAlloc(6u * (u32)sizeof(Vertex));
    g_ocean.vbo = vb;
    g_ocean.vboVerts = tris * 3;
    g_ocean.tex = g_texLand;
    g_ocean.texCount = 6;
    g_ocean.groups[0].first = 0;
    g_ocean.groups[0].count = tris * 3;
    g_ocean.groups[0].tex = 3;       // gfx/sea_b.png
    g_ocean.groups[0].overlay = false;
    g_ocean.groupCount = 1;
    g_ocean.radius = OCEAN_HALF;
    g_ocean.ok = true;
    return true;
}

// Draws the ocean under the landmass.  It has its own blue material (the
// pale sea_b.png is nearly white, so the colour has to come from the
// lighting term), is snapped to the OCEAN_STEP grid to keep the texture
// still, and (v16) is drawn after the opaque land so the sea hidden under
// the island is rejected by the depth test; sea in front of the sunken
// coastal skirt still passes it.
static void drawOcean(const C3D_Mtx* view, float camX, float camZ, const Theme* th) {
    if (!g_ocean.ok) return;
    Tex* t = &g_texLand[3];
    if (!t->ok) return;

    float ox = floorf(camX / OCEAN_STEP + 0.5f) * OCEAN_STEP;
    float oz = floorf(camZ / OCEAN_STEP + 0.5f) * OCEAN_STEP;

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), g_ocean.vbo, sizeof(Vertex), 4, 0x3210);
    C3D_Mtx mv;
    Mtx_Copy(&mv, view);
    Mtx_Translate(&mv, ox, OCEAN_Y, oz, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, &mv);

    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

    // Navy water material (kWater*, shared with the inland water chunks since
    // v22; see the note at kWaterAmb).
    setMaterialUnmapped(th, kWaterAmb, kWaterDif, kWaterSpe, kWaterEmi);

    C3D_TexBind(0, &t->tex);
    C3D_DrawArrays(GPU_TRIANGLES, 0, g_ocean.groups[0].count);
}

// v2.0: flat far-sea horizon fill.  The camera-centred ocean grid spans
// OCEAN_HALF (2400) around the camera, but the far clip plane (CAMERA_FAR,
// 2000) cuts the flat sea before the grid edge, about 5 degrees below the
// true horizon from flight altitude; between the sea's far edge and the sky
// dome's horizon a band of the clear colour showed through (the "blue void"
// reported after v1.9).  This pass fills that band with the far ocean's
// colour: one screen-space quad covering everything below the sea plane's
// vanishing line (the true horizon), computed from the camera and the
// projection so it follows pitch, banking and the stereo eye offset.
//
// It is drawn right after the sky and before the land, ocean, ferry and
// characters, with depth test and depth write off, so everything drawn later
// simply covers it where it exists; it only survives in the band the sea
// grid cannot reach.  The fill uses g_whiteTex (solid white) with the water
// material (kWater*, the same as drawOcean) scaled by the mean colour of
// gfx/sea_b.png, so its flat colour matches the minified sea at the far
// plane, and its normal is world up (0,1,0), the same normal the sea grid
// uses, so the lighting terms match the ocean's at any camera angle.
// v2.0rc: the quad corners are computed in NDC from the vanishing line, then
// converted to world positions at a fixed view depth, so the draw uses the
// ordinary view matrix and the scene's own projection (v2.0 swapped the
// projection uniform to identity for this one draw; that pass left no pixels
// on hardware even though the geometry was right).
//
// Saves the UVs of the land's water group (material 3, kept by
// landDropSeaSheet) for the v24 sea_b scroll.  Call after buildLandChunks:
// the tiling permutes the vertices inside the group, so the saved order has
// to be the final draw order.  Groups larger than WATER_LAND_MAX_VERTS (never
// the bundled 2349-vertex water group: 783 inland water faces) are simply
// left static.
static void waterCaptureLandUVs(void) {
    g_waterFirst = 0;
    g_waterCount = 0;
    g_waterOffApplied = -1.0f;
    g_waterLandGain[0] = g_waterLandGain[1] = g_waterLandGain[2] = 1.0f;
    for (int g = 0; g < g_land.groupCount; ++g) {
        const Group& grp = g_land.groups[g];
        if (grp.overlay || grp.tex != 3 || grp.count <= 0) continue;
        if (grp.count > WATER_LAND_MAX_VERTS) return;
        g_waterFirst = grp.first;
        g_waterCount = grp.count;
        float sr = 0.0f, sg = 0.0f, sb = 0.0f;
        for (int i = 0; i < grp.count; ++i) {
            const Vertex& v = g_land.vbo[grp.first + i];
            g_waterBaseUV[2 * i + 0] = v.u;
            g_waterBaseUV[2 * i + 1] = v.v;
            sr += (float)v.r; sg += (float)v.g; sb += (float)v.b;
        }
        // Mean baked colour of the kept water faces -> material gain (v25).
        const float inv = 1.0f / (255.0f * (float)grp.count);
        const float mean[3] = { sr * inv, sg * inv, sb * inv };
        for (int k = 0; k < 3; ++k) {
            float gain = (mean[k] > 0.02f) ? (1.0f / mean[k]) : 8.0f;
            if (gain > 8.0f) gain = 8.0f;
            if (gain < 1.0f) gain = 1.0f;
            g_waterLandGain[k] = gain;
        }
        return;
    }
}

// Advances the sea_b.png scroll by rewriting texture coordinates (see the
// note at WATER_SCROLL_FRAMES): the ocean grid gets u = x / OCEAN_TILE + off,
// v = z / OCEAN_TILE + off, and the land's water group gets base + off.  Both
// VBOs live in uncached linear memory and are flushed after the rewrite.
// Called from renderScene before the land / ocean draw; the offset is only
// applied when it changed, so the second stereo eye is free.
static void waterScrollUpdate(float timeSec) {
    float du, dv;
    waterScrollUV(timeSec, &du, &dv);
    if (du == g_waterOffApplied) return;
    g_waterOffApplied = du;
    if (g_ocean.ok && g_ocean.vbo) {
        Vertex* v = g_ocean.vbo;
        for (int i = 0; i < g_ocean.vboVerts; ++i) {
            v[i].u = v[i].x / OCEAN_TILE + du;
            v[i].v = v[i].z / OCEAN_TILE + dv;
        }
        GSPGPU_FlushDataCache(v, (u32)g_ocean.vboVerts * (u32)sizeof(Vertex));
    }
    if (g_waterCount > 0 && g_land.ok && g_land.vbo) {
        Vertex* v = g_land.vbo + g_waterFirst;
        for (int i = 0; i < g_waterCount; ++i) {
            v[i].u = g_waterBaseUV[2 * i + 0] + du;
            v[i].v = g_waterBaseUV[2 * i + 1] + dv;
        }
        GSPGPU_FlushDataCache(v, (u32)g_waterCount * (u32)sizeof(Vertex));
    }
}

// Builds the crater lava surface once: the procedural lava texture plus a
// flat mesh at LAVA_Y covering the crater floor.  The floor triangles are
// found in the already-loaded land VBO (g_land, world coordinates, 3 vertices
// per triangle): a triangle is crater floor when all three vertices lie
// within LAVA_FLOOR_RADIUS of (LAVA_X, LAVA_Z) horizontally and at or below
// LAVA_FLOOR_Y.  With the bundled island that is the 18-triangle fan at raw
// y = 1773.1 (world 9.042), reaching 1.4 to 2.5 world units from the centre;
// the walls rise steeply from its edge.  Each floor triangle is copied at
// LAVA_Y, pushed 6% outwards from the crater centre (so its edge tucks into
// the surrounding wall and no hairline gap is left at the boundary) and given
// UVs in world units (drawLava re-derives them every frame to scroll).
// Vertices are stored relative to (LAVA_X, LAVA_Y, LAVA_Z) so drawLava keeps
// translating by that vector.  If no floor triangles are found (a different
// land model) the old 36-segment disc is generated instead, so the volcano
// still has lava.  The land model and its collision grid are untouched.
static bool buildLava(void) {
    memset(&g_lava, 0, sizeof(g_lava));
    g_lavaTriCount = 0;
    if (!makeLavaTexture(&g_lavaTex)) return false;

    // Collect the crater floor triangles from the land VBO.
    int floorCount = 0;
    const float r2max = LAVA_FLOOR_RADIUS * LAVA_FLOOR_RADIUS;
    if (g_land.ok && g_land.vbo) {
        for (int i = 0; i + 2 < g_land.vboVerts && floorCount < LAVA_MAX_TRIS; i += 3) {
            const Vertex* t = &g_land.vbo[i];
            bool floor = true;
            for (int k = 0; k < 3 && floor; ++k) {
                const float dx = t[k].x - LAVA_X, dz = t[k].z - LAVA_Z;
                if (dx * dx + dz * dz > r2max || t[k].y > LAVA_FLOOR_Y) floor = false;
            }
            if (!floor) continue;
            for (int k = 0; k < 3; ++k) {
                const float ex = LAVA_X + (t[k].x - LAVA_X) * LAVA_EDGE_EXPAND;
                const float ez = LAVA_Z + (t[k].z - LAVA_Z) * LAVA_EDGE_EXPAND;
                g_lavaTris[floorCount * 6 + k * 2 + 0] = ex;
                g_lavaTris[floorCount * 6 + k * 2 + 1] = ez;
            }
            ++floorCount;
        }
    }
    g_lavaTriCount = floorCount;

    const int verts = (floorCount > 0) ? floorCount * 3 : LAVA_SEGMENTS * 3;
    Vertex* vb = (Vertex*)linearAlloc((u32)verts * (u32)sizeof(Vertex));
    if (!vb) return false;
    int k = 0;
    float maxR = 0.0f;
    if (floorCount > 0) {
        for (int i = 0; i < floorCount * 3; ++i) {
            Vertex* v = &vb[k++];
            v->x = g_lavaTris[i * 2 + 0] - LAVA_X;
            v->y = 0.0f;
            v->z = g_lavaTris[i * 2 + 1] - LAVA_Z;
            const float r = sqrtf(v->x * v->x + v->z * v->z);
            if (r > maxR) maxR = r;
            v->u = v->x / LAVA_TILE; v->v = v->z / LAVA_TILE;
            v->nx = 0.0f; v->ny = 1.0f; v->nz = 0.0f;
            vertexSetWhite(v);
        }
    } else {
        for (int s = 0; s < LAVA_SEGMENTS; ++s) {
            const float a0 = 2.0f * 3.14159265358979f * (float)s / (float)LAVA_SEGMENTS;
            const float a1 = 2.0f * 3.14159265358979f * (float)(s + 1) / (float)LAVA_SEGMENTS;
            const float xs[3] = { 0.0f, cosf(a0) * LAVA_FALLBACK_RADIUS, cosf(a1) * LAVA_FALLBACK_RADIUS };
            const float zs[3] = { 0.0f, sinf(a0) * LAVA_FALLBACK_RADIUS, sinf(a1) * LAVA_FALLBACK_RADIUS };
            for (int j = 0; j < 3; ++j) {
                Vertex* v = &vb[k++];
                v->x = xs[j]; v->y = 0.0f; v->z = zs[j];
                v->u = xs[j] / LAVA_TILE; v->v = zs[j] / LAVA_TILE;
                v->nx = 0.0f; v->ny = 1.0f; v->nz = 0.0f;
                vertexSetWhite(v);
            }
        }
        maxR = LAVA_FALLBACK_RADIUS;
        // The smoke emitters fall back to this disc as well.
        for (int s = 0; s < 8; ++s) {
            const float a0 = 2.0f * 3.14159265358979f * (float)s / 8.0f;
            const float a1 = 2.0f * 3.14159265358979f * (float)(s + 1) / 8.0f;
            const float r = LAVA_FALLBACK_RADIUS * 0.7f;
            g_lavaTris[s * 6 + 0] = LAVA_X;                 g_lavaTris[s * 6 + 1] = LAVA_Z;
            g_lavaTris[s * 6 + 2] = LAVA_X + cosf(a0) * r;  g_lavaTris[s * 6 + 3] = LAVA_Z + sinf(a0) * r;
            g_lavaTris[s * 6 + 4] = LAVA_X + cosf(a1) * r;  g_lavaTris[s * 6 + 5] = LAVA_Z + sinf(a1) * r;
        }
        g_lavaTriCount = 8;
    }
    GSPGPU_FlushDataCache(vb, (u32)verts * (u32)sizeof(Vertex));
    g_lava.vbo = vb;
    g_lava.vboVerts = verts;
    g_lava.tex = &g_lavaTex;
    g_lava.texCount = 1;
    g_lava.groups[0].first = 0;
    g_lava.groups[0].count = verts;
    g_lava.groups[0].tex = 0;
    g_lava.groups[0].overlay = false;
    g_lava.groupCount = 1;
    g_lava.radius = maxR;
    g_lava.ok = true;
    return true;
}

// Draws the crater lava lake after the opaque land: the surface scrolls its
// texture coordinates by timeSec (so the crust plates drift over the hot
// layer), pulses its emission slightly, and is lit purely by emission so it
// glows in every time-of-day theme, independent of the sky light.
static void drawLava(const C3D_Mtx* view, float timeSec, const Theme* th) {
    if (!g_lava.ok || !g_lava.tex || !g_lava.tex->ok) return;
    const float tu = fmodf(timeSec * LAVA_SCROLL_U, 1.0f);
    const float tv = fmodf(timeSec * LAVA_SCROLL_V, 1.0f);
    Vertex* vb = g_lava.vbo;
    for (int i = 0; i < g_lava.vboVerts; ++i) {
        vb[i].u = vb[i].x / LAVA_TILE + tu;
        vb[i].v = vb[i].z / LAVA_TILE + tv;
    }
    GSPGPU_FlushDataCache(vb, (u32)g_lava.vboVerts * (u32)sizeof(Vertex));

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), vb, sizeof(Vertex), 4, 0x3210);
    C3D_Mtx mv;
    Mtx_Copy(&mv, view);
    Mtx_Translate(&mv, LAVA_X, LAVA_Y, LAVA_Z, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, &mv);

    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

    const float pulse = 0.88f + 0.12f * sinf(timeSec * 2.1f);
    static const float zero4[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const float emi[4] = { pulse, 0.95f * pulse, 0.90f * pulse, 1.0f };
    setMaterialUnmapped(th, zero4, zero4, zero4, emi);

    C3D_TexBind(0, &g_lavaTex.tex);
    C3D_DrawArrays(GPU_TRIANGLES, 0, g_lava.groups[0].count);
}


// ---------------------------------------------------------------------------
// Maneuver visual effects (v14): boost wind and loop sparkle ring
// ---------------------------------------------------------------------------
// The ORAS a/2/5/3 archive holds the Soaring-only effect packages:
// sky_trip_speedup (CGFX wind emitter, etxp_wind01m, plus the speedAMT/BMT/CMT
// streak meshes textured with etxm_demo_smoke01m / etxm_uv02m) and
// sky_trip_pointA (CGFX particles kiraA and kiraA_ring, textures
// etxp_sky_ring01m / etxp_flash01m_z).  MiniSkytrip cannot load BCH or CGFX,
// so those effects are re-created here with three small procedural textures
// and additive world-space quads that are rebuilt on the CPU each frame:
//   1. wind streaks around the flight axis while boostFxTimer runs (A/B);
//   2. a sparkle trail along the loop circle while loopTimer runs and an
//      expanding ring/flash burst around the end of the loop (R/L).
// The original textures can replace the generated ones by exporting them as
// gfx/fx_wind.png (4 stacked horizontal streak bands, alpha mask),
// gfx/fx_spark.png and gfx/fx_ring.png (centred, alpha mask); when a file is
// absent the procedural version is used silently (no "Missing asset" line).
#define FX_TEX_SIZE      64
#define FX_PI            3.14159265358979f
#define FX_WIND_BANDS    4
#define BOOST_FX_STREAKS 26
#define BOOST_FX_VERTS   (BOOST_FX_STREAKS * 6)
#define LOOP_FX_SPARKS   18
#define LOOP_FX_VERTS    ((LOOP_FX_SPARKS + 2) * 6)   // trail + ring + flash

static Tex g_fxWindTex, g_fxSparkTex, g_fxRingTex;
static Vertex* g_boostFxVbo = NULL;
static Vertex* g_loopFxVbo = NULL;

static u8 fxByte(float v) {
    int i = (int)(v * 255.0f + 0.5f);
    if (i < 0) i = 0;
    if (i > 255) i = 255;
    return (u8)i;
}

// Writes one RGBA8 texel into a swizzled 64x64-class texture (same Morton tile
// layout as makeLavaTexture and loadPngTexture; channels stored A,B,G,R).
static void fxPutTexel(u8* dst, int size, int x, int y,
                       float r, float g, float b, float a) {
    const int tilesW = size / 8;
    const size_t tile = ((size_t)(y / 8) * (size_t)tilesW + (size_t)(x / 8)) * 64u;
    u8* d = dst + (tile + (size_t)morton8(x & 7, y & 7)) * 4u;
    d[0] = fxByte(a);
    d[1] = fxByte(b);
    d[2] = fxByte(g);
    d[3] = fxByte(r);
}

// Wind streak mask: FX_WIND_BANDS horizontal bands (band = i % FX_WIND_BANDS
// in the geometry builder).  Each band holds one soft streak that runs along
// u, bright in the middle, fading out to zero at u = 0/1 and at the band's
// top and bottom edges, so neighbouring bands never bleed into each other.
static bool fxMakeWindTexture(Tex* out) {
    memset(out, 0, sizeof(*out));
    if (!C3D_TexInit(&out->tex, FX_TEX_SIZE, FX_TEX_SIZE, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    const int bandH = FX_TEX_SIZE / FX_WIND_BANDS;
    for (int y = 0; y < FX_TEX_SIZE; ++y) {
        const int band = y / bandH;
        const float v = ((float)(y % bandH) + 0.5f) / (float)bandH;
        for (int x = 0; x < FX_TEX_SIZE; ++x) {
            const float u = ((float)x + 0.5f) / (float)FX_TEX_SIZE;
            float ends = sinf(FX_PI * u);
            if (ends < 0.0f) ends = 0.0f;
            ends = powf(ends, 1.3f);
            const float center = 0.5f + 0.035f * sinf(2.0f * FX_PI * (u * (1.0f + 0.3f * (float)band)
                                                                  + 0.21f * (float)band));
            const float d = (v - center) / (0.14f + 0.022f * (float)band);
            const float core = expf(-d * d * 2.2f);
            const float halo = expf(-d * d * 0.5f) * 0.28f;
            float a = ends * (0.85f * core + halo);
            if (a > 1.0f) a = 1.0f;
            fxPutTexel(dst, FX_TEX_SIZE, x, y, 1.0f, 1.0f, 1.0f, a);
        }
    }
    GSPGPU_FlushDataCache(dst, (u32)FX_TEX_SIZE * (u32)FX_TEX_SIZE * 4u);
    C3D_TexSetWrap(&out->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}

// Sparkle mask (kiraA): a bright core, four long cardinal spikes, four short
// diagonal rays and a soft edge falloff; fully transparent at the border.
static bool fxMakeSparkTexture(Tex* out) {
    memset(out, 0, sizeof(*out));
    if (!C3D_TexInit(&out->tex, FX_TEX_SIZE, FX_TEX_SIZE, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    for (int y = 0; y < FX_TEX_SIZE; ++y) {
        const float py = (((float)y + 0.5f) / (float)FX_TEX_SIZE) * 2.0f - 1.0f;
        for (int x = 0; x < FX_TEX_SIZE; ++x) {
            const float px = (((float)x + 0.5f) / (float)FX_TEX_SIZE) * 2.0f - 1.0f;
            const float r = sqrtf(px * px + py * py);
            const float ax = fabsf(px), ay = fabsf(py);
            float a = 0.0f;
            if (r < 1.0f) {
                const float core = expf(-r * r * 16.0f);
                const float armX = expf(-ax * 2.8f) * expf(-ay * ay * 55.0f);
                const float armY = expf(-ay * 2.8f) * expf(-ax * ax * 55.0f);
                const float d1 = (px + py) * 0.70710678f, d2 = (px - py) * 0.70710678f;
                const float diag = 0.5f * (expf(-fabsf(d1) * 4.2f) * expf(-d2 * d2 * 42.0f) +
                                           expf(-fabsf(d2) * 4.2f) * expf(-d1 * d1 * 42.0f));
                float edge = (1.0f - r) / 0.18f;
                if (edge > 1.0f) edge = 1.0f;
                edge = edge * edge * (3.0f - 2.0f * edge);
                a = (core * 1.10f + armX * 0.75f + armY * 0.75f + diag * 0.45f) * edge;
                if (a > 1.0f) a = 1.0f;
            }
            fxPutTexel(dst, FX_TEX_SIZE, x, y, 1.0f, 1.0f, 1.0f, a);
        }
    }
    GSPGPU_FlushDataCache(dst, (u32)FX_TEX_SIZE * (u32)FX_TEX_SIZE * 4u);
    C3D_TexSetWrap(&out->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}

// Ring mask (kiraA_ring): a bright main ring, a thinner inner ring, a faint
// centre glow and eight star points on the ring; zero alpha at the border.
static bool fxMakeRingTexture(Tex* out) {
    memset(out, 0, sizeof(*out));
    if (!C3D_TexInit(&out->tex, FX_TEX_SIZE, FX_TEX_SIZE, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    for (int y = 0; y < FX_TEX_SIZE; ++y) {
        const float py = (((float)y + 0.5f) / (float)FX_TEX_SIZE) * 2.0f - 1.0f;
        for (int x = 0; x < FX_TEX_SIZE; ++x) {
            const float px = (((float)x + 0.5f) / (float)FX_TEX_SIZE) * 2.0f - 1.0f;
            const float r = sqrtf(px * px + py * py);
            float a = 0.0f;
            if (r < 1.0f) {
                const float theta = atan2f(py, px);
                const float dRing = (r - 0.74f) / 0.055f;
                const float dInner = (r - 0.62f) / 0.045f;
                const float dStar = (r - 0.68f) / 0.13f;
                float starWave = 0.5f + 0.5f * cosf(theta * 8.0f);
                starWave = powf(starWave, 8.0f);
                float edge = (1.0f - r) / 0.10f;
                if (edge > 1.0f) edge = 1.0f;
                edge = edge * edge * (3.0f - 2.0f * edge);
                a = expf(-dRing * dRing) + 0.35f * expf(-dInner * dInner) +
                    0.10f * expf(-r * r * 5.0f) + 0.70f * starWave * expf(-dStar * dStar);
                a *= edge;
                if (a > 1.0f) a = 1.0f;
            }
            fxPutTexel(dst, FX_TEX_SIZE, x, y, 1.0f, 1.0f, 1.0f, a);
        }
    }
    GSPGPU_FlushDataCache(dst, (u32)FX_TEX_SIZE * (u32)FX_TEX_SIZE * 4u);
    C3D_TexSetWrap(&out->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}

// True when an optional asset exists; unlike loadAsset this never records a
// "Missing asset" line, so the generated effect textures stay the silent
// default and the PNG overrides are purely optional.
static bool fxAssetExists(const char* rel) {
    FILE* f = openAsset(rel, NULL, 0);
    if (!f) return false;
    fclose(f);
    return true;
}

// Loads an optional override PNG or falls back to the procedural mask (kind:
// 0 = wind bands, 1 = sparkle, 2 = ring).
static bool fxBuildTexture(Tex* out, const char* overrideRel, int kind) {
    memset(out, 0, sizeof(*out));
    if (fxAssetExists(overrideRel) && loadPngTexture(out, overrideRel) && out->ok) {
        C3D_TexSetWrap(&out->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
        return true;
    }
    if (kind == 0) return fxMakeWindTexture(out);
    if (kind == 1) return fxMakeSparkTexture(out);
    return fxMakeRingTexture(out);
}

// Generates the three effect textures and allocates the two dynamic vertex
// buffers (boost and loop) once at startup.  Called by sceneInit.
static bool buildFx(void) {
    const bool t0 = fxBuildTexture(&g_fxWindTex,  "gfx/fx_wind.png",  0);
    const bool t1 = fxBuildTexture(&g_fxSparkTex, "gfx/fx_spark.png", 1);
    const bool t2 = fxBuildTexture(&g_fxRingTex,  "gfx/fx_ring.png",  2);
    if (!g_boostFxVbo) g_boostFxVbo = (Vertex*)linearAlloc((u32)BOOST_FX_VERTS * (u32)sizeof(Vertex));
    if (!g_loopFxVbo)  g_loopFxVbo  = (Vertex*)linearAlloc((u32)LOOP_FX_VERTS * (u32)sizeof(Vertex));
    return t0 && t1 && t2 && g_boostFxVbo && g_loopFxVbo;
}

// Writes one world-space quad (two triangles, six vertices) centred at c with
// half-extents hw/hh along the unit right (r) and up (u) axes, and the given
// UV rectangle.  The normal is unused by the unlit effect material.
static void fxEmitQuad(Vertex* vb, int* n, float cx, float cy, float cz,
                       float rx, float ry, float rz, float ux, float uy, float uz,
                       float hw, float hh, float u0, float u1, float v0, float v1) {
    static const float kx[4] = { -1.0f,  1.0f,  1.0f, -1.0f };
    static const float ky[4] = { -1.0f, -1.0f,  1.0f,  1.0f };
    static const int   kTri[6] = { 0, 1, 2, 0, 2, 3 };
    Vertex* q = vb + *n;
    for (int j = 0; j < 6; ++j) {
        const int c = kTri[j];
        Vertex* v = &q[j];
        v->x = cx + rx * (kx[c] * hw) + ux * (ky[c] * hh);
        v->y = cy + ry * (kx[c] * hw) + uy * (ky[c] * hh);
        v->z = cz + rz * (kx[c] * hw) + uz * (ky[c] * hh);
        v->u = (c == 1 || c == 2) ? u1 : u0;
        v->v = (c == 2 || c == 3) ? v1 : v0;
        v->nx = 0.0f; v->ny = 0.0f; v->nz = 1.0f;
        vertexSetWhite(v);
    }
    *n += 6;
}

// Unlit effect colour: emi = (r,g,b), alpha = a.  Written directly instead of
// through setMaterial so effects keep their brightness in every time-of-day
// theme (setMaterial multiplies emission by the theme's light colour).
static void fxSetColor(float r, float g, float b, float a) {
    C3D_Mtx m;
    memset(&m, 0, sizeof(m));
    m.r[3].x = r; m.r[3].y = g; m.r[3].z = b; m.r[3].w = a;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locMaterial, &m);
}

// Draws a contiguous range of world-space effect quads additively (src alpha,
// one) over the finished scene: no depth test and no depth writes, so the
// short-lived effects never disappear behind the Pokemon or terrain.
static void fxDrawBatch(const Vertex* vbo, int first, int count, Tex* tex,
                        float r, float g, float b, float a) {
    if (!vbo || count <= 0 || !tex || !tex->ok || a <= 0.001f) return;
    fxSetColor(r, g, b, a);
    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), vbo, sizeof(Vertex), 4, 0x3210);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_ONE, GPU_ONE);
    C3D_TexBind(0, &tex->tex);
    C3D_DrawArrays(GPU_TRIANGLES, first, count);
}

// ---------------------------------------------------------------------------
// Volcano smoke and embers (v19)
// ---------------------------------------------------------------------------
// A small fixed pool of smoke puffs and glowing embers floating up from the
// crater lava lake.  They are simulated on the CPU once per frame (in the
// main loop, so the left/right stereo eyes and the menu share the same
// state) and drawn as camera-facing quads over the finished scene:
//   smoke  - alpha-blended grey puffs (warm-lit while they are still over the
//            lava), growing and drifting with the wind as they rise from the
//            lava surface (y 9.08) well above the crater rim (y ~13-15.4), so
//            the plume comes out of the top of the volcano;
//   embers - small additive sparks thrown up from the lava, cooling from
//            yellow to deep red as they climb and fall back.
// Emission points are picked at random inside the crater floor triangles
// recorded by buildLava (g_lavaTris), so every puff starts over the lava.
// Everything is driven by a seeded generator, so the plume looks the same on
// every run, and the buffers are tiny (22 + 20 quads = 252 vertices).
#define VOLCANO_SMOKE   22
#define VOLCANO_EMBERS  20
#define VOC_SMOKE_VERTS (VOLCANO_SMOKE * 6)
#define VOC_EMBER_VERTS (VOLCANO_EMBERS * 6)
#define VOC_TEX_SIZE    64
#define VOC_TAU         6.2831853f

// Flight/menu camera: eye, look-at point and up vector.
struct Camera {
    C3D_FVec pos, target, up;
};

static const float kFarWaterMean[3] = { 0.5686f, 0.8941f, 0.9882f };   // sea_b mean 145,228,252

static void drawOceanHorizon(const C3D_Mtx* view, const C3D_Mtx* proj,
                             const Camera& cam, const Theme* th) {
    if (!g_oceanFillVbo) {
        // buildOcean allocates it; retry here in case the heap was full then.
        g_oceanFillVbo = (Vertex*)linearAlloc(6u * (u32)sizeof(Vertex));
    }
    if (!g_oceanFillVbo) return;
    if (!g_whiteTex.ok) return;
    // Horizontal forward (the flight camera never looks straight down).
    float fx = cam.target.x - cam.pos.x, fz = cam.target.z - cam.pos.z;
    float fl = sqrtf(fx * fx + fz * fz);
    if (fl < 1e-4f) { fx = 1.0f; fz = 0.0f; fl = 1.0f; }
    fx /= fl; fz /= fl;

    // Vanishing line of the sea plane: project two sea-plane directions at
    // infinity, 55 degrees either side of forward, through view then proj.
    // The horizon is the line through those two NDC points.
    float px[2], py[2];
    static const float kYaw[2] = { -0.96f, 0.96f };
    for (int i = 0; i < 2; ++i) {
        const float cs = cosf(kYaw[i]), sn = sinf(kYaw[i]);
        const float dx = fx * cs - fz * sn, dz = fx * sn + fz * cs;
        const float vx = view->r[0].x * dx + view->r[0].z * dz;
        const float vy = view->r[1].x * dx + view->r[1].z * dz;
        const float vz = view->r[2].x * dx + view->r[2].z * dz;
        const float cx = proj->r[0].x * vx + proj->r[0].y * vy + proj->r[0].z * vz;
        const float cy = proj->r[1].x * vx + proj->r[1].y * vy + proj->r[1].z * vz;
        const float cw = proj->r[3].x * vx + proj->r[3].y * vy + proj->r[3].z * vz;
        if (cw < 1e-4f) return;
        px[i] = cx / cw;
        py[i] = cy / cw;
    }
    // citro3d's Mtx_PerspTilt rotates the matrix a quarter turn for the 3DS
    // screens: in clip space the display's UP axis is +x (px) and its RIGHT
    // axis is -y (py, see clip.y = -x_view * ...).  So the region below the
    // horizon is the px < line side: parameterise the horizon line by the
    // horizontal NDC py over [-3, 3] and drop the quad down to px = -3.
    const float dpy = py[1] - py[0];
    if (fabsf(dpy) < 1e-4f) return;
    const float yL = -3.0f, yR = 3.0f, xB = -3.0f;
    const float xL = px[0] + (px[1] - px[0]) * (yL - py[0]) / dpy;   // horizon at py = -3
    const float xR = px[0] + (px[1] - px[0]) * (yR - py[0]) / dpy;   // horizon at py = +3

    // v2.0rc: the quad is emitted as ordinary WORLD-space geometry at a fixed
    // view depth, drawn with the normal view matrix and the scene's own
    // projection (the v2.0 build swapped the projection uniform to identity
    // for this one draw, which produced no pixels on hardware).  For an NDC
    // corner (nx, ny) the view-space point (vx, vy, -d) satisfies
    //   a0*vx + b0*vy = nx*d + c0*d - e0
    //   a1*vx + b1*vy = ny*d + c1*d - e1
    // with a,b,c,e the x,y,z,w of the first two projection rows (c1/e1 carry
    // the stereo eye shift, so both eyes line up).  The view matrix's rows
    // are the camera's right/up/back axes in world space, so the world offset
    // from the eye is vx*row0 + vy*row1 + vz*row2 (vz = -d).  The lighting
    // normal is world up (0,1,0), the same normal the sea grid uses.
    const float a0 = proj->r[0].x, b0 = proj->r[0].y, c0 = proj->r[0].z, e0 = proj->r[0].w;
    const float a1 = proj->r[1].x, b1 = proj->r[1].y, c1 = proj->r[1].z, e1 = proj->r[1].w;
    const float det = a0 * b1 - a1 * b0;
    if (fabsf(det) < 1e-9f) return;
    const float d = 50.0f;   // view depth of the fill plane (near 1 .. far CAMERA_FAR)
    const float Xx = view->r[0].x, Xy = view->r[0].y, Xz = view->r[0].z;
    const float Yx = view->r[1].x, Yy = view->r[1].y, Yz = view->r[1].z;
    const float Zx = view->r[2].x, Zy = view->r[2].y, Zz = view->r[2].z;

    Vertex* vb = g_oceanFillVbo;
    const float qx[6] = { xL,  xB,  xR,   xR,  xB,  xB };
    const float qy[6] = { yL,  yL,  yR,   yR,  yL,  yR };
    for (int i = 0; i < 6; ++i) {
        const float rhs0 = qx[i] * d + c0 * d - e0;
        const float rhs1 = qy[i] * d + c1 * d - e1;
        const float vx = (rhs0 * b1 - rhs1 * b0) / det;
        const float vy = (a0 * rhs1 - a1 * rhs0) / det;
        Vertex* v = &vb[i];
        v->x = cam.pos.x + vx * Xx + vy * Yx - d * Zx;
        v->y = cam.pos.y + vx * Xy + vy * Yy - d * Zy;
        v->z = cam.pos.z + vx * Xz + vy * Yz - d * Zz;
        v->u = 0.0f; v->v = 0.0f;
        v->nx = 0.0f; v->ny = 1.0f; v->nz = 0.0f;
        vertexSetWhite(v);
    }
    GSPGPU_FlushDataCache(vb, 6u * (u32)sizeof(Vertex));

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), vb, sizeof(Vertex), 4, 0x3210);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, view);

    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

    float amb[4], dif[4], spe[4], emi[4];
    for (int c = 0; c < 3; ++c) {
        amb[c] = kWaterAmb[c] * kFarWaterMean[c];
        dif[c] = kWaterDif[c] * kFarWaterMean[c];
        spe[c] = kWaterSpe[c] * kFarWaterMean[c];
        emi[c] = kWaterEmi[c] * kFarWaterMean[c];
    }
    amb[3] = dif[3] = spe[3] = emi[3] = 1.0f;
    setMaterialUnmapped(th, amb, dif, spe, emi);

    C3D_TexBind(0, &g_whiteTex.tex);
    C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
}

struct SmokePuff {
    float x, y, z, vx, vy, vz, age, life, size, phase;
    float warm;   // exp(-age * 1.1), decayed once per frame (v1.1)
};
struct EmberSpark {
    float x, y, z, vx, vy, vz, age, life, size, phase;
    float flick;  // 0.82 + 0.18 * sin(age * 37 + phase), updated once per frame (v1.1)
};
struct VocQuad {
    int   first, count;
    float r, g, b, a;
};

static Tex      g_smokeTex;
static Vertex*  g_volcanoVbo = NULL;
static SmokePuff g_smoke[VOLCANO_SMOKE];
static EmberSpark g_ember[VOLCANO_EMBERS];
static u32      g_vocRng = 0x51a7c0deu;
static bool     g_vocReady = false;

// Deterministic 32-bit LCG in [0, 1): no libc rand(), same plume every run.
static float vocRand(void) {
    g_vocRng = g_vocRng * 1664525u + 1013904223u;
    return (float)((g_vocRng >> 8) & 0xFFFFFFu) / 16777216.0f;
}

static float vocSmooth(float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    return x * x * (3.0f - 2.0f * x);
}

// x^0.75, used instead of powf(x, 0.7) for the smoke growth and ember fade
// curves (v1.1).  Visually indistinguishable here and two sqrtf instructions
// instead of a libm powf call per particle per frame.
static inline float vocPow07(float x) {
    if (x <= 0.0f) return 0.0f;
    const float r = sqrtf(x);
    return r * sqrtf(r);
}

// Smoke puff mask: a soft white blob whose alpha falls to exactly zero at the
// quad border (so puffs never show a square edge), broken up by a little
// value noise so each puff reads as a wispy cloud rather than a disc.
static bool fxMakeSmokeTexture(Tex* out) {
    memset(out, 0, sizeof(*out));
    if (!C3D_TexInit(&out->tex, VOC_TEX_SIZE, VOC_TEX_SIZE, GPU_RGBA8)) return false;
    u8* dst = (u8*)out->tex.data;
    for (int y = 0; y < VOC_TEX_SIZE; ++y) {
        const float v = ((float)y + 0.5f) / (float)VOC_TEX_SIZE;
        const float py = v * 2.0f - 1.0f;
        for (int x = 0; x < VOC_TEX_SIZE; ++x) {
            const float u = ((float)x + 0.5f) / (float)VOC_TEX_SIZE;
            const float px = u * 2.0f - 1.0f;
            const float r = sqrtf(px * px + py * py);
            float a = 0.0f;
            if (r < 1.0f) {
                float fall = (1.0f - r) / 0.62f;
                if (fall > 1.0f) fall = 1.0f;
                fall = fall * fall * (3.0f - 2.0f * fall);
                const float lumps = 0.62f + 0.38f * lavaFbm(u * 0.5f + 0.21f, v * 0.5f + 0.37f, 4, 2);
                a = fall * lumps;
                if (a > 1.0f) a = 1.0f;
            }
            fxPutTexel(dst, VOC_TEX_SIZE, x, y, 1.0f, 1.0f, 1.0f, a);
        }
    }
    GSPGPU_FlushDataCache(dst, (u32)VOC_TEX_SIZE * (u32)VOC_TEX_SIZE * 4u);
    C3D_TexSetWrap(&out->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
    out->ok = true;
    return true;
}

// Random point on the lava lake: a random crater floor triangle with random
// barycentric weights (falls back to the crater centre before buildLava).
static void vocSpawnPoint(float* ox, float* oz) {
    if (g_lavaTriCount > 0) {
        int ti = (int)(vocRand() * (float)g_lavaTriCount);
        if (ti >= g_lavaTriCount) ti = g_lavaTriCount - 1;
        float a = vocRand(), b = vocRand();
        if (a + b > 1.0f) { a = 1.0f - a; b = 1.0f - b; }
        const float* tr = &g_lavaTris[ti * 6];
        *ox = tr[0] + (tr[2] - tr[0]) * a + (tr[4] - tr[0]) * b;
        *oz = tr[1] + (tr[3] - tr[1]) * a + (tr[5] - tr[1]) * b;
    } else {
        *ox = LAVA_X; *oz = LAVA_Z;
    }
}

static void vocSmokeSpawn(SmokePuff* p) {
    vocSpawnPoint(&p->x, &p->z);
    p->y  = LAVA_Y + 0.15f * LAND_SCALE;
    p->vx = (0.22f + (vocRand() - 0.5f) * 0.16f) * LAND_SCALE;   // light wind towards +x
    p->vz = (0.08f + (vocRand() - 0.5f) * 0.16f) * LAND_SCALE;
    p->vy = (0.95f + 0.55f * vocRand()) * LAND_SCALE;
    p->age = 0.0f;
    p->life = 5.0f + 2.5f * vocRand();
    // Size until the first vocSmokeStep (which recomputes it from age/life).
    p->size = (0.30f + 0.12f * vocRand()) * LAND_SCALE;
    p->phase = vocRand() * VOC_TAU;
    p->warm = 1.0f;
}

static void vocSmokeStep(SmokePuff* p, float dt, float warmDecay) {
    p->age += dt;
    p->warm *= warmDecay;
    // Buoyant rise towards a terminal speed, then a gentle wind drift with a
    // slow sideways wobble; the puff grows as it rises and cools.
    p->vy += (1.85f * LAND_SCALE - p->vy) * 0.35f * dt;
    p->vx += ((0.30f + 0.14f * sinf(p->age * 0.8f + p->phase)) * LAND_SCALE - p->vx) * 0.40f * dt;
    p->vz += ((0.12f + 0.14f * cosf(p->age * 0.7f + p->phase)) * LAND_SCALE - p->vz) * 0.40f * dt;
    p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
    float t = p->age / p->life;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    p->size = (0.30f + 1.35f * vocPow07(t)) * LAND_SCALE;
}

static void vocEmberSpawn(EmberSpark* e) {
    vocSpawnPoint(&e->x, &e->z);
    e->y  = LAVA_Y + 0.05f * LAND_SCALE;
    e->vx = (0.15f + (vocRand() - 0.5f) * 0.45f) * LAND_SCALE;
    e->vz = (0.05f + (vocRand() - 0.5f) * 0.45f) * LAND_SCALE;
    e->vy = (2.4f + 2.4f * vocRand()) * LAND_SCALE;
    e->age = 0.0f;
    e->life = 1.1f + 1.3f * vocRand();
    e->size = (0.07f + 0.09f * vocRand()) * LAND_SCALE;
    e->phase = vocRand() * VOC_TAU;
    e->flick = 0.82f + 0.18f * sinf(e->phase);
}

static void vocEmberStep(EmberSpark* e, float dt) {
    e->age += dt;
    // Thrown up fast, slowed by drag and gravity; carried a little by the wind.
    e->vy += (-0.9f * LAND_SCALE - e->vy * 0.55f) * dt;
    e->vx += (0.20f * LAND_SCALE - e->vx) * 0.5f * dt;
    e->vz += (0.08f * LAND_SCALE - e->vz) * 0.5f * dt;
    e->x += e->vx * dt; e->y += e->vy * dt; e->z += e->vz * dt;
    // v1.1: the flicker depends only on age/phase, so compute it once here
    // (shared by both stereo eyes) instead of once per eye in drawVolcanoFx.
    e->flick = 0.82f + 0.18f * sinf(e->age * 37.0f + e->phase);
}

// Builds the smoke mask and the shared quad buffer, spawns the pools and
// prewarms them by advancing every particle to a staggered start age so the
// plume is already full on the first frame.  Called by sceneInit after
// buildLava and buildFx; failure only means no smoke.
static bool volcanoFxInit(void) {
    memset(&g_smokeTex, 0, sizeof(g_smokeTex));
    if (!fxMakeSmokeTexture(&g_smokeTex)) return false;
    if (!g_volcanoVbo)
        g_volcanoVbo = (Vertex*)linearAlloc((u32)(VOC_SMOKE_VERTS + VOC_EMBER_VERTS) * (u32)sizeof(Vertex));
    if (!g_volcanoVbo) return false;
    g_vocRng = 0x51a7c0deu;
    for (int i = 0; i < VOLCANO_SMOKE; ++i) {
        vocSmokeSpawn(&g_smoke[i]);
        float warm = g_smoke[i].life * vocRand();
        while (warm > 0.0f) {
            const float step = (warm > 0.05f) ? 0.05f : warm;
            vocSmokeStep(&g_smoke[i], step, expf(-1.1f * step));
            warm -= step;
        }
    }
    for (int i = 0; i < VOLCANO_EMBERS; ++i) {
        vocEmberSpawn(&g_ember[i]);
        float warm = g_ember[i].life * vocRand();
        while (warm > 0.0f) {
            const float step = (warm > 0.03f) ? 0.03f : warm;
            vocEmberStep(&g_ember[i], step);
            warm -= step;
        }
    }
    g_vocReady = true;
    return true;
}

// Advances the plume by one frame: every particle moves, and the ones whose
// life has run out are respawned at the lava.
static void volcanoFxUpdate(float dt) {
    if (!g_vocReady || dt <= 0.0f) return;
    if (dt > 0.05f) dt = 0.05f;
    // One expf per frame for every puff's warm-glow decay (v1.1) instead of
    // one expf per puff per stereo eye inside drawVolcanoFx.
    const float warmDecay = expf(-1.1f * dt);
    for (int i = 0; i < VOLCANO_SMOKE; ++i) {
        vocSmokeStep(&g_smoke[i], dt, warmDecay);
        if (g_smoke[i].age >= g_smoke[i].life) vocSmokeSpawn(&g_smoke[i]);
    }
    for (int i = 0; i < VOLCANO_EMBERS; ++i) {
        vocEmberStep(&g_ember[i], dt);
        if (g_ember[i].age >= g_ember[i].life) vocEmberSpawn(&g_ember[i]);
    }
}

// Draws the smoke puffs and embers: depth-tested against the scene (so the
// crater rim hides them until they rise out of the top of the volcano) but
// without depth writes, after the characters and flight effects.  Smoke is
// alpha-blended back to front, embers are additive.
static void drawVolcanoFx(const C3D_Mtx* view, const Camera& cam) {
    if (!g_vocReady || !g_volcanoVbo || !g_smokeTex.ok) return;
    float fx = cam.target.x - cam.pos.x, fy = cam.target.y - cam.pos.y, fz = cam.target.z - cam.pos.z;
    const float fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl < 1e-6f) return;
    fx /= fl; fy /= fl; fz /= fl;
    // Cylindrical billboards: quads stand upright (world up) and face the
    // camera horizontally, so the plume never spins as the camera orbits.
    const float rl = sqrtf(fz * fz + fx * fx);
    const float rx = (rl > 1e-6f) ? fz / rl : 1.0f;
    const float rz = (rl > 1e-6f) ? -fx / rl : 0.0f;

    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, view);

    // --- smoke: sort back to front by squared distance to the camera -------
    int order[VOLCANO_SMOKE];
    float dist[VOLCANO_SMOKE];
    int quadCount = 0;
    for (int i = 0; i < VOLCANO_SMOKE; ++i) {
        const SmokePuff* p = &g_smoke[i];
        const float dx = p->x - cam.pos.x, dy = p->y - cam.pos.y, dz = p->z - cam.pos.z;
        dist[i] = dx * dx + dy * dy + dz * dz;
        order[i] = i;
    }
    for (int i = 1; i < VOLCANO_SMOKE; ++i) {
        const int key = order[i];
        int j = i - 1;
        while (j >= 0 && dist[order[j]] < dist[key]) { order[j + 1] = order[j]; --j; }
        order[j + 1] = key;
    }
    VocQuad quads[VOLCANO_SMOKE];
    int n = 0;
    Vertex* vb = g_volcanoVbo;
    for (int k = 0; k < VOLCANO_SMOKE; ++k) {
        const SmokePuff* p = &g_smoke[order[k]];
        const float t = p->age / p->life;
        const float a = 0.40f * vocSmooth(t / 0.12f) * vocSmooth((1.0f - t) / 0.45f);
        if (a < 0.004f) continue;
        // Warm glow from the lava while the puff is young, cooling to grey;
        // a little brighter as it thins out high above the crater.
        const float warm = p->warm;
        const float g0 = 0.24f + 0.26f * warm + 0.10f * t;
        quads[quadCount].first = n;
        quads[quadCount].count = 6;
        quads[quadCount].r = g0 + 0.52f * warm;
        quads[quadCount].g = g0 + 0.20f * warm;
        quads[quadCount].b = g0 - 0.02f + 0.03f * warm;
        quads[quadCount].a = a;
        ++quadCount;
        fxEmitQuad(vb, &n, p->x, p->y, p->z, rx, 0.0f, rz, 0.0f, 1.0f, 0.0f,
                   p->size, p->size * 0.92f, 0.0f, 1.0f, 0.0f, 1.0f);
    }
    int used = n;
    if (quadCount > 0) {
        GSPGPU_FlushDataCache(vb, (u32)used * (u32)sizeof(Vertex));
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                       GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
        BufInfo_Init(C3D_GetBufInfo());
        BufInfo_Add(C3D_GetBufInfo(), vb, sizeof(Vertex), 4, 0x3210);
        C3D_TexBind(0, &g_smokeTex.tex);
        for (int q = 0; q < quadCount; ++q) {
            fxSetColor(quads[q].r, quads[q].g, quads[q].b, quads[q].a);
            C3D_DrawArrays(GPU_TRIANGLES, quads[q].first, quads[q].count);
        }
    }

    // --- embers: small additive sparks -------------------------------------
    int eN = 0;
    VocQuad eq[VOLCANO_EMBERS];
    int eqCount = 0;
    for (int i = 0; i < VOLCANO_EMBERS; ++i) {
        const EmberSpark* e = &g_ember[i];
        const float t = e->age / e->life;
        float fade = 1.0f - t;
        if (fade < 0.0f) fade = 0.0f;
        // Cooling from bright yellow to deep red, with a slight flicker
        // (vocEmberStep updated e->flick for this frame).
        const float flick = e->flick;
        const float hot = fade * fade;
        const float a = 0.95f * vocPow07(fade) * flick;
        if (a < 0.01f) continue;
        const float size = e->size * (0.45f + 0.55f * fade);
        eq[eqCount].first = eN;
        eq[eqCount].count = 6;
        eq[eqCount].r = 1.0f;
        eq[eqCount].g = 0.30f + 0.60f * hot;
        eq[eqCount].b = 0.06f + 0.42f * hot * hot;
        eq[eqCount].a = a;
        ++eqCount;
        fxEmitQuad(vb + VOC_SMOKE_VERTS, &eN, e->x, e->y, e->z, rx, 0.0f, rz, 0.0f, 1.0f, 0.0f,
                   size, size, 0.0f, 1.0f, 0.0f, 1.0f);
    }
    if (eqCount > 0) {
        Vertex* eb = vb + VOC_SMOKE_VERTS;
        GSPGPU_FlushDataCache(eb, (u32)eN * (u32)sizeof(Vertex));
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_ONE, GPU_ONE);
        BufInfo_Init(C3D_GetBufInfo());
        BufInfo_Add(C3D_GetBufInfo(), eb, sizeof(Vertex), 4, 0x3210);
        C3D_TexBind(0, &g_fxSparkTex.tex);
        for (int q = 0; q < eqCount; ++q) {
            fxSetColor(eq[q].r, eq[q].g, eq[q].b, eq[q].a);
            C3D_DrawArrays(GPU_TRIANGLES, eq[q].first, eq[q].count);
        }
    }
    (void)used;
}

// ---------------------------------------------------------------------------
// Skinned characters (Latios/Latias + rider) and animation playback
// ---------------------------------------------------------------------------
struct Character {
    Model   model;     // VBO rewritten on the CPU every frame while animating
    Skin    skin;
    AnimSet anim;
    float*  local;     // boneCount * 16 scratch
    float*  world;     // vertexCount * 3 scratch (model space after centring/scaling)
    float*  blendFrom; // vertexCount * 3: displayed pose frozen when a clip changes
    // v1.1: only source vertices referenced by a VBO corner need skinning
    // (the rider's hidden Go-Goggles leave ~27% of the trainer OBJ vertices
    // unused), so skinDeformEx walks this compact list instead of all of them.
    u16*    usedVerts; // usedCount source vertex indices
    int     usedCount;
    // v1.1: skin bone -> AnimBone index of clipBoneFor, rebuilt only when the
    // clip changes, so skinning no longer runs animFindBone (strcmp scan) for
    // every bone on every pose.
    s16*    clipBone;  // boneCount entries
    const AnimClip* clipBoneFor;
    bool    clipBoneValid;
    // v1.3: rest-pose creased normals per source vertex (model space, copied
    // from the VBO normals loadObjModel built) and the skinned normals of the
    // current pose (vertexCount * 3 each).  Posing transforms restNrm with
    // the same skin matrices as the positions instead of rebuilding normals.
    float*  restNrm;
    float*  worldNrm;
    float   centre[3]; // raw-space centre subtracted for the VBO
    float   scale;     // raw BCH units -> world units
    float   seatY;     // riders: fixed seat height (see kCharDefs), 0 = Pokemon
    bool    ok;
};

// Character slots: index into g_ch, g_anim, the g_tex* arrays and kCharDefs.
// The first two are the rideable Pokemon, the last two the trainers, matching
// PokemonChoice and PlayerChoice (see selectedPokemonChar/selectedPlayerChar).
enum { CH_LATIOS = 0, CH_LATIAS = 1, CH_MAY = 2, CH_BRENDAN = 3, CH_COUNT = 4 };

// The loaded characters (OBJ + skin + animation, one per slot) and their
// texture arrays (pointed to by kCharDefs); filled once by sceneInit.
static Character g_ch[CH_COUNT];
static Tex g_texLatios[2], g_texLatias[2], g_texMay[5], g_texBrendan[5];

struct CharDef {
    const char* obj;
    const char* skin;
    const char* anim;
    int         texCount;
    u32         overlayMask;  // alpha-tested material slots (rider body)
    Tex*        tex;
    const char* const* texFiles;
    float       scale;        // BCH units -> world units
    float       seatY;         // riders: fixed seat height on the Pokemon (model space), 0 = Pokemon
    u32         skipSlotMask;  // material slots left out of the VBO (rider Go-Goggles)
};

// Every character (Pokemon and rider) uses the same raw-units-to-world scale:
// the rider is not shrunk or moved sideways.  Both models are centred on
// their own bounding box (loadObjModel centerY), so at CHAR_SCALE 0.034 the
// Pokemon (raw y -13.1..12.0) spans -0.43..+0.43 world units and the trainer
// (raw y 0..33.5, i.e. may 33.53 / brendan 32.99) spans about -0.57..+0.57:
// the Pokemon is 0.85 world units tall and the rider 1.14 (Brendan 1.12).
// Seated on the Pokemon's back the pair reaches about 1.6 units, 30% of the
// tallest buildings (~5.4 units) instead of the ~2.1 units (40%, 0.045
// scale) that looked oversized next to the island in v11 playtests.
// All seat heights below are raw BCH units multiplied by CHAR_SCALE, so the
// rider, the Pokemon and the seat keep their relative proportions at any
// scale.  The rider is placed straight above the Pokemon's centre at its
// fixed seat point (0, seatY, 0) in Pokemon model space (see kCharDefs and
// riderSeatHeight): no X/Z offset and no clip-dependent height.  The model's
// bounding-box top (its horn tips) is not used for seating.
#define CHAR_SCALE      0.034f

// Fixed seat point (0, seatY, 0) in Pokemon model space for each rider.  The
// rider is rigidly attached there for EVERY animation: the seat never depends
// on the current clip or frame, so the rider cannot bob, jump or hover when
// the clip changes (wait, flip, speed-up, climb, dive, turn, brake).
// The two values were measured on the posed Latios mesh: the rider's lowest
// posed vertex (the sole) sits on the rear back, pressed about
// RIDER_SEAT_SINK (1.111 raw units) in, averaged over 11 phases of each
// clip.  Because the seat is fixed, the sole then follows the animated back
// surface under it instead of the seat following the back: the host test
// measures the sole 0.3..2.1 raw units (0.01..0.07 world) inside the back in
// wait, flip, speed-up and the turns (deepest -2.12 raw: May's left turn and
// Brendan's flip), about 0.3..1.2 raw in the dive clip, up to ~3.3 raw
// (0.11 world) deep in the climb clip (pmup01, where the back under the
// rider rises: May -3.29, Brendan -2.51 raw) and at most +1.03 raw
// (+0.035 world) above it in Brendan's right turn (his back dips there).
// For comparison, the per-clip seat values the constants replace ranged
// from 15.6 raw (Brendan turnR) to 20.4 raw (May climb).
// seatY is the rider's centre above the Pokemon's centre, a little over half
// the rider's 33.3-raw-unit height.
#define RIDER_SEAT_Y_MAY     (18.222f * CHAR_SCALE)   // 0.620 world
#define RIDER_SEAT_Y_BRENDAN (17.778f * CHAR_SCALE)   // 0.604 world

static const char* const kTexLatios[2]  = { "gfx/latios_body.png", "gfx/latios_head.png" };
static const char* const kTexLatias[2]  = { "gfx/latias_body.png", "gfx/latias_head.png" };
// The character OBJs reference mat0..mat4 (may.mtl / brendan.mtl map mat4 to
// *_sw_parts.png as well), so the texture table needs five entries; without
// the fifth slot mat4 fell back to the plain white texture.
static const char* const kTexMay[5]     = { "gfx/may_body.png", "gfx/may_face.png", "gfx/may_head.png",
                                            "gfx/may_sw_parts.png", "gfx/may_sw_parts.png" };
static const char* const kTexBrendan[5] = { "gfx/brendan_body.png", "gfx/brendan_face.png", "gfx/brendan_head.png",
                                            "gfx/brendan_sw_parts.png", "gfx/brendan_sw_parts.png" };
static const CharDef kCharDefs[CH_COUNT] = {
    { "models/latios.obj",  "models/latios.skin",  "skytrip/anim/latios.json",  2, 0u,        g_texLatios,  kTexLatios,  CHAR_SCALE, 0.0f,                0u },
    { "models/latias.obj",  "models/latias.skin",  "skytrip/anim/latias.json",  2, 0u,        g_texLatias,  kTexLatias,  CHAR_SCALE, 0.0f,                0u },
    // mat3 of the rider models is the Go-Goggles (the scuba-like mask over the
    // eyes and the strap around the head in the ORAS Soaring models); it is
    // left out so the riders' faces show.  Set the last field to 0u to bring
    // the goggles back.  mat4 (shoes) is kept.
    { "models/may.obj",     "models/may.skin",     "skytrip/anim/may.json",     5, 1u << 0,   g_texMay,     kTexMay,     CHAR_SCALE, RIDER_SEAT_Y_MAY,    1u << 3 },
    { "models/brendan.obj", "models/brendan.skin", "skytrip/anim/brendan.json", 5, 1u << 0,   g_texBrendan, kTexBrendan, CHAR_SCALE, RIDER_SEAT_Y_BRENDAN, 1u << 3 },
};

struct AnimState {
    int   clip;    // current clip index (-1 = none)
    float frame;   // current frame
    bool  hold;    // a non-looping clip has reached its last frame
    // Pose currently stored in the character's VBO.  Once a clip crossfade
    // has finished, the clips are authored at 30 fps, so the frame is
    // quantised before it is re-skinned.
    bool             posed;
    const AnimClip*  posedClip;
    int              posedFrame;
    float            blendLeft;   // seconds of clip crossfade remaining (0 = none)
};

// Frame timing shown on the bottom screen while flying.
struct PerfStats {
    float fps;
    float cpuMs;    // whole CPU window before C3D_FrameBegin
    float waitMs;
    float drawMs;
    // v17 CPU breakdown: logic (input, game state, sound/music start),
    // pose (animation sampling, skinning, VBO write + cache flush) and hud
    // (bottom-screen text), and inside the pose window the animation
    // sampling + skinning of positions and normals (skin, v1.3; was the
    // per-pose normal rebuild, `nrm`, up to v1.2), the VBO write and the GSP
    // cache flush.
    float logicMs, poseMs, hudMs;
    float skinMs, vboMs, flushMs;
};
#define PERF_TICKS_PER_MS (268111856.0f / 1000.0f)   // svcGetSystemTick rate
static PerfStats g_perf;

static inline float ticksToMs(u64 ticks) {
    return (float)ticks / PERF_TICKS_PER_MS;
}

// Per-frame tick totals for the Perf breakdown: skin (animation sampling and
// skinning of positions + normals in characterEvaluate), vbo (the VBO write)
// and flush (the GSP cache flush), reset at the top of every main-loop frame.
static u64 g_profSkinTicks, g_profVboTicks, g_profFlushTicks;

static AnimState g_anim[CH_COUNT];
static float g_attPitch = 0.0f;   // climb/dive attitude, positive = nose up

// Loads one character: its PNG textures, its OBJ mesh (keeping the raw vertex
// positions for skinning), its SKN1 skin sidecar and its optional animation
// JSON.  The skeleton's inverse-bind matrices and the animation tracks are in
// raw BCH units, so the raw OBJ positions - not the scaled VBO - are handed
// to skinLoad.  Copies the fixed seat height (0 for the Pokemon) into the
// Character.  Returns true when the model, skin and scratch buffers are ready.
static bool loadCharacter(Character* c, const CharDef* d) {
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < d->texCount; ++i) loadPngTexture(&d->tex[i], d->texFiles[i]);

    float* pos = NULL;
    int nv = 0;
    u16* src = NULL;
    c->scale = d->scale;
    c->seatY = d->seatY;
    // pos is the raw OBJ vertex list: skinLoad/skinDeformEx work in raw BCH
    // units, and skinDeformEx converts the skinned result to model space
    // with (p - centre) * scale on the fly.
    if (!loadObjModel(&c->model, d->obj, d->texCount, d->overlayMask, d->scale, true,
                      d->tex, &pos, &nv, &src, c->centre, 0u, d->skipSlotMask)) {
        free(pos);
        return false;
    }
    c->model.srcIndex = src;

    size_t len = 0;
    u8* buf = (u8*)loadAsset(d->skin, false, &len);
    if (!buf || !skinLoad(&c->skin, buf, len, pos, nv)) {
        free(buf);
        free(pos);
        return false;
    }
    free(buf);
    free(pos);

    c->local = (float*)malloc((size_t)c->skin.boneCount * 16 * sizeof(float));
    c->world = (float*)malloc((size_t)c->skin.vertexCount * 3 * sizeof(float));
    c->worldNrm = (float*)malloc((size_t)c->skin.vertexCount * 3 * sizeof(float));
    c->restNrm = (float*)calloc((size_t)c->skin.vertexCount * 3, sizeof(float));
    c->blendFrom = (float*)malloc((size_t)c->skin.vertexCount * 3 * sizeof(float));
    c->clipBone = (s16*)malloc((size_t)c->skin.boneCount * sizeof(s16));
    // Compact list of the source vertices some kept VBO corner references.
    c->usedVerts = (u16*)malloc((size_t)c->skin.vertexCount * sizeof(u16));
    u8* seen = (u8*)calloc((size_t)c->skin.vertexCount, 1);
    if (c->usedVerts && seen) {
        c->usedCount = 0;
        for (int i = 0; i < c->model.vboVerts; ++i) {
            const int s = (int)c->model.srcIndex[i];
            if (s >= 0 && s < (int)c->skin.vertexCount && !seen[s]) {
                seen[s] = 1;
                c->usedVerts[c->usedCount++] = (u16)s;
            }
        }
    }
    free(seen);
    // v1.3: the rest-pose creased normals loadObjModel computed for the VBO
    // (every copy of a shared source vertex carries the same normal) become
    // the per-source-vertex normals that skinDeformEx deforms with the
    // positions on every pose.
    if (c->restNrm) {
        for (int i = 0; i < c->model.vboVerts; ++i) {
            const int s = (int)c->model.srcIndex[i];
            if (s < 0 || s >= (int)c->skin.vertexCount) continue;
            const Vertex* v = &c->model.vbo[i];
            c->restNrm[s * 3 + 0] = v->nx;
            c->restNrm[s * 3 + 1] = v->ny;
            c->restNrm[s * 3 + 2] = v->nz;
        }
        // Source vertices no VBO corner references are never skinned, but an
        // up normal keeps the buffer free of zero vectors.
        for (u32 s = 0; s < c->skin.vertexCount; ++s) {
            float* nr = c->restNrm + (size_t)s * 3;
            if (nr[0] == 0.0f && nr[1] == 0.0f && nr[2] == 0.0f) nr[1] = 1.0f;
        }
    }
    // The animation JSON is optional: without it the model stays in rest pose.
    const char* text = (const char*)loadAsset(d->anim, false, &len);
    if (text) {
        animParseSet(text, (int)len, &c->anim);
        free((void*)text);
    }
    c->ok = c->local && c->world && c->worldNrm && c->restNrm && c->blendFrom &&
            c->clipBone && c->usedVerts && c->usedCount > 0;
    return c->ok;
}

// Evaluates `clip` at `frame` and deforms the mesh on the CPU into c->world
// (positions) and c->worldNrm (normals), model space, per used source vertex.
// Nothing is written to the VBO yet.
// v1.1: the centre/scale conversion to model space is fused into the skinning
// pass (no raw deformed buffer), the clip-bone map is cached per clip, and
// only the vertices that some kept VBO corner references are skinned.
// v1.3: normals are skinned alongside the positions, and the whole call is
// timed for the Perf line's `skin` figure.
static bool characterEvaluate(Character* c, const AnimClip* clip, float frame) {
    if (!c->ok) return false;
    const u64 t0 = (u64)svcGetSystemTick();
    if (clip && (!c->clipBoneValid || c->clipBoneFor != clip)) {
        for (u32 i = 0; i < c->skin.boneCount; ++i) {
            const AnimBone* ab = animFindBone(clip, c->skin.bones[i].name);
            c->clipBone[i] = ab ? (s16)(ab - clip->bones) : (s16)-1;
        }
        c->clipBoneFor = clip;
        c->clipBoneValid = true;
    }
    skinPoseLocalMapped(&c->skin, clip, frame, c->local, clip ? c->clipBone : NULL);
    skinDeformEx(&c->skin, c->local, c->world, c->scale, c->centre,
                 c->usedVerts, c->usedCount, c->restNrm, c->worldNrm);
    g_profSkinTicks += (u64)svcGetSystemTick() - t0;
    return true;
}

// Writes c->world / c->worldNrm into the VBO, optionally blending the
// positions from a frozen `from` pose (alpha 0 = from, 1 = c->world; the
// normals are always the skinned normals of the incoming pose, as before
// v1.3 when the normals were rebuilt from the blended positions), and flushes
// the vertex buffer for the GPU.
static void characterWritePose(Character* c, const float* from, float alpha) {
    Model* m = &c->model;
    const float* wp = c->world;
    const float* wn = c->worldNrm;
    // v17: the steps below are timed separately for the Perf breakdown on the
    // bottom screen (vbo / flush); the ticks only feed that line.  v1.3: the
    // per-pose creased-normal rebuild is gone (normals are skinned), so this
    // pass writes positions and normals together.
    u64 t0 = (u64)svcGetSystemTick();
    if (from) {
        for (int i = 0; i < m->vboVerts; ++i) {
            const int s = m->srcIndex[i];
            const float* ps = wp + s * 3;
            const float* fp = from + s * 3;
            const float* ns = wn + s * 3;
            Vertex* out = &m->vbo[i];
            out->x = fp[0] + (ps[0] - fp[0]) * alpha;
            out->y = fp[1] + (ps[1] - fp[1]) * alpha;
            out->z = fp[2] + (ps[2] - fp[2]) * alpha;
            out->nx = ns[0]; out->ny = ns[1]; out->nz = ns[2];
        }
    } else {
        for (int i = 0; i < m->vboVerts; ++i) {
            const int s = m->srcIndex[i];
            const float* ps = wp + s * 3;
            const float* ns = wn + s * 3;
            Vertex* out = &m->vbo[i];
            out->x = ps[0]; out->y = ps[1]; out->z = ps[2];
            out->nx = ns[0]; out->ny = ns[1]; out->nz = ns[2];
        }
    }
    u64 t1 = (u64)svcGetSystemTick();
    GSPGPU_FlushDataCache(m->vbo, (u32)m->vboVerts * sizeof(Vertex));
    u64 t2 = (u64)svcGetSystemTick();
    g_profVboTicks   += t1 - t0;
    g_profFlushTicks += t2 - t1;
}

// Evaluates `clip` at `frame`, deforms the mesh on the CPU and rewrites the
// VBO positions and smooth normals (no crossfade; used for the rest pose and
// host checks).
static bool characterPose(Character* c, const AnimClip* clip, float frame) {
    if (!characterEvaluate(c, clip, frame)) return false;
    characterWritePose(c, NULL, 0.0f);
    return true;
}

// Advances the current clip by `dt` seconds.  `action` is a clip name suffix
// such as "pmup01"; non-looping clips stop on their last frame.  Most clips
// play at the authored 30 fps; one-shot maneuver clips pass fitDuration > 0
// and are paced so the clip ends together with the maneuver (pmflip01 over
// the 3 s loop, speedup01 over the 1 s boost).
static const AnimClip* animAdvance(Character* c, AnimState* st, const char* action, float dt, float fitDuration) {
    if (!c->ok || !c->anim.ok) return NULL;
    int want = animFindClip(&c->anim, action);
    if (want != st->clip) {
        st->clip = want;
        st->frame = 0.0f;
        st->hold = false;
    }
    if (st->clip < 0) return NULL;
    const AnimClip* clip = &c->anim.clips[st->clip];
    if (!st->hold) {
        float fps = 30.0f;
        if (fitDuration > 0.0f && clip->frameSize > 0.0f) fps = clip->frameSize / fitDuration;
        st->frame += fps * dt;
        if (st->frame >= clip->frameSize) {
            if (clip->loop && clip->frameSize > 0.0f) st->frame = fmodf(st->frame, clip->frameSize);
            else { st->frame = clip->frameSize; st->hold = true; }
        }
    }
    return clip;
}

// Clip crossfade length in seconds.  On a clip change the displayed VBO pose
// is frozen into Character::blendFrom and the incoming clip (sampled at its
// continuous frame) is blended in with a smoothstep curve over this time, so
// wait -> turn -> climb -> flip switches ease instead of popping.
#define ANIM_BLEND_TIME 0.18f

// Freezes the currently displayed VBO positions into Character::blendFrom
// (per source vertex), the "from" pose of a clip crossfade.
static void animSnapshotPose(Character* c) {
    const Model* m = &c->model;
    for (int i = 0; i < m->vboVerts; ++i) {
        const int s = m->srcIndex[i];
        const Vertex* v = &m->vbo[i];
        c->blendFrom[s * 3 + 0] = v->x;
        c->blendFrom[s * 3 + 1] = v->y;
        c->blendFrom[s * 3 + 2] = v->z;
    }
}

// Poses the character when needed.  A clip change starts a smoothstep
// crossfade from the displayed pose (re-skinned every display frame at the
// incoming clip's continuous frame while the fade lasts).  Once no fade is
// active the pose is only re-skinned when the displayed 30 fps animation
// frame or the clip changed since the last pose: skinning the rider and
// Pokemon rewrites thousands of VBO vertices, and at 60 fps two display
// frames show the same animation frame, so reusing the previous pose halves
// that CPU work without changing what is on screen (the clips are authored
// at 30 fps).  Returns true when the mesh was re-posed.
static bool animPoseIfChanged(Character* c, const AnimClip* clip, AnimState* st, float dt) {
    if (!c->ok) return false;
    const bool clipChanged = !st->posed || st->posedClip != clip;
    if (clipChanged) {
        if (st->posed) {
            animSnapshotPose(c);
            st->blendLeft = ANIM_BLEND_TIME;
        } else {
            st->blendLeft = 0.0f;   // first pose ever: nothing to blend from
        }
    }

    const int f = (st->frame > 0.0f) ? (int)st->frame : 0;   // floor: frames never run backwards
    const float left = st->blendLeft;
    if (left > 0.0f) {
        float alpha = 1.0f - left / ANIM_BLEND_TIME;
        if (alpha < 0.0f) alpha = 0.0f;
        else if (alpha > 1.0f) alpha = 1.0f;
        alpha = alpha * alpha * (3.0f - 2.0f * alpha);   // smoothstep ease
        float nextLeft = left - (dt > 0.0f ? dt : 0.0f);
        const bool finish = nextLeft <= 0.0f;
        if (finish) alpha = 1.0f;
        // Continuous incoming frame during the fade; the final blend frame
        // lands on the quantised 30 fps frame so the cached steady-state pose
        // starts from exactly what is displayed.
        characterEvaluate(c, clip, finish ? (float)f : st->frame);
        characterWritePose(c, c->blendFrom, alpha);
        st->blendLeft = finish ? 0.0f : nextLeft;
        st->posed = true;
        st->posedClip = clip;
        st->posedFrame = f;
        return true;
    }

    if (st->posed && st->posedClip == clip && st->posedFrame == f) return false;
    characterPose(c, clip, (float)f);
    st->posed = true;
    st->posedClip = clip;
    st->posedFrame = f;
    return true;
}

// Picks the animation clip for this frame.  The loop and boost clips follow
// the maneuver timers (not the buttons), so a tap plays exactly one flip or
// one speed-up and the clip changes back when the maneuver ends.  steer > 0
// turns right (Circle Pad right), steer < 0 turns left.
static const char* chooseAction(const Game* g, u32 kHeld, float steer, bool flying) {
    if (!flying) return "pmwait01";
    if (g->flight.loopTimer > 0.0f) return "pmflip01";
    if (g->flight.boosting) return "speedup01";
    if (kHeld & KEY_X) return "pmup01";
    if (kHeld & KEY_Y) return "pmdown01";
    if (steer > 0.3f) return "pmturnR01";
    if (steer < -0.3f) return "pmturnL01";
    return "pmwait01";
}

// Maps the menu selection in Game to the character slot drawn for it.
static int selectedPokemonChar(const Game* g) {
    return g->pokemonSel == POKEMON_LATIAS ? CH_LATIAS : CH_LATIOS;
}
static int selectedPlayerChar(const Game* g) {
    return g->playerSel == PLAYER_MAY ? CH_MAY : CH_BRENDAN;
}

// Draws one pass of a posed character at world position (px,py,pz), rotated
// by yaw about Y, then nose-up pitch, then roll, with the theme's lighting.
// pass 0 draws the opaque material groups with depth writes; pass 1 draws the
// alpha-tested "overlay" groups (the rider body, see CharDef::overlayMask)
// blended over the scene.  `pitchUp` is positive for nose-up (climbing, or
// the first half of a loop): the models face +Z, and Mtx_RotateX(+) turns +Z
// toward -Y, so the model rotation is -pitchUp.
static void drawCharacter(Character* c, const C3D_Mtx* view, float px, float py, float pz,
                          float yaw, float pitchUp, float roll, const Theme* th, int pass) {
    if (!c->ok || !c->model.ok) return;
    C3D_Mtx mv;
    Mtx_Copy(&mv, view);
    Mtx_Translate(&mv, px, py, pz, true);
    Mtx_RotateY(&mv, yaw, true);
    Mtx_RotateX(&mv, -pitchUp, true);
    Mtx_RotateZ(&mv, roll, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, &mv);

    if (pass == 0) {
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(true, GPU_GREATER, 96);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
    }
    setMaterial(th, th->amb, th->dif, th->spe, th->emi);

    BufInfo_Init(C3D_GetBufInfo());
    BufInfo_Add(C3D_GetBufInfo(), c->model.vbo, sizeof(Vertex), 4, 0x3210);
    for (int g = 0; g < c->model.groupCount; ++g) {
        const Group& grp = c->model.groups[g];
        if ((int)grp.overlay != pass) continue;
        if (grp.count <= 0) continue;
        Tex* t = (grp.tex >= 0 && grp.tex < c->model.texCount) ? &c->model.tex[grp.tex] : NULL;
        if (!t || !t->ok) t = &g_whiteTex;
        if (!t->ok) continue;
        C3D_TexBind(0, &t->tex);
        C3D_DrawArrays(GPU_TRIANGLES, grp.first, grp.count);
    }
}

// Height of the water group's flat sea sheet in the VBO: the most common
// vertex height of the group (the sheet is one flat grid, raw y = 80, so most
// of the group's vertices sit on it).  The loader recentres Y, so this is
// measured instead of hard-coded.  Returns 0 when the group is missing.
static float landSeaSheetY(const Model* m) {
    if (!m || !m->ok) return 0.0f;
    const Group* water = NULL;
    for (int g = 0; g < m->groupCount; ++g)
        if (!m->groups[g].overlay && m->groups[g].tex == 3) { water = &m->groups[g]; break; }
    if (!water || water->count <= 0) return 0.0f;
    // 1/512-unit bins over 16 units; static so the table stays off the stack.
    enum { SEA_BIN = 512, SEA_BINS = 16 * SEA_BIN };
    static u16 hist[SEA_BINS];
    memset(hist, 0, sizeof(hist));
    float mn = 1e9f;
    for (int i = water->first; i < water->first + water->count; ++i) {
        const float y = m->vbo[i].y;
        if (y < mn) mn = y;
    }
    for (int i = water->first; i < water->first + water->count; ++i) {
        const int b = (int)((m->vbo[i].y - mn) * (float)SEA_BIN + 0.5f);
        if (b >= 0 && b < SEA_BINS) ++hist[b];
    }
    int best = 0;
    for (int b = 1; b < SEA_BINS; ++b)
        if (hist[b] > hist[best]) best = b;
    return mn + ((float)best + 0.5f) / (float)SEA_BIN;
}

// True when the triangle is part of the sea sheet: its highest corner is at
// or below the top of the sheet band (see SEA_SHEET_ABOVE).  How far its
// other corners dip below the sheet does not matter (v1.4): a face that
// never rises above the sheet cannot be inland water.
static bool landFaceIsSeaSheet(const Vertex* t, float sheetY) {
    float mx = t[0].y;
    if (t[1].y > mx) mx = t[1].y;
    if (t[2].y > mx) mx = t[2].y;
    return mx <= sheetY + SEA_SHEET_ABOVE;
}

// v1.5: the dumped land OBJ has 40 terrain (mat0) cliff-panel triangles on
// the south-west coast whose UVs are normalised to the whole atlas (u and v
// span 0..1 across each small panel), so every panel showed the entire
// ground.png squashed into a few pixels: the rainbow smear along the cliff
// edge.  The rest of the coast (666 low steep terrain faces) maps the rock
// strata band of the atlas (ground.png rows ~140..196, v 0.617..0.727) with
// v = 0.6147 + 0.0482*y and u advancing 0.0442 per (pre-scale) world unit
// along the wall.  Those 40 faces are found by their full-atlas UV span
// (>= 0.5 in u or v; no other terrain face comes close) and remapped in
// place onto that same band and tiling, in the land's own pre-scale world
// units, so they match the cliffs around them.  The OBJ on disk is never
// modified.  Returns the number of remapped faces.
static int landFixCliffUVs(Model* m) {
    if (!m || !m->ok || !m->vbo) return 0;
    const Group* terr = NULL;
    for (int g = 0; g < m->groupCount; ++g)
        if (m->groups[g].tex == 0 && !m->groups[g].overlay) { terr = &m->groups[g]; break; }
    if (!terr || terr->count < 3) return 0;
    const int first = terr->first, end = terr->first + terr->count;
    double sx = 0, sz = 0, sxx = 0, sxz = 0, szz = 0;
    int np = 0, found = 0;
    for (int i = first; i + 2 < end; i += 3) {
        const Vertex* t = &m->vbo[i];
        float u0 = t[0].u, u1 = u0, v0 = t[0].v, v1 = v0;
        for (int k = 1; k < 3; ++k) {
            if (t[k].u < u0) u0 = t[k].u;
            if (t[k].u > u1) u1 = t[k].u;
            if (t[k].v < v0) v0 = t[k].v;
            if (t[k].v > v1) v1 = t[k].v;
        }
        if (u1 - u0 < 0.5f && v1 - v0 < 0.5f) continue;
        ++found;
        for (int k = 0; k < 3; ++k) {
            const double x = t[k].x / (double)LAND_SCALE, z = t[k].z / (double)LAND_SCALE;
            sx += x; sz += z; sxx += x * x; sxz += x * z; szz += z * z; ++np;
        }
    }
    if (found == 0 || np == 0) return 0;
    const double mx = sx / np, mz = sz / np;
    const double cxx = sxx / np - mx * mx, cxz = sxz / np - mx * mz, czz = szz / np - mz * mz;
    const double th = 0.5 * atan2(2.0 * cxz, cxx - czz);
    double dx = cos(th), dz = sin(th);
    if (dx < 0.0) { dx = -dx; dz = -dz; }
    int fixed = 0;
    for (int i = first; i + 2 < end; i += 3) {
        Vertex* t = &m->vbo[i];
        float u0 = t[0].u, u1 = u0, v0 = t[0].v, v1 = v0;
        for (int k = 1; k < 3; ++k) {
            if (t[k].u < u0) u0 = t[k].u;
            if (t[k].u > u1) u1 = t[k].u;
            if (t[k].v < v0) v0 = t[k].v;
            if (t[k].v > v1) v1 = t[k].v;
        }
        if (u1 - u0 < 0.5f && v1 - v0 < 0.5f) continue;
        for (int k = 0; k < 3; ++k) {
            const double bx = t[k].x / (double)LAND_SCALE, by = t[k].y / (double)LAND_SCALE;
            const double bz = t[k].z / (double)LAND_SCALE;
            t[k].u = (float)(0.0442 * (bx * dx + bz * dz));
            float vv = (float)(0.6147 + 0.0482 * by);
            if (vv < 0.615f) vv = 0.615f;
            if (vv > 0.745f) vv = 0.745f;
            t[k].v = vv;
        }
        ++fixed;
    }
    if (fixed > 0) GSPGPU_FlushDataCache(m->vbo, (u32)m->vboVerts * (u32)sizeof(Vertex));
    return fixed;
}

// Drops the flat sea sheet from the land's water mesh (mat3, texture slot 3)
// in place: every face that is not part of the sheet (see landFaceIsSeaSheet)
// is kept, in order, at the front of the group (v22); the terrain group is
// not touched (v23).  Returns true when the water group was found and
// processed.  Call after loadObjModel (and its slot/UV swap checks) and
// before buildLandChunks.
// One corner of the water group during landDropSeaSheet, keyed by position
// (1/256 world unit) so faces that share a corner are found after sorting.
typedef struct { int x, y, z, tri; } SeaVert;

static int seaVertCmp(const void* pa, const void* pb) {
    const SeaVert* a = (const SeaVert*)pa;
    const SeaVert* b = (const SeaVert*)pb;
    if (a->x != b->x) return a->x < b->x ? -1 : 1;
    if (a->y != b->y) return a->y < b->y ? -1 : 1;
    if (a->z != b->z) return a->z < b->z ? -1 : 1;
    return a->tri - b->tri;
}

static int seaSetFind(int* par, int a) {
    while (par[a] != a) { par[a] = par[par[a]]; a = par[a]; }
    return a;
}

static bool landDropSeaSheet(Model* m) {
    if (!m || !m->ok) return false;
    Group* water = NULL;
    for (int g = 0; g < m->groupCount; ++g)
        if (!m->groups[g].overlay && m->groups[g].tex == 3) { water = &m->groups[g]; break; }
    if (!water || water->count < 3) return false;

    const int wFirst = water->first, wEnd = water->first + water->count;
    const int tris = (wEnd - wFirst) / 3;
    // Measure the sheet height once per model, on the complete water group, so
    // a second call on the same model sees the same level and keeps the same
    // faces.
    static float g_sheetY = -1e30f;
    static const Model* g_sheetM = NULL;
    if (m != g_sheetM) { g_sheetY = landSeaSheetY(m); g_sheetM = m; }
    const float sheetY = g_sheetY;

    // v1.6: the sea sheet is one water mesh (mat3) that bends up along some
    // coasts.  A handful of its coastal triangles rise above the sheet band
    // (highest corner more than SEA_SHEET_ABOVE over the sheet); those used to
    // survive the drop and stood up in the sea as dark navy wedges drawn with
    // the water material - seen on the south-east island and off the south
    // coast.  A water triangle belongs to the ocean sheet when any triangle of
    // its connected mat3 component lies flat on the sheet; such components are
    // dropped whole.  Real inland water (lakes, ponds, waterfalls) is its own
    // component with no sheet-level triangle, so it is kept as before.
    u8* drop = (u8*)calloc((size_t)tris, 1);
    u8* compSheet = (u8*)calloc((size_t)tris, 1);
    SeaVert* sv = (SeaVert*)malloc((size_t)tris * 3 * sizeof(SeaVert));
    int* par = (int*)malloc((size_t)tris * sizeof(int));
    if (drop && compSheet && sv && par) {
        int n = 0;
        for (int t = 0; t < tris; ++t) {
            const Vertex* v = &m->vbo[wFirst + t * 3];
            if (landFaceIsSeaSheet(v, sheetY)) drop[t] = 1;
            par[t] = t;
            for (int k = 0; k < 3; ++k) {
                sv[n].x = (int)floorf(v[k].x * 256.0f + 0.5f);
                sv[n].y = (int)floorf(v[k].y * 256.0f + 0.5f);
                sv[n].z = (int)floorf(v[k].z * 256.0f + 0.5f);
                sv[n].tri = t;
                ++n;
            }
        }
        qsort(sv, (size_t)n, sizeof(SeaVert), seaVertCmp);
        for (int i = 1; i < n; ++i) {
            if (sv[i].x == sv[i - 1].x && sv[i].y == sv[i - 1].y && sv[i].z == sv[i - 1].z) {
                int ra = seaSetFind(par, sv[i].tri), rb = seaSetFind(par, sv[i - 1].tri);
                if (ra != rb) par[ra] = rb;
            }
        }
        for (int t = 0; t < tris; ++t)
            if (drop[t]) compSheet[seaSetFind(par, t)] = 1;
        for (int t = 0; t < tris; ++t)
            if (compSheet[seaSetFind(par, t)]) drop[t] = 1;
    } else {
        // Out of memory: fall back to the height-only rule (sheet faces plus
        // low bevels), which still leaves the island intact.
        free(drop); drop = NULL;
    }
    free(compSheet);
    free(sv);
    free(par);

    int wr = wFirst;
    for (int t = 0; t < tris; ++t) {
        const Vertex* src = &m->vbo[wFirst + t * 3];
        const bool isDrop = drop ? drop[t] != 0 : landFaceIsSeaSheet(src, sheetY);
        if (isDrop) continue;
        if (wr != wFirst + t * 3) {
            for (int k = 0; k < 3; ++k) m->vbo[wr + k] = src[k];
        }
        wr += 3;
    }
    free(drop);
    water->count = wr - wFirst;
    return true;
}

// Path ribbons (v2.0): the terrain group's 394 ribbon faces sample the
// light-green grass-lane strip of ground.png (u 0.285..0.615, v 0.724..0.812,
// a grass path with darker zigzag borders).  v1.7 moved them into the water
// group as "rivers", which drew the map's paths navy with sea_b.png; they now
// stay in the terrain group (slot 0, ground.png) with their original UVs,
// normals and vertex colours, so drawLand renders them with the authored
// grass-path art.  Nothing is rearranged after landDropSeaSheet.

// Build the flight collision height field from the land model's VBO: every
// triangle of every group except the water group (texture slot 3 = mat3 /
// gfx/sea_b.png, which holds the inland water since v22) is recorded in the
// grid, so ground, volcano, ridges, buildings and islands all block the
// flight.  Call after the land model is loaded and landDropSeaSheet has
// run.
static void buildLandCollision(const Model* m) {
    World_ClearCollision();
    if (!m || !m->ok) return;
    for (int g = 0; g < m->groupCount; ++g) {
        const Group& grp = m->groups[g];
        if (grp.tex == 3) continue;   // water: inland lakes/ponds kept by landDropSeaSheet
        for (int i = 0; i + 2 < grp.count; i += 3) {
            const Vertex* a = &m->vbo[grp.first + i];
            const Vertex* b = &m->vbo[grp.first + i + 1];
            const Vertex* c = &m->vbo[grp.first + i + 2];
            World_AddCollisionTriangle(a->x, a->y, a->z,
                                       b->x, b->y, b->z,
                                       c->x, c->y, c->z);
        }
    }
}

// One-time 3D setup: Citro3D, the top-screen render targets (left eye plus
// the right-eye target used for stereoscopic 3D), the PICA vertex shader
// program and its uniform locations, then every model and texture - the land
// mass (with its atlas swap checks, erase note, collision grid and ocean
// plane), the sky dome and the skinned characters.  A failure at any stage is
// recorded in the g_c3dOk/g_target/g_dvlb/g_land.ok/g_sky.ok flags, which
// printStatusLine reports on the bottom screen; the game keeps running.
static void sceneInit(void) {
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return;
    g_c3dOk = true;

    g_target = C3D_RenderTargetCreate(SCREEN_H, SCREEN_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (g_target) {
        C3D_RenderTargetSetOutput(g_target, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
    }
    // Stereoscopic 3D: a second target for the right eye of the top screen.
    // Parallax is scaled by the 3D slider at render time and the right eye is
    // skipped entirely while the slider is at 0, so 2D mode costs nothing extra.
    g_targetRight = C3D_RenderTargetCreate(SCREEN_H, SCREEN_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (g_targetRight) {
        C3D_RenderTargetSetOutput(g_targetRight, GFX_TOP, GFX_RIGHT, DISPLAY_TRANSFER_FLAGS);
        g_stereoOk = true;
        gfxSet3D(true);
    }

    g_dvlb = DVLB_ParseFile((u32*)vshader_shbin, vshader_shbin_size);
    if (g_dvlb) {
        shaderProgramInit(&g_program);
        shaderProgramSetVsh(&g_program, &g_dvlb->DVLE[0]);
        C3D_BindProgram(&g_program);

        g_locProjection  = shaderInstanceGetUniformLocation(g_program.vertexShader, "projection");
        g_locModelView   = shaderInstanceGetUniformLocation(g_program.vertexShader, "modelView");
        g_locLightVec    = shaderInstanceGetUniformLocation(g_program.vertexShader, "lightVec");
        g_locLightHalfVec = shaderInstanceGetUniformLocation(g_program.vertexShader, "lightHalfVec");
        g_locMaterial    = shaderInstanceGetUniformLocation(g_program.vertexShader, "material");
    }

    C3D_AttrInfo* attrInfo = C3D_GetAttrInfo();
    AttrInfo_Init(attrInfo);
    AttrInfo_AddLoader(attrInfo, 0, GPU_FLOAT, 3); // v0 = position
    AttrInfo_AddLoader(attrInfo, 1, GPU_FLOAT, 2); // v1 = texcoord
    AttrInfo_AddLoader(attrInfo, 2, GPU_FLOAT, 3); // v2 = normal
    AttrInfo_AddLoader(attrInfo, 3, GPU_UNSIGNED_BYTE, 4); // v3 = vertex colour (v25)

    Mtx_PerspTilt(&g_projection, C3D_AngleFromDegrees(50.0f), (float)SCREEN_W / (float)SCREEN_H,
                  1.0f, CAMERA_FAR, false);

    C3D_CullFace(GPU_CULL_NONE);

    // Texture unit 0: texel colour multiplied by the vertex (lighting) colour.
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);

    // Load textures and models.  Each is optional; missing PNGs fall back to
    // the white texture so the model still draws.
    makeSolidTexture(&g_whiteTex, 255, 255, 255, 255);
    // The terrain atlas (ground.png) is used exactly as authored since v23:
    // the repaint of v20-v22 is gone (see the note above loadPngTexture), so
    // the town collage, the brown rock fill and the pale path strip render
    // with the game's own art, as in the reference FBX render.  The extra
    // flag argument on the land slots is kept but patches nothing; it is
    // safe for both slots (0 and 2) in case the two files are swapped.
    for (int i = 0; i < 6; ++i)
        loadPngTexture(&g_texLand[i], kLandTexFiles[i], i == 0 || i == 2);
    // If ground.png and house.png hold each other's atlas (swapped files on
    // the SD card), put the terrain atlas in slot 0 and the facade atlas in
    // slot 2.  The size check also covers a missing file; the content check
    // (edge-detail signature) covers renamed or re-saved copies.
    const bool landSwapBySize = landTexDimsNeedSwap(
        g_texLand[0].ok ? (int)g_texLand[0].tex.width : 0,
        g_texLand[0].ok ? (int)g_texLand[0].tex.height : 0,
        g_texLand[2].ok ? (int)g_texLand[2].tex.width : 0,
        g_texLand[2].ok ? (int)g_texLand[2].tex.height : 0);
    const bool landSwapByContent = landTexContentNeedSwap(&g_texLand[0], &g_texLand[2]);
    if (landSwapBySize || landSwapByContent) {
        Tex tmp = g_texLand[0];
        g_texLand[0] = g_texLand[2];
        g_texLand[2] = tmp;
        snprintf(g_landFixNote, sizeof(g_landFixNote), "files swapped");
    }
    // Sky (v1.9): slots 0..4 are the cloud layers, horizon glow band and
    // star field (gfx/kumo_yoko_a2, kumo_yoko_a1, hare_kumo_ue, horizon,
    // star); slots 5..8 are the backdrop gradients for Day, Morning, Evening
    // and Night, each copied from a gfx/sky.png strip (see skyCol).
    for (int i = 0; i < 5; ++i) loadPngTexture(&g_texSky[i], kSkyTexFiles[i]);
    for (int t = 0; t < TIME_COUNT; ++t)
        makeSkyGradientTexture(&g_texSky[kSkyTexSlot[t]], &kThemes[t]);
    // The backdrop (slot 5) has u = 0 on every vertex: the gradient runs down
    // a single column and the strip is replicated across all 64 columns.
    // Clamp the backdrop textures so column 0 is sampled exactly; the cloud,
    // horizon and star layers (0..4) keep REPEAT (kumo_top and the stars tile
    // their textures across the dome).
    for (int i = SKY_BACKDROP_SLOT; i < SKY_SLOT_COUNT; ++i) {
        if (!g_texSky[i].ok) continue;
        C3D_TexSetWrap(&g_texSky[i].tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        C3D_TexSetFilter(&g_texSky[i].tex, GPU_LINEAR, GPU_LINEAR);
    }

    // Land: mat4/mat5 (skytrip_alpha_a/b) are transparent overlays.
    // The land OBJ's UVs are used exactly as authored (no V flip): the GPU
    // samples textures bottom-up just like OBJ v (see loadObjModel).
    // v1.5: the land is loaded at 0.005 * LAND_SCALE, so the island, its
    // towns, trees and the volcano are LAND_SCALE times larger against the
    // player models (which keep CHAR_SCALE) and every world-space constant
    // that follows LAND_SCALE.
    loadObjModel(&g_land, kLandModelFile, 6, (1u << 4) | (1u << 5), 0.005f * LAND_SCALE, false, g_texLand,
                 NULL, NULL, NULL, NULL, 0xFFFFFFFFu, 0, false, kLandCentre);
    // v1.5: 40 terrain (mat0) cliff panels on the south-west coast carry
    // full-atlas UVs (the whole ground.png squeezed into each panel, which
    // showed as a rainbow smear along the cliff edge); remap them onto the
    // rock-strata band and tiling of the cliffs around them.
    g_landCliffFixCount = landFixCliffUVs(&g_land);
    // An OBJ whose mat0/mat2 numbers are the other way round (buildings
    // numbered first) would draw the facades on the island; detect that from
    // the face normals and point the two groups at the right slots instead.
    if (landSlotsNeedSwap(&g_land)) {
        landSwapSlots(&g_land);
        appendLandNote("mats swapped");
    }
    // And if the UVs themselves belong to the other atlas (an OBJ where the
    // building geometry carries the tiled terrain UVs and the terrain
    // geometry the facade-row UVs), bind the images the other way round.
    if (landUvNeedSwap(&g_land, g_texLand)) {
        landSwapSlots(&g_land);
        appendLandNote("uvs swapped");
    }
    // Water (v22): drop mat3's flat sea sheet (the camera-following ocean
    // plane replaces it out to the horizon) and keep its inland water faces
    // (lakes, ponds, waterfalls), which are drawn navy with sea_b.png.  v2.0:
    // the terrain's path ribbons (the light-green grass-lane strip of
    // ground.png) stay in the terrain group instead of being moved into the
    // water group as v1.7 did; that move drew the paths navy (see the
    // path-ribbon note above).
    landDropSeaSheet(&g_land);
    // Reorder the land's triangles into 24-unit tiles and record one bounding
    // sphere per tile for frustum culling in drawLand (v13).  The same
    // triangles end up in the VBO, just grouped by tile; collision is built
    // afterwards from the reordered buffer and is unaffected by the order.
    buildLandChunks(&g_land);
    waterCaptureLandUVs();   // v24: base UVs of the water group for the scroll
    buildLandCollision(&g_land);
    buildOcean();
    buildLava();
    // Maneuver effects (v14): procedural wind/sparkle/ring masks (optional
    // PNG overrides in gfx/) and the two dynamic vertex buffers.  Failure only
    // disables the effects; the game keeps running without them.
    buildFx();
    // Volcano smoke and embers (v19): needs the lava triangles from
    // buildLava and the spark texture from buildFx, so it is built last.
    volcanoFxInit();

    // Sky dome (v1.9): models/skytrip_sky.obj from the full sky set of
    // sky_trip_map.gltf.  Slots 0..4 (kumo_yoko_a2, kumo_yoko_a1, kumo_top,
    // horizon glow, stars) are the blended overlay groups (mask bits 0..4);
    // slot 5 (sky_test) is the opaque backdrop, repointed at slots 5..8
    // (Day/Morning/Evening/Night, see SKY_SLOT_COUNT) by renderScene.
    // Like the land, the whole dome keeps the OBJ's own V: the 3DS samples
    // textures bottom-up (see loadObjModel), so raw v puts the PNG's first
    // row (zenith of sky.png, top of the cloud textures) at the top of the
    // dome.  The converter already recentres x/z on kLandCentre, so the dome
    // is concentric with the island; keepOrigin keeps the horizon band at
    // eye level and scales it with the land (0.008 * LAND_SCALE).
    loadObjModel(&g_sky, kSkyModelFile, SKY_SLOT_COUNT,
                 (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4),
                 0.008f * LAND_SCALE, false, g_texSky,
                 NULL, NULL, NULL, NULL, 0xFFFFFFFFu, 0, true);
    // slot 5 is the opaque backdrop drawn by drawModel pass 0; the layers on
    // slots 0..4 are drawn alpha-blended on top of it by drawSkyClouds in
    // every theme (stars, then clouds, then the horizon glow).
    g_skyBackdropGroup = findSkyBackdropGroup(&g_sky);

    // Ferry (v1.8): models/ship.obj + .col converted from the supplied
    // ship.gltf (raw map units, same UV convention as the land: OBJ v is
    // used as authored).  Material 1 (the wake plane) is the alpha-tested
    // overlay group whose V is scrolled by shipWakeUpdate; it is optional, a
    // missing ship just leaves the ferry out.
    for (int i = 0; i < 2; ++i) loadPngTexture(&g_texShip[i], kShipTexFiles[i]);
    if (loadObjModel(&g_ship, "models/ship.obj", 2, (1u << 1), 0.005f * LAND_SCALE, false, g_texShip,
                     NULL, NULL, NULL, NULL, 0xFFFFFFFFu)) {
        for (int gi = 0; gi < g_ship.groupCount; ++gi) {
            const Group& grp = g_ship.groups[gi];
            if (grp.tex != 1) continue;
            g_shipWakeFirst = grp.first;
            g_shipWakeCount = grp.count;
            if (g_shipWakeCount > SHIP_WAKE_MAX) g_shipWakeCount = SHIP_WAKE_MAX;
            for (int i = 0; i < g_shipWakeCount; ++i) g_shipWakeBaseV[i] = g_ship.vbo[grp.first + i].v;
        }
    }

    // Skinned characters: OBJ + .skin sidecar (skeleton/weights) + animation JSON.
    for (int i = 0; i < CH_COUNT; ++i) {
        memset(&g_anim[i], 0, sizeof(g_anim[i]));
        g_anim[i].clip = -1;
        loadCharacter(&g_ch[i], &kCharDefs[i]);
    }

}

// ---------------------------------------------------------------------------
// Audio: BCSTM soundtrack (channels 0/1 = left/right) and SFX (channels 2/3)
// ---------------------------------------------------------------------------
#define MUSIC_CHANNELS 2
#define SFX_CHANNELS   2
#define SFX_FIRST_CH   2
#define SFX_RATE       22050
#define SFX_MAX        11025   // 0.5 s

struct MusicTrack {
    u8*  buf;            // linearAlloc'd copy of the .bcstm file
    u8*  chData[2];      // de-interleaved, contiguous channel buffers in buf
    u32  loopByte;       // byte offset of the loop point inside each channel
    u32  loopStart;      // samples before the loop point (whole ADPCM frames)
    u32  loopSamples;    // length of the looping region in samples (whole frames)
    u32  totalSamples;
    float rate;
    u16  coefs[2][16];
    bool loaded;
};

static MusicTrack     g_music;
static int            g_musicIndex = -1;     // 0 = day/evening, 1 = night
static ndspWaveBuf    g_musicWb[2][2];       // [channel][0 = intro, 1 = loop]
static ndspAdpcmData  g_musicAdpcm[2][2];

static bool g_audioOk = false;
static s16  g_sfxBuf[SFX_CHANNELS][SFX_MAX];
static ndspWaveBuf g_sfxWb[SFX_CHANNELS];
static int  g_sfxNext = 0;

static const char* const kMusicFiles[2] = {
    "audio/bgm_sg_sky.dspadpcm.bcstm",
    "audio/bgm_sg_sky2.dspadpcm.bcstm",
};

// Returns the byte offset of the first occurrence of the 4-byte `tag` in
// d[0..limit) (limit is clamped to size), or 0xFFFFFFFF when it is not found.
static u32 findTag(const u8* d, u32 size, const char* tag, u32 limit) {
    if (limit > size) limit = size;
    for (u32 i = 0; i + 4 <= limit; ++i) {
        if (d[i] == (u8)tag[0] && d[i + 1] == (u8)tag[1] && d[i + 2] == (u8)tag[2] && d[i + 3] == (u8)tag[3])
            return i;
    }
    return 0xFFFFFFFFu;
}

// Parses the parts of a BCSTM that the player needs: stream parameters, the
// two ADPCM channel buffers, their coefficient tables and the loop point.
// Locates the INFO and DATA sections.  A CSTM header (BOM 0xFEFF) lists three
// 12-byte section records {u32 type, u32 offset, u32 size} at 0x14:
// type 0x4000 = INFO, 0x4001 = SEEK, 0x4002 = DATA.  DATA normally sits past
// 0x700, so it cannot be found with a small fixed-window scan.  If the table
// is missing or unexpected, fall back to scanning the whole file for the tags.
static bool findBcstmSections(const u8* d, u32 size, u32* infoOut, u32* dataOut) {
    u32 info = 0xFFFFFFFFu, data = 0xFFFFFFFFu;
    if (size >= 0x14u + 36u) {
        for (u32 i = 0; i < 3; ++i) {
            u32 e = 0x14u + i * 12u;
            u32 type = rd32(d + e);
            u32 off  = rd32(d + e + 4);
            if ((u64)off + 8u > (u64)size) continue;
            if (type == 0x4000u && memcmp(d + off, "INFO", 4) == 0) info = off;
            else if (type == 0x4002u && memcmp(d + off, "DATA", 4) == 0) data = off;
        }
    }
    if (info == 0xFFFFFFFFu) info = findTag(d, size, "INFO", size);
    if (data == 0xFFFFFFFFu) data = findTag(d, size, "DATA", size);
    *infoOut = info;
    *dataOut = data;
    return info != 0xFFFFFFFFu && data != 0xFFFFFFFFu;
}

// Parses the BCSTM loaded into m->buf (`size` bytes) and fills in `m`:
// requires stereo DSPADPCM (codec 2) and de-interleaves the block-interleaved
// channel data into two contiguous channel buffers (chData), then records the
// loop byte offset, the looped/total sample counts, the sample rate and the
// two per-channel ADPCM coefficient tables.  Returns false, leaving the track
// unusable, on any header or size it does not expect; never reads past `size`.
static bool parseBcstm(MusicTrack* m, u32 size) {
    const u8* d = m->buf;
    if (size < 0x80 || memcmp(d, "CSTM", 4) != 0) return false;
    u32 info = 0, data = 0;
    if (!findBcstmSections(d, size, &info, &data)) return false;
    if ((u64)info + 0x100u > (u64)size || (u64)data + 0x20u > (u64)size) return false;

    const u8* si = d + info + 0x20;
    u8  codec        = si[0];
    u8  channels     = si[2];
    u32 rate         = rd32(si + 4);
    u32 loopStart    = rd32(si + 8);
    u32 totalSamples = rd32(si + 12);
    u32 numBlocks    = rd32(si + 16);
    u32 blockSize    = rd32(si + 20);
    u32 blockSamples = rd32(si + 24);
    u32 lastPad      = rd32(si + 36);

    if (codec != 2 || channels != 2 || rate == 0) return false;
    if (numBlocks == 0 || blockSize == 0 || blockSamples < 14) return false;
    if (loopStart > totalSamples || totalSamples == 0) return false;

    u32 stride = (numBlocks - 1) * blockSize + lastPad;
    u32 base = data + 0x20;
    if ((u64)base + (u64)stride * 2 > (u64)size) return false;
    if ((blockSize % 8u) != 0u || lastPad == 0u || (lastPad % 8u) != 0u || lastPad > blockSize) return false;

    // BCSTM stores stereo DSPADPCM block-interleaved: every block is stored
    // as [channel 0 block][channel 1 block] and the next block follows
    // ([ch0 k0][ch1 k0][ch0 k1][ch1 k1]...), with the shorter final block of
    // each channel (lastPad bytes) stored back to back.  NDSP plays one
    // channel per voice from one contiguous buffer, so de-interleave in place
    // into channel-major order: channel 0 at base..base+stride, channel 1 at
    // base+stride..base+2*stride.  Treating the interleaved file as
    // channel-major spliced the other channel's blocks into each voice, which
    // sounded like several out-of-sync copies of the song playing at once.
    u8* tmp = (u8*)malloc((size_t)stride * 2);
    if (!tmp) return false;
    {
        const u8* src = m->buf + base;
        u8* dst0 = tmp;
        u8* dst1 = tmp + stride;
        for (u32 k = 0; k < numBlocks; ++k) {
            u32 n = (k + 1 == numBlocks) ? lastPad : blockSize;
            memcpy(dst0, src, n);
            memcpy(dst1, src + n, n);
            dst0 += n;
            dst1 += n;
            src += (size_t)n * 2;
        }
        memcpy(m->buf + base, tmp, (size_t)stride * 2);
    }
    free(tmp);

    m->chData[0] = m->buf + base;
    m->chData[1] = m->buf + base + stride;

    // ADPCM is decoded in 14-sample frames of 8 bytes.  The loop point and
    // the wavebuf lengths are rounded to whole frames so neither voice stops,
    // loops or starts in the middle of a frame, and never reads past the data.
    u32 blockFrames = blockSamples / 14;
    u32 loopFrame = loopStart / 14;
    if (blockFrames == 0 || blockFrames * 8u != blockSize) return false;
    m->loopByte = (loopFrame / blockFrames) * blockSize + (loopFrame % blockFrames) * 8;
    if (m->loopByte > stride) return false;

    u32 strideFrames = stride / 8;
    if (loopFrame > strideFrames) return false;
    u32 availFrames = strideFrames - loopFrame;                 // frames after the loop point
    u32 wantFrames = (totalSamples > loopStart) ? (totalSamples - loopStart + 13u) / 14u : 0u;
    if (wantFrames > availFrames) wantFrames = availFrames;

    m->loopStart = loopFrame * 14u;        // intro (before the loop point), whole frames
    m->loopSamples = wantFrames * 14u;     // looping region, whole frames
    m->totalSamples = totalSamples;
    m->rate = (float)rate;

    // Per-channel ADPCM coefficient tables (INFO entries of type 0x0300).
    int got = 0;
    for (u32 o = info + 8; o + 8 <= info + 0x100 && got < 2; o += 8) {
        if (rd16(d + o) == 0x0300 && rd16(d + o + 2) == 0) {
            u32 target = o + rd32(d + o + 4);
            if (target + 32 > size) return false;
            memcpy(m->coefs[got], d + target, 32);
            ++got;
        }
    }
    return got == 2;
}

// Stops both music voices, frees the loaded soundtrack buffer and marks the
// track unloaded.  Safe to call when audio failed to initialise.
static void musicStop(void) {
    if (!g_audioOk) return;
    ndspChnWaveBufClear(0);
    ndspChnWaveBufClear(1);
    if (g_music.buf) { linearFree(g_music.buf); g_music.buf = NULL; }
    g_music.loaded = false;
}

// Loads and starts one of the two soundtracks.  Returns false when the file
// is missing or invalid (the game keeps running without music).
static bool musicStart(int index) {
    musicStop();
    g_musicIndex = index;
    if (!g_audioOk) return false;

    size_t size = 0;
    u8* buf = (u8*)loadAsset(kMusicFiles[index], true, &size);
    if (!buf) return false;

    memset(&g_music, 0, sizeof(g_music));
    g_music.buf = buf;
    if (!parseBcstm(&g_music, (u32)size)) {
        linearFree(buf);
        g_music.buf = NULL;
        noteMissing(kMusicFiles[index]);
        return false;
    }

    // The DSP reads the stream through its own cache: flush the freshly
    // loaded file before handing its ADPCM buffers to NDSP.
    DSP_FlushDataCache(g_music.buf, (u32)size);

    memset(g_musicWb, 0, sizeof(g_musicWb));
    memset(g_musicAdpcm, 0, sizeof(g_musicAdpcm));

    for (int ch = 0; ch < MUSIC_CHANNELS; ++ch) {
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetRate(ch, g_music.rate);
        ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
        ndspChnSetAdpcmCoefs(ch, g_music.coefs[ch]);

        float mix[12];
        memset(mix, 0, sizeof(mix));
        mix[ch] = 1.0f; // channel 0 -> left output, channel 1 -> right output
        ndspChnSetMix(ch, mix);

        // Intro (everything before the loop point) followed by the looping
        // region.  Both parts stay queued until the track is replaced.
        if (g_music.loopStart > 0 && g_music.loopByte > 0) {
            ndspWaveBuf* wb = &g_musicWb[ch][0];
            wb->data_adpcm = g_music.chData[ch];
            wb->nsamples = g_music.loopStart;
            wb->looping = false;
            wb->adpcm_data = &g_musicAdpcm[ch][0];
            ndspChnWaveBufAdd(ch, wb);
        }
        if (g_music.loopSamples > 0) {
            ndspWaveBuf* wb = &g_musicWb[ch][1];
            wb->data_adpcm = g_music.chData[ch] + g_music.loopByte;
            wb->nsamples = g_music.loopSamples;
            wb->looping = true;
            wb->adpcm_data = &g_musicAdpcm[ch][1];
            ndspChnWaveBufAdd(ch, wb);
        }
    }
    g_music.loaded = true;
    return true;
}

// --- Sound effects ---------------------------------------------------------
// Short procedural tones, so no extra audio files are required.  If you want
// recorded sounds instead, replace the tables below with loaded PCM16 data.
enum SfxId {
    SFX_MOVE = 0, SFX_CONFIRM, SFX_BACK, SFX_START,
    SFX_BOOST_ON, SFX_BOOST_OFF, SFX_LOOP_UP, SFX_LOOP_DOWN,
    SFX_CLIMB, SFX_DIVE, SFX_COUNT
};

struct SfxDef {
    float f0, f1;   // start / end frequency in Hz
    float dur;      // seconds (<= 0.5)
    float vol;      // 0..1
    int   harmonic; // 0 = pure sine, 1 = soft triangle-ish, 2 = bright (2nd harmonic)
};

static const SfxDef kSfx[SFX_COUNT] = {
    /* MOVE      */ { 660.0f, 880.0f, 0.060f, 0.22f, 0 },
    /* CONFIRM   */ { 523.0f, 988.0f, 0.130f, 0.28f, 2 },
    /* BACK      */ { 494.0f, 294.0f, 0.120f, 0.24f, 0 },
    /* START     */ { 392.0f, 1175.0f, 0.380f, 0.30f, 2 },
    /* BOOST_ON  */ { 220.0f, 660.0f, 0.220f, 0.26f, 1 },
    /* BOOST_OFF */ { 660.0f, 200.0f, 0.180f, 0.22f, 1 },
    /* LOOP_UP   */ { 330.0f, 990.0f, 0.260f, 0.24f, 1 },
    /* LOOP_DOWN */ { 990.0f, 330.0f, 0.260f, 0.24f, 1 },
    /* CLIMB     */ { 440.0f, 880.0f, 0.120f, 0.20f, 0 },
    /* DIVE      */ { 880.0f, 440.0f, 0.120f, 0.20f, 0 },
};

// Synthesises one sound effect into the next of the SFX_CHANNELS buffers and
// queues it on that buffer's NDSP channel: a sine tone sweeping f0 -> f1 with
// a ~4 ms attack, a quadratic decay and the harmonic mix chosen by SfxDef.
// The buffer slot alternates so a new effect can start while the previous one
// is still playing.  Does nothing when audio is unavailable.
static void sfxPlay(SfxId id) {
    if (!g_audioOk || (int)id < 0 || (int)id >= SFX_COUNT) return;
    const SfxDef& d = kSfx[id];
    int n = (int)(d.dur * (float)SFX_RATE);
    if (n > SFX_MAX) n = SFX_MAX;
    if (n < 8) return;

    int slot = g_sfxNext;
    g_sfxNext = (g_sfxNext + 1) % SFX_CHANNELS;
    int ch = SFX_FIRST_CH + slot;
    s16* buf = g_sfxBuf[slot];

    float phase = 0.0f;
    int attack = SFX_RATE / 250; // ~4 ms fade-in to avoid clicks
    if (attack < 1) attack = 1;
    for (int i = 0; i < n; ++i) {
        float t = (float)i / (float)(n - 1);
        float f = d.f0 + (d.f1 - d.f0) * t;
        phase += f / (float)SFX_RATE;
        while (phase >= 1.0f) phase -= 1.0f;
        float s = sinf(phase * 6.2831853f);
        if (d.harmonic == 1) s = s * 0.75f + sinf(phase * 18.849556f) * 0.18f;
        else if (d.harmonic == 2) s = s * 0.80f + sinf(phase * 12.566371f) * 0.25f;
        float env = ((i < attack) ? ((float)i / (float)attack) : 1.0f) * (1.0f - t) * (1.0f - t);
        buf[i] = (s16)(s * env * d.vol * 30000.0f);
    }

    ndspChnWaveBufClear(ch);
    DSP_FlushDataCache(buf, (u32)n * 2u);
    ndspWaveBuf* wb = &g_sfxWb[slot];
    memset(wb, 0, sizeof(*wb));
    wb->data_pcm16 = buf;
    wb->nsamples = (u32)n;
    wb->looping = false;
    ndspChnWaveBufAdd(ch, wb);
}

// Initialises NDSP (stereo output, two output channels), configures the two
// SFX voices as mono PCM16 at SFX_RATE mixed equally to both speakers, and
// sets g_audioOk.  Music voices are configured per track in musicStart; when
// ndspInit fails the game simply runs without sound.
static void audioInit(void) {
    g_audioOk = false;
    g_musicIndex = -1;
    memset(&g_music, 0, sizeof(g_music));
    if (R_FAILED(ndspInit())) return;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetOutputCount(2);
    g_audioOk = true;

    for (int i = 0; i < SFX_CHANNELS; ++i) {
        int ch = SFX_FIRST_CH + i;
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetRate(ch, (float)SFX_RATE);
        ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
        float mix[12];
        memset(mix, 0, sizeof(mix));
        mix[0] = 0.65f; // left
        mix[1] = 0.65f; // right
        ndspChnSetMix(ch, mix);
    }
}

// Shuts audio down on exit: stops the music and releases NDSP.
static void audioExit(void) {
    if (!g_audioOk) return;
    musicStop();
    ndspExit();
    g_audioOk = false;
}

// ---------------------------------------------------------------------------
// Camera
// ---------------------------------------------------------------------------
// struct Camera (pos/target/up) lives above the volcano smoke code so
// drawVolcanoFx can take the camera by reference.

// Loop geometry.  A loop (R = up, L = down) is a circle in the vertical plane
// of the current heading: the Pokemon climbs forward over the top (upside
// down at 180 degrees) and comes back level at the same spot; the camera
// follows behind it along the circle.  The missile-like roll of the view that
// was used before is not how the game loops the camera.
#define LOOP_RADIUS_FWD  11.0f   // forward/back reach of the loop path
#define LOOP_RADIUS_UP   10.0f   // height of the loop is twice this

// One frame's flight rig: where the Pokemon is, its nose-up pitch and the
// tangent (fx,fy,fz) and up (ux,uy,uz) vectors of its path.  `attPitch` is
// the small climb/dive attitude offset from X/Y.  `loopAngle` is signed:
// positive = loop up (R key, loopDir +1), negative = loop down (L key,
// loopDir -1), magnitude 0..360.
struct FlightRig {
    float x, y, z;
    float pitch;                  // nose-up radians
    float fx, fy, fz;             // forward (path tangent)
    float ux, uy, uz;             // up
};

// World position of the Pokemon at a signed loop angle (degrees) for the
// current flight position f.x/f.y/f.z: a point on the loop circle, clamped
// above the collision floor.  At 0 degrees this is the plain flight position;
// at +-180 degrees it is the top (loop up) or bottom (loop down) of the arc.
// Shared by flightRig and the loop sparkle trail so the trail follows exactly
// the path the Pokemon flies.
static void flightLoopPosition(const FlightState& f, float angleDeg,
                               float* ox, float* oy, float* oz) {
    float p = C3D_AngleFromDegrees(angleDeg);         // signed radians
    float sgn = (p > 0.0f) ? 1.0f : ((p < 0.0f) ? -1.0f : 0.0f);
    float sy = sinf(f.yaw), cy = cosf(f.yaw);
    float sp = sinf(p), cp = cosf(p);

    // Position on the circle.  At p = 0 / 360 this is the flight position;
    // at p = 180 the Pokemon is at the top (loop up) or bottom (loop down),
    // twice the radius away from the start, heading the opposite way.
    float x = f.x + sgn * sy * LOOP_RADIUS_FWD * sp;
    float z = f.z + sgn * cy * LOOP_RADIUS_FWD * sp;
    float y = f.y + sgn * LOOP_RADIUS_UP * (1.0f - cp);
    // A loop-down path can dip below the terrain; keep the Pokemon above the
    // collision floor at its loop position (world Y is the Pokemon's centre).
    float floorY = World_FlightFloor(x, z);
    if (y < floorY) y = floorY;
    *ox = x; *oy = y; *oz = z;
}

// Computes one frame's flight rig from the flight state: the Pokemon's
// position on the loop circle (clamped above the collision floor), its total
// nose-up pitch (climb/dive attitude plus loop angle) and the unit forward
// and up vectors of its path.  At loopAngle 0 this is plain flight at
// (f.x, f.y, f.z) heading (sin yaw, 0, cos yaw) with up = world up.
static void flightRig(const FlightState& f, float attPitch, FlightRig* r) {
    float p = C3D_AngleFromDegrees(f.loopAngle);      // signed radians
    float sy = sinf(f.yaw), cy = cosf(f.yaw);
    float sp = sinf(p), cp = cosf(p);

    flightLoopPosition(f, f.loopAngle, &r->x, &r->y, &r->z);
    r->pitch = attPitch + p;
    r->fx = sy * cp;  r->fy = sp;  r->fz = cy * cp;
    r->ux = -sy * sp; r->uy = cp;  r->uz = -cy * sp;
}

// Model-space offset (lx,ly,lz: x right, y up, z forward) of a point rigidly
// attached to the character at world position (px,py,pz), rotated by yaw,
// nose-up pitch and bank (roll).  The local offset is rotated by Rz(roll),
// then Rx(pitchUp) (positive lifts +Z toward +Y), then Ry(yaw), i.e.
// Ry(yaw) * Rx(pitchUp) * Rz(roll) * p for a column vector p; drawCharacter
// composes the same rotations for the mesh itself.
static void charPointWorld(float px, float py, float pz, float yaw, float pitchUp, float roll,
                           float lx, float ly, float lz, float* wx, float* wy, float* wz) {
    float sr = sinf(roll), cr = cosf(roll);
    float x1 = lx * cr - ly * sr;
    float y1 = lx * sr + ly * cr;
    float z1 = lz;
    // Rx(-pitchUp): pitchUp > 0 lifts +Z toward +Y.
    float sp = sinf(pitchUp), cp = cosf(pitchUp);
    float y2 = y1 * cp + z1 * sp;
    float z2 = -y1 * sp + z1 * cp;
    float sy = sinf(yaw), cy = cosf(yaw);
    *wx = px + x1 * cy + z2 * sy;
    *wy = py + y2;
    *wz = pz - x1 * sy + z2 * cy;
}

// Rider seat, in Pokemon model space: a FIXED point (0, seatY, 0) straight
// above the Pokemon's centre, one constant per rider (see kCharDefs).  It is
// deliberately independent of the current clip, frame and posed meshes: the
// rider is rigidly attached to the Pokemon, so it keeps the exact same spot
// on the back in every animation and can never jump or bob when the clip
// changes (loops, dive, turns, boost, ...).  Earlier versions measured the
// seat from the posed VBO every frame; switching clips (or frames inside the
// flip) then moved the rider up and down by up to ~0.2 world units at v11's
// 0.045 scale (~0.15 at the current 0.034) relative to the Pokemon, which
// read as the rider hopping around.  The Pokemon's bounding-box top is its
// horn tips, and the chest/neck ahead of the saddle animates strongly, so the
// constant was measured on the posed mesh instead (sole on the rear back,
// pressed RIDER_SEAT_SINK in) - see the CHAR_SCALE / seat comment above for
// the per-clip measurements.
#define RIDER_SEAT_SINK (1.111f * CHAR_SCALE)   // 0.038 world at 0.034
static float riderSeatHeight(const Character* poke, const Character* rider) {
    (void)poke;
    if (rider->seatY > 0.0f) return rider->seatY;
    // Fallback for a rider without a table value: rest on the Pokemon's back.
    return poke->model.maxY * 0.6f;
}

// Chase-camera placement, in world units.  Tuned for the 3DS's small top
// screen: close enough that the Pokemon and rider are clearly readable (the
// old 8-9 unit boom left them tiny), still showing the island ahead.
#define CAM_DIST_BASE      5.4f    // boom length at 0 km/h
#define CAM_DIST_PER_SPEED 0.012f  // shorter at speed: 4.92 cruise, 4.32 boost
#define CAM_DIST_MIN       4.0f
#define CAM_LIFT           1.9f    // camera height above the Pokemon along path-up
#define CAM_TARGET_FWD     4.5f    // look-ahead along the path tangent
#define CAM_TARGET_UP      0.30f   // aim slightly above the Pokemon's centre
#define CAM_PAN_GAIN       1.0f    // camera pan per radian of climb/dive attitude

static void flightCamera(const FlightState& f, float attPitch, Camera* c) {
    FlightRig r;
    flightRig(f, attPitch, &r);

    float dist = CAM_DIST_BASE - f.speed * CAM_DIST_PER_SPEED;
    if (dist < CAM_DIST_MIN) dist = CAM_DIST_MIN;
    const float lift = CAM_LIFT;

    // Climb/dive camera pan, as in the original Soaring game: holding X
    // (attPitch > 0, nose up) swings the boom low and pans the view up onto
    // the Pokemon from below, holding Y (attPitch < 0, nose down) lifts it
    // and pans the view down from above.  The whole chase frame (forward F
    // and up U) pitches around the path's right axis R = F x U, so the pan
    // also works through loops and the horizon stays level.  The model's own
    // nose pitch (r.pitch) is separate.  (On hardware the X/Y pan directions
    // came out reversed with +pan, hence the minus sign.)
    float pan = -attPitch * CAM_PAN_GAIN;
    float sp = sinf(pan), cp = cosf(pan);
    float fx = r.fx * cp - r.ux * sp, fy = r.fy * cp - r.uy * sp, fz = r.fz * cp - r.uz * sp;
    float ux = r.ux * cp + r.fx * sp, uy = r.uy * cp + r.fy * sp, uz = r.uz * cp + r.fz * sp;

    // Behind and above the Pokemon along its own (panned) path frame: in
    // level flight this is the familiar chase camera, and during a loop the
    // camera rides over the top with it (inverted at 180 degrees) instead of
    // spinning around the view axis.
    c->pos = FVec3_New(r.x - fx * dist + ux * lift,
                       r.y - fy * dist + uy * lift,
                       r.z - fz * dist + uz * lift);
    if (c->pos.y < 2.5f) c->pos.y = 2.5f;
    c->target = FVec3_New(r.x + fx * CAM_TARGET_FWD + ux * CAM_TARGET_UP,
                          r.y + fy * CAM_TARGET_FWD + uy * CAM_TARGET_UP,
                          r.z + fz * CAM_TARGET_FWD + uz * CAM_TARGET_UP);

    // Steering banks the camera around the forward axis: f.bank > 0 =
    // banking right, the up vector tilts toward screen-right.  Screen-right
    // (for a view looking along the tangent) is the path's right axis
    // R = F x U, which is (-cos yaw, 0, sin yaw) in level flight and is not
    // changed by the pan rotation.  The boost barrel roll (f.boostRoll) is
    // deliberately left out: the camera does not roll with it.
    float cr = cosf(f.bank), sr = sinf(f.bank);
    float rx = r.fy * r.uz - r.fz * r.uy;
    float ry = r.fz * r.ux - r.fx * r.uz;
    float rz = r.fx * r.uy - r.fy * r.ux;
    c->up = FVec3_New(ux * cr + rx * sr, uy * cr + ry * sr, uz * cr + rz * sr);
}

// C-stick camera orbit (New 3DS; on an original 3DS the KEY_CSTICK_* bits are
// never set, so these offsets stay 0 and flightCamera is used unchanged).
// The C-stick turns the flight camera around the Pokemon: left/right orbit it
// around the player on the world's vertical axis, up/down raise or lower it
// around the camera's right axis.  The orbit is applied on top of the live
// chase camera every frame (see flightCameraOrbit), so the camera keeps
// following the Pokemon while orbited.  Two seconds after the C-stick is
// last touched the offsets ease back to zero, after which the plain chase
// camera tracks the Pokemon again.
struct CameraOrbit {
    float yaw;        // radians about world +Y through the player
    float pitch;      // radians about the camera's right axis (+ = camera up)
    float idle;       // seconds since the C-stick was last moved
    bool  resetting;  // past ORBIT_RESET_DELAY, easing back to 0
};
#define ORBIT_YAW_RATE    2.2f    // rad/s at full C-stick deflection
#define ORBIT_PITCH_RATE  1.6f
#define ORBIT_PITCH_LIMIT 0.85f   // ~49 degrees up or down
#define ORBIT_RESET_DELAY 2.0f    // seconds before the orbit eases back
#define ORBIT_RESET_RATE  6.0f    // ease-back speed (exponential per second)
static CameraOrbit g_orbit;       // the flight camera's current orbit state

// Advances the orbit state from the held C-stick keys: the delay timer resets
// on every frame the stick is moved, and once it has run out for
// ORBIT_RESET_DELAY seconds the offsets decay smoothly to exactly zero.
static void cameraOrbitUpdate(CameraOrbit* o, u32 kHeld, float dt) {
    float ix = 0.0f, iy = 0.0f;
    if (kHeld & KEY_CSTICK_RIGHT) ix += 1.0f;
    if (kHeld & KEY_CSTICK_LEFT)  ix -= 1.0f;
    if (kHeld & KEY_CSTICK_UP)    iy += 1.0f;
    if (kHeld & KEY_CSTICK_DOWN)  iy -= 1.0f;
    if (ix != 0.0f || iy != 0.0f) {
        o->yaw   -= ix * ORBIT_YAW_RATE * dt;    // stick right turns the view right
        o->pitch += iy * ORBIT_PITCH_RATE * dt;  // stick up raises the camera
        if (o->pitch >  ORBIT_PITCH_LIMIT) o->pitch =  ORBIT_PITCH_LIMIT;
        if (o->pitch < -ORBIT_PITCH_LIMIT) o->pitch = -ORBIT_PITCH_LIMIT;
        o->idle = 0.0f;
        o->resetting = false;
    } else {
        o->idle += dt;
        // Only arm the ease-back while there is still an offset to remove, so
        // the state stays settled (resetting == false) once it is back to 0.
        if (o->idle >= ORBIT_RESET_DELAY && (o->yaw != 0.0f || o->pitch != 0.0f))
            o->resetting = true;
    }
    if (o->resetting && (o->yaw != 0.0f || o->pitch != 0.0f)) {
        float k = dt * ORBIT_RESET_RATE;
        if (k > 1.0f) k = 1.0f;
        o->yaw   += (0.0f - o->yaw)   * k;
        o->pitch += (0.0f - o->pitch) * k;
        if (fabsf(o->yaw) < 1e-4f && fabsf(o->pitch) < 1e-4f) {
            o->yaw = 0.0f; o->pitch = 0.0f; o->resetting = false;
        }
    }
}

// Rodrigues rotation of one vector about a unit axis (rx,ry,rz) by the angle
// whose cosine and sine are cs / sn.
static void orbitRotateVec(float* x, float* y, float* z,
                           float rx, float ry, float rz, float cs, float sn) {
    const float vx = *x, vy = *y, vz = *z;
    const float cx = ry * vz - rz * vy;
    const float cy = rz * vx - rx * vz;
    const float cz = rx * vy - ry * vx;
    const float d = (rx * vx + ry * vy + rz * vz) * (1.0f - cs);
    *x = vx * cs + cx * sn + rx * d;
    *y = vy * cs + cy * sn + ry * d;
    *z = vz * cs + cz * sn + rz * d;
}

// Rotates a chase camera (already placed by flightCamera) around `pivot`, the
// Pokemon's position: yaw about world +Y, then pitch about the camera's own
// right axis (R = forward x up), so a positive pitch lifts the camera and
// looks down on the player.  Position, target and up all rotate together, so
// the player stays framed exactly as in the chase view, just seen from
// another side; the camera keeps the 2.5 unit height floor afterwards.
static void cameraOrbitApply(Camera* c, float px, float py, float pz,
                             float yaw, float pitch) {
    if (yaw == 0.0f && pitch == 0.0f) return;
    float ox = c->pos.x - px, oy = c->pos.y - py, oz = c->pos.z - pz;
    float tx = c->target.x - px, ty = c->target.y - py, tz = c->target.z - pz;
    float ux = c->up.x, uy = c->up.y, uz = c->up.z;
    if (yaw != 0.0f) {
        const float cs = cosf(yaw), sn = sinf(yaw);
        float nx = ox * cs + oz * sn, nz = -ox * sn + oz * cs; ox = nx; oz = nz;
        nx = tx * cs + tz * sn; nz = -tx * sn + tz * cs; tx = nx; tz = nz;
        nx = ux * cs + uz * sn; nz = -ux * sn + uz * cs; ux = nx; uz = nz;
    }
    if (pitch != 0.0f) {
        const float fx = tx - ox, fy = ty - oy, fz = tz - oz;
        float rx = fy * uz - fz * uy, ry = fz * ux - fx * uz, rz = fx * uy - fy * ux;
        const float rl = sqrtf(rx * rx + ry * ry + rz * rz);
        if (rl > 1e-6f) {
            rx /= rl; ry /= rl; rz /= rl;
            const float a = -pitch;
            const float cs = cosf(a), sn = sinf(a);
            orbitRotateVec(&ox, &oy, &oz, rx, ry, rz, cs, sn);
            orbitRotateVec(&tx, &ty, &tz, rx, ry, rz, cs, sn);
            orbitRotateVec(&ux, &uy, &uz, rx, ry, rz, cs, sn);
        }
    }
    c->pos = FVec3_New(ox + px, oy + py, oz + pz);
    if (c->pos.y < 2.5f) c->pos.y = 2.5f;
    c->target = FVec3_New(tx + px, ty + py, tz + pz);
    c->up = FVec3_New(ux, uy, uz);
}

// The flight camera with the C-stick orbit on top of it.  flightCamera is
// always recomputed from the current flight state first, so the orbit is a
// pure offset around the Pokemon: it follows the Pokemon every frame while
// flying, while it is orbited, and again once the offsets have returned to 0.
static void flightCameraOrbit(const FlightState& f, float attPitch,
                              const CameraOrbit* o, Camera* c) {
    flightCamera(f, attPitch, c);
    if (o->yaw == 0.0f && o->pitch == 0.0f) return;
    FlightRig r;
    flightRig(f, attPitch, &r);
    cameraOrbitApply(c, r.x, r.y, r.z, o->yaw, o->pitch);
}

// Slow orbit of the island shown on the top screen while the setup menu is
// open: the camera circles the map centre at radius 150 with a gentle height
// wobble and looks at the middle of the island.
static void menuCamera(float t, Camera* c) {
    float a = t * 0.12f;
    c->pos = FVec3_New(cosf(a) * 150.0f * LAND_SCALE,
                       (72.0f + sinf(a * 0.6f) * 10.0f) * LAND_SCALE,
                       sinf(a) * 150.0f * LAND_SCALE);
    c->target = FVec3_New(0.0f, 6.0f * LAND_SCALE, 0.0f);
    c->up = FVec3_New(0.0f, 1.0f, 0.0f);
}

// Stereoscopic 3D eye projection.  iod is the interocular distance and
// STEREO_SCREEN the focal distance in world units: objects at that distance
// from the camera sit on the screen plane (the Pokemon orbits the chase camera
// at about that distance, so it stays near the glass while the island recedes
// behind it).  citro3d expects -iod for the left eye and +iod for the right.
#define STEREO_IOD     0.18f
#define STEREO_SCREEN  6.0f

static void stereoProjection(float iod, C3D_Mtx* out) {
    Mtx_PerspStereoTilt(out, C3D_AngleFromDegrees(50.0f), (float)SCREEN_W / (float)SCREEN_H,
                        1.0f, CAMERA_FAR, iod, STEREO_SCREEN, false);
}

// ---------------------------------------------------------------------------
// Maneuver visual effects: per-frame geometry (boost wind, loop trail/ring)
// ---------------------------------------------------------------------------
// Deterministic hash in 0..1 (same integer mix as lavaLattice) so every
// streak and sparkle keeps its own radius, length, phase and brightness
// without storing particle state between frames.
static float fxHash(int i, int salt) {
    u32 h = (u32)i * 374761393u + (u32)salt * 668265263u + 0x9e3779b9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFFu) / 16777215.0f;
}

static float fxSmooth(float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    return x * x * (3.0f - 2.0f * x);
}

// Screen-right and screen-up unit axes of the camera, used for billboards.
// right = forward x up matches the +X axis of the view matrix built by
// Mtx_LookAt (see tests/host/asset_test.cpp's testLookAt); up is then made
// exactly perpendicular to forward so the quads never shear.
static void fxCameraAxes(const Camera& cam, float* rx, float* ry, float* rz,
                         float* ux, float* uy, float* uz) {
    float fx = cam.target.x - cam.pos.x;
    float fy = cam.target.y - cam.pos.y;
    float fz = cam.target.z - cam.pos.z;
    float fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl < 1e-6f) { fx = 0.0f; fy = 0.0f; fz = 1.0f; fl = 1.0f; }
    fx /= fl; fy /= fl; fz /= fl;
    float ax = cam.up.x, ay = cam.up.y, az = cam.up.z;
    float al = sqrtf(ax * ax + ay * ay + az * az);
    if (al < 1e-6f) { ax = 0.0f; ay = 1.0f; az = 0.0f; al = 1.0f; }
    ax /= al; ay /= al; az /= al;

    float xr = fy * az - fz * ay;
    float yr = fz * ax - fx * az;
    float zr = fx * ay - fy * ax;
    float rl = sqrtf(xr * xr + yr * yr + zr * zr);
    if (rl < 1e-6f) { xr = 1.0f; yr = 0.0f; zr = 0.0f; rl = 1.0f; }
    xr /= rl; yr /= rl; zr /= rl;

    float xu = yr * fz - zr * fy;
    float yu = zr * fx - xr * fz;
    float zu = xr * fy - yr * fx;
    float ul = sqrtf(xu * xu + yu * yu + zu * zu);
    if (ul < 1e-6f) { xu = 0.0f; yu = 1.0f; zu = 0.0f; ul = 1.0f; }
    xu /= ul; yu /= ul; zu /= ul;

    *rx = xr; *ry = yr; *rz = zr;
    *ux = xu; *uy = yu; *uz = zu;
}

// Boost wind: BOOST_FX_STREAKS soft streaks on a converging tunnel around the
// flight axis.  The tunnel is aligned with the path tangent/up from FlightRig
// (not with the barrel roll, because it is air the Pokemon is flying through)
// and sits entirely behind the Pokemon: it starts just behind the player
// (zAhead < 0) and runs back to the chase camera, so no streak is spawned
// ahead of the player.  Each streak slides backward along the axis by phase
// (age * cycles per second), swirls slightly, and shrinks to zero at both
// ends of its travel so respawns never pop.  The whole layer fades in over
// 0.10 s and out over the last 0.42 s of boostFxTimer, which includes the
// BOOST_FX_TAIL after the burst.  Returns the vertex count and writes the
// layer alpha (0..1) to *outAlpha.
static int fxBuildBoost(Vertex* vb, const FlightState& f, const FlightRig& r, float* outAlpha) {
    *outAlpha = 0.0f;
    if (!vb || f.boostFxTimer <= 0.0f) return 0;
    const float total = FLIGHT_BOOST_TIME + BOOST_FX_TAIL;
    float age = total - f.boostFxTimer;
    if (age < 0.0f) age = 0.0f;
    const float env = fxSmooth(age / 0.10f) * fxSmooth(f.boostFxTimer / 0.42f);
    if (env <= 0.002f) return 0;

    // Flight frame: F = path tangent, U = path up, R = F x U (screen right
    // when looking along F from behind).
    float fx = r.fx, fy = r.fy, fz = r.fz;
    float fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl < 1e-6f) { fx = 0.0f; fy = 0.0f; fz = 1.0f; fl = 1.0f; }
    fx /= fl; fy /= fl; fz /= fl;
    float ux = r.ux, uy = r.uy, uz = r.uz;
    float rx = fy * uz - fz * uy;
    float ry = fz * ux - fx * uz;
    float rz = fx * uy - fy * ux;
    float rl = sqrtf(rx * rx + ry * ry + rz * rz);
    if (rl < 1e-6f) { rx = 1.0f; ry = 0.0f; rz = 0.0f; rl = 1.0f; }
    rx /= rl; ry /= rl; rz /= rl;
    ux = ry * fz - rz * fy;
    uy = rz * fx - rx * fz;
    uz = rx * fy - ry * fx;

    const float zAhead = -0.45f;        // spawn just behind the Pokemon (never ahead of it)
    const float zBehind = -3.1f;        // vanish just before the chase camera
    const float span = zAhead - zBehind; // 2.65 world units of travel
    const float cyclesPerSec = 2.9f;    // keeps ~7.7 world units/s of relative wind (span * rate)
    int n = 0;
    for (int i = 0; i < BOOST_FX_STREAKS; ++i) {
        const float hA = fxHash(i, 1), hR = fxHash(i, 2);
        const float hL = fxHash(i, 3), hW = fxHash(i, 4), hS = fxHash(i, 5);
        float phase = hS + age * cyclesPerSec;
        phase -= floorf(phase);
        const float z = zAhead - phase * span;
        const float ahead = (z - zBehind) / span;            // 1 front .. 0 rear
        const float life = fxSmooth((zAhead - z) / 0.75f) * fxSmooth((z - zBehind) / 0.90f);
        if (life <= 0.003f) continue;

        const float angle = hA * 2.0f * FX_PI + age * 0.65f + phase * 0.45f;
        const float ca = cosf(angle), sa = sinf(angle);
        const float rdx = rx * ca + ux * sa;
        const float rdy = ry * ca + uy * sa;
        const float rdz = rz * ca + uz * sa;
        const float radius = (0.85f + 1.45f * hR) * (0.78f + 0.22f * ahead);
        const float cx = r.x + fx * z + rdx * radius;
        const float cy = r.y + fy * z + rdy * radius;
        const float cz = r.z + fz * z + rdz * radius;
        const float halfLen = (0.85f + 1.10f * hL) * (0.35f + 0.65f * life);
        const float halfWid = (0.16f + 0.12f * hW) * (0.40f + 0.60f * life);
        const float v0 = (float)(i % FX_WIND_BANDS) / (float)FX_WIND_BANDS;
        const float v1 = (float)((i % FX_WIND_BANDS) + 1) / (float)FX_WIND_BANDS;
        // u runs along F (streak length), v across the radial (band thickness).
        fxEmitQuad(vb, &n, cx, cy, cz, fx, fy, fz, rdx, rdy, rdz,
                   halfLen, halfWid, 0.0f, 1.0f, v0, v1);
    }
    *outAlpha = 0.66f * env;
    return n;
}

// Loop trail: LOOP_FX_SPARKS camera-facing sparkles at points the Pokemon has
// just flown through on the loop circle (8 degrees apart).  The newest is at
// the Pokemon's current loop angle, older ones shrink toward zero, and the
// trail only exists while loopTimer runs.  Returns the vertex count.
static int fxBuildLoopTrail(Vertex* vb, const FlightState& f, const Camera& cam, float timeSec) {
    if (!vb || f.loopTimer <= 0.0f || f.loopDir == 0) return 0;
    float rx, ry, rz, ux, uy, uz;
    fxCameraAxes(cam, &rx, &ry, &rz, &ux, &uy, &uz);
    const int nMax = LOOP_FX_SPARKS;
    int n = 0;
    for (int k = 0; k < nMax; ++k) {
        // Older trail angle: step backwards along the loop by 8 degrees.
        const float a = f.loopAngle - (float)f.loopDir * 8.0f * (float)k;
        const float along = a * (float)f.loopDir;           // 0..360 on the loop
        if (along <= 0.0f) break;                           // before the loop began
        float x, y, z;
        flightLoopPosition(f, a, &x, &y, &z);
        const float t = (float)k / (float)(nMax - 1);       // 0 newest .. 1 oldest
        const float h = fxHash(k, 11), h2 = fxHash(k, 12);
        float size = (0.38f - 0.27f * t) * (0.65f + 0.55f * h);
        size *= fxSmooth(along / 35.0f);
        size *= 0.86f + 0.14f * sinf(timeSec * 13.0f + (float)k * 1.9f);
        if (size <= 0.004f) continue;
        const float offR = (h - 0.5f) * 0.36f;
        const float offU = (h2 - 0.5f) * 0.36f;
        x += rx * offR + ux * offU;
        y += ry * offR + uy * offU;
        z += rz * offR + uz * offU;
        fxEmitQuad(vb, &n, x, y, z, rx, ry, rz, ux, uy, uz, size, size, 0.0f, 1.0f, 0.0f, 1.0f);
    }
    return n;
}

// Loop ring burst (sky_trip_pointA kiraA_ring + flash).  loopFxTimer spans the
// whole loop plus LOOP_FX_LINGER; the burst phase q = 0..1 starts
// LOOP_FX_PRE seconds before the loop completes (qEnd = PRE/(PRE+LINGER)) and
// ends LOOP_FX_LINGER seconds after it.  The main ring grows from radius 0.55
// to 2.55 and fades in until completion, then fades out; an inner flash peaks
// at completion.  Writes exactly 12 vertices (ring, then flash), or returns 0
// when the burst is not active.  *ringAlpha, *flashAlpha and *flashSize are
// zero when inactive.
static int fxBuildLoopRing(Vertex* vb, const FlightState& f, const FlightRig& r, const Camera& cam,
                           float timeSec, float* ringAlpha, float* flashAlpha, float* flashSize) {
    *ringAlpha = 0.0f; *flashAlpha = 0.0f; *flashSize = 0.0f;
    if (!vb || f.loopFxTimer <= 0.0f) return 0;
    const float total = FLIGHT_LOOP_TIME + LOOP_FX_LINGER;
    const float elapsed = total - f.loopFxTimer;
    const float q = (elapsed - (FLIGHT_LOOP_TIME - LOOP_FX_PRE)) /
                    (LOOP_FX_PRE + LOOP_FX_LINGER);
    if (q <= 0.0f || q >= 1.0f) return 0;

    const float qEnd = LOOP_FX_PRE / (LOOP_FX_PRE + LOOP_FX_LINGER);
    float pre = q / qEnd;
    if (pre > 1.0f) pre = 1.0f;
    float post = (q - qEnd) / (1.0f - qEnd);
    if (post < 0.0f) post = 0.0f;
    if (post > 1.0f) post = 1.0f;
    const float fadeIn = fxSmooth(pre / 0.25f);
    const float fadeOut = 1.0f - fxSmooth(post);
    *ringAlpha = 0.95f * fadeIn * fadeOut;
    *flashAlpha = 0.85f * ((q < qEnd) ? fxSmooth(pre) * fxSmooth(pre) : fadeOut * fadeOut);

    const float radius = 0.55f + 2.0f * sqrtf(q);
    *flashSize = radius * 0.55f + 0.15f;

    float rx, ry, rz, ux, uy, uz;
    fxCameraAxes(cam, &rx, &ry, &rz, &ux, &uy, &uz);
    // Slow spin of the 8-lobed ring so the star points travel around.
    const float spin = timeSec * 0.90f + q * 1.20f;
    const float cs = cosf(spin), sn = sinf(spin);
    const float rrx = rx * cs + ux * sn, rry = ry * cs + uy * sn, rrz = rz * cs + uz * sn;
    const float rux = -rx * sn + ux * cs, ruy = -ry * sn + uy * cs, ruz = -rz * sn + uz * cs;
    int n = 0;
    fxEmitQuad(vb, &n, r.x, r.y, r.z, rrx, rry, rrz, rux, ruy, ruz,
               radius, radius, 0.0f, 1.0f, 0.0f, 1.0f);
    fxEmitQuad(vb, &n, r.x, r.y, r.z, rx, ry, rz, ux, uy, uz,
               *flashSize, *flashSize, 0.0f, 1.0f, 0.0f, 1.0f);
    return n;
}

// Draws both maneuver effect layers over the finished flight scene.  The
// boost layer is drawn first, then the loop trail (both under the ring flash).
// Buffers are rewritten and flushed only while their effect is active; with
// neither effect running this returns immediately (no per-frame cost).
static void drawFlightFx(const C3D_Mtx* view, const Camera& cam, const FlightState& f,
                         const FlightRig& r, float timeSec) {
    if (!g_boostFxVbo && !g_loopFxVbo) return;
    if (f.boostFxTimer <= 0.0f && f.loopFxTimer <= 0.0f && f.loopTimer <= 0.0f) return;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locModelView, view);

    if (g_boostFxVbo && g_fxWindTex.ok && f.boostFxTimer > 0.0f) {
        float alpha = 0.0f;
        const int n = fxBuildBoost(g_boostFxVbo, f, r, &alpha);
        if (n > 0) {
            GSPGPU_FlushDataCache(g_boostFxVbo, (u32)n * (u32)sizeof(Vertex));
            fxDrawBatch(g_boostFxVbo, 0, n, &g_fxWindTex, 0.74f, 0.90f, 1.0f, alpha);
        }
    }

    if (g_loopFxVbo && (f.loopTimer > 0.0f || f.loopFxTimer > 0.0f)) {
        const int trail = fxBuildLoopTrail(g_loopFxVbo, f, cam, timeSec);
        float ringAlpha = 0.0f, flashAlpha = 0.0f, flashSize = 0.0f;
        const int ringVerts = fxBuildLoopRing(g_loopFxVbo + LOOP_FX_SPARKS * 6, f, r, cam,
                                              timeSec, &ringAlpha, &flashAlpha, &flashSize);
        (void)flashSize;
        if (trail > 0 || ringVerts > 0) {
            const int used = LOOP_FX_SPARKS * 6 + ringVerts;
            GSPGPU_FlushDataCache(g_loopFxVbo, (u32)used * (u32)sizeof(Vertex));
            if (trail > 0)
                fxDrawBatch(g_loopFxVbo, 0, trail, &g_fxSparkTex, 0.80f, 0.92f, 1.0f, 0.86f);
            if (ringVerts > 0) {
                const int ringFirst = LOOP_FX_SPARKS * 6;
                fxDrawBatch(g_loopFxVbo, ringFirst, 6, &g_fxRingTex,
                            0.95f, 0.98f, 1.0f, ringAlpha);
                fxDrawBatch(g_loopFxVbo, ringFirst + 6, 6, &g_fxSparkTex,
                            0.86f, 0.95f, 1.0f, flashAlpha);
            }
        }
    }
}

// Draws one eye of the top-screen scene for the current game state with the
// given camera and projection: the sky backdrop with its alpha-blended cloud
// rings, the ocean plane, the landmass with its overlays and crater lava
// pool, and the Pokemon with its rider in flight.  `timeSec` drives the lava
// scroll and pulse and the
// sea_b water scroll (v24).  Called once
// for the left eye and, when stereoscopic 3D is on, again with the
// right-eye projection.
static void renderScene(const Game* g, const Camera& cam, C3D_Mtx* proj, float timeSec) {
    const Theme* th = &kThemes[g->timeSel];

    C3D_Mtx view;
    Mtx_LookAt(&view, cam.pos, cam.target, cam.up, false);

    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_locProjection, proj);
    setLight(th->lx, th->ly, th->lz);

    // Draw order (v16): the sky dome first (backdrop, then the blended cloud
    // rings; depth GPU_ALWAYS, no depth write, so it never hides anything and
    // cannot be depth-tested against terrain), then the opaque land chunks,
    // then the ocean.  The ocean used to be
    // drawn before the land; drawing it after the land lets the depth test
    // reject the sea hidden under the island before the sea_b tile is sampled
    // (the land's own sea patch is hidden at load, see sceneInit, so nothing
    // coplanar with the ocean is left in the land pass).  The blended layers
    // follow on top.
    Frustum fr;
    frustumFromPV(&fr, &view, proj);

    // Sky dome (unlit, no depth writes), centred on the camera: first the
    // opaque backdrop group (mat2, the gradient built for the chosen time of
    // day), then the two cloud ring layers (mat0/mat1, v1.4) alpha-blended
    // over it.  Both are drawn before the land and ocean so anything nearer
    // hides the part of the rings behind or below the horizon.
    if (g_skyBackdropGroup >= 0 && g_skyBackdropGroup < g_sky.groupCount)
        g_sky.groups[g_skyBackdropGroup].tex = kSkyTexSlot[g->timeSel];
    drawModel(&g_sky, &view, cam.pos.x, cam.pos.y, cam.pos.z, th, 0, true);
    drawSkyClouds(&g_sky, &view, cam.pos.x, cam.pos.y, cam.pos.z, th);
    // v2.0: flat far-sea fill up to the true horizon (see drawOceanHorizon).
    drawOceanHorizon(&view, proj, cam, th);

    // Sea_b.png scroll (v24, the game's material animation): advance the ocean
    // and the inland water UVs before drawing them, once per frame.
    waterScrollUpdate(timeSec);
    shipWakeUpdate(timeSec);

    // Opaque landmass (frustum-culled tile chunks, sunken coastal skirt and
    // all), then the open ocean out to the horizon depth-tested against it.
    drawLand(&view, &fr, th, 0);
    drawOcean(&view, cam.pos.x, cam.pos.z, th);
    // Dewford ferry (v1.8): opaque hull over the ocean, wake plane below.
    drawShip(&view, timeSec, th, 0);

    // Transparent land overlay layers (alpha-tested/blended over the scene).
    drawLand(&view, &fr, th, 1);
    drawShip(&view, timeSec, th, 1);
    // Glowing lava pool inside the volcano crater, above the crater floor.
    drawLava(&view, timeSec, th);

    // Player and Pokemon, only while flying.  The setup menu is a pure
    // 2D menu on the bottom screen over the slowly orbiting scenery; the
    // characters have no place hovering in front of that camera.
    if (g->state != APP_FLYING) {
        drawVolcanoFx(&view, cam);
        return;
    }
    const FlightState& f = g->flight;
    FlightRig r;
    flightRig(f, g_attPitch, &r);

    int pokeId = selectedPokemonChar(g), riderId = selectedPlayerChar(g);
    Character* poke = &g_ch[pokeId];
    Character* rider = &g_ch[riderId];
    if (poke->ok && rider->ok) {
        // The Pokemon and its rider share one roll: the steering bank plus
        // the 360-degree barrel roll of a boost burst (f.boostRoll).  The
        // rider sits on the Pokemon's back: same scale, no X/Z offset, at one
        // fixed seat point (0, seatY, 0) per rider that never depends on the
        // clip or frame (riderSeatHeight), so the rider keeps the exact same
        // spot on the back through every animation.  The seat lives in
        // Pokemon model space, so the rider follows yaw, pitch (loops), bank
        // and the boost roll rigidly.
        float roll = f.bank + f.boostRoll;
        float seatY = riderSeatHeight(poke, rider);
        float rx, ry, rz;
        charPointWorld(r.x, r.y, r.z, f.yaw, r.pitch, roll,
                       0.0f, seatY, 0.0f, &rx, &ry, &rz);
        drawCharacter(poke, &view, r.x, r.y, r.z, f.yaw, r.pitch, roll, th, 0);
        drawCharacter(poke, &view, r.x, r.y, r.z, f.yaw, r.pitch, roll, th, 1);
        drawCharacter(rider, &view, rx, ry, rz, f.yaw, r.pitch, roll, th, 0);
        drawCharacter(rider, &view, rx, ry, rz, f.yaw, r.pitch, roll, th, 1);
    }

    // Maneuver effects (v14) go over the finished scene: boost wind streaks
    // (A/B), loop sparkle trail and completion ring (R/L).  Drawn additively
    // without depth test, so they stay visible around the Pokemon even when
    // the terrain or the characters are in front of them.
    drawFlightFx(&view, cam, f, r, timeSec);

    // Volcano smoke and embers last (alpha blended / additive, depth tested
    // without depth writes), so they rise out of the crater in the menu too
    // and correctly pass in front of or behind the flying characters.
    drawVolcanoFx(&view, cam);
}

// ---------------------------------------------------------------------------
// Bottom screen status helpers
// ---------------------------------------------------------------------------
// Short label for the bottom-screen Anim line: the clip name after the last
// '_' (e.g. "pmflip01" from "may_pmflip01"), or "-" when no clip is set.
static const char* clipShortName(const AnimSet* set, const AnimState* st) {
    if (!set || !set->ok || st->clip < 0 || st->clip >= set->clipCount) return "-";
    const char* name = set->clips[st->clip].name;
    const char* us = strrchr(name, '_');
    return us ? us + 1 : name;
}

// Bottom-screen character status during flight: whether the Pokemon and
// rider loaded, which clips are playing, and the Build stamp (with the
// rider's fixed seat height) so a stale .3dsx on the SD card is easy to spot.
// Fills three lines of at most GAME_HUD_COLS characters and returns 3.  The
// missing-model detail lives on the setup menu's "Missing asset:" line; flight
// only says "missing" so the line fits the 40-column bottom screen.
static int formatCharacterLines(const Game* g, char lines[][GAME_HUD_COLS + 1]) {
    int pokeId = selectedPokemonChar(g), riderId = selectedPlayerChar(g);
    const Character& p = g_ch[pokeId];
    const Character& r = g_ch[riderId];
    snprintf(lines[0], GAME_HUD_COLS + 1, "  Pokemon: %s   Rider: %s",
             p.ok ? "drawing" : "missing", r.ok ? "drawing" : "missing");
    snprintf(lines[1], GAME_HUD_COLS + 1, "  Anim: %s / %s",
             p.ok ? clipShortName(&p.anim, &g_anim[pokeId]) : "-",
             r.ok ? clipShortName(&r.anim, &g_anim[riderId]) : "-");
    // Build stamp visible during flight (the setup menu's World: line carries
    // the same tag), so a stale .3dsx copied to the SD card is easy to spot.
    snprintf(lines[2], GAME_HUD_COLS + 1, "  Build: 3D v2.0   seat %.2f (fixed)", r.seatY);
    return 3;
}

static void printCharacterLine(const Game* g) {
    char lines[3][GAME_HUD_COLS + 1];
    const int n = formatCharacterLines(g, lines);
    for (int i = 0; i < n; ++i) printf("%s\n", lines[i]);
}

// Bottom-screen frame timing while flying (see the main loop for what each
// column measures), as three lines of at most GAME_HUD_COLS characters:
//   line 1: fps (whole loop period) and cpu / wait / draw in ms
//   line 2: cpu split into logic / pose / hud
//   line 3: pose split into nrm (creased normals) / vbo (position writes) /
//           flush (GSP cache flush of the VBOs)
// `wait` covers the vblank wait plus any time the GPU is still busy with the
// previous frame, so a large `wait` with a small `cpu` means the renderer /
// GPU is the limit, while a large `cpu` means the 3DS CPU is; the split then
// says which part of the CPU frame it is.
static int formatPerfLines(char lines[][GAME_HUD_COLS + 1]) {
    snprintf(lines[0], GAME_HUD_COLS + 1, "  %2.0ffps cpu%5.1f wait%5.1f draw%5.1f",
             g_perf.fps, g_perf.cpuMs, g_perf.waitMs, g_perf.drawMs);
    snprintf(lines[1], GAME_HUD_COLS + 1, " logic%5.1f pose%5.1f hud%5.1f ms",
             g_perf.logicMs, g_perf.poseMs, g_perf.hudMs);
    snprintf(lines[2], GAME_HUD_COLS + 1, " skin%5.1f vbo%5.1f flush%5.1f",
             g_perf.skinMs, g_perf.vboMs, g_perf.flushMs);
    return 3;
}

static void printPerfLine(void) {
    char lines[3][GAME_HUD_COLS + 1];
    const int n = formatPerfLines(lines);
    for (int i = 0; i < n; ++i) printf("%s\n", lines[i]);
}

// --- Direct bottom-screen text for the flight HUD ---------------------------
// libctru's printf console calls gfxFlushBuffers() (a write-back cache flush
// of the top and bottom framebuffers through the GSP service, two synchronous
// IPC round trips each) after every '\n' and after consoleClear(), so the
// ~20-line flight HUD issued dozens of them per redraw at 10 Hz.  In flight
// the HUD lines are therefore drawn straight into the bottom framebuffer with
// the console's own 8x8 font (same glyphs, pixel layout and colours) and the
// buffer is flushed once per redraw.  The printf helpers above stay for the
// setup menu, which only redraws on input, and as the fallback when the
// console framebuffer is not available (host tests, console init failure).
static u16* g_hudFb = NULL;
static const u8* g_hudFont = NULL;
#define HUD_PIXELS (320 * 240)      // bottom-screen framebuffer size in u16 pixels
#define HUD_ROWS 30                 // 240 px / 8 px tall glyphs
#define HUD_SCREEN_STRIDE 240       // framebuffer is stored column-major (240 px)
#define HUD_FG_COLOR 0xC618u        // console colour 7: RGB565(192,192,192)
#define HUD_BG_COLOR 0x0000u        // console colour 0: black
// v1.1: full-screen clear needed on the next redraw (e.g. after the setup
// menu used the console).  v1.3: row-level diffing - the text of the last
// redraw is kept so rows whose text did not change are not redrawn at all,
// and only the rows that do change are cleared across the full screen width.
static char g_hudPrevText[HUD_ROWS][GAME_HUD_COLS + 1];
static int  g_hudPrevRows = 0;
static bool g_hudPrevValid = false;
static bool g_hudFullClear = true;
// v1.3: prebuilt glyph bitmaps, 8 u64 per character: entry [c] holds the 8
// pixels of glyph column c packed as eight RGB565 values in framebuffer order
// (column-major: the 8 pixels of one glyph column are contiguous), so a glyph
// is 8 aligned 64-bit stores instead of 64 conditional 16-bit stores.
static u64 g_hudGlyphBits[256][8];
// Distance between two framebuffer columns in u64 units (240 u16 = 30 u64).
#define HUD_COL_U64 (HUD_SCREEN_STRIDE * sizeof(u16) / sizeof(u64))

static void hudInit(void) {
    const PrintConsole* pc = consoleGetDefault();
    if (pc && pc->consoleInitialised && pc->frameBuffer && pc->font.gfx &&
        pc->windowWidth >= GAME_HUD_COLS) {
        g_hudFb = pc->frameBuffer;
        g_hudFont = pc->font.gfx;
        // Build the packed glyph bitmaps from the console font: font byte
        // b[7] is the top pixel row, and in the column-major framebuffer the
        // 8 pixels of one glyph column run top (lowest address) to bottom.
        for (int ch = 0; ch < 256; ++ch) {
            const u8* b = g_hudFont + (size_t)ch * 8;
            for (int i = 0; i < 8; ++i) {
                const u8 mask = (u8)(0x80u >> i);
                u64 w = 0;
                for (int k = 0; k < 8; ++k)
                    if (b[7 - k] & mask) w |= (u64)HUD_FG_COLOR << (16 * k);
                g_hudGlyphBits[ch][i] = w;
            }
        }
    }
}

// Clears the whole bottom screen to the console background colour.  The
// framebuffer holds RGB565 pixels and black is 0x0000, so a zero fill works.
static void hudClear(void) {
    memset(g_hudFb, 0, (size_t)HUD_PIXELS * sizeof(u16));
}

// Clears one 8-pixel-tall text row across the full 320-pixel width of the
// column-major framebuffer (v1.1's hudClearRows only zeroed the first
// framebuffer column of every 8-pixel text cell, leaving the other 7 behind).
// The 8 pixels of a row inside one framebuffer column are contiguous and the
// address is 16-byte aligned, so two 64-bit stores per column suffice.
static void hudClearRow(int row) {
    if (row < 0 || row >= HUD_ROWS) return;
    u64* q = (u64*)&g_hudFb[HUD_SCREEN_STRIDE - (row + 1) * 8];
    for (int x = 0; x < 320; ++x, q += HUD_COL_U64) { q[0] = 0; q[1] = 0; }
}

// The setup menu prints through the console; make the next flight HUD redraw
// clear the whole bottom screen once so no menu text survives underneath it.
static void hudQueueFullClear(void) {
    g_hudFullClear = true;
}

// One 8x8 glyph from the prebuilt bitmap table: 8 aligned 64-bit stores, one
// per glyph column, at the same framebuffer addresses as v1.1's hudGlyph
// (column-major: pixel (x, y) sits at x * 240 + (239 - y); the glyph's top
// pixel row is at offset 240 - (row + 1) * 8).
static void hudGlyph(int col, int row, u8 ch) {
    u64* q = (u64*)&g_hudFb[(col * 8) * HUD_SCREEN_STRIDE + (HUD_SCREEN_STRIDE - (row + 1) * 8)];
    const u64* g = g_hudGlyphBits[ch];
    for (int i = 0; i < 8; ++i) q[i * HUD_COL_U64] = g[i];
}

// Clears one text row and draws `s` into it (spaces are skipped: the row was
// just cleared, and anything past the end of `s` is cleared too).
static void hudDrawRow(int row, const char* s) {
    if (row < 0 || row >= HUD_ROWS) return;
    hudClearRow(row);
    for (int c = 0; c < GAME_HUD_COLS && s[c]; ++c)
        if (s[c] != ' ') hudGlyph(c, row, (u8)s[c]);
}

// v1.8: lower-screen map strip, after the original Soaring lower layout
// (skytrip_lower.bclyt: RootPane 320x240, picture "map" 320x240, picture
// "hero" 30x30 centred at 0,0).  That layout is a CGFX/BCLYT file for the
// game's own 2D engine and the map bitmap it names is not stored in a usable
// form, so the engine's text HUD re-creates the same idea with the glyphs it
// already draws: a map centred on the player with the player's marker ('@')
// always at the middle of the strip.  The strip is 40 glyph columns by 4
// rows (the console rows the text HUD leaves free) and one cell is
// HUD_MAP_CELL (28) world units, so it spans +-560 units in X and +-56 in Z
// around the player - deliberately inside the +-576-unit collision grid the
// heights come from.  Each cell samples
// the land height field: ' ' water, '.' land, '^' high ground (>= 60), and
// the ferry 'F' while it is inside the strip.
#define HUD_MAP_ROWS 4
#define HUD_MAP_CELL 28.0f
static int formatMapLines(const Game* g, float timeSec, char lines[][GAME_HUD_COLS + 1]) {
    const FlightState& f = g->flight;
    int px = (int)floorf(f.x / HUD_MAP_CELL);
    int pz = (int)floorf(f.z / HUD_MAP_CELL);
    float sx, sy, sz, syaw;
    shipPose(timeSec, &sx, &sy, &sz, &syaw);
    (void)sy; (void)syaw;
    int fx = (int)floorf(sx / HUD_MAP_CELL), fz = (int)floorf(sz / HUD_MAP_CELL);
    const int cols = GAME_HUD_COLS, rows = HUD_MAP_ROWS;
    const int cc = cols / 2, cr = rows / 2;   // hero cell, centred like "hero" in the layout
    for (int r = 0; r < rows; ++r) {
        // Row 0 is the northern edge (+Z) so the map reads with north up.
        int cz = pz + (cr - r);
        for (int c = 0; c < cols; ++c) {
            int cx = px + (c - cc);
            char ch = ' ';
            if (c == cc && r == cr) ch = '@';
            else if (cx == fx && cz == fz) ch = 'F';
            else {
                float wx = ((float)cx + 0.5f) * HUD_MAP_CELL;
                float wz = ((float)cz + 0.5f) * HUD_MAP_CELL;
                // The height grid stops at +-WORLD_HALF_EXTENT; beyond it the
                // lookup would clamp to the edge cell, so treat it as open sea.
                if (fabsf(wx) <= WORLD_HALF_EXTENT && fabsf(wz) <= WORLD_HALF_EXTENT) {
                    float h = World_TerrainHeight(wx, wz);
                    if (h > 0.0f) ch = h >= 60.0f ? '^' : '.';
                }
            }
            lines[r][c] = ch;
        }
        lines[r][cols] = '\0';
    }
    return rows;
}

// Draws the flight HUD (game lines, then the character status and the perf
// readout) into the bottom framebuffer and flushes it to the GPU once.  Rows
// whose text matches the previous redraw are left alone (v1.3).
static void drawFlightHud(const Game* g, float timeSec) {
    if (!g_hudFb || !g_hudFont) {
        Game_DrawFlight(g);
        printCharacterLine(g);
        printPerfLine();
        return;
    }
    char lines[HUD_ROWS][GAME_HUD_COLS + 1];
    memset(lines, 0, sizeof(lines));
    int n = Game_FormatFlight(g, lines, GAME_HUD_MAX_LINES);
    if (n + 6 <= GAME_HUD_MAX_LINES) {
        n += formatCharacterLines(g, &lines[n]);
        n += formatPerfLines(&lines[n]);
    }
    // v1.8: the map strip lives in the four free console rows at the bottom
    // of the lower screen (see formatMapLines).
    if (n <= HUD_ROWS - HUD_MAP_ROWS) {
        int base = HUD_ROWS - HUD_MAP_ROWS;
        while (n < base) { lines[n][0] = '\0'; ++n; }
        n += formatMapLines(g, timeSec, &lines[base]);
    }
    if (g_hudFullClear) {
        hudClear();
        g_hudFullClear = false;
        g_hudPrevValid = false;
    }
    const int prevRows = g_hudPrevValid ? g_hudPrevRows : 0;
    const int maxRows = n > prevRows ? n : prevRows;
    for (int i = 0; i < maxRows; ++i) {
        if (i >= n) {
            // Row is no longer used: clear the glyphs of the previous redraw.
            hudClearRow(i);
            g_hudPrevText[i][0] = '\0';
        } else if (!g_hudPrevValid || strcmp(g_hudPrevText[i], lines[i]) != 0) {
            hudDrawRow(i, lines[i]);
            memcpy(g_hudPrevText[i], lines[i], (size_t)GAME_HUD_COLS + 1);
            g_hudPrevText[i][GAME_HUD_COLS] = '\0';
        }
    }
    g_hudPrevRows = n;
    g_hudPrevValid = true;
    // One cache flush for the whole bottom framebuffer (153,600 bytes); this
    // replaces the printf console's per-line gfxFlushBuffers() in flight.
    GSPGPU_FlushDataCache(g_hudFb, (u32)(HUD_PIXELS * sizeof(u16)));
}

static void printStatusLine(const Game* g) {
    // Spell out which stage of the 3D setup failed, so the bottom screen shows
    // at a glance whether a blank top screen is a missing file or a GPU issue.
    const char* world = "3D v2.0";
    if (!g_c3dOk)        world = "unavailable (GPU init)";
    else if (!g_target)  world = "unavailable (render target)";
    else if (!g_dvlb)    world = "unavailable (shader)";
    else if (!g_land.ok) world = "unavailable (land model)";
    else if (!g_sky.ok)  world = "3D v2.0 (sky dome missing)";
    printf("\n  World: %s   Audio: %s\n", world, g_audioOk ? "on" : "off");
    printCharacterLine(g);
    printf("  Music: %s\n", g_music.loaded ? "playing" : "not playing");
    if (g_landFixNote[0]) printf("  Land: corrected (%s)\n", g_landFixNote);
    if (g_missingCount > 0) {
        printf("  Missing asset: %s%s\n",
               g_firstMissing, g_missingCount > 1 ? " +more" : "");
        printf("  Looked in: %.36s\n", g_baseDir);
    }
}

// ---------------------------------------------------------------------------
// Main loop
//
// Resolves the asset base folder from argv[0], starts the 3D scene and audio,
// then runs the 3DS main loop: read input, step the game logic, play the
// frame's events as sound effects, switch the soundtrack, advance and pose
// the characters, redraw the bottom-screen HUD, render the top screen (both
// eyes when stereoscopic 3D is on) and update the smoothed perf counters.
// On exit it stops audio and frees every character and model buffer.
// ---------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    (void)argc;

    // Assets live next to the .3dsx (models/, gfx/, audio/).
    if (argv && argv[0] && argv[0][0]) {
        const char* a = argv[0];
        int cut = -1;
        for (int i = 0; a[i]; ++i) if (a[i] == '/' || a[i] == '\\') cut = i;
        if (cut >= 0 && (size_t)(cut + 1) < sizeof(g_baseDir)) {
            memcpy(g_baseDir, a, (size_t)cut + 1);
            g_baseDir[cut + 1] = '\0';
        }
    }

    // Target hardware is the original 3DS/2DS, so no New 3DS clock/L2 speedup
    // is requested; the game runs at the standard clock.
    gfxInitDefault();
    consoleInit(GFX_BOTTOM, NULL);
    hudInit();   // bottom framebuffer + console font for the direct flight HUD

    Game g;
    Game_Init(&g);

    sceneInit();
    audioInit();

    float menuTime = 0.0f;
    float sceneTime = 0.0f;   // drives the lava pool scroll and pulse
    float hudTimer = 0.0f;
    u64 lastTime = osGetTime();
    u64 perfPrevFrame = (u64)svcGetSystemTick();

    printf("  SOARING\n  Loading...\n");

    while (aptMainLoop()) {
        u64 frameStart = (u64)svcGetSystemTick();
        g_profSkinTicks = g_profVboTicks = g_profFlushTicks = 0;   // Perf breakdown
        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();
        if (kDown & KEY_START) break;

        u64 now = osGetTime();
        float dt = (float)(now - lastTime) * 0.001f;
        lastTime = now;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.05f) dt = 0.05f;
        sceneTime += dt;
        volcanoFxUpdate(dt);   // volcano smoke and embers (v19)
        if (sceneTime > 1000.0f) sceneTime -= 1000.0f;   // keep trig/UV math small

        circlePosition cp;
        hidCircleRead(&cp);
        float cpadX = (float)cp.dx / 156.0f;
        float cpadY = (float)cp.dy / 156.0f;

        Game_ClearEvents(&g);
        bool wasMenu = (g.state == APP_MENU);
        if (g.state == APP_MENU) {
            Game_HandleMenuInput(&g, kDown);
        }
        // The button that confirmed the last menu screen is still counted as
        // held on the frame flight starts; remember it so it does not count as
        // a fresh tap for the loop/boost triggers.
        if (wasMenu && g.state == APP_FLYING) g.flight.prevHeld = kHeld;
        if (g.state == APP_FLYING) {
            if (!Game_HandleFlightInput(&g, kDown)) {
                Game_UpdateFlight(&g, kHeld, cpadX, cpadY, wasMenu ? 0.0f : dt);
            }
        }

        // --- Sound effects from this frame's events ------------------------
        if (g.evtMove)       sfxPlay(SFX_MOVE);
        if (g.evtConfirm)    sfxPlay(SFX_CONFIRM);
        if (g.evtBack)       sfxPlay(SFX_BACK);
        if (g.evtStartFlight) sfxPlay(SFX_START);
        if (g.evtRestartFlight) sfxPlay(SFX_BACK);
        if (g.evtBoostStart) sfxPlay(SFX_BOOST_ON);
        if (g.evtBoostStop)  sfxPlay(SFX_BOOST_OFF);
        if (g.evtLoopUp)     sfxPlay(SFX_LOOP_UP);
        if (g.evtLoopDown)   sfxPlay(SFX_LOOP_DOWN);
        if (g.state == APP_FLYING) {
            // Play the climb/dive tone once per press rather than every frame.
            if (kDown & KEY_X) sfxPlay(SFX_CLIMB);
            if (kDown & KEY_Y) sfxPlay(SFX_DIVE);
        }

        // --- Music: silent in the setup menu, starts with the flight -------
        // The menu stays quiet while the player picks a trainer, Pokemon and
        // time of day; the soundtrack for the chosen time starts as soon as
        // the flight begins and stops again if Select returns to the menu.
        int wantMusic = (g.state == APP_FLYING) ? ((g.timeSel == TIME_NIGHT) ? 1 : 0) : -1;
        if (g_audioOk && wantMusic != g_musicIndex) {
            if (wantMusic < 0) {
                musicStop();
                g_musicIndex = -1;
            } else {
                musicStart(wantMusic);
            }
        }

        // --- Characters: clip choice, animation playback and skinning ------
        bool flying = (g.state == APP_FLYING);
        // Nose pitch follows X / Y (positive = nose up, see drawCharacter);
        // the bank used by the renderer comes from the flight state (f.bank),
        // which is smoothed from Circle Pad steering.
        float targetPitch = 0.0f;
        if (flying) {
            if (kHeld & KEY_X) targetPitch = 0.35f;    // nose up while climbing
            if (kHeld & KEY_Y) targetPitch = -0.35f;   // nose down while diving
        }
        float attStep = dt * 8.0f;
        if (attStep > 1.0f) attStep = 1.0f;
        g_attPitch += (targetPitch - g_attPitch) * attStep;

        // C-stick camera orbit (New 3DS only; the KEY_CSTICK_* bits are never
        // set on an original 3DS): while flying, left/right/up/down swing the
        // camera around the Pokemon, and after 2 s without C-stick input the
        // orbit eases back to the normal chase view.  The menu has no orbit.
        if (flying) cameraOrbitUpdate(&g_orbit, kHeld, dt);
        else        g_orbit = CameraOrbit();

        const char* action = chooseAction(&g, kHeld, cpadX, flying);
        // One-shot maneuver clips are paced to end with the maneuver itself.
        float fitDuration = 0.0f;
        if (strcmp(action, "pmflip01") == 0) fitDuration = FLIGHT_LOOP_TIME;
        else if (strcmp(action, "speedup01") == 0) fitDuration = FLIGHT_BOOST_TIME;
        int pokeId = selectedPokemonChar(&g), riderId = selectedPlayerChar(&g);
        const AnimClip* pokeClip = animAdvance(&g_ch[pokeId], &g_anim[pokeId], action, dt, fitDuration);
        const AnimClip* riderClip = animAdvance(&g_ch[riderId], &g_anim[riderId], action, dt, fitDuration);
        // Perf breakdown marker: everything up to here is the "logic" part of
        // the cpu window (input, game state, sound events, clip advance).
        u64 logicT = (u64)svcGetSystemTick();
        // The characters are only drawn in flight, so only pose them there.
        // A clip change crossfades over ANIM_BLEND_TIME; otherwise the pose
        // is only re-skinned when the 30 fps animation frame changes.
        if (flying) {
            animPoseIfChanged(&g_ch[pokeId], pokeClip, &g_anim[pokeId], dt);
            animPoseIfChanged(&g_ch[riderId], riderClip, &g_anim[riderId], dt);
        }
        // Perf breakdown marker: logicT..poseT is the "pose" part (sampling,
        // skinning, creased normals, VBO write + cache flush) and poseT..end
        // is the "hud" part (bottom-screen text).
        u64 poseT = (u64)svcGetSystemTick();

        // --- Bottom screen HUD ---------------------------------------------
        if (g.state == APP_MENU) {
            menuTime += dt;
            hudQueueFullClear();
            if (g.needsRedraw) {
                Game_DrawMenu(&g);
                printStatusLine(&g);
                g.needsRedraw = false;
            }
        } else {
            hudTimer += dt;
            if (hudTimer >= 0.1f || g.needsRedraw) {
                hudTimer = 0.0f;
                drawFlightHud(&g, sceneTime);
                g.needsRedraw = false;
            }
        }

        // --- Top screen 3D scene -------------------------------------------
        u64 logicDone = (u64)svcGetSystemTick();
        u64 perfWait = 0, perfDraw = 0;
        if (g_c3dOk) {
            Camera cam;
            if (g.state == APP_FLYING) flightCameraOrbit(g.flight, g_attPitch, &g_orbit, &cam);
            else                        menuCamera(menuTime, &cam);

            u64 beginT0 = (u64)svcGetSystemTick();
            bool began = C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            u64 beginT1 = (u64)svcGetSystemTick();
            perfWait = beginT1 - beginT0;
            if (began) {
                if (g_target) {
                    // Stereoscopic 3D follows the 3D slider: full parallax at 1,
                    // none at 0 (the right eye is then skipped completely).
                    float slider = g_stereoOk ? osGet3DSliderState() : 0.0f;
                    if (slider < 0.0f) slider = 0.0f;
                    if (slider > 1.0f) slider = 1.0f;
                    bool stereo = g_stereoOk && g_targetRight && slider > 0.02f;
                    C3D_Mtx projL, projR;
                    if (stereo) stereoProjection(-STEREO_IOD * slider, &projL);
                    else        Mtx_Copy(&projL, &g_projection);
                    C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, kThemes[g.timeSel].clear, 0);
                    C3D_FrameDrawOn(g_target);
                    renderScene(&g, cam, &projL, sceneTime);
                    if (stereo) {
                        stereoProjection(STEREO_IOD * slider, &projR);
                        C3D_RenderTargetClear(g_targetRight, C3D_CLEAR_ALL, kThemes[g.timeSel].clear, 0);
                        C3D_FrameDrawOn(g_targetRight);
                        renderScene(&g, cam, &projR, sceneTime);
                    }
                }
                // Every GPU-read buffer (VBOs, textures, music/SFX) is flushed
                // when it is written, so only the command list needs flushing
                // here.  FrameEnd(0) would instead flush the whole linear heap
                // (textures, models and audio: many megabytes) on every frame.
                C3D_FrameEnd(GX_CMDLIST_FLUSH);
                perfDraw = (u64)svcGetSystemTick() - beginT1;
            }
        } else {
            gspWaitForVBlank();
        }

        // --- Frame timing for the bottom-screen perf line ------------------
        // fps  : whole loop period (includes vblank and GPU back-pressure)
        // cpu  : everything before C3D_FrameBegin; split into
        //          logic : input, game state, sound events, clip advance
        //          pose  : animation sampling, skinning, normals, VBO flush
        //                  (nrm = creased normals, vbo = position writes,
        //                   flush = GSP cache flush of the written VBOs)
        //          hud   : bottom-screen text
        // wait : time blocked inside C3D_FrameBegin (next vblank + GPU queue)
        // draw : recording the command list and submitting it in FrameEnd
        float periodMs = ticksToMs(frameStart - perfPrevFrame);
        perfPrevFrame = frameStart;
        if (periodMs > 0.01f) {
            float fps  = 1000.0f / periodMs;
            float cpu  = ticksToMs(logicDone - frameStart);
            float wait = ticksToMs(perfWait);
            float draw = ticksToMs(perfDraw);
            float logicMs = ticksToMs(logicT - frameStart);
            float poseMs  = ticksToMs(poseT - logicT);
            float hudMs   = ticksToMs(logicDone - poseT);
            float skinMs  = ticksToMs(g_profSkinTicks);
            float vboMs   = ticksToMs(g_profVboTicks);
            float flushMs = ticksToMs(g_profFlushTicks);
            if (g_perf.fps <= 0.0f) {
                g_perf.fps = fps; g_perf.cpuMs = cpu;
                g_perf.waitMs = wait; g_perf.drawMs = draw;
                g_perf.logicMs = logicMs; g_perf.poseMs = poseMs; g_perf.hudMs = hudMs;
                g_perf.skinMs = skinMs; g_perf.vboMs = vboMs; g_perf.flushMs = flushMs;
            } else {
                const float a = 0.15f;   // smooth the 10 Hz readout
                g_perf.fps     += (fps  - g_perf.fps)     * a;
                g_perf.cpuMs   += (cpu  - g_perf.cpuMs)   * a;
                g_perf.waitMs  += (wait - g_perf.waitMs)  * a;
                g_perf.drawMs  += (draw - g_perf.drawMs)  * a;
                g_perf.logicMs += (logicMs - g_perf.logicMs) * a;
                g_perf.poseMs  += (poseMs  - g_perf.poseMs)  * a;
                g_perf.hudMs   += (hudMs   - g_perf.hudMs)   * a;
                g_perf.skinMs  += (skinMs  - g_perf.skinMs)  * a;
                g_perf.vboMs   += (vboMs   - g_perf.vboMs)   * a;
                g_perf.flushMs += (flushMs - g_perf.flushMs) * a;
            }
        }
    }

    audioExit();
    for (int i = 0; i < CH_COUNT; ++i) {
        Character& c = g_ch[i];
        if (c.model.vbo) { linearFree(c.model.vbo); c.model.vbo = NULL; }
        free(c.model.srcIndex);
        skinFree(&c.skin);
        animSetFree(&c.anim);
        free(c.local);
        free(c.world);
        free(c.worldNrm);
        free(c.restNrm);
        free(c.blendFrom);
        free(c.usedVerts);
        free(c.clipBone);
    }
    if (g_c3dOk) {
        if (g_land.vbo) linearFree(g_land.vbo);
        if (g_sky.vbo) linearFree(g_sky.vbo);
        if (g_ocean.vbo) linearFree(g_ocean.vbo);
        if (g_oceanFillVbo) { linearFree(g_oceanFillVbo); g_oceanFillVbo = NULL; }
        if (g_lava.vbo) linearFree(g_lava.vbo);
        if (g_boostFxVbo) { linearFree(g_boostFxVbo); g_boostFxVbo = NULL; }
        if (g_volcanoVbo) { linearFree(g_volcanoVbo); g_volcanoVbo = NULL; }
        if (g_loopFxVbo) { linearFree(g_loopFxVbo); g_loopFxVbo = NULL; }
        if (g_dvlb) { shaderProgramFree(&g_program); DVLB_Free(g_dvlb); }
        C3D_Fini();
    }
    gfxExit();
    return 0;
}
