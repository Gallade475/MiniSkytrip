// Skinning support for the Skytrip character models.
//
// Each models/<name>.skin sidecar (format "SKN1", little endian) carries the
// skeleton (parent index, rest TRS, inverse-bind matrix) and per-vertex bone
// influences, aligned 1:1 with the vertices of models/<name>.obj:
//
//   char  magic[4]      "SKN1"
//   u32   boneCount, vertexCount, maxInfluences
//   bones[boneCount]:   char name[24]; s32 parent; f32 restT[3]; f32 restE[3];
//                       f32 restS[3]; f32 invBind[16] (row-major, T*R*S style)
//   vertices[vertexCount]: u8 bone[4]; f32 weight[4]
//
// Matrices are row-major 4x4 for column vectors (p' = M * p, translation in
// m[3], m[7], m[11]); rotation order is SPICA's Euler XYZ: R = Rz * Ry * Rx.
// Pure data/logic: no 3DS headers, so it can be tested on the host.
#pragma once
#include <cstdlib>
#include <cstring>
#include <cmath>
#include "anim.h"

#define SKIN_MAX_BONES 64
#define SKIN_MAX_INFL  4

struct SkinBone {
    char  name[24];
    s32   parent;
    float restT[3], restE[3], restS[3];
    float invBind[16];
    // Derived at load time.
    float restLocal[16];
    float restQ[4];
    u8    rootMotion; // 1 for the Waist bone (see isRootMotionBone note)
};

struct Skin {
    u32 boneCount, vertexCount, maxInfl;
    SkinBone* bones;
    u8*    vBone;     // vertexCount * 4
    float* vWeight;   // vertexCount * 4
    u8*    vInfl;     // vertexCount: active (weight > 0) influence count, 0..4
    float* restPos;   // vertexCount * 3 (normalised model space, same as the OBJ VBO)
    bool   ok;
};

// Little-endian 4-byte readers for the SKN1 sidecar (float / signed / unsigned).
// memcpy is used so the byte pointer `p` needs no alignment.
static inline float u32f(const u8* p) {
    float f;
    memcpy(&f, p, 4);
    return f;
}
static inline s32 u32s(const u8* p) {
    s32 v;
    memcpy(&v, p, 4);
    return v;
}
static inline u32 u32u(const u8* p) {
    u32 v;
    memcpy(&v, p, 4);
    return v;
}

// Writes the 4x4 identity matrix (row-major, column-vector convention).
static inline void mat4Identity(float* m) {
    for (int i = 0; i < 16; ++i) m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
}

// o = a * b (row-major, column vectors).  o may not alias a or b.
static void mat4Mul(const float* a, const float* b, float* o) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            o[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] +
                           a[r * 4 + 2] * b[2 * 4 + c] + a[r * 4 + 3] * b[3 * 4 + c];
        }
    }
}

// Scales a quaternion (xyzw) to unit length in place; a degenerate
// zero-length input becomes the identity rotation (0, 0, 0, 1).
static void quatNormalize(float q[4]) {
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n < 1e-8f) { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; return; }
    float inv = 1.0f / n;
    for (int i = 0; i < 4; ++i) q[i] *= inv;
}

// Quaternion product o = a * b (xyzw, Hamilton convention, so o rotates by b
// first and then by a).  o may alias a or b; inputs are copied up front.
static void quatMul(const float a[4], const float b[4], float o[4]) {
    float ax = a[0], ay = a[1], az = a[2], aw = a[3];
    float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    o[0] = aw * bx + ax * bw + ay * bz - az * by;
    o[1] = aw * by - ax * bz + ay * bw + az * bx;
    o[2] = aw * bz + ax * by - ay * bx + az * bw;
    o[3] = aw * bw - ax * bx - ay * by - az * bz;
}

// SPICA Euler XYZ (radians) -> quaternion, q = qz * qy * qx (R = Rz * Ry * Rx).
static void eulerXYZToQuat(float rx, float ry, float rz, float q[4]) {
    float hx = rx * 0.5f, hy = ry * 0.5f, hz = rz * 0.5f;
    float qx[4] = { sinf(hx), 0.0f, 0.0f, cosf(hx) };
    float qy[4] = { 0.0f, sinf(hy), 0.0f, cosf(hy) };
    float qz[4] = { 0.0f, 0.0f, sinf(hz), cosf(hz) };
    float t[4];
    quatMul(qz, qy, t);
    quatMul(t, qx, q);
}

// Builds the 4x4 row-major matrix T * R(q) * S: the quaternion is normalised
// first (identity when degenerate), then the rotation columns are scaled by s
// along the local axes and the translation t goes into m[3], m[7], m[11].
static void mat4FromTRS(const float t[3], const float q[4], const float s[3], float* m) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float n = sqrtf(x * x + y * y + z * z + w * w);
    if (n < 1e-8f) { x = y = z = 0.0f; w = 1.0f; } else { float inv = 1.0f / n; x *= inv; y *= inv; z *= inv; w *= inv; }
    float xx = x * x, yy = y * y, zz = z * z;
    float xy = x * y, xz = x * z, yz = y * z;
    float wx = w * x, wy = w * y, wz = w * z;
    float r00 = 1.0f - 2.0f * (yy + zz), r01 = 2.0f * (xy - wz),        r02 = 2.0f * (xz + wy);
    float r10 = 2.0f * (xy + wz),        r11 = 1.0f - 2.0f * (xx + zz), r12 = 2.0f * (yz - wx);
    float r20 = 2.0f * (xz - wy),        r21 = 2.0f * (yz + wx),        r22 = 1.0f - 2.0f * (xx + yy);
    float sx = s[0], sy = s[1], sz = s[2];
    m[0] = r00 * sx; m[1] = r01 * sy; m[2]  = r02 * sz; m[3]  = t[0];
    m[4] = r10 * sx; m[5] = r11 * sy; m[6]  = r12 * sz; m[7]  = t[1];
    m[8] = r20 * sx; m[9] = r21 * sy; m[10] = r22 * sz; m[11] = t[2];
    m[12] = 0.0f; m[13] = 0.0f; m[14] = 0.0f; m[15] = 1.0f;
}

// Frees the bone, influence and rest-position arrays of a skin and zeroes the
// structure (safe on a zeroed or partially loaded skin).
static void skinFree(Skin* sk) {
    free(sk->bones); free(sk->vBone); free(sk->vWeight); free(sk->vInfl); free(sk->restPos);
    memset(sk, 0, sizeof(*sk));
}

// Parses a SKN1 buffer.  `objPos` (vertexCount*3 floats in OBJ vertex order)
// becomes the rest position buffer.
static bool skinLoad(Skin* sk, const u8* d, size_t len, const float* objPos, int objVerts) {
    memset(sk, 0, sizeof(*sk));
    const size_t boneSize = 24 + 4 + 12 + 12 + 12 + 64;
    if (len < 16 || memcmp(d, "SKN1", 4) != 0) return false;
    u32 boneCount = u32u(d + 4), vertexCount = u32u(d + 8), maxInfl = u32u(d + 12);
    if (boneCount == 0 || boneCount > SKIN_MAX_BONES) return false;
    if ((int)vertexCount != objVerts || vertexCount == 0) return false;
    if (maxInfl == 0 || maxInfl > SKIN_MAX_INFL) return false;
    if (len < 16 + (size_t)boneCount * boneSize + (size_t)vertexCount * 20) return false;

    sk->bones = (SkinBone*)calloc(boneCount, sizeof(SkinBone));
    sk->vBone = (u8*)calloc((size_t)vertexCount * 4, 1);
    sk->vWeight = (float*)calloc((size_t)vertexCount * 4, sizeof(float));
    sk->vInfl = (u8*)calloc(vertexCount, 1);
    sk->restPos = (float*)calloc((size_t)vertexCount * 3, sizeof(float));
    if (!sk->bones || !sk->vBone || !sk->vWeight || !sk->vInfl || !sk->restPos) { skinFree(sk); return false; }
    sk->boneCount = boneCount;
    sk->vertexCount = vertexCount;
    sk->maxInfl = maxInfl;

    const u8* p = d + 16;
    for (u32 i = 0; i < boneCount; ++i) {
        SkinBone& b = sk->bones[i];
        memcpy(b.name, p, 24);
        b.name[23] = '\0';
        b.parent = u32s(p + 24);
        for (int k = 0; k < 3; ++k) b.restT[k] = u32f(p + 28 + k * 4);
        for (int k = 0; k < 3; ++k) b.restE[k] = u32f(p + 40 + k * 4);
        for (int k = 0; k < 3; ++k) b.restS[k] = u32f(p + 52 + k * 4);
        for (int k = 0; k < 16; ++k) b.invBind[k] = u32f(p + 64 + k * 4);
        eulerXYZToQuat(b.restE[0], b.restE[1], b.restE[2], b.restQ);
        mat4FromTRS(b.restT, b.restQ, b.restS, b.restLocal);
        // The Waist bone is the root-motion bone (see skinPoseLocalMapped).
        b.rootMotion = (strcmp(b.name, "Waist") == 0) ? 1 : 0;
        if (b.parent < -1 || b.parent >= (s32)boneCount || b.parent == (s32)i) b.parent = -1;
        p += boneSize;
    }
    for (u32 v = 0; v < vertexCount; ++v) {
        for (int k = 0; k < 4; ++k) sk->vBone[v * 4 + k] = p[k];
        u8 nz = 0;
        for (int k = 0; k < 4; ++k) {
            sk->vWeight[v * 4 + k] = u32f(p + 4 + k * 4);
            if (sk->vWeight[v * 4 + k] > 0.0f) ++nz;
        }
        sk->vInfl[v] = nz;
        for (int k = 0; k < 4; ++k)
            if (sk->vBone[v * 4 + k] >= boneCount) sk->vBone[v * 4 + k] = 0;
        p += 20;
    }
    memcpy(sk->restPos, objPos, (size_t)vertexCount * 3 * sizeof(float));
    sk->ok = true;
    return true;
}

// Shortest-arc spherical interpolation between two unit quaternions.
static void quatSlerp(const float a[4], const float b[4], float u, float o[4]) {
    float bb[4];
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    for (int k = 0; k < 4; ++k) bb[k] = b[k];
    if (dot < 0.0f) { for (int k = 0; k < 4; ++k) bb[k] = -bb[k]; dot = -dot; }
    if (dot > 0.9995f) {
        for (int k = 0; k < 4; ++k) o[k] = a[k] + (bb[k] - a[k]) * u;
    } else {
        if (dot > 1.0f) dot = 1.0f;
        float th = acosf(dot), s = sinf(th);
        float w0 = sinf((1.0f - u) * th) / s, w1 = sinf(u * th) / s;
        for (int k = 0; k < 4; ++k) o[k] = a[k] * w0 + bb[k] * w1;
    }
    quatNormalize(o);
}

// Bracket of rotation keys around `frame`: the largest key frame <= frame and
// the smallest key frame >= frame, taken over all three Euler channels, so
// the returned interval contains no rotation key inside it.
static bool rotationKeyBracket(const AnimBone* ab, float frame, float* lo, float* hi) {
    bool anyKeys = false;
    float l = -1e30f, h = 1e30f;
    for (int k = 0; k < 3; ++k) {
        const AnimTrack* t = &ab->ch[3 + k];
        if (t->kind != ANIM_KIND_SCALAR_KEYS || t->count <= 0 || !t->data) continue;
        anyKeys = true;
        int stride = (t->interp == ANIM_HERMITE) ? 3 : 2;
        const float* kd = t->data;
        int n = t->count;
        float cl, ch;
        if (frame <= kd[0]) {
            cl = ch = kd[0];
        } else if (frame >= kd[(n - 1) * stride]) {
            cl = ch = kd[(n - 1) * stride];
        } else {
            int i = 0;
            while (i + 1 < n && kd[(i + 1) * stride] <= frame) ++i;
            cl = kd[i * stride];
            ch = kd[(i + 1) * stride];
        }
        if (cl > l) l = cl;
        if (ch < h) h = ch;
    }
    if (!anyKeys) return false;
    *lo = l;
    *hi = h;
    return true;
}

// Rotation of a primitive-4 ("transform") bone.  The clips store Euler XYZ
// angles; near Y = +-90 degrees the X and Z keys can jump apart by a radian or
// more within one frame while describing the same smooth rotation (gimbal
// lock).  Interpolating each Euler channel on its own would swing the bone
// wildly there, so the Euler triple is converted to quaternions at the
// bracketing rotation key frames and slerped instead.
static void evalEulerRotation(const AnimBone* ab, float frame, const float restE[3], float q[4]) {
    float lo, hi;
    if (!rotationKeyBracket(ab, frame, &lo, &hi) || lo >= hi - 1e-6f) {
        float e[3];
        for (int k = 0; k < 3; ++k) e[k] = animEvalScalar(&ab->ch[3 + k], frame, restE[k]);
        eulerXYZToQuat(e[0], e[1], e[2], q);
        return;
    }
    float e0[3], e1[3], q0[4], q1[4];
    for (int k = 0; k < 3; ++k) {
        e0[k] = animEvalScalar(&ab->ch[3 + k], lo, restE[k]);
        e1[k] = animEvalScalar(&ab->ch[3 + k], hi, restE[k]);
    }
    eulerXYZToQuat(e0[0], e0[1], e0[2], q0);
    eulerXYZToQuat(e1[0], e1[1], e1[2], q1);
    quatSlerp(q0, q1, (frame - lo) / (hi - lo), q);
}

// The "Waist" bone is the character's root-motion bone.  Its translation
// channel carries whole-body travel (the flip clip carries the body along a
// loop path up to ~830 BCH units forward and ~450 up, the dive/speed clips
// move it up to ~160 units) and its rotation channel carries the
// corresponding whole-body turn (in the flip clip it pitches over and ends
// turned 180 degrees).  This game moves and orients the character with its
// own flight state (and loop pitch) and camera, so the Waist keeps its rest
// orientation and the clip's base (frame 0) position; every other bone (arms,
// head, ...) still animates fully.
// Computes each bone's local matrix for `frame` of `clip` (NULL = rest pose).
// `localOut` must hold sk->boneCount * 16 floats.  `clipBone`, when given,
// maps every skin bone i to its AnimBone index in `clip` (-1 = no track), so
// the per-pose name lookup (animFindBone, a strcmp scan of the clip) is done
// once per clip change instead of once per bone per pose.
static void skinPoseLocalMapped(const Skin* sk, const AnimClip* clip, float frame,
                                float* localOut, const s16* clipBone) {
    for (u32 i = 0; i < sk->boneCount; ++i) {
        const SkinBone& b = sk->bones[i];
        float* out = localOut + i * 16;
        const AnimBone* ab = NULL;
        if (clip) {
            if (clipBone) {
                const s16 bi = clipBone[i];
                if (bi >= 0 && (int)bi < clip->boneCount) ab = &clip->bones[bi];
            } else {
                ab = animFindBone(clip, b.name);
            }
        }
        if (!ab) { memcpy(out, b.restLocal, 16 * sizeof(float)); continue; }
        float t[3], q[4], s[3];
        for (int k = 0; k < 3; ++k) { t[k] = b.restT[k]; s[k] = b.restS[k]; }
        for (int k = 0; k < 4; ++k) q[k] = b.restQ[k];
        const bool root = b.rootMotion != 0;
        float tFrame = root ? 0.0f : frame;
        if (ab->primitive == 4) {
            for (int k = 0; k < 3; ++k) {
                s[k] = root ? b.restS[k] : animEvalScalar(&ab->ch[k], frame, b.restS[k]);
                t[k] = animEvalScalar(&ab->ch[6 + k], tFrame, b.restT[k]);
            }
            if (!root) evalEulerRotation(ab, frame, b.restE, q);
        } else if (ab->primitive == 7) {
            if (!root) animEvalVec(&ab->ch[0], frame, b.restS, 3, s);
            if (!root) animEvalVec(&ab->ch[1], frame, b.restQ, 4, q);
            animEvalVec(&ab->ch[2], tFrame, b.restT, 3, t);
            quatNormalize(q);
        }
        mat4FromTRS(t, q, s, out);
    }
}

// Wrapper without a clip-bone map (kept for the host tests and rest poses).
static inline void skinPoseLocal(const Skin* sk, const AnimClip* clip, float frame, float* localOut) {
    skinPoseLocalMapped(sk, clip, frame, localOut, NULL);
}

// Deforms `sk->restPos` with the local matrices into `outPos` (vertexCount*3
// when `used` is NULL, otherwise only the `usedCount` source vertices listed
// in `used`, written to outPos[v*3]).  When `centre` is non-NULL each output
// is converted to model space with (p - centre) * scale on the fly, so the
// caller does not need a separate pass over the deformed vertices.  Only the
// stored non-zero influences are visited (vInfl, most characters have 1-2).
//
// v1.3: optional normal skinning.  When `restNrm` (unit rest-pose normals,
// vertexCount*3, model space) and `outNrm` (vertexCount*3) are given, every
// used vertex's normal is transformed by the weighted rotation/scale part
// (upper-left 3x3) of the same skin matrices and normalised, the standard
// linear-blend-skinning of normals.  The caller no longer has to recompute
// creased normals from the posed geometry every frame.  Bones must be
// ordered parent-first (true for the BCH skeletons we export).
template <bool WITH_NRM>
static void skinDeformImpl(const Skin* sk, const float* local, float* outPos,
                           float scale, const float* centre,
                           const u16* used, int usedCount,
                           const float* restNrm, float* outNrm) {
    const u32 nb = sk->boneCount;
    float world[SKIN_MAX_BONES][16];
    float skinM[SKIN_MAX_BONES][16];
    for (u32 i = 0; i < nb; ++i) {
        s32 par = sk->bones[i].parent;
        if (par >= 0 && (u32)par < i) mat4Mul(world[par], local + i * 16, world[i]);
        else memcpy(world[i], local + i * 16, 16 * sizeof(float));
        mat4Mul(world[i], sk->bones[i].invBind, skinM[i]);
    }
    const float* rp = sk->restPos;
    const int total = used ? usedCount : (int)sk->vertexCount;
    for (int ui = 0; ui < total; ++ui) {
        const u32 v = used ? (u32)used[ui] : (u32)ui;
        const float x = rp[v * 3 + 0], y = rp[v * 3 + 1], z = rp[v * 3 + 2];
        float ox = 0.0f, oy = 0.0f, oz = 0.0f;
        float nx0 = 0.0f, ny0 = 0.0f, nz0 = 0.0f;
        float snx = 0.0f, sny = 0.0f, snz = 0.0f;
        if (WITH_NRM) {
            nx0 = restNrm[v * 3 + 0];
            ny0 = restNrm[v * 3 + 1];
            nz0 = restNrm[v * 3 + 2];
        }
        const u32 cnt = sk->vInfl ? (u32)sk->vInfl[v] : (u32)SKIN_MAX_INFL;
        if (cnt > 0) {
            const u8* vb = sk->vBone + v * 4;
            const float* vw = sk->vWeight + v * 4;
            const float* m = skinM[vb[0]];
            const float w0 = vw[0];
            ox = w0 * (m[0] * x + m[1] * y + m[2] * z + m[3]);
            oy = w0 * (m[4] * x + m[5] * y + m[6] * z + m[7]);
            oz = w0 * (m[8] * x + m[9] * y + m[10] * z + m[11]);
            if (WITH_NRM) {
                snx = w0 * (m[0] * nx0 + m[1] * ny0 + m[2] * nz0);
                sny = w0 * (m[4] * nx0 + m[5] * ny0 + m[6] * nz0);
                snz = w0 * (m[8] * nx0 + m[9] * ny0 + m[10] * nz0);
            }
            for (u32 k = 1; k < cnt && k < SKIN_MAX_INFL; ++k) {
                const float w = vw[k];
                if (w <= 0.0f) continue;
                m = skinM[vb[k]];
                ox += w * (m[0] * x + m[1] * y + m[2] * z + m[3]);
                oy += w * (m[4] * x + m[5] * y + m[6] * z + m[7]);
                oz += w * (m[8] * x + m[9] * y + m[10] * z + m[11]);
                if (WITH_NRM) {
                    snx += w * (m[0] * nx0 + m[1] * ny0 + m[2] * nz0);
                    sny += w * (m[4] * nx0 + m[5] * ny0 + m[6] * nz0);
                    snz += w * (m[8] * nx0 + m[9] * ny0 + m[10] * nz0);
                }
            }
        }
        if (centre) {
            outPos[v * 3 + 0] = (ox - centre[0]) * scale;
            outPos[v * 3 + 1] = (oy - centre[1]) * scale;
            outPos[v * 3 + 2] = (oz - centre[2]) * scale;
        } else {
            outPos[v * 3 + 0] = ox;
            outPos[v * 3 + 1] = oy;
            outPos[v * 3 + 2] = oz;
        }
        if (WITH_NRM) {
            const float l2 = snx * snx + sny * sny + snz * snz;
            if (l2 > 1e-12f) {
                const float inv = 1.0f / sqrtf(l2);
                outNrm[v * 3 + 0] = snx * inv;
                outNrm[v * 3 + 1] = sny * inv;
                outNrm[v * 3 + 2] = snz * inv;
            } else {
                // Degenerate (e.g. a bone scaled to zero): keep the rest normal.
                outNrm[v * 3 + 0] = nx0;
                outNrm[v * 3 + 1] = ny0;
                outNrm[v * 3 + 2] = nz0;
            }
        }
    }
}

static void skinDeformEx(const Skin* sk, const float* local, float* outPos,
                         float scale, const float* centre,
                         const u16* used, int usedCount,
                         const float* restNrm = NULL, float* outNrm = NULL) {
    if (restNrm && outNrm)
        skinDeformImpl<true>(sk, local, outPos, scale, centre, used, usedCount, restNrm, outNrm);
    else
        skinDeformImpl<false>(sk, local, outPos, scale, centre, used, usedCount, NULL, NULL);
}

// Deforms every vertex in raw space (host tests / rest pose).
static inline void skinDeform(const Skin* sk, const float* local, float* outPos) {
    skinDeformEx(sk, local, outPos, 1.0f, NULL, NULL, 0);
}
