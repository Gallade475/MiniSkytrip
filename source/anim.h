// Skytrip character animation runtime for MiniSkytrip.
//
// Parses the converted animation JSON (skytrip/anim/<model>.json, produced by
// tools/skytrip_convert_anim.py) and evaluates its tracks: scalar
// step/linear/hermite curves for "transform" bones and per-frame vector/quat
// samples for "transformQuaternion" bones.  Pure data/logic: includes no 3DS
// headers, so it can be compiled and unit-tested on the host.
#pragma once
#include <cstdlib>
#include <cstring>
#include <cmath>

// ---------------------------------------------------------------------------
// Minimal JSON reader for the animation schema
// ---------------------------------------------------------------------------
// Cursor over an in-memory JSON text.  Every method first skips whitespace;
// nothing here allocates, and failures leave the cursor where it was (so the
// parser can just stop and report false).  The reader understands only the
// subset of JSON that the animation schema uses: objects, arrays, strings
// (with \n, \t and literal escapes), numbers, true/false and null.
struct Js {
    const char* p;    // cursor
    const char* end;  // one past the last byte of the buffer

    // Advances past JSON whitespace (space, tab, CR, LF).
    void skipWs() {
        while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
    }
    // Consumes the next non-whitespace character if it is `c`.
    bool eat(char c) { skipWs(); if (p < end && *p == c) { ++p; return true; } return false; }
    // True when the next non-whitespace character is `c` (does not consume it).
    bool peek(char c) { skipWs(); return p < end && *p == c; }
    // Parses a double-quoted string into out[0..cap) (truncated if longer, and
    // NUL-terminated); out == NULL just skips it.  Returns false when the next
    // character is not a quote.
    bool str(char* out, int cap) {
        skipWs();
        if (p >= end || *p != '"') return false;
        ++p;
        int n = 0;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c == '\\' && p < end) {
                char e = *p++;
                c = (e == 'n') ? '\n' : (e == 't') ? '\t' : e;
            }
            if (out && n + 1 < cap) out[n++] = c;
        }
        if (p < end && *p == '"') ++p;
        if (out && cap > 0) out[n < cap ? n : cap - 1] = '\0';
        return true;
    }
    // Parses a JSON number with strtod and stores it as a float (out may be
    // NULL).  The buffer is expected to be NUL-terminated at `end` or beyond,
    // which loadAsset guarantees; returns false if no number starts here.
    bool num(float* out) {
        skipWs();
        if (p >= end) return false;
        char* e = NULL;
        double v = strtod(p, &e);
        if (e == p) return false;
        p = e;
        if (out) *out = (float)v;
        return true;
    }
    // Matches the literal word `w` at the cursor and consumes it on success;
    // on a mismatch the cursor stays at the first non-whitespace character.
    bool word(const char* w) {
        skipWs();
        size_t n = strlen(w);
        if (p + n > end || memcmp(p, w, n) != 0) return false;
        p += n;
        return true;
    }
    // Parses the literals true / false into *out (optional).
    bool boolean(bool* out) {
        skipWs();
        if (word("true")) { if (out) *out = true; return true; }
        if (word("false")) { if (out) *out = false; return true; }
        return false;
    }
    // Skips any JSON value (string, object, array, or a bare number / true /
    // false / null token); used for fields the animation runtime does not need.
    bool skipValue() {
        skipWs();
        if (p >= end) return false;
        char c = *p;
        if (c == '"') return str(NULL, 0);
        if (c == '{') {
            ++p;
            if (eat('}')) return true;
            for (;;) {
                if (!str(NULL, 0) || !eat(':') || !skipValue()) return false;
                if (eat(',')) continue;
                return eat('}');
            }
        }
        if (c == '[') {
            ++p;
            if (eat(']')) return true;
            for (;;) {
                if (!skipValue()) return false;
                if (eat(',')) continue;
                return eat(']');
            }
        }
        // number / true / false / null
        const char* s = p;
        while (p < end && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' &&
               *p != '\r' && *p != '\t') ++p;
        return p != s;
    }
};

// Growable float scratch used while parsing key/sample arrays (key triples are
// collected here first and compacted into the track's own array afterwards).
struct FloatVec {
    float* v;
    int n, cap;
    // Starts out empty (no allocation yet).
    void init() { v = NULL; n = cap = 0; }
    // Appends one float, doubling the buffer when it is full.
    bool push(float x) {
        if (n == cap) {
            int nc = cap ? cap * 2 : 64;
            float* nv = (float*)realloc(v, (size_t)nc * sizeof(float));
            if (!nv) return false;
            v = nv; cap = nc;
        }
        v[n++] = x;
        return true;
    }
    // Resets the count to zero but keeps the allocation for the next array.
    void clear() { n = 0; }
    // Frees the buffer and resets the vector to the init() state.
    void release() { free(v); v = NULL; n = cap = 0; }
};

// ---------------------------------------------------------------------------
// Animation data
// ---------------------------------------------------------------------------
enum { ANIM_KIND_ABSENT = 0, ANIM_KIND_SCALAR_CONST, ANIM_KIND_SCALAR_KEYS,
       ANIM_KIND_VEC_CONST, ANIM_KIND_VEC_SAMPLES };
enum { ANIM_STEP = 0, ANIM_LINEAR = 1, ANIM_HERMITE = 2 };

struct AnimTrack {
    u8 kind;      // ANIM_KIND_*
    u8 interp;    // ANIM_STEP / ANIM_LINEAR / ANIM_HERMITE
    u8 dim;       // scalar = 1, vector channels = 3 or 4
    u8 pad;
    int count;    // key or sample count
    float c[4];   // constant value
    float* data;  // keys: count * (interp==HERMITE ? 3 : 2) floats [frame,value(,slope)]
                  // samples: count * dim floats, one vector per frame from frame 0
};

struct AnimBone {
    char name[24];
    u8 primitive;      // 4 = transform (euler), 7 = transformQuaternion
    u8 pad[3];
    AnimTrack ch[9];   // prim 4: ch[0..2] scale xyz, [3..5] euler xyz, [6..8] translate xyz
                       // prim 7: ch[0] scale vec3, ch[1] rotation quat xyzw, ch[2] translate vec3
};

struct AnimClip {
    char name[48];
    bool loop;
    float frameSize;
    int boneCount;
    AnimBone* bones;
};

struct AnimSet {
    AnimClip* clips;
    int clipCount;
    bool ok;
};

// Frees one track's key/sample array.  Leaves kind and count alone, so it is
// meant for teardown (animSetFree) rather than for reusing a track.
static void animTrackFree(AnimTrack* t) {
    if (t->data) { free(t->data); t->data = NULL; }
}

// Frees every track, every clip's bone array and the clip array itself, then
// resets the set to empty (ok = false).  Safe to call twice or on a set that
// failed to parse.
static void animSetFree(AnimSet* s) {
    for (int i = 0; i < s->clipCount; ++i) {
        AnimClip& c = s->clips[i];
        for (int b = 0; b < c.boneCount; ++b)
            for (int k = 0; k < 9; ++k) animTrackFree(&c.bones[b].ch[k]);
        free(c.bones);
    }
    free(s->clips);
    s->clips = NULL;
    s->clipCount = 0;
    s->ok = false;
}

// Parses one scalar "transform" channel: null (absent, keep the rest-pose
// value), {"constant": v}, or {"interp": "step"|"linear"|"hermite", "keys":
// [[frame, value(, slope)] ...]}.  Keys are read as [frame, value, slope]
// triples (the slope defaults to 0 when omitted) and compacted to stride
// floats per key: 2 for step/linear, 3 for hermite.  Unknown fields are
// skipped.  On success t->kind is ABSENT, SCALAR_CONST or SCALAR_KEYS.
static bool animParseScalarTrack(Js& js, AnimTrack* t) {
    memset(t, 0, sizeof(*t));
    t->kind = ANIM_KIND_ABSENT;
    t->dim = 1;
    if (js.word("null")) return true;
    if (!js.eat('{')) return false;
    bool first = true;
    bool ok = true;
    FloatVec keys; keys.init();
    while (ok && !js.eat('}')) {
        if (!first && !js.eat(',')) { ok = false; break; }
        first = false;
        char key[24];
        if (!js.str(key, sizeof(key)) || !js.eat(':')) { ok = false; break; }
        if (strcmp(key, "constant") == 0) {
            if (!js.num(&t->c[0])) { ok = false; break; }
            t->kind = ANIM_KIND_SCALAR_CONST;
        } else if (strcmp(key, "interp") == 0) {
            char s[16];
            if (!js.str(s, sizeof(s))) { ok = false; break; }
            t->interp = (strcmp(s, "hermite") == 0) ? ANIM_HERMITE
                      : (strcmp(s, "linear") == 0) ? ANIM_LINEAR : ANIM_STEP;
        } else if (strcmp(key, "keys") == 0) {
            if (!js.eat('[')) { ok = false; break; }
            keys.clear();
            bool kfirst = true;
            while (!js.eat(']')) {
                if (!kfirst && !js.eat(',')) { ok = false; break; }
                kfirst = false;
                if (!js.eat('[')) { ok = false; break; }
                float f = 0, v = 0, s = 0;
                if (!js.num(&f) || !js.eat(',') || !js.num(&v)) { ok = false; break; }
                if (js.eat(',') && !js.num(&s)) { ok = false; break; }
                if (!js.eat(']')) { ok = false; break; }
                if (!keys.push(f) || !keys.push(v) || !keys.push(s)) { ok = false; break; }
            }
            t->kind = ANIM_KIND_SCALAR_KEYS;
        } else {
            if (!js.skipValue()) { ok = false; break; }
        }
    }
    if (ok && t->kind == ANIM_KIND_SCALAR_KEYS) {
        int stride = (t->interp == ANIM_HERMITE) ? 3 : 2;
        // keys were pushed as triples; compact to stride floats per key
        int nkeys = keys.n / 3;
        t->count = nkeys;
        t->data = (float*)malloc((size_t)(nkeys * stride > 0 ? nkeys * stride : 1) * sizeof(float));
        if (!t->data) ok = false;
        else {
            for (int i = 0; i < nkeys; ++i) {
                t->data[i * stride + 0] = keys.v[i * 3 + 0];
                t->data[i * stride + 1] = keys.v[i * 3 + 1];
                if (stride == 3) t->data[i * stride + 2] = keys.v[i * 3 + 2];
            }
        }
    }
    keys.release();
    return ok;
}

// Parses one vector "transformQuaternion" channel with `dim` components (3
// for scale and translation, 4 for the xyzw rotation quaternion): null
// (absent, keep the rest-pose value), {"constant": [v...]} or {"samples":
// [[v...] ...]} holding one vector per frame from frame 0.  Samples are
// stored tightly as count * dim floats.  Unknown fields are skipped.  On
// success t->kind is ABSENT, VEC_CONST or VEC_SAMPLES.
static bool animParseVecTrack(Js& js, AnimTrack* t, int dim) {
    memset(t, 0, sizeof(*t));
    t->kind = ANIM_KIND_ABSENT;
    t->dim = (u8)dim;
    if (js.word("null")) return true;
    if (!js.eat('{')) return false;
    bool first = true;
    bool ok = true;
    FloatVec vec; vec.init();
    while (ok && !js.eat('}')) {
        if (!first && !js.eat(',')) { ok = false; break; }
        first = false;
        char key[24];
        if (!js.str(key, sizeof(key)) || !js.eat(':')) { ok = false; break; }
        if (strcmp(key, "constant") == 0) {
            if (!js.eat('[')) { ok = false; break; }
            for (int i = 0; i < dim; ++i) {
                if (i && !js.eat(',')) { ok = false; break; }
                if (!js.num(&t->c[i])) { ok = false; break; }
            }
            if (ok && !js.eat(']')) ok = false;
            t->kind = ANIM_KIND_VEC_CONST;
        } else if (strcmp(key, "samples") == 0) {
            if (!js.eat('[')) { ok = false; break; }
            vec.clear();
            bool sfirst = true;
            while (!js.eat(']')) {
                if (!sfirst && !js.eat(',')) { ok = false; break; }
                sfirst = false;
                if (!js.eat('[')) { ok = false; break; }
                for (int i = 0; i < dim; ++i) {
                    float x = 0;
                    if (i && !js.eat(',')) { ok = false; break; }
                    if (!js.num(&x) || !vec.push(x)) { ok = false; break; }
                }
                if (ok && !js.eat(']')) { ok = false; break; }
            }
            t->kind = ANIM_KIND_VEC_SAMPLES;
        } else {
            if (!js.skipValue()) { ok = false; break; }
        }
    }
    if (ok && t->kind == ANIM_KIND_VEC_SAMPLES) {
        t->count = vec.n / dim;
        t->data = (float*)malloc((size_t)(vec.n > 0 ? vec.n : 1) * sizeof(float));
        if (!t->data) ok = false;
        else if (vec.n > 0) memcpy(t->data, vec.v, (size_t)vec.n * sizeof(float));
    }
    vec.release();
    return ok;
}

// Parses one bone record: {"name", "primitive", and its channels}.  With
// primitive "transform" (4) the channels are scalar "scale" / "rotation" /
// "translation" xyz triples going to ch[0..8]; with "transformQuaternion" (7)
// they are vector tracks going to ch[0] (scale vec3), ch[1] (rotation quat
// xyzw) and ch[2] (translation vec3).  A bone needs a name and one of those
// two primitives; other keys are skipped.  Returns false on malformed input.
static bool animParseBone(Js& js, AnimBone* b) {
    memset(b, 0, sizeof(*b));
    if (!js.eat('{')) return false;
    bool first = true, ok = true;
    bool quat = false;
    bool gotPrim = false;
    while (ok && !js.eat('}')) {
        if (!first && !js.eat(',')) { ok = false; break; }
        first = false;
        char key[24];
        if (!js.str(key, sizeof(key)) || !js.eat(':')) { ok = false; break; }
        if (strcmp(key, "name") == 0) {
            if (!js.str(b->name, sizeof(b->name))) ok = false;
        } else if (strcmp(key, "primitive") == 0) {
            char s[32];
            if (!js.str(s, sizeof(s))) ok = false;
            else if (strcmp(s, "transform") == 0) { b->primitive = 4; gotPrim = true; }
            else if (strcmp(s, "transformQuaternion") == 0) { b->primitive = 7; gotPrim = true; quat = true; }
            else ok = false;
        } else if (!quat && (strcmp(key, "scale") == 0 || strcmp(key, "rotation") == 0 ||
                             strcmp(key, "translation") == 0)) {
            int base = (key[0] == 's') ? 0 : (key[0] == 'r') ? 3 : 6;
            if (!js.eat('[')) { ok = false; break; }
            for (int i = 0; i < 3 && ok; ++i) {
                if (i && !js.eat(',')) { ok = false; break; }
                if (!animParseScalarTrack(js, &b->ch[base + i])) ok = false;
            }
            if (ok && !js.eat(']')) ok = false;
        } else if (quat && (strcmp(key, "scale") == 0 || strcmp(key, "rotationQuaternion") == 0 ||
                            strcmp(key, "translation") == 0)) {
            int ch = (key[0] == 's') ? 0 : (key[0] == 'r') ? 1 : 2;
            int dim = (ch == 1) ? 4 : 3;
            if (!animParseVecTrack(js, &b->ch[ch], dim)) ok = false;
        } else {
            if (!js.skipValue()) ok = false;
        }
    }
    return ok && gotPrim && b->name[0] != '\0';
}

// Parses one clip record: {"name", "loop", "frameSize", "bones": [...]}.  The
// bone array grows by doubling as bones are read, and whatever was parsed is
// stored in c->bones / c->boneCount even when a later bone fails.  Unknown
// keys are skipped.  Returns false on malformed input.
static bool animParseClip(Js& js, AnimClip* c) {
    memset(c, 0, sizeof(*c));
    if (!js.eat('{')) return false;
    bool first = true, ok = true;
    int boneCap = 0, boneN = 0;
    AnimBone* bones = NULL;
    while (ok && !js.eat('}')) {
        if (!first && !js.eat(',')) { ok = false; break; }
        first = false;
        char key[24];
        if (!js.str(key, sizeof(key)) || !js.eat(':')) { ok = false; break; }
        if (strcmp(key, "name") == 0) {
            if (!js.str(c->name, sizeof(c->name))) ok = false;
        } else if (strcmp(key, "loop") == 0) {
            if (!js.boolean(&c->loop)) ok = false;
        } else if (strcmp(key, "frameSize") == 0) {
            if (!js.num(&c->frameSize)) ok = false;
        } else if (strcmp(key, "bones") == 0) {
            if (!js.eat('[')) { ok = false; break; }
            bool bfirst = true;
            while (ok && !js.eat(']')) {
                if (!bfirst && !js.eat(',')) { ok = false; break; }
                bfirst = false;
                if (boneN == boneCap) {
                    int nc = boneCap ? boneCap * 2 : 16;
                    AnimBone* nb = (AnimBone*)realloc(bones, (size_t)nc * sizeof(AnimBone));
                    if (!nb) { ok = false; break; }
                    bones = nb; boneCap = nc;
                }
                if (!animParseBone(js, &bones[boneN])) { ok = false; break; }
                ++boneN;
            }
        } else {
            if (!js.skipValue()) ok = false;
        }
    }
    c->bones = bones;
    c->boneCount = boneN;
    return ok;
}

// Parses a whole animation JSON buffer.  Fills *out (call animSetFree later).
static bool animParseSet(const char* text, int len, AnimSet* out) {
    memset(out, 0, sizeof(*out));
    Js js;
    js.p = text;
    js.end = text + len;
    if (!js.eat('{')) return false;
    bool first = true, ok = true;
    int clipCap = 0, clipN = 0;
    AnimClip* clips = NULL;
    while (ok && !js.eat('}')) {
        if (!first && !js.eat(',')) { ok = false; break; }
        first = false;
        char key[24];
        if (!js.str(key, sizeof(key)) || !js.eat(':')) { ok = false; break; }
        if (strcmp(key, "clips") == 0) {
            if (!js.eat('[')) { ok = false; break; }
            bool cfirst = true;
            while (ok && !js.eat(']')) {
                if (!cfirst && !js.eat(',')) { ok = false; break; }
                cfirst = false;
                if (clipN == clipCap) {
                    int nc = clipCap ? clipCap * 2 : 8;
                    AnimClip* ncl = (AnimClip*)realloc(clips, (size_t)nc * sizeof(AnimClip));
                    if (!ncl) { ok = false; break; }
                    clips = ncl; clipCap = nc;
                }
                if (!animParseClip(js, &clips[clipN])) { ok = false; break; }
                ++clipN;
            }
        } else {
            if (!js.skipValue()) ok = false;
        }
    }
    out->clips = clips;
    out->clipCount = clipN;
    out->ok = ok && clipN > 0;
    if (!out->ok) animSetFree(out);
    return out->ok;
}

// ---------------------------------------------------------------------------
// Track evaluation
// ---------------------------------------------------------------------------

// Scalar track value at `frame`; `def` is used for absent channels.
static float animEvalScalar(const AnimTrack* t, float frame, float def) {
    if (t->kind == ANIM_KIND_ABSENT) return def;
    if (t->kind == ANIM_KIND_SCALAR_CONST) return t->c[0];
    if (t->kind != ANIM_KIND_SCALAR_KEYS || t->count <= 0 || !t->data) return def;
    int stride = (t->interp == ANIM_HERMITE) ? 3 : 2;
    const float* k = t->data;
    int n = t->count;
    if (frame <= k[0]) return k[1];
    if (frame >= k[(n - 1) * stride]) return k[(n - 1) * stride + 1];
    int lo = 0, hi = n - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) >> 1;
        if (k[mid * stride] <= frame) lo = mid; else hi = mid;
    }
    const float* a = k + lo * stride;
    const float* b = k + hi * stride;
    float f0 = a[0], v0 = a[1], f1 = b[0], v1 = b[1];
    float span = f1 - f0;
    if (span <= 1e-6f) return v1;
    float u = (frame - f0) / span;
    if (t->interp == ANIM_STEP) return v0;
    if (t->interp == ANIM_LINEAR) return v0 + (v1 - v0) * u;
    // Cubic Hermite with the stored tangents (per frame).
    float m0 = a[2] * span, m1 = b[2] * span;
    float u2 = u * u, u3 = u2 * u;
    float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
    float h10 = u3 - 2.0f * u2 + u;
    float h01 = -2.0f * u3 + 3.0f * u2;
    float h11 = u3 - u2;
    return h00 * v0 + h10 * m0 + h01 * v1 + h11 * m1;
}

// Vector channel (constant vec or per-frame samples); fills `out[dim]`.
// `def` is used for absent channels.  Returns true when the channel is present.
static bool animEvalVec(const AnimTrack* t, float frame, const float* def, int dim, float* out) {
    for (int i = 0; i < dim; ++i) out[i] = def[i];
    if (t->kind == ANIM_KIND_ABSENT) return false;
    if (t->kind == ANIM_KIND_VEC_CONST) {
        for (int i = 0; i < dim; ++i) out[i] = t->c[i];
        return true;
    }
    if (t->kind != ANIM_KIND_VEC_SAMPLES || t->count <= 0 || !t->data) return false;
    int n = t->count;
    float f = frame;
    if (f < 0.0f) f = 0.0f;
    if (f > (float)(n - 1)) f = (float)(n - 1);
    int i0 = (int)f;
    int i1 = (i0 + 1 < n) ? i0 + 1 : i0;
    float u = f - (float)i0;
    const float* a = t->data + (size_t)i0 * dim;
    const float* b = t->data + (size_t)i1 * dim;
    for (int i = 0; i < dim; ++i) out[i] = a[i] + (b[i] - a[i]) * u;
    return true;
}

// Finds the clip whose name ends with `suffix`; falls back to the first clip
// ending with "wait01", then one ending with "wait02", then to clip 0.
// Returns -1 when the set is empty.
static int animFindClip(const AnimSet* s, const char* suffix) {
    if (!s || !s->ok || s->clipCount <= 0) return -1;
    if (suffix && suffix[0]) {
        for (int i = 0; i < s->clipCount; ++i) {
            size_t a = strlen(s->clips[i].name), b = strlen(suffix);
            if (a >= b && strcmp(s->clips[i].name + a - b, suffix) == 0) return i;
        }
    }
    for (int w = 0; w < 2; ++w) {
        const char* fb = w == 0 ? "wait01" : "wait02";
        size_t b = strlen(fb);
        for (int i = 0; i < s->clipCount; ++i) {
            size_t a = strlen(s->clips[i].name);
            if (a >= b && strcmp(s->clips[i].name + a - b, fb) == 0) return i;
        }
    }
    return 0;
}

// Finds a bone of `c` by exact name; returns NULL when the clip has no bone
// with that name (the caller then keeps the bone's rest pose).
static const AnimBone* animFindBone(const AnimClip* c, const char* name) {
    for (int i = 0; i < c->boneCount; ++i)
        if (strcmp(c->bones[i].name, name) == 0) return &c->bones[i];
    return NULL;
}
