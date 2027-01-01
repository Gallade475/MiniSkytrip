#pragma once
// Minimal citro3d surface for compiling source/main.cpp on the host so that
// its asset loaders (OBJ, PNG, BCSTM) can be exercised without devkitARM.
// Only C3D_TexInit does real work (it allocates a CPU buffer for the swizzled
// texels); everything else is an inert stub.

#include <3ds.h>
#include <stdlib.h>
#include <string.h>

#define C3D_DEFAULT_CMDBUF_SIZE 0x40000
#define C3D_FRAME_SYNCDRAW 1
#define GX_CMDLIST_FLUSH 2
#define C3D_CLEAR_ALL 0
#define C3D_Both 0

enum {
    // GPU_FORMATS as in libctru's gpu/enums.h: byte 0, unsigned byte 1, short 2,
    // float 3 (only the names main.cpp passes to AttrInfo_AddLoader matter here).
    GPU_RGBA8 = 0, GPU_REPEAT = 0, GPU_CLAMP_TO_EDGE = 1, GPU_LINEAR = 0,
    GPU_BYTE = 0, GPU_UNSIGNED_BYTE = 1, GPU_SHORT = 2, GPU_FLOAT = 3,
    GPU_ALWAYS, GPU_LEQUAL, GPU_GEQUAL, GPU_GREATER, GPU_WRITE_COLOR, GPU_WRITE_ALL,
    GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO,
    GPU_CULL_NONE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_MODULATE, GPU_TRIANGLES,
    GPU_VERTEX_SHADER, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8,
};
typedef int GPU_TEXCOLOR;
typedef int GPU_TEXTURE_WRAP_PARAM;
typedef int GPU_TEXTURE_FILTER_PARAM;
typedef int GPU_FORMATS;
typedef int GPU_TESTFUNC;
typedef int GPU_WRITEMASK;
typedef int GPU_BLENDEQUATION;
typedef int GPU_BLENDFACTOR;
typedef int GPU_CULLMODE;
typedef int GPU_TEVSRC;
typedef int GPU_COMBINEFUNC;
typedef int GPU_TEVCOMB;
typedef int GPU_SHADER_TYPE;
typedef int GPU_Primitive;
typedef int GPU_COLORBUF;
typedef int C3D_DEPTHTYPE;
typedef int GPU_TEXFACE;

// Same layout as real citro3d: PICA row order is (w, z, y, x) in memory.
typedef union {
    struct { float w, z, y, x; };
    float c[4];
} C3D_FVec;
typedef union { C3D_FVec r[4]; float m[16]; } C3D_Mtx;
typedef struct { void* data; u16 width, height; } C3D_Tex;
typedef struct { int dummy; } C3D_TexEnv;
typedef struct { int dummy; } C3D_AttrInfo;
typedef struct { int dummy; } C3D_BufInfo;
typedef struct { int dummy; } C3D_RenderTarget;
typedef struct { u32 DVLE[4]; } DVLB_s;
typedef struct { void* vertexShader; } shaderProgram_s;

static inline C3D_FVec FVec3_New(float x, float y, float z) { C3D_FVec v; v.x = x; v.y = y; v.z = z; v.w = 0.0f; return v; }
static inline float C3D_AngleFromDegrees(float deg) { return deg * 3.14159265358979f / 180.0f; }

static inline void Mtx_Copy(C3D_Mtx* d, const C3D_Mtx* s) { *d = *s; }
static inline void Mtx_Identity(C3D_Mtx* m) { int i; for (i = 0; i < 16; ++i) m->m[i] = 0.0f; m->m[0] = m->m[5] = m->m[10] = m->m[15] = 1.0f; }
static inline void Mtx_Translate(C3D_Mtx* m, float x, float y, float z, bool r) { (void)m; (void)x; (void)y; (void)z; (void)r; }
static inline void Mtx_RotateX(C3D_Mtx* m, float a, bool r) { (void)m; (void)a; (void)r; }
static inline void Mtx_RotateY(C3D_Mtx* m, float a, bool r) { (void)m; (void)a; (void)r; }
static inline void Mtx_RotateZ(C3D_Mtx* m, float a, bool r) { (void)m; (void)a; (void)r; }
static inline void Mtx_LookAt(C3D_Mtx* m, C3D_FVec p, C3D_FVec t, C3D_FVec u, bool lh) { (void)m; (void)p; (void)t; (void)u; (void)lh; }
static inline void Mtx_PerspTilt(C3D_Mtx* m, float f, float a, float n, float fa, bool lh) { (void)m; (void)f; (void)a; (void)n; (void)fa; (void)lh; }
static inline void Mtx_PerspStereoTilt(C3D_Mtx* m, float f, float a, float n, float fa, float iod, float scr, bool lh) { (void)m; (void)f; (void)a; (void)n; (void)fa; (void)iod; (void)scr; (void)lh; }

static inline bool C3D_Init(size_t s) { (void)s; return true; }
static inline void C3D_Fini(void) {}
static inline C3D_RenderTarget* C3D_RenderTargetCreate(int w, int h, GPU_COLORBUF c, C3D_DEPTHTYPE d) { (void)w; (void)h; (void)c; (void)d; return (C3D_RenderTarget*)1; }
static inline void C3D_RenderTargetSetOutput(C3D_RenderTarget* t, int s, int side, u32 f) { (void)t; (void)s; (void)side; (void)f; }
static inline DVLB_s* DVLB_ParseFile(u32* b, u32 s) { (void)b; (void)s; return NULL; }
static inline void shaderProgramInit(shaderProgram_s* p) { p->vertexShader = NULL; }
static inline void shaderProgramFree(shaderProgram_s* p) { (void)p; }
static inline void DVLB_Free(DVLB_s* d) { (void)d; }
static inline void shaderProgramSetVsh(shaderProgram_s* p, u32* v) { (void)p; (void)v; }
static inline void C3D_BindProgram(shaderProgram_s* p) { (void)p; }
static inline int shaderInstanceGetUniformLocation(void* s, const char* n) { (void)s; (void)n; return 0; }
static inline C3D_AttrInfo* C3D_GetAttrInfo(void) { static C3D_AttrInfo a; return &a; }
static inline void AttrInfo_Init(C3D_AttrInfo* a) { (void)a; }
static inline int AttrInfo_AddLoader(C3D_AttrInfo* a, int r, GPU_FORMATS f, int c) { (void)a; (void)r; (void)f; (void)c; return 0; }
static inline C3D_BufInfo* C3D_GetBufInfo(void) { static C3D_BufInfo b; return &b; }
static inline void BufInfo_Init(C3D_BufInfo* b) { (void)b; }
static inline int BufInfo_Add(C3D_BufInfo* b, const void* d, ptrdiff_t s, int c, u64 p) { (void)b; (void)d; (void)s; (void)c; (void)p; return 0; }
static inline C3D_TexEnv* C3D_GetTexEnv(int i) { static C3D_TexEnv e; (void)i; return &e; }
static inline void C3D_TexEnvInit(C3D_TexEnv* e) { (void)e; }
static inline void C3D_TexEnvSrc(C3D_TexEnv* e, int m, GPU_TEVSRC a, GPU_TEVSRC b, GPU_TEVSRC c) { (void)e; (void)m; (void)a; (void)b; (void)c; }
static inline void C3D_TexEnvFunc(C3D_TexEnv* e, int m, GPU_COMBINEFUNC f) { (void)e; (void)m; (void)f; }
static inline void C3D_CullFace(GPU_CULLMODE m) { (void)m; }
static inline void C3D_DepthTest(bool e, GPU_TESTFUNC f, GPU_WRITEMASK m) { (void)e; (void)f; (void)m; }
static inline void C3D_AlphaTest(bool e, GPU_TESTFUNC f, int r) { (void)e; (void)f; (void)r; }
static inline void C3D_AlphaBlend(GPU_BLENDEQUATION ce, GPU_BLENDEQUATION ae, GPU_BLENDFACTOR s, GPU_BLENDFACTOR d, GPU_BLENDFACTOR sa, GPU_BLENDFACTOR da) { (void)ce; (void)ae; (void)s; (void)d; (void)sa; (void)da; }
static inline void C3D_TexBind(int u, C3D_Tex* t) { (void)u; (void)t; }
static inline void C3D_DrawArrays(GPU_Primitive p, int f, int c) { (void)p; (void)f; (void)c; }
static inline void C3D_FVUnifSet(GPU_SHADER_TYPE t, int id, float x, float y, float z, float w) { (void)t; (void)id; (void)x; (void)y; (void)z; (void)w; }
static inline void C3D_FVUnifMtx4x4(GPU_SHADER_TYPE t, int id, const C3D_Mtx* m) { (void)t; (void)id; (void)m; }
static inline void C3D_RenderTargetClear(C3D_RenderTarget* t, int b, u32 c, u32 d) { (void)t; (void)b; (void)c; (void)d; }
static inline bool C3D_FrameBegin(u8 f) { (void)f; return false; }
static inline bool C3D_FrameDrawOn(C3D_RenderTarget* t) { (void)t; return false; }
static inline void C3D_FrameEnd(u8 f) { (void)f; }

// Real allocation so the asset test can inspect the swizzled texels.
static inline bool C3D_TexInit(C3D_Tex* tex, u16 w, u16 h, GPU_TEXCOLOR fmt) {
    (void)fmt;
    tex->width = w;
    tex->height = h;
    tex->data = calloc((size_t)w * (size_t)h * 4, 1);
    return tex->data != NULL;
}
static inline void C3D_TexSetWrap(C3D_Tex* t, GPU_TEXTURE_WRAP_PARAM s, GPU_TEXTURE_WRAP_PARAM w) { (void)t; (void)s; (void)w; }
static inline void C3D_TexSetFilter(C3D_Tex* t, GPU_TEXTURE_FILTER_PARAM a, GPU_TEXTURE_FILTER_PARAM b) { (void)t; (void)a; (void)b; }

// Mipmap path used by loadPngTexture (v16).  On the host the chain is not
// built (the test only inspects the level-0 texels), but the allocation is
// counted so asset_test can check that PNG textures request one.
#define GPU_TEXFACE_2D 0
static int g_hostTexMipmapInits = 0;
static inline bool C3D_TexInitMipmap(C3D_Tex* tex, u16 w, u16 h, GPU_TEXCOLOR fmt) {
    ++g_hostTexMipmapInits;
    return C3D_TexInit(tex, w, h, fmt);
}
static inline void C3D_TexGenerateMipmap(C3D_Tex* tex, GPU_TEXFACE face) { (void)tex; (void)face; }
static inline void C3D_TexSetFilterMipmap(C3D_Tex* tex, GPU_TEXTURE_FILTER_PARAM f) { (void)tex; (void)f; }
static inline void C3D_TexFlush(C3D_Tex* tex) { (void)tex; }
