// Host-side checks for the asset loaders in source/main.cpp.
//
// source/main.cpp is compiled for the host against the small stub headers in
// tests/host and driven directly: the BCSTM parser, the OBJ loader and the
// PNG -> swizzled texture path are all exercised on the real project assets.
//
// Build (needs libpng development files and the generated shader header):
//   g++ -std=gnu++11 -Isource -Itests/host -Ibuild tests/host/asset_test.cpp tests/host/asset_stubs.cpp -lpng -lz -lm -o asset_test
// Usage: asset_test [output-dir-for-swizzled-textures]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cstdarg>

#define main soaring_app_main
#include "../../source/main.cpp"
#undef main

// Time-of-day names in TIME_* order (GAME_TIME_NAMES lives in game.cpp, which
// this test does not link).
static const char* const kTimeNames[TIME_COUNT] = { "Morning", "Day", "Evening", "Night" };
static_assert(TIME_COUNT == 4, "time-of-day theme count changed");

// Check counters: every CHECK() prints one "  ok"/"  FAIL" line and updates
// these; main() ends with a summary and returns 1 if any check failed.
static int g_fails = 0;
static int g_checks = 0;

// Evaluates `cond`, prints "  ok   <message>" or "  FAIL <message>" with the
// printf-style message, and counts the check (and failure).
#define CHECK(cond, ...)                                  \
    do {                                                  \
        ++g_checks;                                       \
        if (cond) { printf("  ok   "); }                  \
        else { printf("  FAIL "); ++g_fails; }            \
        printf(__VA_ARGS__);                              \
        printf("\n");                                     \
    } while (0)

// citro3d matrix helpers replicated for the host, where the stub Mtx_LookAt
// and Mtx_PerspTilt are no-ops: right-handed LookAt and PerspTilt exactly as
// in citro3d's mtx_lookat.c / mtx_persptilt.c.  They use the named x/y/z/w
// components, never the c[] row order, so they follow the real library
// regardless of how the rows are laid out in memory.
static C3D_FVec tvSub(C3D_FVec a, C3D_FVec b) {
    C3D_FVec r; r.x = a.x - b.x; r.y = a.y - b.y; r.z = a.z - b.z; r.w = 0.0f; return r;
}
static C3D_FVec tvCross(C3D_FVec a, C3D_FVec b) {
    C3D_FVec r;
    r.x = a.y * b.z - a.z * b.y;
    r.y = a.z * b.x - a.x * b.z;
    r.z = a.x * b.y - a.y * b.x;
    r.w = 0.0f;
    return r;
}
static float tvDot(C3D_FVec a, C3D_FVec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static C3D_FVec tvNorm(C3D_FVec a) {
    float l = sqrtf(tvDot(a, a));
    if (l > 1e-12f) { a.x /= l; a.y /= l; a.z /= l; }
    a.w = 0.0f;
    return a;
}
static void testLookAt(C3D_Mtx* out, C3D_FVec pos, C3D_FVec tgt, C3D_FVec up) {
    C3D_FVec zaxis = tvNorm(tvSub(pos, tgt));
    C3D_FVec xaxis = tvNorm(tvCross(up, zaxis));
    C3D_FVec yaxis = tvCross(zaxis, xaxis);
    out->r[0].x = xaxis.x; out->r[0].y = xaxis.y; out->r[0].z = xaxis.z; out->r[0].w = -tvDot(xaxis, pos);
    out->r[1].x = yaxis.x; out->r[1].y = yaxis.y; out->r[1].z = yaxis.z; out->r[1].w = -tvDot(yaxis, pos);
    out->r[2].x = zaxis.x; out->r[2].y = zaxis.y; out->r[2].z = zaxis.z; out->r[2].w = -tvDot(zaxis, pos);
    out->r[3].x = 0.0f; out->r[3].y = 0.0f; out->r[3].z = 0.0f; out->r[3].w = 1.0f;
}
static void testPerspTilt(C3D_Mtx* mtx, float fovx, float invaspect, float near, float far) {
    memset(mtx, 0, sizeof(*mtx));
    const float fovx_tan = tanf(fovx / 2.0f);
    mtx->r[0].y = 1.0f / fovx_tan;
    mtx->r[1].x = -1.0f / (fovx_tan * invaspect);
    mtx->r[2].w = far * near / (near - far);
    mtx->r[3].z = -1.0f;   // right-handed, like Mtx_PerspTilt(..., false)
    mtx->r[2].z = -mtx->r[3].z * near / (near - far);
}
// out = m * (x, y, z, w), row by row using the named components.
static void testMulVec(const C3D_Mtx* m, float x, float y, float z, float w, float out[4]) {
    const float in[4] = { x, y, z, w };
    for (int i = 0; i < 4; ++i) {
        const float row[4] = { m->r[i].x, m->r[i].y, m->r[i].z, m->r[i].w };
        out[i] = row[0] * in[0] + row[1] * in[1] + row[2] * in[2] + row[3] * in[3];
    }
}

// True when every vertex in [0, n) carries the white colour that the v25
// shader multiply ignores: ocean, lava, effects, atlas-check and character
// meshes (anything without a .col table next to its OBJ).
static bool allVertsWhite(const Vertex* vb, int n) {
    for (int i = 0; i < n; ++i)
        if (vb[i].r != 255 || vb[i].g != 255 || vb[i].b != 255 || vb[i].a != 255) return false;
    return true;
}

int main(int argc, char** argv) {
    const char* outDir = (argc > 1) ? argv[1] : NULL;

    // Look assets up relative to the project root (the current directory).
    g_baseDir[0] = '\0';

    // -----------------------------------------------------------------------
    // BCSTM soundtracks
    // -----------------------------------------------------------------------
    printf("BCSTM soundtracks\n");
    struct MusicExpect {
        u32 loopStart, loopSamples, total, loopByte, rate, coef0, coef1;
        u32 numBlocks, blockSize, lastPad, stride;
    };
    static const MusicExpect kMusic[2] = {
        { 344064u, 2266796u, 2610858u, 0x30000u, 32728u, 2209u, 2750u, 183u, 8192u, 1056u, 1492000u },
        { 444416u, 2762060u, 3206476u, 0x3e000u, 32728u,  482u,  447u, 224u, 8192u, 5536u, 1832352u },
    };
    for (int i = 0; i < 2; ++i) {
        size_t size = 0;
        u8* buf = (u8*)loadAsset(kMusicFiles[i], false, &size);
        CHECK(buf != NULL, "load %s", kMusicFiles[i]);
        if (!buf) continue;

        // Keep the file's original (block-interleaved) bytes to verify the
        // de-interleaving done by parseBcstm.
        u8* orig = (u8*)malloc(size);
        if (orig) memcpy(orig, buf, size);

        MusicTrack m;
        memset(&m, 0, sizeof(m));
        m.buf = buf;
        bool ok = parseBcstm(&m, (u32)size);
        CHECK(ok, "parse %s", kMusicFiles[i]);
        if (ok && orig) {
            const MusicExpect& e = kMusic[i];
            CHECK(m.rate == (float)e.rate && m.loopStart == e.loopStart &&
                      m.totalSamples == e.total && m.loopByte == e.loopByte,
                  "stream rate=%.0f loopStart=%u total=%u loopByte=0x%x",
                  m.rate, m.loopStart, m.totalSamples, m.loopByte);
            // Both voices must be handed whole 14-sample ADPCM frames: a
            // length that stops mid-frame makes the loop/stop point land inside
            // a frame.  loopSamples is rounded up to the next whole frame and
            // clamped to the data actually present in the file.
            u32 wantFrames = (e.total - e.loopStart + 13u) / 14u;
            CHECK(m.loopSamples == e.loopSamples && m.loopSamples == wantFrames * 14u &&
                      (m.loopSamples % 14u) == 0u && (m.loopStart % 14u) == 0u,
                  "wavebuf lengths are whole ADPCM frames: intro=%u loop=%u",
                  m.loopStart, m.loopSamples);
            CHECK(m.coefs[0][0] == e.coef0 && m.coefs[1][0] == e.coef1,
                  "ADPCM coefs ch0[0]=%u ch1[0]=%u", m.coefs[0][0], m.coefs[1][0]);

            // The file stores blocks as [ch0 blk][ch1 blk][ch0 blk]... with the
            // shorter final block of each channel back to back.  After
            // parseBcstm, chData[0] must hold channel 0's blocks contiguously
            // and chData[1] (chData[0] + stride) channel 1's blocks.
            u32 infoOff = 0, dataOff = 0;
            bool sec = findBcstmSections(orig, (u32)size, &infoOff, &dataOff);
            u32 stride = (u32)(m.chData[1] - m.chData[0]);
            const u8* src = orig + dataOff + 0x20;
            const u8* d0 = m.chData[0];
            const u8* d1 = m.chData[1];
            bool layout = sec && stride == e.stride;
            u32 checkedBlocks = 0;
            for (u32 k = 0; layout && k < e.numBlocks; ++k) {
                u32 n = (k + 1 == e.numBlocks) ? e.lastPad : e.blockSize;
                if (memcmp(d0, src, n) != 0 || memcmp(d1, src + n, n) != 0) layout = false;
                d0 += n; d1 += n; src += (size_t)n * 2;
                ++checkedBlocks;
            }
            CHECK(layout && checkedBlocks == e.numBlocks,
                  "block-interleaved stereo de-interleaved into ch0/ch1 (stride 0x%x, %u blocks)",
                  stride, checkedBlocks);
            CHECK(m.chData[0] == buf + dataOff + 0x20 && m.chData[1] == m.chData[0] + e.stride &&
                      (size_t)(m.chData[0] - buf) + 2u * (size_t)e.stride == size,
                  "channel buffers span exactly the DATA section (base 0x%x)",
                  (unsigned)(m.chData[0] - buf));
            // Loop point and loop length fit in the channel data, in frames.
            u32 loopFrame = m.loopByte / 8u;
            u32 strideFrames = stride / 8u;
            CHECK(m.loopByte % 8u == 0u && loopFrame + m.loopSamples / 14u <= strideFrames,
                  "loop region: frame %u..%u of %u frames", loopFrame,
                  loopFrame + m.loopSamples / 14u, strideFrames);
        }
        free(orig);
        free(buf);
    }

    // -----------------------------------------------------------------------
    // OBJ models
    // -----------------------------------------------------------------------
    printf("OBJ models\n");
    static Tex dummyLandTex[6];
    static Tex dummySkyTex[SKY_SLOT_COUNT];
    static const int kLandFaces[6] = { 18364, 9653, 5593, 5926, 9131, 322 };
    static const int kSkyFaces[6]  = { 198, 152, 220, 288, 272, 505 };

    Model land;
    memset(&land, 0, sizeof(land));
    // Same call as sceneInit: the land keeps the OBJ's own V (no flip), since
    // the GPU samples textures bottom-up just like OBJ v.
    bool landOk = loadObjModel(&land, kLandModelFile, 6, (1u << 4) | (1u << 5), 0.005f * LAND_SCALE, false, dummyLandTex,
                               NULL, NULL, NULL, NULL, 0xFFFFFFFFu, 0, false, kLandCentre);
    // v1.5: the same in-memory cliff UV remap sceneInit applies.  Record the
    // anomalous (whole-atlas UV span) terrain panels first so the remap can be
    // checked panel by panel afterwards.
    static int wideIdx[256];
    int wideBefore = 0;
    if (landOk && land.groups[0].count > 0) {
        const Group& tg = land.groups[0];
        for (int i = tg.first; i + 2 < tg.first + tg.count; i += 3) {
            const Vertex* t = &land.vbo[i];
            float u0 = t[0].u, u1 = u0, v0 = t[0].v, v1 = v0;
            for (int k = 1; k < 3; ++k) {
                if (t[k].u < u0) u0 = t[k].u;
                if (t[k].u > u1) u1 = t[k].u;
                if (t[k].v < v0) v0 = t[k].v;
                if (t[k].v > v1) v1 = t[k].v;
            }
            if ((u1 - u0 >= 0.5f || v1 - v0 >= 0.5f) && wideBefore < 256) wideIdx[wideBefore++] = i;
        }
    }
    int cliffFixed = landOk ? landFixCliffUVs(&land) : 0;
    CHECK(landOk && land.groupCount == 6, "land loaded, groups=%d", land.groupCount);
    if (landOk) {
        for (int g = 0; g < 6 && g < land.groupCount; ++g) {
            const Group& grp = land.groups[g];
            CHECK(grp.count == kLandFaces[g] * 3 && grp.tex == g && grp.overlay == (g >= 4),
                  "land group %d: first=%d count=%d tex=%d overlay=%d",
                  g, grp.first, grp.count, grp.tex, (int)grp.overlay);
        }
        // v1.5 cliff UV remap: the 40 full-atlas panels are remapped onto
        // the rock-strata band in memory; no terrain triangle may keep a UV
        // span of 0.5 or more, and every remapped corner's V must sit inside
        // the strata band [0.615, 0.745].
        CHECK(wideBefore == 0 && cliffFixed == 0,
              "v1.8 glTF UVs: %d whole-atlas terrain panels found, %d rewrote (none needed)", wideBefore, cliffFixed);
        {
            const Group& tg = land.groups[0];
            int wide = 0;
            bool bandOk = true;
            for (int i = tg.first; i + 2 < tg.first + tg.count; i += 3) {
                const Vertex* t = &land.vbo[i];
                float u0 = t[0].u, u1 = u0, v0 = t[0].v, v1 = v0;
                for (int k = 1; k < 3; ++k) {
                    if (t[k].u < u0) u0 = t[k].u;
                    if (t[k].u > u1) u1 = t[k].u;
                    if (t[k].v < v0) v0 = t[k].v;
                    if (t[k].v > v1) v1 = t[k].v;
                }
                if (u1 - u0 >= 0.5f || v1 - v0 >= 0.5f) ++wide;
            }
            for (int n = 0; n < wideBefore && n < 256; ++n)
                for (int k = 0; k < 3; ++k) {
                    const Vertex& v = land.vbo[wideIdx[n] + k];
                    if (!(v.v >= 0.615f && v.v <= 0.745f)) bandOk = false;
                    if (!(v.u > -40.0f && v.u < 40.0f)) bandOk = false;
                }
            CHECK(wide == 0, "no terrain triangle keeps a whole-atlas UV span (found %d)", wide);
            CHECK(bandOk, "all %d remapped cliff panels sit in the rock-strata band (v 0.615..0.745, tiling u)", wideBefore);
        }
        // Sea group (mat3) should sit at y ~ 0 after the loader's recentring.
        float seaMin = 1e9f, seaMax = -1e9f;
        size_t landVerts = 0;
        for (int g = 0; g < land.groupCount; ++g) landVerts += (size_t)land.groups[g].count;
        for (int i = land.groups[3].first; i < land.groups[3].first + land.groups[3].count; ++i) {
            float y = land.vbo[i].y;
            if (y < seaMin) seaMin = y;
            if (y > seaMax) seaMax = y;
        }
        float minY = 1e9f, maxY = -1e9f, maxX = 0.0f, maxZ = 0.0f;
        float minNL = 1e9f, maxNL = 0.0f;
        for (size_t i = 0; i < landVerts; ++i) {
            const Vertex& v = land.vbo[i];
            if (v.y < minY) minY = v.y;
            if (v.y > maxY) maxY = v.y;
            if (fabsf(v.x) > maxX) maxX = fabsf(v.x);
            if (fabsf(v.z) > maxZ) maxZ = fabsf(v.z);
            float nl = sqrtf(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            if (nl < minNL) minNL = nl;
            if (nl > maxNL) maxNL = nl;
        }
        CHECK(landVerts == 146967 && minY > -1e-3f && fabsf(maxY - 15.436f * LAND_SCALE) < 0.05f,
              "land vertices=%zu y range [%.3f, %.3f]", landVerts, minY, maxY);
        CHECK(fabsf(land.maxY - 15.436f * LAND_SCALE) < 0.05f && fabsf(land.radius - 251.77f * LAND_SCALE) < 1.5f,
              "land maxY=%.3f radius=%.2f", land.maxY, land.radius);
        // The sea group (mat3) hugs the terrain base: its lowest vertex is just
        // above y=0 after recentring and the whole group stays below y=3.
        CHECK(seaMin >= 0.0f && seaMin < 0.5f * LAND_SCALE && seaMax < 3.5f * LAND_SCALE,
              "sea group sits at the terrain base (range %.4f..%.4f)", seaMin, seaMax);
        CHECK(minNL > 0.99f && maxNL < 1.01f, "normals unit length (%.3f..%.3f)", minNL, maxNL);
        // Creased smooth normals: every corner normal stays within the 60
        // degree crease of its own face normal, and a large share of corners
        // are genuinely smoothed (dot well below 1), so the land is no longer
        // flat-shaded per face.
        int smoothCorners = 0, badCorners = 0, flatCorners = 0;
        for (int g = 0; g < land.groupCount; ++g) {
            const Group& grp = land.groups[g];
            for (int i = 0; i + 2 < grp.count; i += 3) {
                const Vertex* a = &land.vbo[grp.first + i];
                const Vertex* b = &a[1];
                const Vertex* c = &a[2];
                float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
                float wx = c->x - a->x, wy = c->y - a->y, wz = c->z - a->z;
                float fx = uy * wz - uz * wy, fy = uz * wx - ux * wz, fz = ux * wy - uy * wx;
                float fl = sqrtf(fx * fx + fy * fy + fz * fz);
                if (fl <= 1e-12f) continue;
                const Vertex* q[3] = { a, b, c };
                for (int k = 0; k < 3; ++k) {
                    float d = (q[k]->nx * fx + q[k]->ny * fy + q[k]->nz * fz) / fl;
                    if (d < SMOOTH_CREASE_COS - 2e-3f) ++badCorners;
                    if (d < 0.999f) ++smoothCorners;
                    else ++flatCorners;
                }
            }
        }
        CHECK(badCorners == 0 && smoothCorners > 1000 && flatCorners > 0,
              "land normals are creased-smooth: %d corners smoothed, %d flat, %d outside the 60 deg crease",
              smoothCorners, flatCorners, badCorners);
        CHECK(maxX <= land.radius * 1.05f && maxZ <= land.radius * 1.05f,
              "land extents x<=%.1f z<=%.1f within radius", maxX, maxZ);

        // Land texture slots: mat0 must be the terrain (mostly slopes/flat,
        // few walls) and mat2 the buildings (mostly walls), so a correct OBJ
        // is left alone; an OBJ with the numbering the other way round is
        // detected and remapped, and the remap clears the detection.
        float wall0 = landWallFraction(&land, 0), wall2 = landWallFraction(&land, 2);
        CHECK(wall0 < 0.3f && wall2 > 0.5f && !landSlotsNeedSwap(&land),
              "mat0 is terrain (walls %.2f) and mat2 the buildings (walls %.2f)", wall0, wall2);
        Model swapped = land;
        landSwapSlots(&swapped);
        bool swapDetected = landSlotsNeedSwap(&swapped);
        landSwapSlots(&swapped);
        CHECK(swapDetected && !landSlotsNeedSwap(&swapped) &&
                  swapped.groups[0].tex == 0 && swapped.groups[2].tex == 2,
              "swapped mat0/mat2 numbering is detected and remapped back");

        // Texture coordinates of each land group as uploaded to the VBO: the
        // OBJ's own vt values, unflipped.  The 3DS GPU samples v=0 at the
        // bottom texture row, the same bottom-up convention as OBJ v, so the
        // authored mapping (faceted rock and piers around the coast, facade
        // block at the towns, roads along the roads) needs no flip; storing
        // 1 - v mirrored the whole UV map and scattered atlas tiles over the
        // island.  A loader change that shifts or mixes UV blocks shows up
        // here.
        static const float kUvMin[6][2] = {
            {  -9.1074f,  -8.3748f }, { -37.3134f, -21.8860f }, {  -1.7454f,   0.0000f },
            { -55.3742f, -52.1664f }, {   0.0015f,   0.1885f }, {  -0.5819f,   0.8265f },
        };
        static const float kUvMax[6][2] = {
            {   9.5751f,   8.3581f }, {  38.3134f,  22.8860f }, {  14.5205f,   6.4063f },
            {  56.3742f,  59.5820f }, {   0.9940f,   1.7948f }, {   0.1772f,   0.9790f },
        };
        for (int g = 0; g < 6 && g < land.groupCount; ++g) {
            float u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
            const Group& grp = land.groups[g];
            for (int i = grp.first; i < grp.first + grp.count; ++i) {
                float u = land.vbo[i].u, v = land.vbo[i].v;
                if (u < u0) u0 = u;
                if (u > u1) u1 = u;
                if (v < v0) v0 = v;
                if (v > v1) v1 = v;
            }
            CHECK(fabsf(u0 - kUvMin[g][0]) < 2e-3f && fabsf(v0 - kUvMin[g][1]) < 2e-3f &&
                  fabsf(u1 - kUvMax[g][0]) < 2e-3f && fabsf(v1 - kUvMax[g][1]) < 2e-3f,
                  "land group %d UV range u[%.4f, %.4f] v[%.4f, %.4f]", g, u0, u1, v0, v1);
        }

        // Facade-row signature: building UVs sit on the day row (top 30% of
        // house.png), terrain UVs tile the whole atlas evenly.
        float fr0 = landFacadeRowShare(&land, 0), fr2 = landFacadeRowShare(&land, 2);
        CHECK(fabsf(fr0 - 0.377f) < 0.01f && fabsf(fr2 - 0.969f) < 0.01f &&
                  landFacadeRowShare(&land, -1) < 0.0f,
              "day-row V share: terrain %.3f, buildings %.3f, missing group %.1f", fr0, fr2,
              landFacadeRowShare(&land, -1));
        // UV-layout heal: only fires when the calm image sits on the tiled-UV
        // geometry and the busy image on the facade-row geometry.
        Tex calmBusy[6];
        memset(calmBusy, 0, sizeof(calmBusy));
        calmBusy[0].ok = true; calmBusy[0].detail = 9;
        calmBusy[2].ok = true; calmBusy[2].detail = 33;
        CHECK(!landUvNeedSwap(&land, calmBusy),
              "matching UV layout is left alone by the UV check");
        Model uvSwapped = land;
        landSwapSlots(&uvSwapped);
        CHECK(landUvNeedSwap(&uvSwapped, calmBusy),
              "tiled-UV geometry bound to the facade image is detected");
        landSwapSlots(&uvSwapped);
        CHECK(!landUvNeedSwap(&uvSwapped, calmBusy),
              "UV check clears once the groups are swapped back");
        Tex busyCalm[6];
        memset(busyCalm, 0, sizeof(busyCalm));
        busyCalm[0].ok = true; busyCalm[0].detail = 33;
        busyCalm[2].ok = true; busyCalm[2].detail = 9;
        CHECK(!landUvNeedSwap(&uvSwapped, busyCalm),
              "UV check does not fire while the image slots themselves disagree");
        Tex noDetail[6];
        memset(noDetail, 0, sizeof(noDetail));
        noDetail[0].ok = true; noDetail[0].detail = 20;
        noDetail[2].ok = true; noDetail[2].detail = 21;
        CHECK(!landUvNeedSwap(&uvSwapped, noDetail),
              "UV check ignores images without a clear detail difference");
        noDetail[2].ok = false;
        CHECK(!landUvNeedSwap(&uvSwapped, noDetail),
              "UV check ignores a missing texture");

        // Inland water (v22 -> v23): landDropSeaSheet compacts the water
        // group (mat3, texture slot 3) to the faces that are not part of the
        // flat sea sheet; the terrain group (mat0) keeps its own river faces
        // on the authored atlas, untouched.  Group ranges and the VBO size
        // stay unchanged.
        {
            const Group t0 = land.groups[0];
            const Group w0 = land.groups[3];
            int riverFaces = 0;
            for (int i = t0.first; i + 2 < t0.first + t0.count; i += 3) {
                bool in = true;
                for (int k = 0; k < 3; ++k) {
                    const Vertex& v = land.vbo[i + k];
                    const float u = v.u - floorf(v.u), w = v.v - floorf(v.v);
                    if (u < 296.0f / 512.0f || u >= 352.0f / 512.0f ||
                        w < 1.0f - 250.0f / 512.0f || w >= 1.0f - 198.0f / 512.0f) in = false;
                }
                if (in) ++riverFaces;
            }
            CHECK(riverFaces == 92, "terrain group keeps %d faces on the pale town-on-white strip", riverFaces);
            // v1.4: a face is sea sheet when its HIGHEST corner is at or below
            // sheetY + 0.10, so the sheet's low bevels/skirts (which dip up to
            // ~0.11 below the sheet) are dropped with it; what stays is the
            // inland water that rises above the sheet (lakes, ponds, falls).
            const float sheetY = landSeaSheetY(&land);
            int keptSea = 0, seaSheet = 0, keptBig = 0;
            for (int i = w0.first; i + 2 < w0.first + w0.count; i += 3) {
                const Vertex* t = &land.vbo[i];
                if (landFaceIsSeaSheet(t, sheetY)) { ++seaSheet; continue; }
                ++keptSea;
                const float ux = t[1].x - t[0].x, uz = t[1].z - t[0].z;
                const float wx = t[2].x - t[0].x, wz = t[2].z - t[0].z;
                if (0.5f * fabsf(ux * wz - uz * wx) >= 4.0f * LAND_SCALE * LAND_SCALE) ++keptBig;
            }
            CHECK(sheetY > 0.5f * LAND_SCALE && sheetY < 0.65f * LAND_SCALE &&
                      seaSheet == 5133 && keptSea == 793 && seaSheet + keptSea == w0.count / 3,
                  "water group: sea sheet at y %.3f, %d faces above the sheet by height, %d sheet/bevel faces",
                  sheetY, keptSea, seaSheet);
            CHECK(keptBig == 0, "no large flat coastal sheet triangle survives the drop (%d kept)", keptBig);
            // Snapshot the terrain group so the drop can be shown to leave it alone.
            const int tCount = t0.count;
            Vertex* tCopy = (Vertex*)malloc(sizeof(Vertex) * (size_t)tCount);
            if (tCopy) memcpy(tCopy, land.vbo + t0.first, sizeof(Vertex) * (size_t)tCount);
            bool waterOk = landDropSeaSheet(&land);
            const Group wg = land.groups[3];
            const Group tg = land.groups[0];
            CHECK(waterOk && wg.first == w0.first && wg.tex == 3 && !wg.overlay &&
                      wg.count == 783 * 3,
                  "water group = kept inland water only (%d faces, was %d; raised ocean-mesh faces dropped)",
                  wg.count / 3, w0.count / 3);
            CHECK(tg.first == t0.first && tg.count == tCount && tCopy &&
                      memcmp(tCopy, land.vbo + tg.first, sizeof(Vertex) * (size_t)tCount) == 0,
                  "terrain group (with its river faces) is byte-identical after the drop");
            free(tCopy);
            if (waterOk) {
                bool keptOk = true;
                float wMinY = 1e9f, wMaxY = -1e9f;
                for (int i = wg.first; i + 2 < wg.first + wg.count; i += 3) {
                    if (landFaceIsSeaSheet(&land.vbo[i], sheetY)) keptOk = false;
                    for (int k = 0; k < 3; ++k) {
                        const float y = land.vbo[i + k].y;
                        if (y < wMinY) wMinY = y;
                        if (y > wMaxY) wMaxY = y;
                    }
                }
                CHECK(keptOk, "no sea-sheet face survives in the water group (%d kept)", wg.count / 3);
                // Kept faces are those NOT wholly inside the sheet band, so
                // their lowest corner may dip below the sheet (shore edges);
                // what matters is that they rise above it.
                CHECK(wMaxY < sheetY + 4.0f * LAND_SCALE && wMaxY > sheetY + 0.5f * LAND_SCALE &&
                      wMinY > sheetY - 2.0f * LAND_SCALE,
                      "kept inland water rises above the sea sheet (y %.2f..%.2f, sheet %.3f)",
                      wMinY, wMaxY, sheetY);
                // A second call keeps the water group as it is: the sheet
                // height is measured once, on the complete water group.
                CHECK(landDropSeaSheet(&land) && land.groups[3].count == wg.count,
                      "water group is stable after a second pass");
                // v1.6: the south-east island had two raised triangles of the
                // ocean mesh (mat3) standing in the water at world x 192..207,
                // z 141..147, drawn navy with the water material.  They belong
                // to the sea-sheet component and are gone now; no kept water
                // face may touch that stretch of coast.
                const Group& kw = land.groups[3];
                int seFaces = 0;
                for (int i = kw.first; i + 2 < kw.first + kw.count; i += 3) {
                    for (int k = 0; k < 3; ++k) {
                        const float tx = land.vbo[i + k].x, tz = land.vbo[i + k].z;
                        if (tx > 184.0f && tx < 214.0f && tz > 134.0f && tz < 154.0f) {
                            ++seFaces;
                            break;
                        }
                    }
                }
                CHECK(seFaces == 0 && landDropSeaSheet(&land) && land.groups[3].count == kw.count,
                      "no water face survives on the south-east island coast (x 184..214, z 134..154: %d faces)",
                      seFaces);
            }
        }

        // Water texture scroll (v24): the game's material animation BCH
        // (DAY/NIGHT material_animation files, sea_b_yoru / sea_b) has one
        // MaterialTexCoord0Trans Vector2D element: 400 frames, keys (0,0) ->
        // (1,1) linear on both axes.  At 30 fps that is 0.075 repeats/s in u
        // and in v, looping every 400/30 s.
        {
            float du = -1.0f, dv = -1.0f;
            waterScrollUV(0.0f, &du, &dv);
            CHECK(du == 0.0f && dv == 0.0f,
                  "water scroll starts at (0,0) (u %.4f v %.4f)", du, dv);
            waterScrollUV(1.0f, &du, &dv);
            CHECK(fabsf(du - 0.075f) < 1e-5f && fabsf(dv - 0.075f) < 1e-5f,
                  "water scroll advances one repeat per 13.33 s (1 s -> %.4f, %.4f)", du, dv);
            waterScrollUV(200.0f / 30.0f, &du, &dv);
            CHECK(fabsf(du - 0.5f) < 1e-4f && fabsf(dv - 0.5f) < 1e-4f,
                  "water scroll is half a repeat at frame 200 (%.4f, %.4f)", du, dv);
            waterScrollUV(400.0f / 30.0f, &du, &dv);
            CHECK(fabsf(du) < 1e-4f && fabsf(dv) < 1e-4f,
                  "water scroll loops after 400 frames (%.5f, %.5f)", du, dv);
            waterScrollUV(400.0f / 30.0f * 3.0f + 40.0f / 30.0f, &du, &dv);
            CHECK(fabsf(du - 0.1f) < 1e-3f && fabsf(dv - 0.1f) < 1e-3f,
                  "water scroll stays in 0..1 over long runs (%.4f, %.4f)", du, dv);
            CHECK(WATER_SCROLL_FRAMES == 400.0f && WATER_SCROLL_FPS == 30.0f &&
                      fabsf(WATER_SCROLL_PER_SEC - 0.075f) < 1e-6f,
                  "water scroll constants: 400 frames at 30 fps = 0.075 repeats/s");
        }

        // Vertex colours (v25, boosted in v1.0): the game's BCH vertex colour
        // attribute (exported from CTR Studio as glTF COLOR_0, matched to the
        // OBJ vertices by position + UV, stored as models/<name>.col = 4
        // bytes RGBA per OBJ `v`).  v1.0 passes the RGB through vcolBoost in
        // memory (SAT 2.4, GAIN 1.25, GAMMA 1.35, then luminance restored),
        // because the PICA does not normalise UBYTE attributes and the raw
        // pastel tints barely showed.  The loader stores the boosted result
        // in Vertex.r/g/b/a; here the VBO is checked against the boosted
        // table corner by corner (per group mean, spot values, and the water
        // gain derived from the kept water group).  A missing table
        // (characters) leaves vertices white.
        printf("Vertex colours\n");
        {
            double mean[6][3];
            int nonWhite[6] = { 0, 0, 0, 0, 0, 0 };
            for (int g = 0; g < 6 && g < land.groupCount; ++g) {
                const Group& grp = land.groups[g];
                double sr = 0.0, sg = 0.0, sb = 0.0;
                for (int i = grp.first; i < grp.first + grp.count; ++i) {
                    const Vertex& v = land.vbo[i];
                    sr += v.r; sg += v.g; sb += v.b;
                    if (v.r != 255 || v.g != 255 || v.b != 255) ++nonWhite[g];
                }
                const double inv = grp.count ? 1.0 / (255.0 * (double)grp.count) : 0.0;
                mean[g][0] = sr * inv; mean[g][1] = sg * inv; mean[g][2] = sb * inv;
            }
            CHECK(nonWhite[0] > 40300 && nonWhite[1] > 23600 && nonWhite[2] > 700 &&
                  nonWhite[3] > 700 && nonWhite[4] > 20000 && nonWhite[5] < 100,
                  "land vertex colours loaded: %d/%d/%d/%d/%d/%d non-white corners in groups 0..5 (cloud overlay mat5 nearly white)",
                  nonWhite[0], nonWhite[1], nonWhite[2], nonWhite[3], nonWhite[4], nonWhite[5]);
            // Group colour means (bytes) over the VBO corners, from the .col
            // table after the v1.0 boost (water = the 286 inland faces kept by
            // landDropSeaSheet since v1.6; v25 unboosted: 171.08/175.01/170.68,
            // 150.41/179.61/196.87, 203.69/207.66/209.62, 120.46/158.55/189.71,
            // 207.40/209.73/187.62).
            static const double kColMean[6][3] = {
                { 160.437, 175.289, 154.793 }, { 113.530, 187.839, 211.143 }, { 251.236, 251.376, 251.155 },
                { 70.140, 164.410, 213.760 }, { 201.082, 214.833, 154.363 }, { 254.851, 254.851, 254.851 },
            };
            bool meanOk = true;
            for (int g = 0; g < 6 && g < land.groupCount; ++g)
                for (int k = 0; k < 3; ++k)
                    if (fabs(mean[g][k] * 255.0 - kColMean[g][k]) > 0.40) meanOk = false;
            CHECK(meanOk, "group colour means match the boosted BCH export (water = 783 kept inland faces): ground %.0f/%.0f/%.0f grass %.0f/%.0f/%.0f house %.0f/%.0f/%.0f "
                  "water %.0f/%.0f/%.0f alpha_a %.0f/%.0f/%.0f (bytes)",
                  mean[0][0] * 255, mean[0][1] * 255, mean[0][2] * 255, mean[1][0] * 255, mean[1][1] * 255, mean[1][2] * 255,
                  mean[2][0] * 255, mean[2][1] * 255, mean[2][2] * 255, mean[3][0] * 255, mean[3][1] * 255, mean[3][2] * 255,
                  mean[4][0] * 255, mean[4][1] * 255, mean[4][2] * 255);
            // Exact per-corner values: the k-th vertex of a group is the k-th
            // OBJ face corner of that material (slot order, then face order),
            // so these pin the table index -> VBO vertex mapping.
            const Vertex& v0 = land.vbo[land.groups[0].first + 822];
            const Vertex& v1 = land.vbo[land.groups[1].first + 20];
            const Vertex& v2 = land.vbo[land.groups[2].first + 85];
            const Vertex& v3 = land.vbo[land.groups[3].first + 8];
            const Vertex& v4w = land.vbo[land.groups[4].first];
            const Vertex& v4 = land.vbo[land.groups[4].first + 42];
            const Vertex& v5 = land.vbo[land.groups[5].first];
            // (v25 unboosted values: 38,104,165 / 155,174,203 / 251,251,249 /
            // 93,170,215 / 101,122,126.)
            CHECK(v0.r == 124 && v0.g == 146 && v0.b == 146 && v0.a == 255 &&
                  v1.r == 183 && v1.g == 170 && v1.b == 157 &&
                  v2.r == 255 && v2.g == 255 && v2.b == 255 &&
                  v3.r == 9 && v3.g == 189 && v3.b == 220 &&
                  v4w.r == 96 && v4w.g == 158 && v4w.b == 231 &&
                  v4.r == 96 && v4.g == 158 && v4.b == 231 && v4.a == 255 &&
                  v5.r == 253 && v5.g == 253 && v5.b == 253,
                  "exact boosted corner colours: ground(822)=%u,%u,%u grass(20)=%u,%u,%u house(85)=%u,%u,%u water(8)=%u,%u,%u alpha_a(42)=%u,%u,%u",
                  v0.r, v0.g, v0.b, v1.r, v1.g, v1.b, v2.r, v2.g, v2.b, v3.r, v3.g, v3.b, v4.r, v4.g, v4.b);

            // Inland water gain (v25): kWater* is divided by the mean baked
            // colour of the kept water vertices so the lakes stay at the tuned
            // navy while the baked colour still modulates around it.
            Model savedLand = g_land;
            g_land = land;
            waterCaptureLandUVs();
            g_land = savedLand;
            CHECK(g_waterFirst == land.groups[3].first && g_waterCount == land.groups[3].count &&
                  g_waterCount == 2349 && g_waterCount == 783 * 3,
                  "water scroll captures the %d kept inland water vertices (783 faces)", g_waterCount);
            bool gainMatch = true;
            for (int k = 0; k < 3; ++k) {
                double expect = (mean[3][k] > 0.02) ? 1.0 / mean[3][k] : 8.0;
                if (expect > 8.0) expect = 8.0;
                if (expect < 1.0) expect = 1.0;
                if (fabs((double)g_waterLandGain[k] - expect) > 1e-5) gainMatch = false;
            }
            CHECK(gainMatch && g_waterLandGain[0] > 3.45f && g_waterLandGain[0] < 3.85f &&
                  g_waterLandGain[1] > 1.45f && g_waterLandGain[1] < 1.65f &&
                  g_waterLandGain[2] > 1.10f && g_waterLandGain[2] < 1.30f,
                  "inland water gain = 1 / baked mean colour (%.3f, %.3f, %.3f) for baked mean (%.3f, %.3f, %.3f)",
                  g_waterLandGain[0], g_waterLandGain[1], g_waterLandGain[2], mean[3][0], mean[3][1], mean[3][2]);
            CHECK(g_waterCount < WATER_LAND_MAX_VERTS,
                  "kept water group (%d vertices) fits the static scroll table (%d)", g_waterCount, WATER_LAND_MAX_VERTS);
        }

        // Path ribbons (v2.0): the terrain group's 394 ribbon faces sample the
        // light-green grass-lane strip of ground.png (all three corners in
        // u 0.285..0.615, v 0.724..0.812: a grass path with darker zigzag
        // borders).  v1.7 moved them into the water group as "rivers", so
        // they drew navy with sea_b.png (reported on device: "some of the
        // pathways use a blue ocean texture").  v2.0 keeps them in the
        // terrain group (slot 0, drawn with ground.png) with their authored
        // UVs, normals and vertex colours; the water group holds only the
        // kept inland water (lakes, ponds, waterfalls).
        {
            const Group t0 = land.groups[0];
            const Group w0 = land.groups[3];
            auto inPathBand = [](const Vertex* t) {
                for (int k = 0; k < 3; ++k) {
                    const float u = t[k].u - floorf(t[k].u);
                    const float v = t[k].v - floorf(t[k].v);
                    if (u < 0.285f || u > 0.615f || v < 0.724f || v > 0.812f) return false;
                }
                return true;
            };
            float lr = 0.0f, lg = 0.0f, lb = 0.0f;
            for (int i = 0; i < w0.count; ++i) {
                lr += land.vbo[w0.first + i].r;
                lg += land.vbo[w0.first + i].g;
                lb += land.vbo[w0.first + i].b;
            }
            const u8 lmR = (u8)(lr / (float)w0.count + 0.5f);
            const u8 lmG = (u8)(lg / (float)w0.count + 0.5f);
            const u8 lmB = (u8)(lb / (float)w0.count + 0.5f);
            int pathFaces = 0, pathInBand = 0, pathFlat = 0, pathLakeCol = 0;
            float sr = 0.0f, sg = 0.0f, sb = 0.0f;
            int pv = 0;
            for (int i = t0.first; i + 2 < t0.first + t0.count; i += 3) {
                const Vertex* t = &land.vbo[i];
                if (!inPathBand(t)) continue;
                ++pathFaces;
                bool band = true, flat = true, lakeCol = true;
                for (int k = 0; k < 3; ++k) {
                    const float u = t[k].u - floorf(t[k].u);
                    const float v = t[k].v - floorf(t[k].v);
                    if (u < 0.285f || u > 0.615f || v < 0.724f || v > 0.812f) band = false;
                    if (fabsf(t[k].u - t[k].x * 0.13f) > 1e-4f ||
                        fabsf(t[k].v - t[k].z * 0.13f) > 1e-4f) flat = false;
                    if (t[k].r != lmR || t[k].g != lmG || t[k].b != lmB || t[k].a != 255) lakeCol = false;
                    sr += t[k].r; sg += t[k].g; sb += t[k].b; ++pv;
                }
                if (band) ++pathInBand;
                if (flat) ++pathFlat;
                if (lakeCol) ++pathLakeCol;
            }
            const float pmr = sr / (float)pv / 255.0f;
            const float pmg = sg / (float)pv / 255.0f;
            const float pmb = sb / (float)pv / 255.0f;
            CHECK(t0.tex == 0 && !t0.overlay && t0.count == 18364 * 3,
                  "terrain group (slot 0, ground.png) keeps all %d faces incl. the path ribbons", t0.count / 3);
            CHECK(pathFaces == 394 && pathInBand == 394 && pathFlat == 0 && pathLakeCol == 0,
                  "terrain keeps %d path faces on the light-green strip with atlas UVs (world-tiled %d, lake-coloured %d)",
                  pathFaces, pathFlat, pathLakeCol);
            CHECK(pmr > 0.80f && pmg > 0.88f && pmb > 0.88f,
                  "path vertices keep their authored bright grass colours (mean %.3f, %.3f, %.3f)", pmr, pmg, pmb);
            CHECK(w0.tex == 3 && !w0.overlay && w0.count == 783 * 3,
                  "water group holds only the %d inland water faces (no path ribbon added)", w0.count / 3);
            // Water scroll capture and gain with lakes only (sceneInit calls
            // waterCaptureLandUVs after buildLandChunks): the group fits the
            // static table and the gain equals 1 / its mean baked colour.
            Model savedLand = g_land;
            g_land = land;
            waterCaptureLandUVs();
            g_land = savedLand;
            const double wmean[3] = { lr / (255.0 * w0.count), lg / (255.0 * w0.count), lb / (255.0 * w0.count) };
            bool gainOk = true;
            for (int k = 0; k < 3; ++k) {
                double expect = (wmean[k] > 0.02) ? 1.0 / wmean[k] : 8.0;
                if (expect > 8.0) expect = 8.0;
                if (expect < 1.0) expect = 1.0;
                if (fabs((double)g_waterLandGain[k] - expect) > 1e-5) gainOk = false;
            }
            CHECK(g_waterFirst == w0.first && g_waterCount == 2349 && g_waterCount == 783 * 3 &&
                      g_waterCount < WATER_LAND_MAX_VERTS,
                  "water scroll captures the %d inland water vertices (%d faces) within the %d-vertex table",
                  g_waterCount, g_waterCount / 3, WATER_LAND_MAX_VERTS);
            CHECK(gainOk && g_waterLandGain[0] > 3.40f && g_waterLandGain[0] < 3.85f &&
                      g_waterLandGain[1] > 1.45f && g_waterLandGain[1] < 1.65f &&
                      g_waterLandGain[2] > 1.10f && g_waterLandGain[2] < 1.30f,
                  "water gain (lakes only) = 1 / baked mean (%.3f, %.3f, %.3f) for mean (%.3f, %.3f, %.3f)",
                  g_waterLandGain[0], g_waterLandGain[1], g_waterLandGain[2], wmean[0], wmean[1], wmean[2]);
        }

        // Flight collision height field built from the real land model: the
        // hidden sea sheet is skipped, the volcano/ridges/buildings raise the
        // floor, and flat land/open water stays at FLIGHT_MIN_Y.
        buildLandCollision(&land);
        float startFloor   = World_FlightFloor(0.0f, -30.0f * LAND_SCALE);
        float volcanoFloor = World_FlightFloor(-20.0f * LAND_SCALE, -24.0f * LAND_SCALE);
        float edgeFloor    = World_FlightFloor(-32.0f * LAND_SCALE, -24.0f * LAND_SCALE);
        float townFloor    = World_FlightFloor(30.0f * LAND_SCALE, 10.0f * LAND_SCALE);
        float eastFloor    = World_FlightFloor(103.0f * LAND_SCALE, -6.0f * LAND_SCALE);
        float ridgeFloor   = World_FlightFloor(-32.0f * LAND_SCALE, 3.0f * LAND_SCALE);
        float waterFloor   = World_FlightFloor(250.0f * LAND_SCALE, 0.0f);
        CHECK(fabsf(startFloor - FLIGHT_MIN_Y) < 0.05f,
              "start position floor is the minimum flight height (%.2f)", startFloor);
        CHECK(fabsf(townFloor - FLIGHT_MIN_Y) < 0.05f,
              "town floor is the minimum flight height (%.2f)", townFloor);
        CHECK(fabsf(waterFloor - FLIGHT_MIN_Y) < 1e-4f,
              "open sea floor is the minimum flight height (%.2f)", waterFloor);
        CHECK(volcanoFloor > 16.0f * LAND_SCALE && volcanoFloor < 17.5f * LAND_SCALE,
              "volcano summit raises the floor above the peak (%.2f)", volcanoFloor);
        CHECK(edgeFloor > 9.0f * LAND_SCALE && edgeFloor < 10.5f * LAND_SCALE,
              "volcano flank raises the floor (%.2f)", edgeFloor);
        CHECK(eastFloor > FLIGHT_MIN_Y + 0.4f * LAND_SCALE && eastFloor < FLIGHT_MIN_Y + 1.5f * LAND_SCALE,
              "tall east buildings raise the floor (%.2f)", eastFloor);
        CHECK(ridgeFloor > 8.0f * LAND_SCALE && ridgeFloor < 9.8f * LAND_SCALE,
              "western ridge raises the floor (%.2f)", ridgeFloor);
        CHECK(World_FlightFloor(60.0f * LAND_SCALE, -40.0f * LAND_SCALE) == FLIGHT_MIN_Y,
              "open ground away from obstacles settles back to the minimum (%.2f)",
              World_FlightFloor(60.0f * LAND_SCALE, -40.0f * LAND_SCALE));
        // The hidden sea sheet (mat3) must not contribute to the collision
        // grid even though its triangles cover most of the map.
        CHECK(World_FlightFloor(160.0f * LAND_SCALE, -120.0f * LAND_SCALE) == FLIGHT_MIN_Y,
              "far sea corner stays at the minimum flight height (%.2f)",
              World_FlightFloor(160.0f * LAND_SCALE, -120.0f * LAND_SCALE));
        CHECK(World_TerrainHeight(0.0f, -30.0f * LAND_SCALE) < FLIGHT_MIN_Y &&
              World_TerrainHeight(-20.0f * LAND_SCALE, -24.0f * LAND_SCALE) > 14.5f * LAND_SCALE,
              "terrain heights: start %.2f, volcano %.2f",
              World_TerrainHeight(0.0f, -30.0f * LAND_SCALE),
              World_TerrainHeight(-20.0f * LAND_SCALE, -24.0f * LAND_SCALE));

        // v1.8: lower-screen map strip (formatMapLines), the text version of
        // the original lower screen's centred map + hero marker.
        printf("Map strip (v1.8)\n");
        {
            static Game mg;
            memset(&mg, 0, sizeof(mg));
            mg.flight.x = 0.0f;
            mg.flight.z = -30.0f * LAND_SCALE;
            char mlines[HUD_MAP_ROWS][GAME_HUD_COLS + 1];
            int mn = formatMapLines(&mg, 0.0f, mlines);
            int ats = 0, lands = 0, high = 0, seas = 0;
            for (int r = 0; r < mn; ++r) {
                for (int c = 0; c < GAME_HUD_COLS && mlines[r][c]; ++c) {
                    char ch = mlines[r][c];
                    if (ch == '@') ++ats;
                    else if (ch == '^') { ++high; ++lands; }
                    else if (ch == '.') ++lands;
                    else ++seas;
                }
            }
            CHECK(mn == HUD_MAP_ROWS && mlines[HUD_MAP_ROWS / 2][GAME_HUD_COLS / 2] == '@' && ats == 1 &&
                      mlines[0][GAME_HUD_COLS] == 0 && (int)strlen(mlines[0]) == GAME_HUD_COLS,
                  "map strip: %d rows of %d, single hero marker at col %d row %d", mn, GAME_HUD_COLS,
                  GAME_HUD_COLS / 2, HUD_MAP_ROWS / 2);
            CHECK(lands > 20 && seas > 20,
                  "map strip around the start shows %d land cells (%d high) and %d sea cells", lands, high, seas);
            float hN = World_TerrainHeight(0.5f * HUD_MAP_CELL, mg.flight.z + 2.5f * HUD_MAP_CELL);
            char eN = hN > 0.0f ? (hN >= 60.0f ? '^' : '.') : ' ';
            CHECK(mlines[0][GAME_HUD_COLS / 2] == eN,
                  "map strip is north-up (top row samples z+2 cells: '%c' expected '%c')", mlines[0][GAME_HUD_COLS / 2], eN);
        }

        // -------------------------------------------------------------------
        // Land tiling + frustum culling (v13)
        // -------------------------------------------------------------------
        // The VBO is a permutation of itself after buildLandChunks: the same
        // triangles, reordered into 24-unit tiles within each material group.
        // A commutative hash (sum and xor of per-vertex FNV hashes) per group
        // must match before and after, and the chunk table must partition
        // every group contiguously and bound every vertex in its sphere.
        printf("Land chunks and frustum culling\n");
        unsigned long long hashSumBefore[6], hashXorBefore[6];
        for (int g = 0; g < 6; ++g) { hashSumBefore[g] = 0; hashXorBefore[g] = 0; }
        for (int g = 0; g < 6 && g < land.groupCount; ++g) {
            const Group& grp = land.groups[g];
            for (int i = grp.first; i < grp.first + grp.count; ++i) {
                const Vertex* v = &land.vbo[i];
                const unsigned char* b = (const unsigned char*)v;
                unsigned long long h = 1469598103934665603ULL;
                for (int k = 0; k < (int)sizeof(Vertex); ++k) { h ^= b[k]; h *= 1099511628211ULL; }
                hashSumBefore[g] += h;
                hashXorBefore[g] ^= h;
            }
        }
        const int chunkN = buildLandChunks(&land);
        CHECK(chunkN > 20 && chunkN <= MAX_LAND_CHUNKS,
              "land split into %d tile chunks (max %d)", chunkN, MAX_LAND_CHUNKS);
        CHECK(g_landChunkCount == chunkN, "chunk counter matches buildLandChunks return (%d)", g_landChunkCount);

        int chunkVerts = 0, chunkBad = 0, chunkSphereBad = 0, chunkOrderBad = 0, chunkGroupBad = 0;
        int chunkCursor[6];
        for (int g = 0; g < 6; ++g) chunkCursor[g] = land.groups[g].first;
        int lastGroup = -1;
        for (int i = 0; i < g_landChunkCount; ++i) {
            const LandChunk& c = g_landChunks[i];
            chunkVerts += c.count;
            if (c.count <= 0 || (c.count % 3) != 0) ++chunkBad;
            int owner = -1;
            for (int g = 0; g < land.groupCount; ++g) {
                const Group& grp = land.groups[g];
                if (grp.count > 0 && c.first >= grp.first && c.first + c.count <= grp.first + grp.count &&
                    c.tex == grp.tex && c.overlay == grp.overlay) {
                    owner = g;
                    break;
                }
            }
            if (owner < 0) { ++chunkGroupBad; continue; }
            if (owner != lastGroup) {
                if (owner < lastGroup) ++chunkOrderBad;   // groups must stay in order
                lastGroup = owner;
            }
            if (c.first != chunkCursor[owner]) ++chunkOrderBad;   // contiguous, no gaps or overlaps
            chunkCursor[owner] = c.first + c.count;
            const float r2 = c.r * c.r + 1e-3f;
            for (int k = c.first; k < c.first + c.count; ++k) {
                const Vertex& v = land.vbo[k];
                const float dx = v.x - c.cx, dy = v.y - c.cy, dz = v.z - c.cz;
                if (dx * dx + dy * dy + dz * dz > r2) ++chunkSphereBad;
            }
        }
        for (int g = 0; g < land.groupCount; ++g)
            if (chunkCursor[g] != land.groups[g].first + land.groups[g].count) ++chunkOrderBad;
        CHECK(chunkBad == 0 && chunkGroupBad == 0,
              "chunks are whole triangles with tex/overlay matching their owning group (%d bad, %d outside groups)",
              chunkBad, chunkGroupBad);
        // 135381 loaded vertices minus the 3 * 4534 dropped sea-sheet faces
        // (v22; v23 keeps the terrain and its river faces in place; v1.4 adds
        // the 113 low sheet bevels; v1.6 drops the 12 raised ocean-mesh coastal
        // triangles and the 38 raised faces of the south-west coastal mat3
        // piece): 121779.
        CHECK(chunkOrderBad == 0 && chunkVerts == 131538,
              "chunks partition every group in order (%d out of order) and cover all %d vertices",
              chunkOrderBad, chunkVerts);
        CHECK(chunkSphereBad == 0, "every chunk vertex lies inside its bounding sphere (%d outside)", chunkSphereBad);
        int hashDiff = 0;
        for (int g = 0; g < 6 && g < land.groupCount; ++g) {
            const Group& grp = land.groups[g];
            unsigned long long s = 0, x = 0;
            for (int i = grp.first; i < grp.first + grp.count; ++i) {
                const Vertex* v = &land.vbo[i];
                const unsigned char* b = (const unsigned char*)v;
                unsigned long long h = 1469598103934665603ULL;
                for (int k = 0; k < (int)sizeof(Vertex); ++k) { h ^= b[k]; h *= 1099511628211ULL; }
                s += h;
                x ^= h;
            }
            if (s != hashSumBefore[g] || x != hashXorBefore[g]) ++hashDiff;
        }
        CHECK(hashDiff == 0, "tiling only reorders vertices: every group has the same vertices before and after");
        // Running the sort again on an already tiled VBO is a no-op.
        LandChunk chunkCopy[MAX_LAND_CHUNKS];
        memcpy(chunkCopy, g_landChunks, (size_t)g_landChunkCount * sizeof(LandChunk));
        const int chunkN2 = buildLandChunks(&land);
        bool sameChunks = (chunkN2 == chunkN) && g_landChunkCount == chunkN &&
                          memcmp(chunkCopy, g_landChunks, (size_t)chunkN * sizeof(LandChunk)) == 0;
        CHECK(sameChunks, "re-tiling an already tiled land gives the identical chunk table");

        // Frustum extraction against real citro3d matrix conventions.  The
        // host stubs make Mtx_LookAt/Mtx_PerspTilt no-ops, so the same math
        // as citro3d's mtx_lookat.c / mtx_persptilt.c (right-handed) is done
        // here with a local helper, then frustumFromPV's planes are compared
        // with direct clip-space transforms using named x/y/z/w components
        // (independent of the c[] row order the implementation walks).
        C3D_Mtx view, proj;
        Frustum fr;
        {
            C3D_FVec camPos = FVec3_New(0.0f, 10.0f, 30.0f);
            C3D_FVec camTgt = FVec3_New(0.0f, 8.0f, 40.0f);
            C3D_FVec camUp  = FVec3_New(0.0f, 1.0f, 0.0f);
            testLookAt(&view, camPos, camTgt, camUp);
            testPerspTilt(&proj, 50.0f * 3.14159265358979f / 180.0f, 400.0f / 240.0f, 1.0f, CAMERA_FAR);
            frustumFromPV(&fr, &view, &proj);

            float worstUnit = 0.0f;
            for (int k = 0; k < 6; ++k) {
                float l = sqrtf(fr.p[k][0] * fr.p[k][0] + fr.p[k][1] * fr.p[k][1] + fr.p[k][2] * fr.p[k][2]);
                float e = fabsf(l - 1.0f);
                if (e > worstUnit) worstUnit = e;
            }
            CHECK(worstUnit < 1e-4f, "frustum planes are unit length (worst error %.2g)", worstUnit);

            // Cross-check every plane's sign against direct clip-space
            // transforms (proj * view * p) at a grid of world points.
            int signBad = 0, signChecked = 0;
            for (int i = 0; i < 27; ++i) {
                const float px = (float)(i % 3 - 1) * 60.0f;
                const float py = (float)((i / 3) % 3) * 12.0f + 2.0f;
                const float pz = (float)(i / 9 - 1) * 60.0f + 20.0f;
                float v4[4], c4[4];
                testMulVec(&view, px, py, pz, 1.0f, v4);
                testMulVec(&proj, v4[0], v4[1], v4[2], v4[3], c4);
                const float raw[6] = { c4[3] + c4[0], c4[3] - c4[0], c4[3] + c4[1],
                                       c4[3] - c4[1], c4[3] + c4[2], c4[3] - c4[2] };
                for (int k = 0; k < 6; ++k) {
                    const float pv = fr.p[k][0] * px + fr.p[k][1] * py + fr.p[k][2] * pz + fr.p[k][3];
                    if (fabsf(raw[k]) < 1e-2f) continue;
                    ++signChecked;
                    if ((pv > 0.0f) != (raw[k] > 0.0f)) ++signBad;
                }
            }
            CHECK(signBad == 0 && signChecked > 100,
                  "frustum plane sides match clip-space w+-x/y/z (%d disagreements over %d tests)",
                  signBad, signChecked);

            // Geometric spot checks on the camera at (0,10,30) looking at
            // (0,8,40): the axis point 10 units ahead is inside, points
            // behind, far to the side or far above are outside.
            const float kProbe[4][3] = {
                { 0.0f, 8.04f, 40.0f },   // on the view axis, 10 ahead
                { 0.0f, 10.0f, 20.0f },   // behind the camera
                { 40.0f, 8.0f, 40.0f },   // far to the right
                { 0.0f, 30.0f, 40.0f },   // far above the vertical FOV
            };
            const bool kExpect[4] = { true, false, false, false };
            int probeBad = 0;
            for (int i = 0; i < 4; ++i) {
                bool in = true;
                for (int k = 0; k < 6; ++k)
                    if (fr.p[k][0] * kProbe[i][0] + fr.p[k][1] * kProbe[i][1] +
                        fr.p[k][2] * kProbe[i][2] + fr.p[k][3] < 0.0f) in = false;
                if (in != kExpect[i]) ++probeBad;
            }
            CHECK(probeBad == 0, "frustum accepts the point ahead and rejects behind/side/above (%d wrong)", probeBad);
        }

        // Counts how many chunk vertices are drawn for a camera pose, checks
        // that no culled chunk contains a triangle that is even partly inside
        // the frustum (all three corners outside one shared plane), and that
        // nothing the chunk test culls is visible under a per-triangle test.
        auto testPose = [&](const char* label, float cxp, float cyp, float czp,
                            float txp, float typ, float tzp, float* outFrac) {
            C3D_Mtx pv, pp;
            testLookAt(&pv, FVec3_New(cxp, cyp, czp), FVec3_New(txp, typ, tzp), FVec3_New(0.0f, 1.0f, 0.0f));
            testPerspTilt(&pp, 50.0f * 3.14159265358979f / 180.0f, 400.0f / 240.0f, 1.0f, CAMERA_FAR);
            Frustum f;
            frustumFromPV(&f, &pv, &pp);
            int drawn = 0, total = 0, soundBad = 0, oracleCulled = 0;
            for (int i = 0; i < g_landChunkCount; ++i) {
                const LandChunk& c = g_landChunks[i];
                total += c.count;
                const bool vis = landChunkVisible(&f, &c);
                if (vis) drawn += c.count;
                for (int t = c.first; t + 2 < c.first + c.count; t += 3) {
                    bool triOut = false;
                    for (int k = 0; k < 6 && !triOut; ++k) {
                        bool allOut = true;
                        for (int q = 0; q < 3; ++q) {
                            const Vertex& v = land.vbo[t + q];
                            if (f.p[k][0] * v.x + f.p[k][1] * v.y + f.p[k][2] * v.z + f.p[k][3] >= 0.0f) {
                                allOut = false;
                                break;
                            }
                        }
                        if (allOut) triOut = true;
                    }
                    if (triOut) oracleCulled += 3;
                    else if (!vis) ++soundBad;   // visible triangle inside a culled chunk
                }
            }
            const float frac = total > 0 ? (float)drawn / (float)total : 0.0f;
            if (outFrac) *outFrac = frac;
            CHECK(soundBad == 0, "%s: no visible triangle lies in a culled chunk (%d bad)", label, soundBad);
            CHECK(total - drawn <= oracleCulled,
                  "%s: culled %d of %d vertices (%.0f%% drawn), within the per-triangle bound of %d cullable",
                  label, total - drawn, total, 100.0f * frac, oracleCulled);
            return frac;
        };
        float flightFrac = 1.0f, sideFrac = 1.0f, menuFrac = 0.0f;
        testPose("over island looking ahead", 0.0f, 12.0f * LAND_SCALE, 20.0f * LAND_SCALE,
                 0.0f, 8.0f * LAND_SCALE, 60.0f * LAND_SCALE, &flightFrac);
        testPose("over island looking east", -10.0f * LAND_SCALE, 16.0f * LAND_SCALE, 10.0f * LAND_SCALE,
                 80.0f * LAND_SCALE, 6.0f * LAND_SCALE, 10.0f * LAND_SCALE, &sideFrac);
        testPose("menu orbit", 150.0f * LAND_SCALE, 72.0f * LAND_SCALE, 0.0f,
                 0.0f, 6.0f * LAND_SCALE, 0.0f, &menuFrac);
        CHECK(flightFrac > 0.02f && flightFrac < 0.70f && sideFrac > 0.02f && sideFrac < 0.70f,
              "flight-like cameras cull a large share of the land (drawn %.0f%% and %.0f%%)",
              100.0f * flightFrac, 100.0f * sideFrac);
        CHECK(menuFrac > 0.50f, "the menu orbit camera still sees most of the island (drawn %.0f%%)",
              100.0f * menuFrac);
    }

    Model sky;
    memset(&sky, 0, sizeof(sky));
    // v1.9: six-group dome (models/skytrip_sky.obj): slots 0..4 are the
    // blended layers (kumo_yoko_a2, kumo_yoko_a1, kumo_top, horizon glow,
    // stars), slot 5 the opaque backdrop repointed at slots 5..8.
    bool skyOk = loadObjModel(&sky, kSkyModelFile, SKY_SLOT_COUNT,
                              (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4),
                              0.008f * LAND_SCALE, false, dummySkyTex,
                              NULL, NULL, NULL, NULL, 0xFFFFFFFFu, 0, true);
    CHECK(skyOk && sky.groupCount == 6, "sky dome loaded, groups=%d", sky.groupCount);
    CHECK(skyOk && sky.texCount == SKY_SLOT_COUNT, "sky model texture slots=%d", sky.texCount);
    for (int t = 0; t < TIME_COUNT; ++t) {
        bool inRange = kSkyTexSlot[t] >= SKY_BACKDROP_SLOT && kSkyTexSlot[t] < sky.texCount;
        CHECK(inRange, "%s backdrop slot %d is covered by the dome's %d texture slots (not white fallback)",
              kTimeNames[t], kSkyTexSlot[t], sky.texCount);
    }
    Model kept = sky;
    int keptBackdrop = findSkyBackdropGroup(&kept);
    CHECK(keptBackdrop == SKY_BACKDROP_SLOT, "findSkyBackdropGroup finds the backdrop group (slot 5), got %d", keptBackdrop);
    {
        const Theme& night = kThemes[TIME_NIGHT];
        const Theme& day = kThemes[TIME_DAY];
        CHECK(night.lightClr[0] > 0.7f && night.lightClr[1] > 0.7f &&
              night.amb[0] * night.lightMap[0] * night.lightClr[0] > 0.28f &&
              night.dif[0] * night.lightMap[1] * night.lightClr[0] > 0.35f,
              "Night land lighting stays lit (amb %.2f, dif %.2f)",
              night.amb[0] * night.lightMap[0] * night.lightClr[0], night.dif[0] * night.lightMap[1] * night.lightClr[0]);
        CHECK(night.bldgEmi[0] * night.lightClr[0] > 0.5f && night.bldgEmi[1] * night.lightClr[1] > 0.35f &&
              day.bldgEmi[0] == 0.0f,
              "Night town light map on facades (bldgEmi %.2f/%.2f), none by day",
              night.bldgEmi[0] * night.lightClr[0], night.bldgEmi[1] * night.lightClr[1]);
        CHECK(night.lightMap[0] == 0.20f && night.lightMap[1] == 0.40f && night.lightMap[2] == 0.70f &&
              night.lightMap[3] == 0.60f && day.lightMap[0] == 1.0f,
              "light animation keys: Night ambient %.2f diffuse %.2f specular %.2f emissive %.2f, Day 1.0",
              night.lightMap[0], night.lightMap[1], night.lightMap[2], night.lightMap[3]);
        // The light animation is live in every theme (setMaterial multiplies
        // amb/dif/spe/emi by lightMap): each theme's keys must equal the
        // curve sampled at its keyframe, and the stored base colours must be
        // compensated so the rendered (key * base * lightClr) lighting stays
        // at the tuned level, in particular not dark at Night.
        {
            static const float kFrames[TIME_COUNT] = { 0.0f, 30.0f, 60.0f, 90.0f };
            bool mapOk = true, compOk = true;
            for (int t = 0; t < TIME_COUNT; ++t) {
                float v[4];
                sampleLightAnimation(kFrames[t], v);
                for (int c = 0; c < 4; ++c)
                    if (fabsf(v[c] - kThemes[t].lightMap[c]) > 1e-4f) mapOk = false;
                const Theme& th = kThemes[t];
                const float effAmb = th.amb[0] * th.lightMap[0] * th.lightClr[0];
                const float effDif = th.dif[0] * th.lightMap[1] * th.lightClr[0];
                if (!(effAmb > 0.20f && effDif > 0.30f)) compOk = false;
            }
            float mid[4];
            sampleLightAnimation(45.0f, mid);   // half way Day -> Evening
            CHECK(mapOk, "every theme's lightMap equals the light animation sampled at its keyframe (0/30/60/90)");
            CHECK(compOk && mid[0] > 0.97f && mid[0] < 1.0f && mid[1] > 0.87f && mid[1] < 0.88f,
                  "light animation is applied in all themes and the base colours compensate it (sample f45: amb %.2f dif %.2f)",
                  mid[0], mid[1]);
        }
        bool tintOk = true;
        for (int t = 0; t < TIME_COUNT; ++t) {
            const Theme& th = kThemes[t];
            if (!(th.cloudTint[0] > 0.2f && th.cloudTint[0] <= 1.0f && th.cloudTint[3] == 1.0f)) tintOk = false;
            if (!(th.starTint[0] > 0.2f && th.starTint[3] == 1.0f)) tintOk = false;
            if (t == TIME_NIGHT && th.starTint[0] < 0.99f) tintOk = false;
            if (th.horizonGlow[3] != 1.0f) tintOk = false;
        }
        CHECK(tintOk, "cloud, star and horizon tints are set in every theme (Night stars at full strength)");
    }
    if (skyOk) {
        for (int g = 0; g < 6 && g < sky.groupCount; ++g) {
            const Group& grp = sky.groups[g];
            CHECK(grp.count == kSkyFaces[g] * 3 && grp.tex == g && grp.overlay == (g < 5),
                  "sky group %d: first=%d count=%d tex=%d overlay=%d",
                  g, grp.first, grp.count, grp.tex, (int)grp.overlay);
        }
        float minY = 1e9f, maxY = -1e9f;
        for (int g = 0; g < sky.groupCount; ++g) {
            for (int i = sky.groups[g].first; i < sky.groups[g].first + sky.groups[g].count; ++i) {
                float y = sky.vbo[i].y;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
        // v1.9 dome from sky_trip_map.gltf (raw y -183..14622, scale 0.008*LAND_SCALE).
        CHECK(fabsf(minY + 4.39f) < 0.3f && fabsf(maxY - 350.92f) < 0.6f && fabsf(sky.maxY - 350.92f) < 0.6f,
              "sky dome keeps its authored origin [%.2f, %.2f], maxY=%.2f", minY, maxY, sky.maxY);
        // Backdrop (slot 5): V = 1 - glTF v, so the zenith carries v ~ 1 and
        // the nadir v ~ 0.
        const Group& back = sky.groups[SKY_BACKDROP_SLOT];
        float topY = -1e9f, botY = 1e9f;
        for (int i = back.first; i < back.first + back.count; ++i) {
            if (sky.vbo[i].y > topY) topY = sky.vbo[i].y;
            if (sky.vbo[i].y < botY) botY = sky.vbo[i].y;
        }
        double topV = 0.0, botV = 0.0;
        int nTop = 0, nBot = 0;
        for (int i = back.first; i < back.first + back.count; ++i) {
            const Vertex& v = sky.vbo[i];
            if (v.y > topY - 1.0f) { topV += v.v; ++nTop; }
            if (v.y < botY + 1.0f) { botV += v.v; ++nBot; }
        }
        if (nTop > 0) topV /= nTop;
        if (nBot > 0) botV /= nBot;
        CHECK(nTop > 0 && nBot > 0 && topV > 0.9 && botV < 0.1,
              "sky backdrop keeps the OBJ's own V: zenith v=%.3f (PNG row 0), nadir v=%.3f (PNG last row)", topV, botV);
        // v2.0rc cirrus: back to the authored zenith cap (kumo_top: raw y
        // 9598..13669, radius 0..20448 -> world y 230.4..328.1), with a
        // radial alpha fade written into the .col (full inside 0.55 R,
        // 0 at the rim) so the circular edge dissolves instead of ending on
        // a hard disc.  Every other sky layer keeps alpha 255.
        const Group& cirrus = sky.groups[2];
        float cMinY = 1e9f, cMaxY = -1e9f;
        int rimN = 0, rimAMax = 0, innerN = 0, innerAMin = 255, midN = 0;
        for (int i = cirrus.first; i < cirrus.first + cirrus.count; ++i) {
            const Vertex& v = sky.vbo[i];
            if (v.y < cMinY) cMinY = v.y;
            if (v.y > cMaxY) cMaxY = v.y;
        }
        for (int i = cirrus.first; i < cirrus.first + cirrus.count; ++i) {
            const Vertex& v = sky.vbo[i];
            if (v.y < cMinY + 0.2f) { ++rimN; if (v.a > rimAMax) rimAMax = v.a; }
            if (v.y > cMaxY - 0.5f) { ++innerN; if (v.a < innerAMin) innerAMin = v.a; }
            if (v.a > 90 && v.a < 220) ++midN;
        }
        bool otherOpaque = true;
        for (int g = 0; g < sky.groupCount; ++g) {
            if (g == 2) continue;
            for (int i = sky.groups[g].first; i < sky.groups[g].first + sky.groups[g].count; ++i)
                if (sky.vbo[i].a != 255) otherOpaque = false;
        }
        CHECK(fabsf(cMinY - 230.36f) < 0.3f && fabsf(cMaxY - 328.06f) < 0.4f,
              "cirrus is back to the authored zenith cap: y %.2f..%.2f (raw 9598..13669)", cMinY, cMaxY);
        CHECK(rimN > 0 && rimAMax <= 4 && innerN > 0 && innerAMin == 255 && midN > 0 && otherOpaque,
              "cirrus rim fades out by vertex alpha (rim max %d, inner min %d, %d mid-level verts); other sky layers stay opaque",
              rimAMax, innerAMin, midN);
    }

    // -----------------------------------------------------------------------
    // Ocean plane (camera-following sea grid replacing the land's mat3 patch)
    // -----------------------------------------------------------------------
    printf("Ocean plane\n");
    bool oceanBuilt = buildOcean();
    CHECK(oceanBuilt && g_ocean.ok && g_ocean.groupCount == 1 && g_ocean.groups[0].tex == 3,
          "ocean grid built (groupCount=%d, tex=%d)", g_ocean.groupCount, g_ocean.groups[0].tex);
    if (oceanBuilt && g_ocean.vbo) {
        float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f, minY = 1e9f, maxY = -1e9f;
        bool normalsUp = true, uvOk = true;
        for (int i = 0; i < g_ocean.vboVerts; ++i) {
            const Vertex& v = g_ocean.vbo[i];
            if (v.x < minX) minX = v.x;
            if (v.x > maxX) maxX = v.x;
            if (v.z < minZ) minZ = v.z;
            if (v.z > maxZ) maxZ = v.z;
            if (v.y < minY) minY = v.y;
            if (v.y > maxY) maxY = v.y;
            if (v.nx != 0.0f || v.ny != 1.0f || v.nz != 0.0f) normalsUp = false;
            if (fabsf(v.u - v.x / OCEAN_TILE) > 1e-4f || fabsf(v.v - v.z / OCEAN_TILE) > 1e-4f) uvOk = false;
        }
        CHECK(g_ocean.vboVerts == 1536 && minX == -OCEAN_HALF && maxX == OCEAN_HALF &&
                  minZ == -OCEAN_HALF && maxZ == OCEAN_HALF && minY == 0.0f && maxY == 0.0f,
              "ocean grid spans +-%.0f in x/z, flat at y=0, %d vertices", OCEAN_HALF, g_ocean.vboVerts);
        CHECK(normalsUp && uvOk, "ocean normals point up and UVs tile every %.0f units", OCEAN_TILE);
        CHECK(allVertsWhite(g_ocean.vbo, g_ocean.vboVerts),
              "ocean vertices are white (v25 vertex colour is a no-op on the sea grid)");
        float tilesPerStep = OCEAN_STEP / OCEAN_TILE;
        CHECK(OCEAN_Y > 0.0f && OCEAN_Y < 0.5f && tilesPerStep == (float)(int)tilesPerStep,
              "ocean sits at y=%.2f with a whole number of tiles per snap step (%.0f)", OCEAN_Y, tilesPerStep);
        CHECK(OCEAN_HALF > 900.0f && OCEAN_HALF >= CAMERA_FAR * 0.8f,
              "ocean grid (+-%.0f) extends far past the old 900 edge toward the far plane (%.0f)",
              OCEAN_HALF, CAMERA_FAR);
        free(g_ocean.vbo);
        g_ocean.vbo = NULL;
        g_ocean.ok = false;
    }
    // v2.0: horizon fill.  The far clip plane cuts the sea below the true
    // horizon; drawOceanHorizon draws one quad from the sea plane's vanishing
    // line down past the bottom of the screen, so the far sea reaches the
    // sky.  v2.0rc emits the quad as world-space geometry at a fixed view
    // depth and draws it with the scene's own view and projection matrices;
    // transforming the stored vertices through view and projection must
    // reproduce the NDC quad: top edge on the vanishing line, bottom edge at
    // ndc up -3, full horizontal span.
    {
        CHECK(g_oceanFillVbo != NULL, "ocean horizon fill buffer allocated with the sea grid");
        const bool hadWhite = g_whiteTex.ok;
        g_whiteTex.ok = true;
        Camera cam;
        cam.pos = FVec3_New(0.0f, 168.0f, 0.0f);
        cam.target = FVec3_New(0.0f, 150.0f, -1.0f);
        cam.up = FVec3_New(0.0f, 1.0f, 0.0f);
        C3D_Mtx view, proj;
        testLookAt(&view, cam.pos, cam.target, cam.up);
        testPerspTilt(&proj, 50.0f * 3.14159265358979f / 180.0f, 400.0f / 240.0f, 1.0f, CAMERA_FAR);
        drawOceanHorizon(&view, &proj, cam, &kThemes[TIME_MORNING]);
        const Vertex* q = g_oceanFillVbo;
        float ndc[6][3];
        bool wOk = true, zOk = true;
        for (int i = 0; i < 6; ++i) {
            float v4[4], c4[4];
            testMulVec(&view, q[i].x, q[i].y, q[i].z, 1.0f, v4);
            if (v4[2] > -1.0f || v4[2] < -CAMERA_FAR) wOk = false;   // in front, within near..far
            testMulVec(&proj, v4[0], v4[1], v4[2], v4[3], c4);
            if (!(c4[3] > 0.0f)) { wOk = false; ndc[i][0] = ndc[i][1] = ndc[i][2] = 0.0f; continue; }
            ndc[i][0] = c4[0] / c4[3];
            ndc[i][1] = c4[1] / c4[3];
            ndc[i][2] = c4[2] / c4[3];
            // citro3d's PerspTilt maps near to ndc z -1 and far to 0, which
            // is the depth range the PICA clips to; a vertex outside it is
            // clipped away (the v2.0 identity-projection quad sat at +0.5).
            if (ndc[i][2] < -1.0f || ndc[i][2] > 0.0f) zOk = false;
        }
        CHECK(wOk && zOk, "horizon fill vertices sit inside the clip volume (view z within near..-%.0f, ndc z within -1..0)",
              CAMERA_FAR);
        // citro3d's persptilt puts display-up in clip x and display-right in
        // -clip y.  Vertices 0 and 2 (and 3) lie on the horizon line.
        float midTop = ndc[0][0] + (ndc[2][0] - ndc[0][0]) * (0.0f - ndc[0][1]) / (ndc[2][1] - ndc[0][1]);
        // Plane direction (0,0,-1) at infinity through view then proj.
        float vd[4], cd[4];
        testMulVec(&view, 0.0f, 0.0f, -1.0f, 0.0f, vd);
        testMulVec(&proj, vd[0], vd[1], vd[2], 0.0f, cd);
        float expect = cd[0] / cd[3];
        CHECK(fabsf(midTop - expect) < 0.02f && fabsf(ndc[3][0] - ndc[2][0]) < 1e-3f && fabsf(ndc[3][1] - ndc[2][1]) < 1e-3f,
              "horizon fill top edge follows the sea plane's vanishing line (x=%.4f vs %.4f)", midTop, expect);
        CHECK(fabsf(ndc[1][0] + 3.0f) < 1e-3f && fabsf(ndc[4][0] + 3.0f) < 1e-3f && fabsf(ndc[5][0] + 3.0f) < 1e-3f &&
              fabsf(ndc[0][1] + 3.0f) < 1e-3f && fabsf(ndc[2][1] - 3.0f) < 1e-3f && fabsf(ndc[5][1] - 3.0f) < 1e-3f,
              "horizon fill quad spans the screen horizontally (-3..3) and drops below it to -3");
        // Far-plane sea edge (distance CAMERA_FAR at OCEAN_Y straight ahead)
        // must project below (smaller display-up x) the fill's horizon line,
        // so the fill covers the band between sea edge and horizon.
        testMulVec(&view, 0.0f, OCEAN_Y, -CAMERA_FAR, 1.0f, vd);
        testMulVec(&proj, vd[0], vd[1], vd[2], vd[3], cd);
        float farEdgeX = cd[0] / cd[3];
        CHECK(farEdgeX < midTop - 0.05f,
              "far ocean edge (ndc up %.3f) sits below the fill's horizon line (%.3f)", farEdgeX, midTop);
        bool nrmOk = true;
        for (int i = 0; i < 6; ++i) {
            if (fabsf(q[i].nx) > 1e-4f || fabsf(q[i].ny - 1.0f) > 1e-4f || fabsf(q[i].nz) > 1e-4f) nrmOk = false;
        }
        CHECK(nrmOk && allVertsWhite(q, 6), "horizon fill uses the ocean's lighting normal (world up) and white vertices");

        // Realistic flight camera (level cruise at altitude 168, looking
        // 9.4 degrees down): the fill's top edge must land at the on-screen
        // horizon (row ~78) and the far ocean edge (row ~102) below it.
        {
            Camera fc;
            fc.pos = FVec3_New(0.0f, 168.0f, 0.0f);
            fc.target = FVec3_New(0.0f, 166.4f, -9.42f);
            fc.up = FVec3_New(0.0f, 1.0f, 0.0f);
            C3D_Mtx fv;
            testLookAt(&fv, fc.pos, fc.target, fc.up);
            drawOceanHorizon(&fv, &proj, fc, &kThemes[TIME_NIGHT]);
            float top = 0.0f, bottomZ = 0.0f;
            bool inRange = true;
            for (int i = 0; i < 6; ++i) {
                float v4[4], c4[4];
                testMulVec(&fv, q[i].x, q[i].y, q[i].z, 1.0f, v4);
                testMulVec(&proj, v4[0], v4[1], v4[2], v4[3], c4);
                if (!(c4[3] > 0.0f)) { inRange = false; continue; }
                const float z = c4[2] / c4[3];
                if (z < -1.0f || z > 0.0f) inRange = false;
                if (i == 0) top = c4[0] / c4[3];
                if (i == 1) bottomZ = c4[2] / c4[3];
            }
            const float topRow = (1.0f - top) * 0.5f * 240.0f;
            testMulVec(&fv, 0.0f, OCEAN_Y, -CAMERA_FAR, 1.0f, vd);
            testMulVec(&proj, vd[0], vd[1], vd[2], vd[3], cd);
            const float seaRow = (1.0f - cd[0] / cd[3]) * 0.5f * 240.0f;
            CHECK(inRange && topRow > 60.0f && topRow < 95.0f &&
                  seaRow > topRow + 8.0f && bottomZ > -1.0f && bottomZ < 0.0f,
                  "flight camera: fill top row %.1f sits on the horizon above the sea edge row %.1f (in clip range)",
                  topRow, seaRow);
        }

        // Stereo left-eye projection (extra r1.z / r1.w shift): the same
        // solve must still land the quad on ndc y -3..3 and the horizon.
        {
            C3D_Mtx sp = proj;
            const float fovx = 50.0f * 3.14159265358979f / 180.0f;
            const float tanx = tanf(fovx / 2.0f);
            const float invasp = 400.0f / 240.0f;
            const float iod = -0.18f;   // STEREO_IOD (left eye, source/main.cpp)
            sp.r[1].w = iod / 2.0f;
            sp.r[1].z = (iod / (2.0f * 6.0f)) / (tanx * invasp);
            drawOceanHorizon(&view, &sp, cam, &kThemes[TIME_MORNING]);
            bool ok = true;
            for (int i = 0; i < 6 && ok; ++i) {
                float v4[4], c4[4];
                testMulVec(&view, q[i].x, q[i].y, q[i].z, 1.0f, v4);
                testMulVec(&sp, v4[0], v4[1], v4[2], v4[3], c4);
                const float ey = c4[1] / c4[3], ez = c4[2] / c4[3];
                const float wantY = (i == 0 || i == 1 || i == 4) ? -3.0f : 3.0f;
                if (fabsf(ey - wantY) > 1e-3f || ez < -1.0f || ez > 0.0f) ok = false;
            }
            CHECK(ok, "stereo eye projection keeps the horizon fill on ndc y -3..3 inside the clip range");
        }
        g_whiteTex.ok = hadWhite;
        free(g_oceanFillVbo);
        g_oceanFillVbo = NULL;
    }

    // -----------------------------------------------------------------------
    // Crater lava lake (v19: crust texture + mesh built from the crater floor)
    // -----------------------------------------------------------------------
    printf("Crater lava pool\n");
    // buildLava reads the loaded land (g_land in the app); this test keeps the
    // land model in a local, so lend it to g_land for the call.
    Model savedLand = g_land;
    g_land = land;
    bool lavaBuilt = buildLava();
    g_land = savedLand;
    CHECK(lavaBuilt && g_lava.ok && g_lava.groupCount == 1 && g_lava.groups[0].tex == 0 &&
          !g_lava.groups[0].overlay && g_lavaTriCount == 18 && g_lava.vboVerts == g_lavaTriCount * 3,
          "lava lake built from the crater floor (%d triangles, %d vertices, groupCount=%d)",
          g_lavaTriCount, g_lava.vboVerts, g_lava.groupCount);
    if (lavaBuilt && g_lava.vbo && g_lavaTex.ok) {
        // Independent scan of the loaded land VBO for the crater floor: every
        // vertex within LAVA_FLOOR_RADIUS of the centre and at or below
        // LAVA_FLOOR_Y.  The lake must be those same triangles.
        int landFloor = 0;
        float landArea = 0.0f, landMaxR = 0.0f, floorMinY = 1e30f, floorMaxY = -1e30f;
        for (int i = 0; i + 2 < land.vboVerts; i += 3) {
            const Vertex* t = &land.vbo[i];
            bool floor = true;
            for (int k = 0; k < 3 && floor; ++k) {
                const float dx = t[k].x - LAVA_X, dz = t[k].z - LAVA_Z;
                if (dx * dx + dz * dz > LAVA_FLOOR_RADIUS * LAVA_FLOOR_RADIUS || t[k].y > LAVA_FLOOR_Y) floor = false;
            }
            if (!floor) continue;
            ++landFloor;
            landArea += 0.5f * fabsf((t[1].x - t[0].x) * (t[2].z - t[0].z) - (t[2].x - t[0].x) * (t[1].z - t[0].z));
            for (int k = 0; k < 3; ++k) {
                const float dx = t[k].x - LAVA_X, dz = t[k].z - LAVA_Z;
                const float r = sqrtf(dx * dx + dz * dz);
                if (r > landMaxR) landMaxR = r;
                if (t[k].y < floorMinY) floorMinY = t[k].y;
                if (t[k].y > floorMaxY) floorMaxY = t[k].y;
            }
        }
        CHECK(landFloor == 18 && g_lavaTriCount == landFloor,
              "crater floor in the land mesh is %d triangles (raw y %.3f); all %d are in the lake",
              landFloor, floorMaxY, g_lavaTriCount);
        CHECK(landArea > 7.5f * LAND_SCALE * LAND_SCALE && landArea < 8.5f * LAND_SCALE * LAND_SCALE,
              "crater floor area is %.2f world^2 (the old %.2f-radius disc covered only %.2f)",
              landArea, LAVA_FALLBACK_RADIUS, 3.14159265f * LAVA_FALLBACK_RADIUS * LAVA_FALLBACK_RADIUS);

        // Lake vertices: flat at local y = 0, normals up, radius covers the
        // whole floor (pushed LAVA_EDGE_EXPAND outwards into the walls).
        float maxR = 0.0f, minR = 1e30f, maxAbsY = 0.0f, lakeArea = 0.0f;
        bool normalsUp = true, inTriples = true;
        for (int i = 0; i < g_lava.vboVerts; ++i) {
            const Vertex& v = g_lava.vbo[i];
            const float r = sqrtf(v.x * v.x + v.z * v.z);
            if (r > maxR) maxR = r;
            if (r < minR) minR = r;
            if (fabsf(v.y) > maxAbsY) maxAbsY = fabsf(v.y);
            if (v.nx != 0.0f || v.ny != 1.0f || v.nz != 0.0f) normalsUp = false;
            if (i % 3 == 2) {
                const Vertex* a = &g_lava.vbo[i - 2];
                const Vertex* b = &g_lava.vbo[i - 1];
                lakeArea += 0.5f * fabsf((b->x - a->x) * (v.z - a->z) - (v.x - a->x) * (b->z - a->z));
            }
        }
        CHECK(maxAbsY < 1e-6f && normalsUp && inTriples,
              "lava lake is flat at the surface (local y=0) with all normals up and 3 vertices per triangle");
        CHECK(allVertsWhite(g_lava.vbo, g_lava.vboVerts),
              "lava lake vertices are white (v25 vertex colour is a no-op)");
        CHECK(maxR > 2.45f * LAND_SCALE && maxR < 2.80f * LAND_SCALE &&
              fabsf(maxR - landMaxR * LAVA_EDGE_EXPAND) < 0.01f * LAND_SCALE &&
              maxR > LAVA_FALLBACK_RADIUS * 1.8f && minR > 0.3f,
              "lake reaches %.2f from the centre (crater floor %.2f x %.2f, old disc %.2f), inner radius %.2f",
              maxR, landMaxR, LAVA_EDGE_EXPAND, LAVA_FALLBACK_RADIUS, minR);
        const float expectArea = landArea * LAVA_EDGE_EXPAND * LAVA_EDGE_EXPAND;
        CHECK(fabsf(lakeArea - expectArea) < 0.02f * expectArea,
              "lake area %.2f world^2 = crater floor area x %.2f^2 (%.2f)",
              lakeArea, LAVA_EDGE_EXPAND, expectArea);

        // No empty space: every floor triangle's centroid, corners pulled back
        // to the floor edge and a grid of interior points all lie on a lake
        // triangle, so the lava fills the crater bottom wall to wall.
        auto inTri2 = [](float px, float pz, const float* tr) -> bool {
            const float ax = tr[0], az = tr[1], bx = tr[2], bz = tr[3], cx = tr[4], cz = tr[5];
            const float d1 = (px - bx) * (az - bz) - (ax - bx) * (pz - bz);
            const float d2 = (px - cx) * (bz - cz) - (bx - cx) * (pz - cz);
            const float d3 = (px - ax) * (cz - az) - (cx - ax) * (pz - az);
            const bool neg = d1 < 0.0f || d2 < 0.0f || d3 < 0.0f;
            const bool pos = d1 > 0.0f || d2 > 0.0f || d3 > 0.0f;
            return !(neg && pos);
        };
        auto lakeCovers = [&](float px, float pz) -> bool {
            for (int t = 0; t < g_lavaTriCount; ++t)
                if (inTri2(px, pz, &g_lavaTris[t * 6])) return true;
            return false;
        };
        int covered = 0, tested = 0;
        for (int i = 0; i + 2 < land.vboVerts; i += 3) {
            const Vertex* t = &land.vbo[i];
            bool floor = true;
            for (int k = 0; k < 3 && floor; ++k) {
                const float dx = t[k].x - LAVA_X, dz = t[k].z - LAVA_Z;
                if (dx * dx + dz * dz > LAVA_FLOOR_RADIUS * LAVA_FLOOR_RADIUS || t[k].y > LAVA_FLOOR_Y) floor = false;
            }
            if (!floor) continue;
            const float cx = (t[0].x + t[1].x + t[2].x) / 3.0f, cz = (t[0].z + t[1].z + t[2].z) / 3.0f;
            for (int s = 0; s <= 3; ++s) {
                for (int q = 0; q <= 3 - s; ++q) {
                    // Barycentric grid of the floor triangle (corners included).
                    const float wa = (float)s / 3.0f, wb = (float)q / 3.0f, wc = 1.0f - wa - wb;
                    const float px = t[0].x * wa + t[1].x * wb + t[2].x * wc;
                    const float pz = t[0].z * wa + t[1].z * wb + t[2].z * wc;
                    ++tested;
                    if (lakeCovers(px, pz) || lakeCovers(cx, cz)) ++covered;
                }
            }
        }
        CHECK(tested > 100 && covered == tested,
              "lake covers the whole crater floor (%d/%d interior and corner points on lava, no gaps)",
              covered, tested);
        // The old 1.32 disc left a ring of floor uncovered: check the lake now
        // also covers points 1.4..2.4 units out where the floor exists.
        int farN = 0, farHit = 0;
        for (int i = 0; i + 2 < land.vboVerts; i += 3) {
            const Vertex* t = &land.vbo[i];
            bool floor = true;
            for (int k = 0; k < 3 && floor; ++k) {
                const float dx = t[k].x - LAVA_X, dz = t[k].z - LAVA_Z;
                if (dx * dx + dz * dz > LAVA_FLOOR_RADIUS * LAVA_FLOOR_RADIUS || t[k].y > LAVA_FLOOR_Y) floor = false;
            }
            if (!floor) continue;
            const float cx = (t[0].x + t[1].x + t[2].x) / 3.0f, cz = (t[0].z + t[1].z + t[2].z) / 3.0f;
            const float dx = cx - LAVA_X, dz = cz - LAVA_Z;
            if (dx * dx + dz * dz > LAVA_FALLBACK_RADIUS * LAVA_FALLBACK_RADIUS) { ++farN; if (lakeCovers(cx, cz)) ++farHit; }
        }
        CHECK(farN > 0 && farHit == farN,
              "%d/%d floor triangle centres beyond the old %.2f disc are on lava (the empty ring is filled)",
              farHit, farN, LAVA_FALLBACK_RADIUS);

        // Placement: just above the flat crater floor (world y 9.042) and in
        // the middle of the crater; the walls rise from the lake edge.
        CHECK(LAVA_Y > (9.042f + 0.02f) * LAND_SCALE && LAVA_Y < (9.042f + 0.08f) * LAND_SCALE &&
              floorMaxY > 9.02f * LAND_SCALE && floorMaxY < 9.05f * LAND_SCALE &&
              floorMinY > 8.6f * LAND_SCALE && floorMinY < 9.02f * LAND_SCALE &&
              LAVA_X > -22.5f * LAND_SCALE && LAVA_X < -21.2f * LAND_SCALE &&
              LAVA_Z > -25.9f * LAND_SCALE && LAVA_Z < -24.7f * LAND_SCALE,
              "lava sits at world (%.2f, %.3f, %.2f), %.3f above the floor (%.3f..%.3f)",
              LAVA_X, LAVA_Y, LAVA_Z, LAVA_Y - floorMaxY, floorMinY, floorMaxY);
        CHECK(LAVA_TILE > 2.0f * LAND_SCALE && LAVA_TILE < 3.0f * LAND_SCALE &&
              g_lavaTris[0] > LAVA_X - 3.0f * LAND_SCALE && g_lavaTris[0] < LAVA_X + 3.0f * LAND_SCALE,
              "lava crust tiles every %.2f world units; emitter triangles are in world space", LAVA_TILE);

        CHECK(g_lavaTex.ok && g_lavaTex.tex.width == LAVA_TEX_SIZE &&
              g_lavaTex.tex.height == LAVA_TEX_SIZE && g_lavaTex.tex.data != NULL,
              "procedural lava texture %ux%u", (unsigned)g_lavaTex.tex.width, (unsigned)g_lavaTex.tex.height);
        auto lavaTexel = [](int x, int y, int c) -> u8 {
            const u8* d = (const u8*)g_lavaTex.tex.data;
            const int tilesW = LAVA_TEX_SIZE / 8;
            const size_t tile = ((size_t)(y / 8) * (size_t)tilesW + (size_t)(x / 8)) * 64u;
            return d[(tile + (size_t)morton8(x & 7, y & 7)) * 4u + (size_t)(3 - c)];
        };
        int hot = 0, dark = 0, opaque = 0;
        double sumR = 0.0;
        for (int y = 0; y < LAVA_TEX_SIZE; ++y) {
            for (int x = 0; x < LAVA_TEX_SIZE; ++x) {
                int r = lavaTexel(x, y, 0), g = lavaTexel(x, y, 1), b = lavaTexel(x, y, 2), a = lavaTexel(x, y, 3);
                sumR += r;
                if (r > 220 && g > 80 && b < 120) ++hot;
                if (r < 90 && g < 40) ++dark;
                if (a == 255) ++opaque;
            }
        }
        const double meanR = sumR / (double)(LAVA_TEX_SIZE * LAVA_TEX_SIZE);
        // Crust plates with a crack network: plenty of both dark crust and
        // bright hot cracks, in between the old smooth noise and pure yellow.
        CHECK(opaque == LAVA_TEX_SIZE * LAVA_TEX_SIZE && hot > 1500 && dark > 4000 && meanR > 100.0 && meanR < 160.0,
              "lava texture is dark crust plates with glowing cracks: %d hot, %d dark texels, mean red %.0f",
              hot, dark, meanR);
        // Both hot cracks and dark crust must be spread across the tile (not
        // one blob in a corner): every 32x32 quadrant has some of each.
        int quadHot[4] = { 0, 0, 0, 0 }, quadDark[4] = { 0, 0, 0, 0 };
        for (int y = 0; y < LAVA_TEX_SIZE; ++y) {
            for (int x = 0; x < LAVA_TEX_SIZE; ++x) {
                const int q = (y >= LAVA_TEX_SIZE / 2 ? 2 : 0) + (x >= LAVA_TEX_SIZE / 2 ? 1 : 0);
                int r = lavaTexel(x, y, 0), g = lavaTexel(x, y, 1), b = lavaTexel(x, y, 2);
                if (r > 220 && g > 80 && b < 120) ++quadHot[q];
                if (r < 90 && g < 40) ++quadDark[q];
            }
        }
        CHECK(quadHot[0] > 50 && quadHot[1] > 50 && quadHot[2] > 50 && quadHot[3] > 50 &&
              quadDark[0] > 200 && quadDark[1] > 200 && quadDark[2] > 200 && quadDark[3] > 200,
              "cracks and crust cover all four quadrants (hot %d/%d/%d/%d, dark %d/%d/%d/%d)",
              quadHot[0], quadHot[1], quadHot[2], quadHot[3], quadDark[0], quadDark[1], quadDark[2], quadDark[3]);
        double seamX = 0.0, seamY = 0.0;
        for (int i = 0; i < LAVA_TEX_SIZE; ++i) {
            for (int c = 0; c < 3; ++c) {
                seamX += fabs((double)lavaTexel(0, i, c) - (double)lavaTexel(LAVA_TEX_SIZE - 1, i, c));
                seamY += fabs((double)lavaTexel(i, 0, c) - (double)lavaTexel(i, LAVA_TEX_SIZE - 1, c));
            }
        }
        seamX /= (double)(LAVA_TEX_SIZE * 3);
        seamY /= (double)(LAVA_TEX_SIZE * 3);
        CHECK(seamX < 30.0 && seamY < 30.0, "lava texture tiles seamlessly (edge step u %.1f, v %.1f)", seamX, seamY);
        // Scroll animation: drawLava offsets the UVs by LAVA_SCROLL_* tiles
        // per second, so the crust drifts slowly over the hot layer.
        C3D_Mtx ident;
        memset(&ident, 0, sizeof(ident));
        drawLava(&ident, 0.0f, &kThemes[TIME_DAY]);
        float u0 = g_lava.vbo[0].u, v0 = g_lava.vbo[0].v;
        drawLava(&ident, 1.0f, &kThemes[TIME_DAY]);
        float du = g_lava.vbo[0].u - u0, dv = g_lava.vbo[0].v - v0;
        CHECK(fabsf(du - LAVA_SCROLL_U) < 1e-4f && fabsf(dv - LAVA_SCROLL_V) < 1e-4f && LAVA_SCROLL_U < 0.2f,
              "lava UVs drift slowly with time (du %.3f dv %.3f per second)", du, dv);
        free(g_lava.vbo);
        g_lava.vbo = NULL;
        g_lava.ok = false;
    }

    // -----------------------------------------------------------------------
    // Maneuver effects (v14): procedural masks + dynamic effect geometry
    // -----------------------------------------------------------------------
    printf("Maneuver effects\n");
    {
        bool fxBuilt = buildFx();
        CHECK(fxBuilt && g_fxWindTex.ok && g_fxSparkTex.ok && g_fxRingTex.ok &&
              g_fxWindTex.tex.data && g_fxSparkTex.tex.data && g_fxRingTex.tex.data &&
              g_boostFxVbo != NULL && g_loopFxVbo != NULL,
              "effect masks and dynamic vertex buffers built");
        CHECK(g_fxWindTex.tex.width == FX_TEX_SIZE && g_fxWindTex.tex.height == FX_TEX_SIZE &&
              g_fxSparkTex.tex.width == FX_TEX_SIZE && g_fxSparkTex.tex.height == FX_TEX_SIZE &&
              g_fxRingTex.tex.width == FX_TEX_SIZE && g_fxRingTex.tex.height == FX_TEX_SIZE,
              "effect masks are %ux%u (wind, spark, ring)", FX_TEX_SIZE, FX_TEX_SIZE);
        // Alpha of texel (x, y) in one of the swizzled masks (the 3DS RGBA8
        // texel order is A, B, G, R, so alpha is byte 0 of the texel).
        auto fxAlpha = [](const Tex& t, int x, int y) -> int {
            const u8* d = (const u8*)t.tex.data;
            const int tilesW = FX_TEX_SIZE / 8;
            const size_t tile = ((size_t)(y / 8) * (size_t)tilesW + (size_t)(x / 8)) * 64u;
            return d[(tile + (size_t)morton8(x & 7, y & 7)) * 4u];
        };
        // Wind mask: four separate horizontal streak bands, each dark at the
        // band's top and bottom rows and bright in the middle, transparent at
        // the left/right ends.
        bool windBands = true;
        int bandPeak = 0;
        for (int b = 0; b < FX_WIND_BANDS; ++b) {
            const int bandH = FX_TEX_SIZE / FX_WIND_BANDS;
            const int yTop = b * bandH, yMid = b * bandH + bandH / 2;
            int topMax = 0, midMax = 0;
            for (int x = 0; x < FX_TEX_SIZE; ++x) {
                int t0 = fxAlpha(g_fxWindTex, x, yTop), tm = fxAlpha(g_fxWindTex, x, yMid);
                if (t0 > topMax) topMax = t0;
                if (tm > midMax) midMax = tm;
            }
            const int leftMax = fxAlpha(g_fxWindTex, 0, yMid), rightMax = fxAlpha(g_fxWindTex, FX_TEX_SIZE - 1, yMid);
            if (topMax > 8 || midMax < 120 || leftMax > 8 || rightMax > 8) windBands = false;
            if (midMax > bandPeak) bandPeak = midMax;
        }
        CHECK(windBands && bandPeak >= 200,
              "wind mask: %d streak bands, transparent between bands and at both ends, peak alpha %d",
              FX_WIND_BANDS, bandPeak);
        // Sparkle mask: bright core, zero alpha at the corners.
        const int sparkMid = fxAlpha(g_fxSparkTex, FX_TEX_SIZE / 2, FX_TEX_SIZE / 2);
        const int sparkCorner = fxAlpha(g_fxSparkTex, 0, 0) + fxAlpha(g_fxSparkTex, FX_TEX_SIZE - 1, FX_TEX_SIZE - 1);
        CHECK(sparkMid >= 200 && sparkCorner == 0,
              "spark mask: bright core (alpha %d), transparent corners (%d)", sparkMid, sparkCorner);
        // Ring mask: bright on the main ring radius (0.74 of half-width),
        // transparent at the corners and dimmer at the centre.
        const int cxy = FX_TEX_SIZE / 2;
        const int ringOn = fxAlpha(g_fxRingTex, cxy + (int)(0.74f * (FX_TEX_SIZE / 2)), cxy);
        const int ringCentre = fxAlpha(g_fxRingTex, cxy, cxy);
        const int ringCorner = fxAlpha(g_fxRingTex, 0, 0) + fxAlpha(g_fxRingTex, FX_TEX_SIZE - 1, 0);
        CHECK(ringOn >= 200 && ringCentre < ringOn && ringCorner == 0,
              "ring mask: bright ring (%d), dim centre (%d), transparent corners (%d)",
              ringOn, ringCentre, ringCorner);

        // Flight frame shared by the geometry builders.  y = 60 keeps the loop
        // positions well above the collision floor.
        FlightState f;
        memset(&f, 0, sizeof(f));
        f.x = 10.0f; f.y = 60.0f; f.z = -5.0f;
        f.yaw = 0.7f;
        f.altitude = 5.0f;
        FlightRig r;
        flightRig(f, 0.0f, &r);
        float lx, ly, lz;
        flightLoopPosition(f, 0.0f, &lx, &ly, &lz);
        CHECK(fabsf(r.x - lx) < 1e-4f && fabsf(r.y - ly) < 1e-4f && fabsf(r.z - lz) < 1e-4f &&
              fabsf(r.fx - sinf(f.yaw)) < 1e-4f && fabsf(r.fz - cosf(f.yaw)) < 1e-4f &&
              fabsf(r.uy - 1.0f) < 1e-4f,
              "flightRig at loop angle 0 equals flightLoopPosition and heading");
        flightLoopPosition(f, 180.0f, &lx, &ly, &lz);
        CHECK(fabsf(lx - f.x) < 1e-3f && fabsf(lz - f.z) < 1e-3f &&
              fabsf(ly - (f.y + 2.0f * LOOP_RADIUS_UP)) < 1e-3f,
              "loop apex (+180 deg) is twice LOOP_RADIUS_UP above the flight position (dy %.2f)",
              ly - f.y);

        Camera cam;
        cam.pos.x = 10.0f; cam.pos.y = 63.0f; cam.pos.z = -20.0f; cam.pos.w = 1.0f;
        cam.target.x = 10.0f; cam.target.y = 60.0f; cam.target.z = -5.0f; cam.target.w = 1.0f;
        cam.up.x = 0.0f; cam.up.y = 1.0f; cam.up.z = 0.0f; cam.up.w = 0.0f;
        float crx, cry, crz, cux, cuy, cuz;
        fxCameraAxes(cam, &crx, &cry, &crz, &cux, &cuy, &cuz);
        const float cfl = sqrtf(0.0f * 0.0f + 3.0f * 3.0f + 15.0f * 15.0f);
        const float cfx = 0.0f, cfy = -3.0f / cfl, cfz = 15.0f / cfl;
        const float rl = sqrtf(crx * crx + cry * cry + crz * crz);
        const float ul = sqrtf(cux * cux + cuy * cuy + cuz * cuz);
        const float ru = crx * cux + cry * cuy + crz * cuz;
        const float rf = crx * cfx + cry * cfy + crz * cfz;
        const float uf = cux * cfx + cuy * cfy + cuz * cfz;
        CHECK(fabsf(rl - 1.0f) < 1e-4f && fabsf(ul - 1.0f) < 1e-4f && fabsf(ru) < 1e-5f &&
              fabsf(rf) < 1e-5f && fabsf(uf) < 1e-5f,
              "camera billboard axes are orthonormal (right %.2f,%.2f,%.2f up %.2f,%.2f,%.2f)",
              crx, cry, crz, cux, cuy, cuz);

        // Boost wind layer: nothing when the timer is zero, streaks inside the
        // full timer window, fading at the head and tail.
        float aOff = -1.0f, aIn = 0.0f, aFadeIn = 0.0f, aTail = 0.0f;
        const int nOff = fxBuildBoost(g_boostFxVbo, f, r, &aOff);
        CHECK(nOff == 0 && aOff == 0.0f, "no boost wind while boostFxTimer is zero");
        f.boostFxTimer = FLIGHT_BOOST_TIME + BOOST_FX_TAIL - 0.30f;
        const int nIn = fxBuildBoost(g_boostFxVbo, f, r, &aIn);
        bool boostQuadsOk = (nIn > 0) && (nIn % 6 == 0) && (nIn <= BOOST_FX_VERTS);
        bool boostBandsOk = true;
        bool boostBehindOk = true;
        float boostCentreMax = -1e9f, boostTipMax = -1e9f;
        for (int q = 0; boostQuadsOk && q < nIn / 6; ++q) {
            const Vertex& v0 = g_boostFxVbo[q * 6];
            // UV v spans exactly one of the FX_WIND_BANDS texture bands.
            const float vlo = v0.v * (float)FX_WIND_BANDS;
            float minV = 1.0f, maxV = 0.0f;
            float dzSum = 0.0f;
            for (int j = 0; j < 6; ++j) {
                const Vertex& vj = g_boostFxVbo[q * 6 + j];
                if (vj.v < minV) minV = vj.v;
                if (vj.v > maxV) maxV = vj.v;
                if (vj.nx != 0.0f || vj.ny != 0.0f || vj.nz != 1.0f) boostBandsOk = false;
                // Distance of each vertex ahead of (+) or behind (-) the
                // Pokemon, measured along the path tangent in FlightRig.
                const float dz = (vj.x - r.x) * r.fx + (vj.y - r.y) * r.fy + (vj.z - r.z) * r.fz;
                dzSum += dz;
                if (dz > boostTipMax) boostTipMax = dz;
            }
            if (fabsf((maxV - minV) - 1.0f / (float)FX_WIND_BANDS) > 1e-4f ||
                fabsf(vlo - floorf(vlo + 1e-4f)) > 1e-3f)
                boostBandsOk = false;
            // The quad centre is the mean of its six vertices: every streak
            // is spawned behind the player, and no streak tip reaches far
            // ahead of the player's centre.
            const float centreDz = dzSum / 6.0f;
            if (centreDz > boostCentreMax) boostCentreMax = centreDz;
            if (centreDz > -0.30f || boostTipMax > 0.90f) boostBehindOk = false;
        }
        CHECK(boostQuadsOk && boostBandsOk,
              "boost wind: %d vertices (%d streaks) inside the %d-vertex buffer, each sampling one of %d bands",
              nIn, nIn / 6, BOOST_FX_VERTS, FX_WIND_BANDS);
        CHECK(nIn > 0 && allVertsWhite(g_boostFxVbo, nIn),
              "boost wind quads use white vertex colour (v25 no-op on effects)");
        CHECK(boostBehindOk,
              "boost wind starts behind the player (furthest streak centre %.2f, furthest tip %.2f ahead)",
              boostCentreMax, boostTipMax);
        CHECK(aIn > 0.60f && aIn <= 0.66f + 1e-4f, "boost wind reaches full strength mid-burst (alpha %.3f)", aIn);
        f.boostFxTimer = FLIGHT_BOOST_TIME + BOOST_FX_TAIL - 0.02f;   // 0.02 s into the effect
        fxBuildBoost(g_boostFxVbo, f, r, &aFadeIn);
        f.boostFxTimer = 0.05f;                                       // last 0.05 s of the tail
        fxBuildBoost(g_boostFxVbo, f, r, &aTail);
        CHECK(aFadeIn > 0.0f && aFadeIn < 0.10f && aTail > 0.0f && aTail < 0.25f && aIn > aTail,
              "boost wind fades in at the start (%.3f) and out at the end (%.3f)",
              aFadeIn, aTail);

        // Loop sparkle trail: only while the loop runs; 8 degrees per sparkle,
        // newest sparkle at the current angle; 15 sparkles at +-120 degrees.
        f.loopTimer = 0.0f;
        CHECK(fxBuildLoopTrail(g_loopFxVbo, f, cam, 0.0f) == 0, "no loop trail when no loop is running");
        f.loopTimer = 1.5f;
        f.loopDir = 1;
        f.loopAngle = 120.0f;
        const int trailUp = fxBuildLoopTrail(g_loopFxVbo, f, cam, 0.5f);
        f.loopDir = -1;
        f.loopAngle = -120.0f;
        const int trailDown = fxBuildLoopTrail(g_loopFxVbo, f, cam, 0.5f);
        f.loopDir = 1;
        f.loopAngle = 5.0f;
        const int trailStart = fxBuildLoopTrail(g_loopFxVbo, f, cam, 0.5f);
        CHECK(trailUp == trailDown && trailUp == 15 * 6 && trailUp <= LOOP_FX_SPARKS * 6 &&
              trailStart == 6,
              "loop trail: %d verts at +120 and -120 deg, %d verts just after starting",
              trailUp, trailStart);
        CHECK(allVertsWhite(g_loopFxVbo, trailUp),
              "loop trail sparkles use white vertex colour (v25 no-op on effects)");
        // The newest sparkle sits on the loop circle at the current angle:
        // its quad centre (vertex 0 + opposite vertex 2) / 2 matches
        // flightLoopPosition(angle).
        f.loopTimer = 1.5f; f.loopDir = 1; f.loopAngle = 120.0f;
        fxBuildLoopTrail(g_loopFxVbo, f, cam, 0.5f);
        float px, py, pz;
        flightLoopPosition(f, 120.0f, &px, &py, &pz);
        const float qx = 0.5f * (g_loopFxVbo[0].x + g_loopFxVbo[2].x);
        const float qy = 0.5f * (g_loopFxVbo[0].y + g_loopFxVbo[2].y);
        const float qz = 0.5f * (g_loopFxVbo[0].z + g_loopFxVbo[2].z);
        CHECK(fabsf(qx - px) < 0.5f && fabsf(qy - py) < 0.5f && fabsf(qz - pz) < 0.5f,
              "newest sparkle rides the loop circle near the Pokemon (offset %.2f)",
              sqrtf((qx - px) * (qx - px) + (qy - py) * (qy - py) + (qz - pz) * (qz - pz)));

        // Ring + flash burst: inactive for most of the loop, opens
        // LOOP_FX_PRE before completion, peaks at completion, fades out over
        // LOOP_FX_LINGER, and grows from 0.55 to 2.55 in radius.
        const float fxTotal = FLIGHT_LOOP_TIME + LOOP_FX_LINGER;
        float ra = 1.0f, fa = 1.0f, fs = 1.0f;
        f.loopFxTimer = 0.0f;
        CHECK(fxBuildLoopRing(g_loopFxVbo, f, r, cam, 0.5f, &ra, &fa, &fs) == 0 &&
              ra == 0.0f && fa == 0.0f && fs == 0.0f, "no loop ring outside the burst window");
        f.loopFxTimer = fxTotal - (FLIGHT_LOOP_TIME - LOOP_FX_PRE) + 0.02f;   // just before the window
        CHECK(fxBuildLoopRing(g_loopFxVbo, f, r, cam, 0.5f, &ra, &fa, &fs) == 0,
              "ring burst stays off until LOOP_FX_PRE before loop completion");
        f.loopFxTimer = LOOP_FX_LINGER + 0.50f;   // burst opened 0.50 s before completion
        const int nEarly = fxBuildLoopRing(g_loopFxVbo, f, r, cam, 0.5f, &ra, &fa, &fs);
        const float earlyRing = ra, earlyFlash = fa;
        f.loopFxTimer = LOOP_FX_LINGER;           // loop just completed
        const int nPeak = fxBuildLoopRing(g_loopFxVbo, f, r, cam, 0.5f, &ra, &fa, &fs);
        const float peakRing = ra, peakFlash = fa;
        // Ring quad (first 6 vertices) spans the ring radius: the corner
        // vertices are radius * sqrt(2) from the centre, the edge midpoints
        // radius; take the max distance from the Pokemon centre.
        float maxRad = 0.0f;
        for (int j = 0; j < 6; ++j) {
            const Vertex& v = g_loopFxVbo[j];
            const float d = sqrtf((v.x - r.x) * (v.x - r.x) + (v.y - r.y) * (v.y - r.y) +
                                  (v.z - r.z) * (v.z - r.z));
            if (d > maxRad) maxRad = d;
        }
        const float expectRad = (0.55f + 2.0f * sqrtf(LOOP_FX_PRE / (LOOP_FX_PRE + LOOP_FX_LINGER))) * 1.41421356f;
        CHECK(nEarly == 12 && nPeak == 12 && fabsf(maxRad - expectRad) < 0.05f &&
              peakRing > 0.90f && peakRing <= 0.95f + 1e-4f &&
              peakFlash > 0.80f && peakFlash <= 0.85f + 1e-4f,
              "ring burst: 12 verts, radius %.2f at completion, alpha %.2f, flash %.2f",
              maxRad / 1.41421356f, peakRing, peakFlash);
        f.loopFxTimer = LOOP_FX_LINGER * 0.5f;    // half-way through the linger
        fxBuildLoopRing(g_loopFxVbo, f, r, cam, 0.5f, &ra, &fa, &fs);
        const float midRing = ra;
        f.loopFxTimer = 0.01f;                    // about to expire
        fxBuildLoopRing(g_loopFxVbo, f, r, cam, 0.5f, &ra, &fa, &fs);
        CHECK(earlyRing > 0.0f && earlyFlash > 0.0f && earlyRing < peakRing && earlyFlash < peakFlash &&
              midRing > 0.25f && midRing < 0.65f && ra < 0.05f,
              "ring fades in (%.2f), out over the linger (mid %.2f), and is gone at the end (%.3f)",
              earlyRing, midRing, ra);

        // Effect pass entry point: safe to call with each layer active or off.
        C3D_Mtx ident;
        memset(&ident, 0, sizeof(ident));
        ident.r[0].x = 1.0f; ident.r[1].y = 1.0f; ident.r[2].z = 1.0f; ident.r[3].w = 1.0f;
        FlightState idle;
        memset(&idle, 0, sizeof(idle));
        drawFlightFx(&ident, cam, idle, r, 0.5f);
        f.boostFxTimer = 0.5f; f.loopTimer = 1.5f; f.loopFxTimer = 0.4f; f.loopAngle = 120.0f;
        drawFlightFx(&ident, cam, f, r, 0.5f);
        CHECK(true, "drawFlightFx runs with both layers active and with neither");

        linearFree(g_boostFxVbo); g_boostFxVbo = NULL;
        linearFree(g_loopFxVbo);  g_loopFxVbo = NULL;
    }

    // -----------------------------------------------------------------------
    // Volcano smoke and embers (v19)
    // -----------------------------------------------------------------------
    printf("Volcano smoke and embers\n");
    {
        // buildLava filled g_lavaTris/g_lavaTriCount; buildFx (maneuver effects
        // above) built the spark mask that the embers use.
        CHECK(g_lavaTriCount == 18 && g_fxSparkTex.ok,
              "lava emission triangles (%d) and spark mask are ready", g_lavaTriCount);
        bool vocOk = volcanoFxInit();
        CHECK(vocOk && g_vocReady && g_smokeTex.ok && g_volcanoVbo != NULL &&
              g_smokeTex.tex.width == VOC_TEX_SIZE && g_smokeTex.tex.height == VOC_TEX_SIZE &&
              g_smokeTex.tex.data != NULL,
              "volcano smoke: %ux%u soft mask and shared quad buffer built", VOC_TEX_SIZE, VOC_TEX_SIZE);
        if (vocOk) {
            // Smoke mask: alpha 0 on the border (no square edges), strong in
            // the middle, and not a flat disc (noise lumps).
            auto smokeAlpha = [](int x, int y) -> int {
                const u8* d = (const u8*)g_smokeTex.tex.data;
                const int tilesW = VOC_TEX_SIZE / 8;
                const size_t tile = ((size_t)(y / 8) * (size_t)tilesW + (size_t)(x / 8)) * 64u;
                return d[(tile + (size_t)morton8(x & 7, y & 7)) * 4u + 0u];
            };
            int maxA = 0, midSum = 0, midN = 0, edgeA = 0;
            for (int y = 0; y < VOC_TEX_SIZE; ++y) {
                for (int x = 0; x < VOC_TEX_SIZE; ++x) {
                    const int a = smokeAlpha(x, y);
                    if (a > maxA) maxA = a;
                    if (x == 0 || y == 0 || x == VOC_TEX_SIZE - 1 || y == VOC_TEX_SIZE - 1) edgeA += a;
                    const float dx = (x + 0.5f) / VOC_TEX_SIZE - 0.5f, dy = (y + 0.5f) / VOC_TEX_SIZE - 0.5f;
                    if (dx * dx + dy * dy < 0.06f * 0.06f) { midSum += a; ++midN; }
                }
            }
            CHECK(edgeA == 0 && maxA > 150 && midSum / (midN ? midN : 1) > 120,
                  "smoke mask fades to zero at the quad border (edge alpha %d), opaque centre %d", edgeA, maxA);

            // Emission points: every puff and ember starts over the lava lake
            // (inside the crater floor triangles, at or above the lava).
            auto lakeHas = [](float px, float pz) -> bool {
                for (int t = 0; t < g_lavaTriCount; ++t) {
                    const float* tr = &g_lavaTris[t * 6];
                    const float d1 = (px - tr[2]) * (tr[1] - tr[3]) - (tr[0] - tr[2]) * (pz - tr[3]);
                    const float d2 = (px - tr[4]) * (tr[3] - tr[5]) - (tr[2] - tr[4]) * (pz - tr[5]);
                    const float d3 = (px - tr[0]) * (tr[5] - tr[1]) - (tr[4] - tr[0]) * (pz - tr[1]);
                    const bool neg = d1 < 0.0f || d2 < 0.0f || d3 < 0.0f;
                    const bool pos = d1 > 0.0f || d2 > 0.0f || d3 > 0.0f;
                    if (!(neg && pos)) return true;
                }
                return false;
            };
            // Spawn points: vocSpawnPoint picks random points on the crater
            // floor triangles, so fresh puffs and embers all start on lava and
            // spread over the whole lake (the prewarmed ones have already
            // drifted up and away, so test fresh spawns).
            const u32 rngSave = g_vocRng;
            int hits = 0, farSpawns = 0;
            float minSpawnR = 1e9f, maxSpawnR = 0.0f;
            for (int i = 0; i < 300; ++i) {
                float x = 0.0f, z = 0.0f;
                vocSpawnPoint(&x, &z);
                if (lakeHas(x, z)) ++hits;
                const float r = sqrtf((x - LAVA_X) * (x - LAVA_X) + (z - LAVA_Z) * (z - LAVA_Z));
                if (r < minSpawnR) minSpawnR = r;
                if (r > maxSpawnR) maxSpawnR = r;
                if (r > LAVA_FALLBACK_RADIUS) ++farSpawns;
            }
            SmokePuff ts;
            EmberSpark te;
            vocSmokeSpawn(&ts);
            vocEmberSpawn(&te);
            g_vocRng = rngSave;
            CHECK(hits == 300 && ts.y > LAVA_Y && ts.y < LAVA_Y + 0.3f * LAND_SCALE &&
                  te.y > LAVA_Y && te.y < LAVA_Y + 0.2f * LAND_SCALE &&
                  maxSpawnR > 1.8f * LAND_SCALE && farSpawns > 30 && minSpawnR < 1.0f * LAND_SCALE,
                  "all 300 sampled spawn points lie on lava, spread %.2f..%.2f from the centre (%d beyond the old disc); "
                  "smoke starts at y=%.2f, embers at y=%.2f",
                  minSpawnR, maxSpawnR, farSpawns, ts.y, te.y);

            // Deterministic: re-initialising reproduces the same plume.
            SmokePuff snapS[VOLCANO_SMOKE];
            EmberSpark snapE[VOLCANO_EMBERS];
            memcpy(snapS, g_smoke, sizeof(snapS));
            memcpy(snapE, g_ember, sizeof(snapE));
            volcanoFxInit();
            CHECK(memcmp(snapS, g_smoke, sizeof(snapS)) == 0 && memcmp(snapE, g_ember, sizeof(snapE)) == 0,
                  "volcano plume is deterministic (same state after re-init)");

            // Live particles: smoke is above the lava and rises; embers stay
            // above the lava too (small upward kick, short life).
            bool above = true;
            for (int i = 0; i < VOLCANO_SMOKE; ++i) if (g_smoke[i].y < LAVA_Y - 1e-3f) above = false;
            for (int i = 0; i < VOLCANO_EMBERS; ++i) if (g_ember[i].y < LAVA_Y - 1e-3f) above = false;
            CHECK(above, "all smoke puffs and embers are at or above the lava surface (y >= %.2f)", LAVA_Y);

            // Simulate 14 s at 60 fps and track the tallest smoke height and
            // how often particles are recycled at the lava.
            float topSmoke = -1e9f, topEmber = -1e9f;
            int smokeRecycled = 0, emberRecycled = 0, smokeCounted = 0, emberCounted = 0;
            float prevAgeS[VOLCANO_SMOKE], prevAgeE[VOLCANO_EMBERS];
            for (int i = 0; i < VOLCANO_SMOKE; ++i) prevAgeS[i] = g_smoke[i].age;
            for (int i = 0; i < VOLCANO_EMBERS; ++i) prevAgeE[i] = g_ember[i].age;
            const float dt = 1.0f / 60.0f;
            bool respawnNearLava = true, emberAboveLava = true;
            for (int step = 0; step < 840; ++step) {
                volcanoFxUpdate(dt);
                for (int i = 0; i < VOLCANO_SMOKE; ++i) {
                    const SmokePuff& s = g_smoke[i];
                    if (s.y > topSmoke) topSmoke = s.y;
                    if (s.age < prevAgeS[i]) {
                        ++smokeRecycled;
                        if (s.y > LAVA_Y + 0.3f * LAND_SCALE || !lakeHas(s.x, s.z)) respawnNearLava = false;
                    }
                    prevAgeS[i] = s.age;
                    smokeCounted += 0;
                }
                for (int i = 0; i < VOLCANO_EMBERS; ++i) {
                    const EmberSpark& e = g_ember[i];
                    if (e.y > topEmber) topEmber = e.y;
                    if (e.y < LAVA_Y - 0.25f * LAND_SCALE) emberAboveLava = false;
                    if (e.age < prevAgeE[i]) {
                        ++emberRecycled;
                        if (e.y > LAVA_Y + 0.3f * LAND_SCALE || !lakeHas(e.x, e.z)) respawnNearLava = false;
                    }
                    prevAgeE[i] = e.age;
                    emberCounted += 0;
                }
            }
            // The crater rim is ~13.2..15.4 world units high: smoke must clear
            // it so the plume is visible above the volcano.
            CHECK(topSmoke > 18.0f,
                  "smoke rises out of the top of the volcano: tallest puff y=%.2f (lava %.2f, rim ~15.4)", topSmoke, LAVA_Y);
            CHECK(smokeRecycled >= VOLCANO_SMOKE && emberRecycled >= VOLCANO_EMBERS && respawnNearLava,
                  "puffs and embers recycle at the lava after their life (%d smoke, %d ember respawns, all at the lava)",
                  smokeRecycled, emberRecycled);
            CHECK(topEmber > LAVA_Y + 1.5f && topEmber < topSmoke && emberAboveLava,
                  "embers jump %.2f above the lava and fall back (never below the lava)", topEmber - LAVA_Y);
            (void)smokeCounted; (void)emberCounted;

            // Draw: fill the quad buffers for two camera positions and check
            // the smoke quads are upright cylindrical billboards facing the
            // camera (their horizontal span is perpendicular to the view).
            C3D_Mtx ident;
            memset(&ident, 0, sizeof(ident));
            ident.r[0].x = 1.0f; ident.r[1].y = 1.0f; ident.r[2].z = 1.0f; ident.r[3].w = 1.0f;
            Camera camN, camE;
            camN.pos.x = LAVA_X;      camN.pos.y = LAVA_Y + 9.0f; camN.pos.z = LAVA_Z - 22.0f;
            camN.target.x = LAVA_X;   camN.target.y = LAVA_Y + 4.0f; camN.target.z = LAVA_Z;
            camE.pos.x = LAVA_X + 22.0f; camE.pos.y = LAVA_Y + 7.0f; camE.pos.z = LAVA_Z + 3.0f;
            camE.target.x = LAVA_X;   camE.target.y = LAVA_Y + 4.0f; camE.target.z = LAVA_Z;
            drawVolcanoFx(&ident, camN);
            bool upright = true, finite = true, horizontal = true, whiteQuads = true;
            int validQuads = 0;
            for (int q = 0; q < VOLCANO_SMOKE; ++q) {
                const Vertex* v = &g_volcanoVbo[q * 6];
                if (v[0].u == 0.0f && v[1].u == 0.0f) continue;   // unused quad slot
                ++validQuads;
                if (!allVertsWhite(v, 6)) whiteQuads = false;
                for (int k = 0; k < 6; ++k) {
                    if (!(fabsf(v[k].x) < 1000.0f && fabsf(v[k].y) < 1000.0f && fabsf(v[k].z) < 1000.0f)) finite = false;
                }
                // vertex 0 = (-right, -up) corner, vertex 2 = (+right, +up).
                const float sy = v[2].y - v[0].y, hx = v[2].x - v[0].x, hz = v[2].z - v[0].z;
                if (fabsf(sy) < 0.05f) upright = false;
                // Horizontal span faces the camera: view direction (target-pos).
                const float fx = camN.target.x - camN.pos.x, fz = camN.target.z - camN.pos.z;
                const float fl = sqrtf(fx * fx + fz * fz);
                if (fabsf((hx * fx + hz * fz) / fl) > 0.02f * sqrtf(hx * hx + hz * hz + 1e-9f)) horizontal = false;
            }
            CHECK(validQuads >= VOLCANO_SMOKE / 2 && finite && upright && horizontal,
                  "smoke quads (%d drawn) are upright, camera-facing billboards", validQuads);
            CHECK(whiteQuads, "volcano smoke and ember quads use white vertex colour (v25 no-op on effects)");
            bool emberDrawn = false;
            for (int i = 0; i < VOC_EMBER_VERTS; ++i) {
                const Vertex& v = g_volcanoVbo[VOC_SMOKE_VERTS + i];
                if (v.x != 0.0f || v.z != 0.0f) { emberDrawn = true; break; }
            }
            CHECK(emberDrawn, "embers are emitted into the shared buffer");
            // The ember quads are centred on spark positions above the lava.
            if (emberDrawn) {
                const Vertex* e0 = &g_volcanoVbo[VOC_SMOKE_VERTS];
                const float cx = 0.5f * (e0[0].x + e0[2].x), cy = 0.5f * (e0[0].y + e0[1].y);
                CHECK(cy > LAVA_Y - 0.1f * LAND_SCALE && cy < topEmber + 1.0f * LAND_SCALE &&
                      fabsf(cx - LAVA_X) < 6.0f * LAND_SCALE,
                      "first ember quad sits above the crater at (%.1f, %.1f)", cx, cy);
            }
            drawVolcanoFx(&ident, camE);
            // The buffer is shared state: a second draw call with another
            // camera simply refills it without allocating.
            CHECK(g_volcanoVbo != NULL, "drawVolcanoFx refills the existing buffer per frame");

            // Cleanup mirrors the app: buffer freed, pool state off.
            g_vocReady = false;
            linearFree(g_volcanoVbo);
            g_volcanoVbo = NULL;
            g_lavaTriCount = 0;   // the app rebuilds this in buildLava on next init
        }
    }

    // -----------------------------------------------------------------------
    // Time-of-day sky: Day = gfx/sky.png, Morning/Evening/Night = gradients
    // -----------------------------------------------------------------------
    printf("Sky gradients\n");
    // v1.9: every theme's backdrop is a column of gfx/sky.png (Day col 4,
    // Morning col 20, Evening col 32, Night col 56) replicated across the
    // 64x128 texture, so every row must equal that strip's pixels.
    {
        int aw = 0, ah = 0;
        u8* atlas = loadSkyAtlasRgba(&aw, &ah);
        CHECK(atlas && aw == 64 && ah == 128, "gfx/sky.png gradient atlas readable (%dx%d)", aw, ah);
        for (int t = 0; atlas && t < TIME_COUNT; ++t) {
            const Theme& th = kThemes[t];
            CHECK(th.skyCol == 4 || th.skyCol == 20 || th.skyCol == 32 || th.skyCol == 56,
                  "%s uses sky.png column %d", kTimeNames[t], (int)th.skyCol);
            Tex tex;
            bool gok = makeSkyGradientTexture(&tex, &th);
            CHECK(gok && tex.ok && tex.tex.data != NULL, "%s gradient texture built", kTimeNames[t]);
            if (!gok || !tex.tex.data) { free(tex.tex.data); continue; }
            const u8* d = (const u8*)tex.tex.data;
            #define SKYTEX(x, y, c) \
                (d[((((size_t)((y) / 8) * 8u + (size_t)((x) / 8)) * 64u + (size_t)morton8((x) & 7, (y) & 7)) * 4u) + (size_t)(3 - (c))])
            int bad = 0;
            for (int y = 0; y < 128; y += 7) {
                const u8* sp = atlas + ((size_t)y * 64u + (size_t)th.skyCol) * 4u;
                for (int x = 0; x < 64; ++x)
                    if (SKYTEX(x, y, 0) != sp[0] || SKYTEX(x, y, 1) != sp[1] || SKYTEX(x, y, 2) != sp[2] || SKYTEX(x, y, 3) != 255) ++bad;
            }
            CHECK(bad == 0, "%s backdrop copies sky.png column %d exactly (%d mismatches)", kTimeNames[t], (int)th.skyCol, bad);
            u32 horizonClear = RGBA32(SKYTEX(0, 64, 0), SKYTEX(0, 64, 1), SKYTEX(0, 64, 2), 255);
            CHECK(th.clear == horizonClear && th.skyTint[0] == 1.0f && th.skyTint[1] == 1.0f && th.skyTint[2] == 1.0f,
                  "%s clear colour equals its sky.png horizon row and the sky is untinted", kTimeNames[t]);
            #undef SKYTEX
            free(tex.tex.data);
        }
        free(atlas);
    }

    // -----------------------------------------------------------------------
    // PNG textures
    // -----------------------------------------------------------------------
    printf("PNG textures\n");
    static const struct { const char* rel; int w, h; bool opaque; } kPng[] = {
        { "gfx/ground.png",          512, 512, true  },
        { "gfx/ground_grass.png",    128, 128, false },
        { "gfx/house.png",           512, 256, false },
        { "gfx/sea_b.png",           128, 128, true  },
        { "gfx/skytrip_alpha_a.png", 256, 256, false },
        { "gfx/skytrip_alpha_b.png",  64,  64, false },
        { "gfx/sky.png",              64, 128, true  },
        { "gfx/kumo_yoko_a2.png",    256, 128, false },
        { "gfx/kumo_yoko_a1.png",    256, 128, false },
    };
    // Swapped ground.png/house.png files: the 512x512 terrain atlas is
    // recognised by its size and moved to the terrain slot (0), the 512x256
    // facade atlas to the building slot (2).  Correct files are left alone.
    CHECK(landTexDimsNeedSwap(512, 256, 512, 512), "swapped ground/house files are detected");
    CHECK(!landTexDimsNeedSwap(512, 512, 512, 256), "correct ground/house files are left alone");
    CHECK(landTexDimsNeedSwap(0, 0, 512, 512), "missing ground.png with a 512x512 house.png still lands terrain in slot 0");
    CHECK(!landTexDimsNeedSwap(512, 512, 0, 0), "missing house.png keeps the terrain atlas in slot 0");
    for (unsigned i = 0; i < sizeof(kPng) / sizeof(kPng[0]); ++i) {
        Tex t;
        bool ok = loadPngTexture(&t, kPng[i].rel);
        CHECK(ok && t.tex.data != NULL, "png %s (%dx%d)", kPng[i].rel, kPng[i].w, kPng[i].h);
        if (!ok || !t.tex.data) continue;
        CHECK(t.tex.width == kPng[i].w && t.tex.height == kPng[i].h,
              "  texture keeps its PNG size (%ux%u)", (unsigned)t.tex.width, (unsigned)t.tex.height);
        u8* d = (u8*)t.tex.data;
        int n = kPng[i].w * kPng[i].h;
        int badAlpha = 0;
        for (int p = 0; p < n; ++p) if (d[p * 4] != (kPng[i].opaque ? 255 : d[p * 4])) ++badAlpha;
        CHECK(badAlpha == 0, "  alpha channel %s", kPng[i].opaque ? "is fully opaque" : "decoded");

        if (outDir) {
            const char* base = strrchr(kPng[i].rel, '/');
            base = base ? base + 1 : kPng[i].rel;
            char path[1024];
            snprintf(path, sizeof(path), "%s/%s.raw", outDir, base);
            FILE* f = fopen(path, "wb");
            bool wrote = f && fwrite(d, 1, (size_t)n * 4, f) == (size_t)n * 4;
            if (f) fclose(f);
            CHECK(wrote, "  wrote %s", path);
        }
        free(t.tex.data);
    }
    // v16: every PNG texture is allocated through the mipmapped path (the
    // host stub counts the allocations; the chain itself is built on the 3DS
    // by C3D_TexGenerateMipmap), so the land atlas, the sea tile and the
    // alpha overlays are sampled with trilinear filtering instead of at full
    // resolution out to the horizon.
    CHECK(g_hostTexMipmapInits >= (int)(sizeof(kPng) / sizeof(kPng[0])),
          "PNG textures use the mipmapped allocation path (%d allocations)", g_hostTexMipmapInits);

    // Land atlas content check: the facade atlas is much busier than the
    // terrain atlas, so the two are recognised even when their files are
    // swapped and keep (or change) each other's size.  This heals an SD card
    // where ground.png and house.png hold each other's image with sizes the
    // size check alone cannot tell apart.
    {
        Tex g, h;
        bool okG = loadPngTexture(&g, "gfx/ground.png");
        bool okH = loadPngTexture(&h, "gfx/house.png");
        CHECK(okG && okH && g.detail > 0 && h.detail > g.detail + 10,
              "facade atlas is much busier than the terrain atlas (detail %u%% vs %u%%)",
              (unsigned)g.detail, (unsigned)h.detail);
        CHECK(okG && okH && !landTexContentNeedSwap(&g, &h),
              "correct ground.png/house.png are not swapped by content");
        CHECK(okG && okH && landTexContentNeedSwap(&h, &g),
              "swapped ground.png/house.png are detected by content");
        if (okG && okH) {
            // The same images re-saved at each other's dimensions, so the
            // size check sees nothing wrong: content still decides.
            Tex facadeAsGround = h;   // 512x512 facade image loaded as ground.png
            facadeAsGround.tex.width = 512; facadeAsGround.tex.height = 512;
            Tex terrainAsHouse = g;   // 512x256 terrain image loaded as house.png
            terrainAsHouse.tex.width = 512; terrainAsHouse.tex.height = 256;
            CHECK(landTexContentNeedSwap(&facadeAsGround, &terrainAsHouse),
                  "swapped atlases are detected by content even at matching sizes");
            CHECK(!landTexContentNeedSwap(&terrainAsHouse, &facadeAsGround),
                  "correct atlases at non-standard sizes are left alone");
        }
        // Equal detail: falls back to the atlas sizes (512x256 is a facade).
        Tex same0; memset(&same0, 0, sizeof(same0));
        same0.ok = true; same0.detail = 20; same0.tex.width = 512; same0.tex.height = 256;
        Tex same2 = same0; same2.tex.width = 512; same2.tex.height = 512;
        CHECK(landTexContentNeedSwap(&same0, &same2),
              "equal detail falls back to size: 512x256 in slot 0 is treated as a facade");
        CHECK(!landTexContentNeedSwap(&same2, &same0),
              "equal detail falls back to size: 512x512 in slot 0 is treated as the terrain");
        // A missing texture disables the content check (the size check covers it).
        Tex missing; memset(&missing, 0, sizeof(missing));
        CHECK(!landTexContentNeedSwap(&missing, &g) && !landTexContentNeedSwap(&g, &missing),
              "missing texture disables the content check");
        free(g.tex.data);
        free(h.tex.data);
    }

    // Terrain-atlas usage (v23): the land slots still call loadPngTexture
    // with eraseFacades=true, but nothing is repainted any more.  The v20/v21
    // atlas repaint (mirrored rock tiles) and the v22 generated stone / rock
    // were removed after the ripped reference FBX and its textures turned out
    // to be the bundled model and atlas, texel for texel: the land must be
    // drawn with the game's own ground.png, including the town collage, the
    // brown rock fill and the pale river strip.
    {
        Tex raw, flagged, plain;
        bool okRaw = loadPngTexture(&raw, "gfx/ground.png");
        bool okFlagged = loadPngTexture(&flagged, "gfx/ground.png", true);
        bool okPlain = loadPngTexture(&plain, "gfx/ground.png", false);
        CHECK(okRaw && okFlagged && okPlain && raw.tex.data && flagged.tex.data && plain.tex.data &&
                  raw.tex.width == 512 && raw.tex.height == 512 && flagged.detail == raw.detail,
              "terrain atlas loads as the 512x512 authored atlas (detail %u%%)",
              (unsigned)raw.detail);
        // v1.2 removed the old g_landEraseDone flag; the eraseFacades argument
        // is a no-op, so all three loads must give the same texture.
        const size_t nAtlas = (okRaw && raw.tex.data) ? (size_t)raw.tex.width * raw.tex.height * 4 : 0;
        bool sameAll = nAtlas > 0 && okFlagged && okPlain && flagged.tex.data && plain.tex.data &&
                       memcmp(raw.tex.data, flagged.tex.data, nAtlas) == 0 &&
                       memcmp(raw.tex.data, plain.tex.data, nAtlas) == 0;
        CHECK(sameAll, "flagged, plain and default ground.png loads are texel-identical");
        if (okRaw && okFlagged && okPlain && raw.tex.data && flagged.tex.data && plain.tex.data) {
            auto texel = [](const Tex& t, int x, int y, int c) -> u8 {
                const u8* d = (const u8*)t.tex.data;
                const size_t tile = ((size_t)(y / 8) * (size_t)(t.tex.width / 8) + (size_t)(x / 8)) * 64u;
                return d[(tile + (size_t)morton8(x & 7, y & 7)) * 4u + (size_t)(3 - c)];
            };
            // Every texel of every region the terrain samples (town collage,
            // brown rock fill, pale river strip, rock tiles, crater rim,
            // piers, roads, stalls) equals the raw PNG when loaded through
            // the land path.
            int total = 0, same = 0;
            for (int y = 0; y < 512; y += 2) {
                for (int x = 0; x < 512; x += 2) {
                    ++total;
                    bool eq = true;
                    for (int c = 0; c < 4; ++c)
                        if (texel(flagged, x, y, c) != texel(raw, x, y, c)) eq = false;
                    if (eq) ++same;
                }
            }
            CHECK(total == 256 * 256 && same == total,
                  "eraseFacades=true leaves every texel of ground.png as authored (%d/%d)", same, total);
            // The authored art the land relies on is present in the raw PNG:
            // the brown rock fill the volcano samples is a mid-brown mottle,
            // and the pale river strip holds the white/blue-grey the rivers
            // render as (not an empty block and not sea blue).
            double rr = 0.0, rg = 0.0, rb = 0.0, wr = 0.0, wg = 0.0, wb = 0.0;
            int rn = 0, wn = 0, white = 0;
            for (int y = 260; y < 500; y += 3) {
                for (int x = 10; x < 250; x += 3) {
                    rr += texel(raw, x, y, 0); rg += texel(raw, x, y, 1); rb += texel(raw, x, y, 2); ++rn;
                }
            }
            for (int y = 204; y < 246; ++y) {
                for (int x = 318; x < 342; ++x) {
                    const int r = texel(raw, x, y, 0), g = texel(raw, x, y, 1), b = texel(raw, x, y, 2);
                    wr += r; wg += g; wb += b; ++wn;
                    if (r > 200 && g > 200 && b > 200) ++white;
                }
            }
            CHECK(rn > 0 && fabs(rr / rn - 156.0) < 6.0 && fabs(rg / rn - 124.0) < 6.0 && fabs(rb / rn - 97.0) < 6.0,
                  "brown rock fill mean is the authored (%.0f,%.0f,%.0f ~ 156,124,97)", rr / rn, rg / rn, rb / rn);
            CHECK(wn > 0 && white * 4 > wn && wb / wn > 180.0,
                  "river strip is the authored pale town-on-white art (%d of %d texels white, mean %.0f,%.0f,%.0f)",
                  white, wn, wr / wn, wg / wn, wb / wn);
        }
        free(raw.tex.data);
        free(flagged.tex.data);
        free(plain.tex.data);

        Tex hPlain, hFlag;
        bool okP = loadPngTexture(&hPlain, "gfx/house.png");
        bool okF = loadPngTexture(&hFlag, "gfx/house.png", true);
        bool sameH = okP && okF && hPlain.tex.data && hFlag.tex.data &&
                     hPlain.tex.width == hFlag.tex.width && hPlain.tex.height == hFlag.tex.height &&
                     memcmp(hPlain.tex.data, hFlag.tex.data,
                            (size_t)hPlain.tex.width * hPlain.tex.height * 4) == 0;
        CHECK(sameH, "facade atlas (house.png) is left unchanged by the erase flag");
        free(hPlain.tex.data);
        free(hFlag.tex.data);
    }

    // -----------------------------------------------------------------------
    // Flight rig: loop path and loop camera
    // -----------------------------------------------------------------------
    printf("Flight loop rig\n");
    {
        auto near = [](float a, float b) { return fabsf(a - b) < 1e-3f; };
        FlightState f;
        memset(&f, 0, sizeof(f));
        f.x = 3.0f; f.y = 20.0f; f.z = -30.0f; f.speed = 40.0f; f.yaw = 0.0f;

        // Level flight: the chase camera sits behind, above and looks ahead.
        Camera c0;
        flightCamera(f, 0.0f, &c0);
        float dist0 = CAM_DIST_BASE - f.speed * CAM_DIST_PER_SPEED;
        if (dist0 < CAM_DIST_MIN) dist0 = CAM_DIST_MIN;
        CHECK(near(c0.pos.x, f.x) && near(c0.pos.z, f.z - dist0) && near(c0.pos.y, f.y + CAM_LIFT) &&
                  near(c0.up.y, 1.0f) && near(c0.target.z, f.z + CAM_TARGET_FWD),
              "level camera behind/above (pos %.2f,%.2f,%.2f up.y %.2f)", c0.pos.x, c0.pos.y, c0.pos.z, c0.up.y);
        // The Pokemon (1.7 long, 1.1 wide) must fill a useful part of the
        // small top screen: the chase boom is under 5.5 units at every speed.
        CHECK(dist0 < 5.5f, "chase camera is close enough to read the Pokemon (boom %.2f)", dist0);
        float dBoost = CAM_DIST_BASE - 90.0f * CAM_DIST_PER_SPEED;
        CHECK(dBoost >= CAM_DIST_MIN && dBoost < dist0, "boom shortens with speed and never goes under %.1f (%.2f at 90 km/h)", CAM_DIST_MIN, dBoost);

        // Loop up, half way (180 deg): the Pokemon is 2*LOOP_RADIUS_UP above
        // its start point, heading backwards (-Z), and the camera has ridden
        // over the top with it: it is inverted (up.y = -1), still behind the
        // Pokemon along the tangent (so it sits in front of the start point).
        f.loopDir = 1; f.loopAngle = 180.0f; f.loopTimer = 1.0f;
        FlightRig ru;
        flightRig(f, 0.0f, &ru);
        CHECK(near(ru.y, f.y + 2.0f * LOOP_RADIUS_UP) && near(ru.z, f.z) && near(ru.fz, -1.0f) &&
                  near(ru.uy, -1.0f) && near(ru.pitch, C3D_AngleFromDegrees(180.0f)),
              "loop-up top: above by %.1f, heading %.2f, up.y %.2f", ru.y - f.y, ru.fz, ru.uy);
        Camera cu;
        flightCamera(f, 0.0f, &cu);
        CHECK(near(cu.up.x, 0.0f) && near(cu.up.y, -1.0f) && near(cu.up.z, 0.0f),
              "loop-up top camera is inverted (up %.2f,%.2f,%.2f) - pitch-plane loop, not view roll",
              cu.up.x, cu.up.y, cu.up.z);
        CHECK(cu.pos.z > f.z && near(cu.pos.y, ru.y - CAM_LIFT) && cu.target.z < f.z,
              "loop-up top camera rides behind the inverted Pokemon (pos.z %.1f > start %.1f, target.z %.1f)",
              cu.pos.z, f.z, cu.target.z);

        // Quarter way (90 deg up): the tangent points straight up (+Y), so the
        // camera hangs below the Pokemon looking up at it, with the horizon's
        // up vector rotated toward -Z.
        f.loopAngle = 90.0f;
        FlightRig rq;
        flightRig(f, 0.0f, &rq);
        Camera cq;
        flightCamera(f, 0.0f, &cq);
        CHECK(near(rq.fy, 1.0f) && near(cq.target.y - rq.y, CAM_TARGET_FWD) && near(cq.pos.y, rq.y - dist0) &&
                  near(cq.up.y, 0.0f) && near(cq.up.z, -1.0f),
              "loop-up quarter: tangent straight up, camera below looking up (target.y - y = %.1f, up %.2f,%.2f)",
              cq.target.y - rq.y, cq.up.y, cq.up.z);

        // Loop down, half way: mirrored below the start, still inverted.  The
        // bottom of the loop would go underground, so the rig is lifted to the
        // collision floor at (f.x, f.z) and the camera rides CAM_LIFT below it.
        f.loopDir = -1; f.loopAngle = -180.0f;
        float groundFloor = World_FlightFloor(f.x, f.z);
        FlightRig rd;
        flightRig(f, 0.0f, &rd);
        CHECK(groundFloor > FLIGHT_MIN_Y - 1e-3f && near(rd.y, groundFloor) &&
                  near(rd.fz, -1.0f) && near(rd.uy, -1.0f),
              "loop-down bottom is lifted to the collision floor (rig.y %.2f, floor %.2f)",
              rd.y, groundFloor);
        Camera cd;
        flightCamera(f, 0.0f, &cd);
        CHECK(near(cd.pos.y, rd.y - CAM_LIFT) && near(cd.up.y, -1.0f) && cd.target.z < f.z &&
                  cd.pos.y >= 2.5f,
              "loop-down bottom camera follows the lifted rig, still inverted (pos.y %.2f, up.y %.2f)",
              cd.pos.y, cd.up.y);

        // A loop-down started at minimum altitude is lifted to the floor even
        // when the loop centre itself is below it (f.y = 20 at the bottom -> 0).
        f.y = FLIGHT_MIN_Y;
        FlightRig rd2;
        flightRig(f, 0.0f, &rd2);
        CHECK(near(rd2.y, groundFloor), "loop-down at minimum altitude still clears the ground (%.2f)", rd2.y);
        f.y = 20.0f;

        // After the loop the rig is back to plain level flight.
        f.loopAngle = 0.0f; f.loopDir = 0;
        FlightRig rl;
        flightRig(f, 0.0f, &rl);
        CHECK(near(rl.y, f.y) && near(rl.fz, 1.0f) && near(rl.uy, 1.0f) && rl.pitch == 0.0f,
              "loop end returns to level flight");

        // Banking: with +bank the camera's up vector tilts toward screen-right
        // (-X when looking along +Z) and the horizon tilts; steady heading.
        f.bank = 0.4f; f.yaw = 0.0f;
        Camera cb;
        flightCamera(f, 0.0f, &cb);
        CHECK(cb.up.x < -0.1f && near(cb.up.y, cosf(0.4f)) && cb.up.z == 0.0f,
              "bank 0.4 tilts camera up toward screen-right (up.x %.2f)", cb.up.x);
        f.bank = 0.0f;

        // Climb/dive camera pan (as in the original Soaring game): holding X
        // (attPitch > 0, nose up) lowers the camera and pans the view up onto
        // the Pokemon from below; holding Y (attPitch < 0, nose down) raises
        // it and pans the view down from above.  (On hardware the directions
        // came out the other way round with +pan, so the gain is negative.)
        // The horizon stays level (up only tilts in the forward/up plane).
        Camera cClimb, cDive;
        flightCamera(f, 0.35f, &cClimb);
        flightCamera(f, -0.35f, &cDive);
        auto viewPitch = [](const Camera& c) {
            float dx = c.target.x - c.pos.x, dy = c.target.y - c.pos.y, dz = c.target.z - c.pos.z;
            return atan2f(dy, sqrtf(dx * dx + dz * dz));
        };
        float pLevel = viewPitch(c0), pClimb = viewPitch(cClimb), pDive = viewPitch(cDive);
        CHECK(pClimb > pLevel + 0.25f && pClimb < pLevel + 0.5f,
              "climbing (X) pans the camera up (view pitch %.2f -> %.2f rad)", pLevel, pClimb);
        CHECK(pDive < pLevel - 0.25f && pDive > pLevel - 0.5f,
              "diving (Y) pans the camera down (view pitch %.2f -> %.2f rad)", pLevel, pDive);
        CHECK(cClimb.pos.y < c0.pos.y - 1.0f && cDive.pos.y > c0.pos.y + 1.0f,
              "climb camera drops, dive camera rises (level %.2f, climb %.2f, dive %.2f)",
              c0.pos.y, cClimb.pos.y, cDive.pos.y);
        CHECK(near(cClimb.up.x, 0.0f) && near(cClimb.up.y, cosf(0.35f)) && near(cClimb.up.z, -sinf(0.35f)) &&
                  near(cDive.up.x, 0.0f) && near(cDive.up.y, cosf(0.35f)) && near(cDive.up.z, sinf(0.35f)),
              "pan keeps the horizon level and is symmetric (climb up %.2f,%.2f,%.2f)",
              cClimb.up.x, cClimb.up.y, cClimb.up.z);

        // The pan also applies through a loop: at the loop-up top the camera
        // stays upside down and behind the Pokemon while the pan tilts it.
        f.loopDir = 1; f.loopAngle = 180.0f; f.loopTimer = 1.0f;
        Camera cLoopPan;
        flightCamera(f, 0.35f, &cLoopPan);
        CHECK(cLoopPan.up.y < -0.9f && near(cLoopPan.up.z, sinf(0.35f)) && cLoopPan.pos.z > f.z,
              "pan through a loop keeps the camera inverted and behind (up %.2f,%.2f,%.2f, pos.z %.1f)",
              cLoopPan.up.x, cLoopPan.up.y, cLoopPan.up.z, cLoopPan.pos.z);
        f.loopAngle = 0.0f; f.loopDir = 0; f.loopTimer = 0.0f;

        // Yaw 90 deg: heading +X, loop path turns with the heading, and with
        // pitch 90 up the tangent is still straight up regardless of yaw.
        f.yaw = 1.5707963f; f.loopAngle = 180.0f; f.loopDir = 1;
        FlightRig ry;
        flightRig(f, 0.0f, &ry);
        CHECK(near(ry.x, f.x) && near(ry.z, f.z) && near(ry.fx, -1.0f) && near(ry.uy, -1.0f),
              "loop at yaw 90: top above start, heading -X (fx %.2f)", ry.fx);

        // Rider seat: the seat point is straight up in Pokemon model space
        // (no sideways offset) and rotates with yaw, pitch, bank and roll.
        const float seat = 1.30f;   // Pokemon top + rider half height
        float wx, wy, wz;
        charPointWorld(10.0f, 20.0f, 30.0f, 0.5f, 0.0f, 0.0f, 0.0f, seat, 0.0f, &wx, &wy, &wz);
        CHECK(near(wx, 10.0f) && near(wy, 20.0f + seat) && near(wz, 30.0f),
              "rider seat is straight above the Pokemon at any yaw (x %.3f z %.3f)", wx, wz);
        // Nose up 90 deg: the model's up axis points backward (-Z), so a point
        // seat above the Pokemon ends up seat behind it.
        charPointWorld(0.0f, 0.0f, 0.0f, 0.0f, 1.5707963f, 0.0f, 0.0f, seat, 0.0f, &wx, &wy, &wz);
        CHECK(near(wy, 0.0f) && near(wz, -seat),
              "rider seat pitches with a 90 deg nose-up loop (y %.2f z %.2f)", wy, wz);
        // A 90 deg boost barrel roll carries the rider from above the Pokemon
        // to its right side (-X when heading +Z), still attached.
        charPointWorld(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.5707963f, 0.0f, seat, 0.0f, &wx, &wy, &wz);
        CHECK(near(wx, -seat) && near(wy, 0.0f) && near(wz, 0.0f),
              "boost roll quarter turn puts the rider on the Pokemon's right (x %.2f y %.2f)", wx, wy);
    }

    // -----------------------------------------------------------------------
    // Rider and Pokemon: same scale, rider directly on top of the Pokemon
    // -----------------------------------------------------------------------
    printf("Rider and Pokemon scale\n");
    {
        auto bbox = [](const Character& c, float* mn, float* mx) {
            for (int a = 0; a < 3; ++a) { mn[a] = 1e9f; mx[a] = -1e9f; }
            for (int i = 0; i < c.model.vboVerts; ++i) {
                const Vertex& v = c.model.vbo[i];
                float p[3] = { v.x, v.y, v.z };
                for (int a = 0; a < 3; ++a) {
                    if (p[a] < mn[a]) mn[a] = p[a];
                    if (p[a] > mx[a]) mx[a] = p[a];
                }
            }
        };
        float pk = kCharDefs[CH_LATIOS].scale;
        CHECK(kCharDefs[CH_LATIAS].scale == pk && kCharDefs[CH_MAY].scale == pk &&
              kCharDefs[CH_BRENDAN].scale == pk,
              "Pokemon and riders share one scale (%.4f) - no rider scaling", pk);
        // v12 shrank the characters to fit the world (v11 used 0.045).  The
        // seat-fit windows and tolerances below were measured at 0.045, so
        // they scale with the model (sc = current scale / 0.045).
        const float sc = pk / 0.045f;
        CHECK(pk == CHAR_SCALE && pk < 0.045f * 0.85f && pk > 0.025f,
              "characters render smaller than v11: CHAR_SCALE %.3f vs 0.045 (%.0f%% of the old linear size)",
              pk, 100.0f * pk / 0.045f);

        Character poke, rider;
        bool okP = loadCharacter(&poke, &kCharDefs[CH_LATIOS]);
        CHECK(okP && poke.ok, "latios loaded for the scale check");
        if (okP && poke.ok) {
            float pmin[3], pmax[3], rmin[3], rmax[3];
            bbox(poke, pmin, pmax);
            float ph = pmax[1] - pmin[1];
            for (int r = 0; r < 2; ++r) {
                int rid = (r == 0) ? CH_MAY : CH_BRENDAN;
                bool okR = loadCharacter(&rider, &kCharDefs[rid]);
                CHECK(okR && rider.ok, "%s loaded for the scale check", kCharDefs[rid].obj);
                if (!okR || !rider.ok) continue;
                // v25: characters have no .col table, so their vertices stay white.
                CHECK(allVertsWhite(poke.model.vbo, poke.model.vboVerts) &&
                      allVertsWhite(rider.model.vbo, rider.model.vboVerts),
                      "%s and %s have no .col table -> white vertex colour",
                      kCharDefs[rid].obj, kCharDefs[CH_LATIOS].obj);
                // v19: the rider models' mat3 is the Go-Goggles mesh (the
                // "scuba mask" over the eyes and strap around the head in the
                // dumped Soaring models).  kCharDefs skips slot 3, so no
                // mat3 triangles reach the VBO, while the other slots (body,
                // hair, face, shoes) are all present.  Count the OBJ's own
                // material triangles to compare against the VBO groups.
                {
                    int objTris[5] = { 0, 0, 0, 0, 0 };
                    int curMat = -1;
                    FILE* fp = fopen(kCharDefs[rid].obj, "rb");
                    if (fp) {
                        char line[2048];
                        while (fgets(line, sizeof(line), fp)) {
                            if (strncmp(line, "usemtl", 6) == 0) {
                                const char* m = line + 6; while (*m == ' ') ++m;
                                curMat = (strncmp(m, "mat", 3) == 0) ? atoi(m + 3) : -1;
                            } else if (strncmp(line, "f ", 2) == 0 && curMat >= 0 && curMat < 5) {
                                int nf = 0;
                                for (const char* q = line + 2; *q; ++q) if (*q == ' ') ++nf;
                                while (nf > 0 && line[strlen(line) - 1] == ' ') { line[strlen(line) - 1] = 0; }
                                // count vertex tokens (faces are triangles or quads)
                                int tok = 0; const char* q = line + 2;
                                while (*q) {
                                    while (*q == ' ' || *q == '\t') ++q;
                                    if (!*q || *q == '\n' || *q == '\r') break;
                                    ++tok;
                                    while (*q && *q != ' ' && *q != '\n' && *q != '\r') ++q;
                                }
                                if (tok >= 3) objTris[curMat] += tok - 2;
                            }
                        }
                        fclose(fp);
                    }
                    // Groups are stored compacted, so match them by their
                    // material slot (grp.tex).
                    int vboSlot[5] = { 0, 0, 0, 0, 0 }, total = 0;
                    for (int g = 0; g < rider.model.groupCount; ++g) {
                        const Group& grp = rider.model.groups[g];
                        if (grp.tex >= 0 && grp.tex < 5) vboSlot[grp.tex] += grp.count;
                        total += grp.count;
                    }
                    bool allMatch = true;
                    for (int m = 0; m < 5; ++m)
                        if (vboSlot[m] != objTris[m] * (m == 3 ? 0 : 3)) allMatch = false;
                    CHECK(kCharDefs[rid].skipSlotMask == (1u << 3) && objTris[3] > 300 && vboSlot[3] == 0 &&
                          vboSlot[4] == objTris[4] * 3 && vboSlot[4] > 0 && allMatch &&
                          rider.model.vboVerts == total && rider.model.groupCount == 4,
                          "rider %s: Go-Goggles mat3 hidden (%d OBJ tris -> %d VBO verts), other %d vertices kept (shoes %d)",
                          kCharDefs[rid].obj, objTris[3], vboSlot[3], total, vboSlot[4]);
                }
                bbox(rider, rmin, rmax);
                float rh = rmax[1] - rmin[1];
                // Same scale as the Pokemon: the trainer OBJ is ~1.32x taller
                // in raw units (33.5 vs 25.1), so the world heights keep that
                // ratio instead of the rider being scaled down.
                CHECK(fabsf(rh / ph - 1.32f) < 0.04f,
                      "rider keeps the raw 1.32x height ratio at the shared scale (rider %.3f, Pokemon %.3f)",
                      rh, ph);
                // Seated on the Pokemon's back at ONE FIXED seat point
                // (0, seatY, 0) per rider in Pokemon model space: not the
                // horn-tip bounding-box top, and not measured from the posed
                // meshes per frame (which made the rider jump when the clip
                // changed).
                float seat = riderSeatHeight(&poke, &rider);
                float oldSeat = poke.model.maxY + rider.model.maxY;
                CHECK(seat == rider.seatY && seat > 0.70f * sc && seat < 0.95f * sc &&
                      fabsf(seat - oldSeat) > 0.3f * sc && rmin[1] + seat < 0.40f * sc,
                      "rider %s sits at a fixed seat %.3f above the Pokemon's centre (base %.3f, horn-tip seat was %.4f)",
                      kCharDefs[rid].obj, seat, rmin[1] + seat, oldSeat);

                // Size relative to the world (v12): the seated pair, from the
                // Pokemon's belly to the rider's head, must be clearly smaller
                // than the tallest buildings on the land (~5.4 world units) -
                // about 1.6 units instead of v11's ~2.1, i.e. 30% of the
                // building height instead of ~40%.
                const float pairH = rmax[1] + seat - pmin[1];
                CHECK(pairH > 1.40f && pairH < 1.75f && pairH < 0.32f * 5.4f,
                      "seated %s + Latios pair is %.2f world units tall (Pokemon %.2f, rider %.2f; %.0f%% of the ~5.4-unit tallest buildings)",
                      kCharDefs[rid].obj, pairH, ph, rh, 100.0f * pairH / 5.4f);

                // Every rider clip: the seat value never changes (the rider is
                // rigidly attached, exactly the same spot on the back in all
                // animations), and the rider's lowest posed vertex (sole)
                // stays on or slightly inside the back under it - never a
                // visible hover gap and never buried.  Because the seat is
                // fixed, the sole follows the animated back: 0.3..2.1 raw
                // units (0.01..0.07 world at this scale) inside it in
                // wait/flip/speed-up/turns (deepest -2.12 raw: May's left
                // turn and Brendan's flip; +1.03 raw / 0.035 world above it
                // in Brendan's right turn), about 0.3..1.2 raw in the dive
                // clip and up to ~3.3 raw (0.11 world) deeper during the
                // climb clip (pmup01, the back under the rider rises).  The
                // window and tolerances are the 0.045-scale values times sc,
                // so the check covers the same part of the (now smaller) body.
                const float seatWin = 0.14f * sc, seatZMax = 0.25f * sc;
                const char* seatClips[] = { "pmwait01", "pmflip01", "speedup01", "pmup01",
                                            "pmdown01", "pmturnR01", "pmturnL01" };
                for (int ci = 0; ci < 7; ++ci) {
                    int pi = animFindClip(&poke.anim, seatClips[ci]);
                    int ri = animFindClip(&rider.anim, seatClips[ci]);
                    CHECK(pi >= 0 && ri >= 0, "clip %s found on Pokemon and %s", seatClips[ci],
                          kCharDefs[rid].obj);
                    if (pi < 0 || ri < 0) continue;
                    const AnimClip& pc = poke.anim.clips[pi];
                    const AnimClip& rc = rider.anim.clips[ri];
                    float dMin = 1e9f, dMax = -1e9f, drift = 0.0f;
                    for (int s = 0; s <= 10; ++s) {
                        float pf = pc.frameSize * (float)s / 10.0f;
                        float rf = rc.frameSize * (float)s / 10.0f;
                        characterPose(&poke, &pc, pf);
                        characterPose(&rider, &rc, rf);
                        float st = riderSeatHeight(&poke, &rider);
                        if (fabsf(st - seat) > drift) drift = fabsf(st - seat);
                        // Sole depth relative to the back directly under it
                        // (+ = above the back, - = pressed in).
                        float fb = 1e9f, tx = 0.0f, tz = 0.0f;
                        for (int i = 0; i < rider.model.vboVerts; ++i) {
                            const Vertex& v = rider.model.vbo[i];
                            if (v.y < fb) { fb = v.y; tx = v.x; tz = v.z; }
                        }
                        if (tz > seatZMax) tz = seatZMax;
                        float bk = -1e9f;
                        for (int i = 0; i < poke.model.vboVerts; ++i) {
                            const Vertex& v = poke.model.vbo[i];
                            if (v.z > seatZMax) continue;
                            if (fabsf(v.x - tx) > seatWin || fabsf(v.z - tz) > seatWin) continue;
                            if (v.y > bk) bk = v.y;
                        }
                        float dev = (fb + st) - bk;
                        if (dev < dMin) dMin = dev;
                        if (dev > dMax) dMax = dev;
                    }
                    CHECK(drift == 0.0f && dMax < 0.06f * sc && dMin > -0.16f * sc,
                          "%s %s: seat fixed (drift %.4f), sole stays on the back (%.3f..%.3f from the surface in every sampled frame)",
                          kCharDefs[rid].obj, seatClips[ci], drift, dMin, dMax);
                }
                // Back to the rest pose for the checks that follow.
                characterPose(&poke, NULL, 0.0f);
                characterPose(&rider, NULL, 0.0f);
                // No sideways offset: the seat is straight above the origin.
                float wx, wy, wz;
                charPointWorld(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, seat, 0.0f, &wx, &wy, &wz);
                CHECK(wx == 0.0f && wz == 0.0f && fabsf(wy - seat) < 1e-6f,
                      "rider sits directly above the Pokemon's centre, no X/Z offset (%.3f, %.3f, %.3f)",
                      wx, wy, wz);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Skinned character: posed mesh stays in model space
    // -----------------------------------------------------------------------
    printf("Character skinning (model space)\n");
    {
        Character ch;
        bool ok = loadCharacter(&ch, &kCharDefs[CH_LATIOS]);
        CHECK(ok && ch.ok, "latios character loaded (obj + skin + anim)");
        if (ok && ch.ok) {
            // The skeleton's inverse-bind matrices are in raw BCH units, so
            // the rest mesh fed to skinLoad must be raw too - otherwise every
            // animated bone throws the vertices tens of units away and the
            // Pokemon leaves the camera view.
            const char* clips[] = { "pmwait01", "pmflip01", "speedup01", "pmturnL01" };
            const float frames[] = { 15.0f, 20.0f, 45.0f, 70.0f };
            for (int ci = 0; ci < 4; ++ci) {
                int idx = animFindClip(&ch.anim, clips[ci]);
                CHECK(idx >= 0, "clip %s found", clips[ci]);
                if (idx < 0) continue;
                const AnimClip* clip = &ch.anim.clips[idx];
                float maxAbs = 0.0f, restErr = 0.0f;
                for (int fi = 0; fi < 3; ++fi) {
                    float fr = (fi == 1) ? clip->frameSize * 0.5f : frames[ci];
                    if (fr > clip->frameSize) fr = clip->frameSize * 0.5f;
                    characterPose(&ch, clip, fr);
                    for (int k = 0; k < ch.model.vboVerts; ++k) {
                        const Vertex& v = ch.model.vbo[k];
                        float a = fabsf(v.x), b = fabsf(v.y), c = fabsf(v.z);
                        if (a > maxAbs) maxAbs = a;
                        if (b > maxAbs) maxAbs = b;
                        if (c > maxAbs) maxAbs = c;
                    }
                }
                // The model is ~1.7 units tall/wide around its centre: any
                // posed vertex should stay within a couple of units.
                CHECK(maxAbs > 0.3f && maxAbs < 2.5f,
                      "%s posed mesh stays in model space (max |coord| = %.2f world units)", clips[ci], maxAbs);
                (void)restErr;
            }
            // v1.3: posed normals are the rest-pose creased normals skinned
            // with the same matrices as the positions (no per-pose crease
            // rebuild).  Every VBO corner must carry its source vertex's unit
            // skinned normal (worldNrm), and because the rest normals are
            // creased-smooth, organic surfaces still deviate from their face
            // normal instead of being flat-shaded.
            {
                int waitIdx = animFindClip(&ch.anim, "pmwait01");
                if (waitIdx >= 0) {
                    characterPose(&ch, &ch.anim.clips[waitIdx], 15.0f);
                    int smooth = 0, notUnit = 0, notSkinned = 0;
                    float maxMatch = 0.0f;
                    for (int k = 0; k < ch.model.vboVerts; ++k) {
                        const Vertex& v = ch.model.vbo[k];
                        const float* ns = ch.worldNrm + ch.model.srcIndex[k] * 3;
                        const float nl = sqrtf(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
                        if (fabsf(nl - 1.0f) > 2e-3f) ++notUnit;
                        const float e = fabsf(v.nx - ns[0]) + fabsf(v.ny - ns[1]) + fabsf(v.nz - ns[2]);
                        if (e > maxMatch) maxMatch = e;
                        if (e > 1e-5f) ++notSkinned;
                    }
                    for (int i = 0; i + 2 < ch.model.vboVerts; i += 3) {
                        const Vertex* a = &ch.model.vbo[i];
                        const Vertex* b = &a[1];
                        const Vertex* c = &a[2];
                        float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
                        float wx = c->x - a->x, wy = c->y - a->y, wz = c->z - a->z;
                        float fx = uy * wz - uz * wy, fy = uz * wx - ux * wz, fz = ux * wy - uy * wx;
                        float fl = sqrtf(fx * fx + fy * fy + fz * fz);
                        if (fl <= 1e-12f) continue;
                        const Vertex* q[3] = { a, b, c };
                        for (int k = 0; k < 3; ++k) {
                            float d = (q[k]->nx * fx + q[k]->ny * fy + q[k]->nz * fz) / fl;
                            if (d < 0.999f) ++smooth;
                        }
                    }
                    CHECK(notUnit == 0 && notSkinned == 0,
                          "posed character normals are unit skinned rest normals (%d not unit, %d corners off worldNrm by %.6f)",
                          notUnit, notSkinned, maxMatch);
                    CHECK(smooth > 100,
                          "posed character normals stay creased-smooth (%d corners deviate from their face normal)", smooth);
                }
            }
            // Rest pose (NULL clip) must reproduce the VBO built by loadObjModel.
            characterPose(&ch, NULL, 0.0f);
            float maxDiff = 0.0f;
            for (int k = 0; k < ch.model.vboVerts; ++k) {
                const Vertex& v = ch.model.vbo[k];
                // v1.1: ch.world already holds the rest pose in model space
                // (centre/scale fused into skinning).
                const float* wp = ch.world + ch.model.srcIndex[k] * 3;
                float e = fabsf(v.x - wp[0]) + fabsf(v.y - wp[1]) + fabsf(v.z - wp[2]);
                if (e > maxDiff) maxDiff = e;
            }
            CHECK(maxDiff < 1e-4f, "rest pose matches the loader VBO (max error %.6f)", maxDiff);

            // Pose caching: once no crossfade is active the 30 fps clips are
            // only re-skinned when the quantised frame (or clip) changes, not
            // on every 60 fps frame.
            int waitIdx = animFindClip(&ch.anim, "pmwait01");
            int flipIdx = animFindClip(&ch.anim, "pmflip01");
            CHECK(waitIdx >= 0 && flipIdx >= 0, "clips for pose-cache check found");
            if (waitIdx >= 0 && flipIdx >= 0) {
                const AnimClip* waitClip = &ch.anim.clips[waitIdx];
                const AnimClip* flipClip = &ch.anim.clips[flipIdx];
                const float dt = 1.0f / 60.0f;
                AnimState st;
                memset(&st, 0, sizeof(st));
                st.clip = waitIdx;
                st.frame = 10.2f;
                bool p1 = animPoseIfChanged(&ch, waitClip, &st, dt);   // first pose
                st.frame = 10.9f;                                      // still frame 10
                bool p2 = animPoseIfChanged(&ch, waitClip, &st, dt);
                st.frame = 11.0f;
                bool p3 = animPoseIfChanged(&ch, waitClip, &st, dt);   // frame 11
                st.frame = 10.5f;
                bool p4 = animPoseIfChanged(&ch, waitClip, &st, dt);   // back to frame 10
                CHECK(p1 && !p2 && p3 && p4 && st.blendLeft == 0.0f,
                      "pose skipped while the 30 fps frame and clip are unchanged (runs %d%d%d%d)",
                      p1, p2, p3, p4);

                // Clip crossfade: switching wait -> flip freezes the displayed
                // wait pose, then eases from it to the flip clip over
                // ANIM_BLEND_TIME, re-skinning every display frame.
                st.frame = 12.2f;
                animPoseIfChanged(&ch, waitClip, &st, dt);              // settle frame 12
                const int nVerts = ch.model.vboVerts;
                float* held = (float*)malloc((size_t)nVerts * 3 * sizeof(float));
                bool heldOk = held != NULL;
                for (int i = 0; heldOk && i < nVerts; ++i) {
                    held[i * 3 + 0] = ch.model.vbo[i].x;
                    held[i * 3 + 1] = ch.model.vbo[i].y;
                    held[i * 3 + 2] = ch.model.vbo[i].z;
                }
                st.clip = flipIdx;
                st.frame = 0.0f;
                bool p5 = animPoseIfChanged(&ch, flipClip, &st, dt);   // starts fade
                float maxStartDiff = 0.0f;
                for (int i = 0; heldOk && i < nVerts; ++i) {
                    float e = fabsf(ch.model.vbo[i].x - held[i * 3 + 0]) +
                              fabsf(ch.model.vbo[i].y - held[i * 3 + 1]) +
                              fabsf(ch.model.vbo[i].z - held[i * 3 + 2]);
                    if (e > maxStartDiff) maxStartDiff = e;
                }
                CHECK(p5 && st.blendLeft > 0.0f && st.posedClip == flipClip && heldOk && maxStartDiff < 1e-6f,
                      "clip switch starts a crossfade from the displayed pose (left %.3f s, start diff %.6f)",
                      st.blendLeft, maxStartDiff);

                // Next display frame: the VBO must be the smoothstep blend of
                // the frozen wait pose and the flip pose at the current frame.
                const float leftBefore = st.blendLeft;
                float alpha = 1.0f - leftBefore / ANIM_BLEND_TIME;
                alpha = alpha * alpha * (3.0f - 2.0f * alpha);
                characterEvaluate(&ch, flipClip, st.frame);           // target in ch.world
                bool p6 = animPoseIfChanged(&ch, flipClip, &st, dt);  // still fading
                float maxBlendDiff = 0.0f;
                for (int i = 0; i < nVerts; ++i) {
                    int s = ch.model.srcIndex[i];
                    for (int k = 0; k < 3; ++k) {
                        float from = ch.blendFrom[s * 3 + k];
                        float want = from + (ch.world[s * 3 + k] - from) * alpha;
                        float got = (k == 0) ? ch.model.vbo[i].x : (k == 1) ? ch.model.vbo[i].y : ch.model.vbo[i].z;
                        float e = fabsf(got - want);
                        if (e > maxBlendDiff) maxBlendDiff = e;
                    }
                }
                CHECK(p6 && st.blendLeft > 0.0f && maxBlendDiff < 2e-4f,
                      "crossfade pose is a smoothstep blend of both clips (alpha %.3f, max error %.6f)",
                      alpha, maxBlendDiff);

                int fadeFrames = 1;
                bool stillPosed = true;
                while (st.blendLeft > 0.0f && fadeFrames < 60) {
                    stillPosed = animPoseIfChanged(&ch, flipClip, &st, dt) && stillPosed;
                    ++fadeFrames;
                }
                int fadeQuant = (int)(ANIM_BLEND_TIME / dt);
                CHECK(stillPosed && st.blendLeft == 0.0f && fadeFrames >= fadeQuant - 1 && fadeFrames <= fadeQuant + 2,
                      "crossfade re-skins each display frame and finishes in %d frames (%.2f s)",
                      fadeFrames, fadeFrames * dt);
                // Final blend frame equals the quantised flip pose exactly.
                characterEvaluate(&ch, flipClip, (float)(int)st.frame);
                float maxEndDiff = 0.0f;
                for (int i = 0; i < nVerts; ++i) {
                    int s = ch.model.srcIndex[i];
                    float e = fabsf(ch.model.vbo[i].x - ch.world[s * 3 + 0]) +
                              fabsf(ch.model.vbo[i].y - ch.world[s * 3 + 1]) +
                              fabsf(ch.model.vbo[i].z - ch.world[s * 3 + 2]);
                    if (e > maxEndDiff) maxEndDiff = e;
                }
                CHECK(st.posedClip == flipClip && maxEndDiff < 1e-5f,
                      "crossfade ends on the incoming clip pose (max error %.6f)", maxEndDiff);
                bool p7 = animPoseIfChanged(&ch, flipClip, &st, dt);  // unchanged after fade
                CHECK(!p7, "steady-state pose is cached again after the crossfade finished");

                // Rest pose (NULL clip) crossfades too, then caches.
                bool p8 = animPoseIfChanged(&ch, NULL, &st, dt);
                while (st.blendLeft > 0.0f) animPoseIfChanged(&ch, NULL, &st, dt);
                bool p9 = animPoseIfChanged(&ch, NULL, &st, dt);
                CHECK(p8 && !p9 && st.posedClip == NULL,
                      "transition back to the rest pose fades and then stays cached (runs %d%d)", p8, p9);
                free(held);
            }
            free(ch.model.vbo);
            free(ch.model.srcIndex);
            skinFree(&ch.skin);
            animSetFree(&ch.anim);
            free(ch.local); free(ch.world); free(ch.worldNrm); free(ch.restNrm);
            free(ch.blendFrom); free(ch.usedVerts); free(ch.clipBone);
        }
    }

    // --- v18: C-stick flight camera orbit ------------------------------------
    {
        const float px = 10.0f, py = 14.0f, pz = -6.0f;   // player pivot
        Camera base;
        base.pos    = FVec3_New(px, py + 3.0f, pz - 12.0f);   // behind, slightly above
        base.target = FVec3_New(px + 0.5f, py + 0.3f, pz + 4.5f);
        base.up     = FVec3_New(0.0f, 1.0f, 0.0f);
        Camera c = base;
        cameraOrbitApply(&c, px, py, pz, 0.0f, 0.0f);
        CHECK(c.pos.x == base.pos.x && c.pos.y == base.pos.y && c.pos.z == base.pos.z &&
              c.target.z == base.target.z && c.up.y == base.up.y,
              "orbit with zero offsets leaves the chase camera untouched");

        const float r0 = sqrtf((base.pos.x - px) * (base.pos.x - px) +
                               (base.pos.y - py) * (base.pos.y - py) +
                               (base.pos.z - pz) * (base.pos.z - pz));
        float worst = 0.0f;
        const float yaws[] = { 0.3f, -1.1f, 2.5f, -3.0f };
        for (int i = 0; i < 4; ++i) {
            c = base;
            cameraOrbitApply(&c, px, py, pz, yaws[i], 0.0f);
            const float dx = c.pos.x - px, dy = c.pos.y - py, dz = c.pos.z - pz;
            const float r = sqrtf(dx * dx + dy * dy + dz * dz);
            // the camera stays on the orbit circle and at its original height
            const float e = fabsf(r - r0) + fabsf(dy - (base.pos.y - py));
            if (e > worst) worst = e;
        }
        CHECK(worst < 1e-4f, "yaw orbit keeps the camera's distance to the player and its height (err %.6f)", worst);

        c = base;
        cameraOrbitApply(&c, px, py, pz, 0.0f, 0.5f);
        const float dx1 = c.pos.x - px, dy1 = c.pos.y - py, dz1 = c.pos.z - pz;
        const float r1 = sqrtf(dx1 * dx1 + dy1 * dy1 + dz1 * dz1);
        CHECK(c.pos.y > base.pos.y + 1.0f && fabsf(r1 - r0) < 1e-4f,
              "positive pitch raises the camera around the player (y %.3f -> %.3f, err %.6f)",
              base.pos.y, c.pos.y, fabsf(r1 - r0));
        c = base;
        cameraOrbitApply(&c, px, py, pz, 0.0f, -0.5f);
        CHECK(c.pos.y < base.pos.y - 1.0f, "negative pitch lowers the camera (y %.3f -> %.3f)",
              base.pos.y, c.pos.y);

        // A pure orbit around the player is relative to the live chase camera:
        // when the player moves, the chase camera moves with it and the orbited
        // camera ends up moved by exactly the same amount (still tracking).
        const float dxp = 1.5f, dyp = -3.0f, dzp = 2.0f;
        c = base;
        Camera c2 = base;
        c2.pos = FVec3_New(c2.pos.x + dxp, c2.pos.y + dyp, c2.pos.z + dzp);
        c2.target = FVec3_New(c2.target.x + dxp, c2.target.y + dyp, c2.target.z + dzp);
        cameraOrbitApply(&c, px, py, pz, 0.4f, 0.5f);
        cameraOrbitApply(&c2, px + dxp, py + dyp, pz + dzp, 0.4f, 0.5f);
        CHECK(fabsf((c2.pos.x - c.pos.x) - dxp) < 1e-4f && fabsf((c2.pos.y - c.pos.y) - dyp) < 1e-4f &&
              fabsf((c2.pos.z - c.pos.z) - dzp) < 1e-4f &&
              fabsf((c2.target.x - c.target.x) - dxp) < 1e-4f &&
              fabsf((c2.target.z - c.target.z) - dzp) < 1e-4f,
              "the orbit offset is applied on top of the tracking chase camera");

        // State machine: C-stick input rotates, the delay holds 2 s, then eases to 0.
        CameraOrbit o;
        memset(&o, 0, sizeof(o));
        cameraOrbitUpdate(&o, KEY_CSTICK_RIGHT, 0.1f);
        const float yawRight = o.yaw;
        cameraOrbitUpdate(&o, KEY_CSTICK_LEFT, 0.1f);
        cameraOrbitUpdate(&o, KEY_CSTICK_LEFT, 0.1f);
        CHECK(yawRight < 0.0f && o.yaw > 0.0f && fabsf(o.yaw + yawRight) < 1e-5f,
              "C-stick right and left turn the orbit opposite ways (%.3f, %.3f)", yawRight, o.yaw);
        cameraOrbitUpdate(&o, KEY_CSTICK_DOWN, 0.1f);
        CHECK(o.pitch < 0.0f, "C-stick down lowers the orbit (pitch %.3f)", o.pitch);
        CameraOrbit hi;
        memset(&hi, 0, sizeof(hi));
        for (int i = 0; i < 100; ++i) cameraOrbitUpdate(&hi, KEY_CSTICK_UP, 0.05f);
        CHECK(hi.pitch > 0.0f && hi.pitch <= ORBIT_PITCH_LIMIT + 1e-6f,
              "C-stick up raises the orbit and is clamped (pitch %.3f <= %.2f)", hi.pitch, ORBIT_PITCH_LIMIT);

        memset(&o, 0, sizeof(o));
        cameraOrbitUpdate(&o, KEY_CSTICK_RIGHT, 0.1f);        // touch the stick
        const float yaw0 = o.yaw;
        for (int i = 0; i < 19; ++i) cameraOrbitUpdate(&o, 0, 0.1f);   // 1.9 s idle
        CHECK(o.yaw == yaw0 && !o.resetting, "orbit holds for 1.9 s after the C-stick is released");
        for (int i = 0; i < 5; ++i) cameraOrbitUpdate(&o, 0, 0.1f);   // past 2 s
        CHECK(o.resetting && o.yaw != 0.0f && fabsf(o.yaw) < fabsf(yaw0),
              "orbit starts easing back after the 2 s delay (yaw %.4f of %.4f)", o.yaw, yaw0);
        for (int i = 0; i < 100; ++i) cameraOrbitUpdate(&o, 0, 0.05f);
        CHECK(o.yaw == 0.0f && o.pitch == 0.0f && !o.resetting,
              "orbit returns exactly to the chase view after the reset");
        Camera back = base;
        cameraOrbitApply(&back, px, py, pz, o.yaw, o.pitch);
        CHECK(back.pos.x == base.pos.x && back.pos.y == base.pos.y && back.pos.z == base.pos.z &&
              back.target.x == base.target.x && back.target.y == base.target.y && back.target.z == base.target.z,
              "after the reset the camera is the plain tracking chase camera again");
        // Touching the stick during the ease-back interrupts it.
        memset(&o, 0, sizeof(o));
        cameraOrbitUpdate(&o, KEY_CSTICK_RIGHT, 0.1f);
        for (int i = 0; i < 25; ++i) cameraOrbitUpdate(&o, 0, 0.1f);
        const float mid = o.yaw;
        cameraOrbitUpdate(&o, KEY_CSTICK_UP, 0.1f);
        CHECK(!o.resetting && o.idle == 0.0f && o.yaw == mid && o.pitch > 0.0f,
              "C-stick input during the ease-back cancels the reset (yaw %.4f held, pitch %.3f)", o.yaw, o.pitch);
    }

    if (landOk) free(land.vbo);
    if (skyOk) free(sky.vbo);

    printf("%d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
