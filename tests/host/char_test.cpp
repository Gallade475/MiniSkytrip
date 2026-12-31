// Host-side check of the animation JSON parser/evaluator (source/anim.h) and
// the SKN1 skin loader/deformer (source/skin.h) against the real game assets:
// skytrip/anim/<model>.json, models/<model>.obj and models/<model>.skin.
#include <3ds.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include "anim.h"
#include "skin.h"

static int failures = 0;   // total failed checks; main() returns 1 if nonzero

// Records a failed expectation with its description and keeps going, so one
// run reports every problem instead of stopping at the first.
static void check(bool cond, const std::string& what) {
    if (!cond) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

// Reads a whole file into `out`; returns false when it cannot be opened or
// read in full, or is empty.
static bool readFile(const char* path, std::vector<unsigned char>& out) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0) { std::fclose(f); return false; }
    out.resize((size_t)n);
    size_t got = std::fread(out.data(), 1, (size_t)n, f);
    std::fclose(f);
    return got == (size_t)n;
}

// Reads just the "v x y z" lines of an OBJ, mirroring loadObjModel's vertex order
// (the order the .skin sidecar's per-vertex bone/weight arrays are aligned to).
static bool readObjPositions(const char* path, std::vector<float>& pos) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        if (line[0] == 'v' && line[1] == ' ') {
            float x = 0, y = 0, z = 0;
            if (std::sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3) {
                pos.push_back(x); pos.push_back(y); pos.push_back(z);
            }
        }
    }
    std::fclose(f);
    return !pos.empty();
}

// True if any of the n floats is NaN or absurdly large (the guard against a
// broken quaternion or a divide by zero poisoning the posed mesh).
static bool anyNaN(const float* v, int n) {
    for (int i = 0; i < n; ++i)
        if (v[i] != v[i] || v[i] > 1e30f || v[i] < -1e30f) return true;
    return false;
}

// What the test expects of one character's exported assets.
struct Expect {
    const char* model;
    int clips;
    int animBones;         // bones animated by the clips
    int skinBones;         // bones in the .skin skeleton (extras stay at rest)
    const char* idle;      // clip picked for "pmwait01"
    float idleFrames;      // > 0: expected frameSize of the idle clip
    const char* extra;     // a flight clip every model must have
};

// For each of the four characters: parses its animation JSON, checks the clip
// and bone counts and the idle/fallback lookup, evaluates every track at
// several frames, then loads its skin and verifies that the rest pose
// reproduces the OBJ and that every clip deforms the mesh finitely and
// within the model's bounds.
int main() {
    // Expected values per model: clip count, bones in the first clip, bones
    // in the .skin skeleton, the idle clip suffix (Latios/Latias have no
    // pmwait01 and fall back to pmwait02), the idle frameSize where fixed,
    // and a flight clip every model must contain.
    const Expect kExpect[] = {
        { "latios",  13,  8, 12, "pmwait02", 90.0f, "pmflip01" },
        { "latias",  13,  8, 12, "pmwait02", 90.0f, "pmflip01" },
        { "may",     14, 40, 50, "pmwait01", 0.0f,  "pmflip01" },
        { "brendan", 14, 40, 50, "pmwait01", 0.0f,  "pmflip01" },
    };

    for (int m = 0; m < 4; ++m) {
        const Expect& ex = kExpect[m];
        std::string model = ex.model;

        // --- animation JSON ------------------------------------------------
        std::vector<unsigned char> json;
        std::string animPath = "skytrip/anim/" + model + ".json";
        check(readFile(animPath.c_str(), json), animPath + " readable");
        if (json.empty()) continue;
        AnimSet set;
        bool parsed = animParseSet((const char*)json.data(), (int)json.size(), &set);
        check(parsed && set.ok, model + ": animParseSet");
        if (!set.ok) continue;
        check(set.clipCount == ex.clips, model + ": clip count");
        check(set.clips[0].boneCount == ex.animBones, model + ": first clip bone count");
        check(strlen(set.clips[0].name) > 0 && set.clips[0].frameSize > 0.0f,
              model + ": first clip has name and frameSize");
        check(animFindBone(&set.clips[0], "Origin") != NULL, model + ": Origin bone present");

        // Idle fallback: riders have pmwait01, Latios/Latias fall back to pmwait02.
        int idle = animFindClip(&set, "pmwait01");
        check(idle >= 0, model + ": idle clip found");
        std::string idleName = idle >= 0 ? set.clips[idle].name : "";
        size_t al = idleName.size(), need = strlen(ex.idle);
        check(al >= need && idleName.compare(al - need, need, ex.idle) == 0,
              model + ": idle clip ends with " + ex.idle + " (got " + idleName + ")");
        if (ex.idleFrames > 0.0f && idle >= 0)
            check(std::fabs(set.clips[idle].frameSize - ex.idleFrames) < 0.01f,
                  model + ": idle frameSize");
        int flip = animFindClip(&set, ex.extra);
        check(flip >= 0 && strcmp(set.clips[flip].name + strlen(set.clips[flip].name) - 8, ex.extra) == 0,
              model + ": " + ex.extra + " clip found");
        // Unknown suffixes still resolve to a playable clip.
        int unk = animFindClip(&set, "doesnotexist");
        check(unk >= 0, model + ": unknown action falls back to a clip");

        // Track evaluation: scalar hermite/constant keys stay finite and match
        // their endpoint values; clip lookup by suffix is exact.  Every
        // non-absent channel of every bone of every clip is counted
        // (trackCount), split into scalar key tracks and quaternion/vector
        // sample tracks, and sampled at several frames across the clip.
        int nanTracks = 0, trackCount = 0, keyTracks = 0, vecTracks = 0;
        for (int c = 0; c < set.clipCount; ++c) {
            const AnimClip& clip = set.clips[c];
            check(clip.boneCount > 0 && clip.frameSize > 0.0f, model + ": clip valid");
            for (int b = 0; b < clip.boneCount; ++b) {
                const AnimBone& bone = clip.bones[b];
                for (int k = 0; k < 9; ++k) {
                    const AnimTrack& t = bone.ch[k];
                    if (t.kind == ANIM_KIND_ABSENT) continue;
                    ++trackCount;
                    if (t.kind == ANIM_KIND_SCALAR_KEYS) {
                        ++keyTracks;
                        check(t.count >= 1 && t.data != NULL, model + ": key track has data");
                        int stride = (t.interp == ANIM_HERMITE) ? 3 : 2;
                        float firstF = t.data[0], lastF = t.data[(t.count - 1) * stride];
                        float a = animEvalScalar(&t, firstF, 0.0f);
                        float b2 = animEvalScalar(&t, lastF, 0.0f);
                        check(a == t.data[1] || std::fabs(a - t.data[1]) < 1e-5f, model + ": first key value");
                        check(b2 == t.data[(t.count - 1) * stride + 1] ||
                              std::fabs(b2 - t.data[(t.count - 1) * stride + 1]) < 1e-5f,
                              model + ": last key value");
                        for (int s = 0; s <= 16; ++s) {
                            float f = clip.frameSize * (float)s / 16.0f;
                            float v = animEvalScalar(&t, f, 0.0f);
                            if (v != v || v > 1e30f || v < -1e30f) ++nanTracks;
                        }
                    } else if (t.kind == ANIM_KIND_VEC_SAMPLES) {
                        ++vecTracks;
                        int dim = t.dim;
                        float out[4];
                        float def[4] = { 0, 0, 0, 1 };
                        for (int s = 0; s <= 8; ++s) {
                            float f = clip.frameSize * (float)s / 8.0f;
                            animEvalVec(&t, f, def, dim, out);
                            if (anyNaN(out, dim)) ++nanTracks;
                        }
                    }
                }
            }
        }
        check(trackCount > 0, model + ": has animation tracks");
        check(nanTracks == 0, model + ": all evaluated track samples finite");
        std::printf("  %-8s clips=%2d bones(first)=%2d tracks=%3d keyTracks=%3d vecTracks=%2d idle=%s\n",
                    model.c_str(), set.clipCount, set.clips[0].boneCount, trackCount,
                    keyTracks, vecTracks, idleName.c_str());

        // --- skin sidecar + deformation ------------------------------------
        std::vector<float> objPos;
        std::string objPath = "models/" + model + ".obj";
        check(readObjPositions(objPath.c_str(), objPos), objPath + " readable");
        int nv = (int)objPos.size() / 3;
        std::vector<unsigned char> skinBuf;
        std::string skinPath = "models/" + model + ".skin";
        check(readFile(skinPath.c_str(), skinBuf), skinPath + " readable");
        Skin sk;
        bool loaded = !skinBuf.empty() &&
                      skinLoad(&sk, skinBuf.data(), skinBuf.size(), objPos.data(), nv);
        check(loaded && sk.ok, model + ": skinLoad");
        if (!sk.ok) { animSetFree(&set); continue; }
        check((int)sk.vertexCount == nv, model + ": skin vertex count matches OBJ");
        check(sk.boneCount == (u32)ex.skinBones, model + ": skin bone count matches expectation");

        std::vector<float> local(sk.boneCount * 16), deformed(sk.vertexCount * 3);

        // Rest pose (clip == NULL) must reproduce the OBJ vertex positions.
        skinPoseLocal(&sk, NULL, 0.0f, local.data());
        skinDeform(&sk, local.data(), deformed.data());
        float maxRestErr = 0.0f;
        for (u32 v = 0; v < sk.vertexCount; ++v)
            for (int k = 0; k < 3; ++k)
                maxRestErr = std::fmax(maxRestErr, std::fabs(deformed[v * 3 + k] - objPos[v * 3 + k]));
        // OBJ coordinates are written with 6 decimals and the sidecar rest
        // matrices are single precision, so a few thousandths of a unit is the
        // expected noise floor (models are 60-80 units long).
        check(maxRestErr < 0.05f, model + ": rest pose matches OBJ");
        std::printf("  %-8s verts=%4d bones=%2u maxInfl=%u restPoseMaxErr=%.5f (BCH units)\n",
                    model.c_str(), nv, sk.boneCount, sk.maxInfl, maxRestErr);

        // Every clip at several frames: finite, non-exploding deformation, and
        // at least one clip that actually bends the mesh away from rest.
        // Each clip is posed at 5 frames (0, 1/4, ..., 1x frameSize) through
        // skinPoseLocal + skinDeform; maxDisp/maxCoord track the largest
        // vertex displacement from rest and the largest absolute coordinate
        // over all clips, and movedClips counts clips that move any vertex by
        // more than 0.25 BCH units.
        float maxDisp = 0.0f, maxCoord = 0.0f;
        int badDeform = 0, movedClips = 0;
        for (int c = 0; c < set.clipCount; ++c) {
            const AnimClip& clip = set.clips[c];
            float clipDisp = 0.0f;
            for (int s = 0; s <= 4; ++s) {
                float f = clip.frameSize * (float)s / 4.0f;
                skinPoseLocal(&sk, &clip, f, local.data());
                skinDeform(&sk, local.data(), deformed.data());
                if (anyNaN(deformed.data(), (int)deformed.size())) ++badDeform;
                for (u32 v = 0; v < sk.vertexCount; ++v) {
                    float dx = deformed[v * 3 + 0] - objPos[v * 3 + 0];
                    float dy = deformed[v * 3 + 1] - objPos[v * 3 + 1];
                    float dz = deformed[v * 3 + 2] - objPos[v * 3 + 2];
                    float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (d > clipDisp) clipDisp = d;
                    for (int k = 0; k < 3; ++k) {
                        float a = std::fabs(deformed[v * 3 + k]);
                        if (a > maxCoord) maxCoord = a;
                    }
                }
            }
            if (clipDisp > 0.25f) ++movedClips;
            if (clipDisp > maxDisp) maxDisp = clipDisp;
        }
        check(badDeform == 0, model + ": all deformed vertices finite");
        check(movedClips >= set.clipCount - 1, model + ": clips deform the mesh");
        check(maxDisp > 1.0f, model + ": deformation is non-trivial");
        // Regression guard: root-motion travel (the flip clip moves the Waist
        // ~830 units) must not fling the character away from its anchor.
        check(maxCoord < 150.0f, model + ": deformation stays near the model bounds");
        check(maxDisp < 120.0f, model + ": deformation stays near the model bounds (displacement)");
        std::printf("  %-8s deformedClips=%2d/%2d maxDisplacement=%.2f maxCoord=%.2f (BCH units)\n",
                    model.c_str(), movedClips, set.clipCount, maxDisp, maxCoord);

        skinFree(&sk);
        animSetFree(&set);
    }

    if (failures) {
        std::printf("CHARACTER TEST FAILED (%d failure(s))\n", failures);
        return 1;
    }
    std::printf("CHARACTER TEST PASSED\n");
    return 0;
}
