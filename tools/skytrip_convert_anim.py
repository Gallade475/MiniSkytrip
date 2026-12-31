#!/usr/bin/env python3
"""Convert Skytrip TM packages' skeletal animations (BCH) to JSON.

Reads the ``.bin`` packages from ``skytrip/`` (magic ``TM``, table of
0x80-aligned section offsets, each section a BCH or CGFX file), finds every
embedded BCH that carries a skeletal animation, and writes one JSON file per
package.  CGFX camera animations and the main model BCH are skipped.

Format reference: SPICA H3D BCH (backward version 0x21) skeletal animation
records with mesh "transform" (primitive 4) and "transformQuaternion"
(primitive 7) segments.  Curve/group decoding follows the public
n3ds_importer (GPL-3.0) descriptions; relocation follows nitrogen (MIT).
Standard library only.

Output schema (per package ``<name>.json``)::

    {
      "format": "soaring-skytrip-anim", "version": 1,
      "package": "00000000", "source": "00000000.bin",
      "clips": [
        {"name": "...", "sourceIndex": 0, "loop": true, "frameSize": 30.0,
         "bones": [
           {"name": "Origin", "primitive": "transform",
            "scale": [T, T, T], "rotation": [T, T, T], "translation": [T, T, T]}
           | {"name": "Origin", "primitive": "transformQuaternion",
              "scale": C3, "rotationQuaternion": C4, "translation": C3}
         ]}
      ]
    }

Track encodings for primitive "transform":
  null             channel absent: keep the bone's rest-pose value
  {"constant": v}  value is the same on every frame
  {"interp": "step" | "linear" | "hermite", "keys": [[frame, value] ...]}
                   "hermite" keys are [frame, value, slope]

For primitive "transformQuaternion":
  {"constant": [v...]}            frame-independent vector
  {"samples": [[v...] ...]}       one vector per frame, frame 0 first

Frames are in animation frames (0 .. frameSize); values are in BCH model
units (same scale as models/<model>.obj).  Euler rotations are radians XYZ,
quaternions are xyzw.  Slopes are the quantized tangents as stored (the
reference readers do not rescale them by valueScale).
"""
import argparse
import json
import os
import struct
import sys

# Byte size of one stored key for each key quantization (the "quant" field in
# a curve header); the variants differ in how frame/value/slope are packed.
KEY_SIZE = {0: 16, 1: 8, 2: 6, 3: 12, 4: 6, 5: 4, 6: 8, 7: 4}
# Curve headers differ by BCH backward version: files older than 0x20 reach
# the header through a pointer stored at +0x0C of the curve record, while
# 0x20 and newer store the header fields inline at the record itself.
MODERN_VERSION = 0x20
# Sanity cap on key/sample counts read from the file (guards against corrupt
# headers turning into huge loops or allocations).
MAX_KEYS = 0x4000
# Curve interpolation enum as stored in the file -> name in the JSON schema.
INTERP_NAMES = {0: "step", 1: "linear", 2: "hermite"}
# Index into the BCH "contents" table that holds the H3DSkeletalAnimation
# array (each entry is {values pointer, count}).
SKELETAL_DICT = 8


# --------------------------------------------------------------------------
# TM package
# --------------------------------------------------------------------------

def split_package(data):
    """Split a TM package into [(index, bytes)] using its offset table."""
    if data[:2] != b"TM":
        raise ValueError("not a TM package")
    # File start: "TM" + 6 bytes of flags/size, then a table of little-endian
    # u32 absolute offsets, each >= 0x80 and strictly increasing, ending with
    # (or followed by) the file size.  The first entry that breaks those rules
    # ends the table.  Every consecutive offset pair is one embedded file.
    offset = 8
    offs = []
    while offset + 4 <= len(data):
        value = struct.unpack_from("<I", data, offset)[0]
        if value == 0 or value < 0x80 or value > len(data):
            break
        if offs and value <= offs[-1]:
            break
        offs.append(value)
        offset += 4
    # Make sure the last section runs to the end of the package even when the
    # table omitted the final end offset.
    if not offs or offs[-1] != len(data):
        offs.append(len(data))
    return [(i, data[offs[i]:offs[i + 1]]) for i in range(len(offs) - 1)]


# --------------------------------------------------------------------------
# BCH header + relocation (nitrogen, MIT)
# --------------------------------------------------------------------------

def read_header(data):
    """Parse the BCH file header -> dict of section base offsets.

    Layout (relative to file start): "BCH\0", u8 backward version, 3 pad
    bytes; then the four section offsets (contents, strings, commands,
    rawdata) at 0x08; for backward >= 0x21 an extra "rawext" offset at 0x18;
    then the relocation table offset and the four table lengths
    (clen, slen, cmdlen, rlen); for 0x21+ extlen; finally reloc_len, the byte
    length of the relocation table that relocate() walks.
    """
    if data[:4] != b"BCH\x00":
        raise ValueError("not a BCH file")
    backward = data[4]
    has_ext = backward >= 0x21
    contents, strings, commands, rawdata = struct.unpack_from("<4i", data, 0x08)
    pos = 0x18
    rawext = struct.unpack_from("<i", data, pos)[0] if has_ext else 0
    pos += 4 if has_ext else 0
    reloc = struct.unpack_from("<i", data, pos)[0]
    pos += 4
    clen, slen, cmdlen, rlen = struct.unpack_from("<4i", data, pos)
    pos += 16
    extlen = struct.unpack_from("<i", data, pos)[0] if has_ext else 0
    pos += 4 if has_ext else 0
    relloc_len = struct.unpack_from("<i", data, pos)[0]
    return {
        "backward": backward, "contents": contents, "strings": strings,
        "commands": commands, "rawdata": rawdata, "rawext": rawext,
        "reloc": reloc, "reloc_len": relloc_len,
    }


def _section_base(section, h):
    """File offset of a BCH section index (0..13) from the parsed header.

    Sections 0-2 are the contents, strings and commands tables; 3 and 4-6
    share the commands/rawdata bases; 7 and 12 are the "extended" raw-data
    sections, flagged by bit 31 in the pointer so later decoding knows they
    live outside the main rawdata region; 9-11 and 13 use rawext.
    """
    if section == 0:
        return h["contents"]
    if section == 1:
        return h["strings"]
    if section in (2, 3):
        return h["commands"]
    if section in (4, 5, 6, 8):
        return h["rawdata"]
    if section == 7:
        return h["rawdata"] | (1 << 31)
    if section in (9, 10, 11, 13):
        return h["rawext"]
    if section == 12:
        return h["rawext"] | (1 << 31)
    return 0


def relocate(buf, h):
    """Apply the BCH relocation table to `buf` (a bytearray) in place.

    Each 4-byte entry packs a source section (bits 29-31), a target section
    (bits 25-28) and a pointer (bits 0-24).  The pointer is shifted left by
    2 for every target section except 1 (strings), and the target section's
    base offset is added to the u32 at the source address.  Section numbers
    are adjusted for very old (target += 1 below section 3) and intermediate
    (target -= 1 at 6 and above) backward versions.  Bit 31 of the patched
    address (the "extended" flag of _section_base) is masked off when
    addressing.
    """
    bc = h["backward"]
    for off in range(0, h["reloc_len"], 4):
        value = struct.unpack_from("<I", buf, h["reloc"] + off)[0]
        ptr = value & 0x1FFFFFF
        target = (value >> 25) & 0xF
        source = (value >> 29) & 0x7
        if 7 < bc < 0x21 and target >= 6:
            target -= 1
        if bc < 7 and target >= 3:
            target += 1
        if target != 1:
            ptr <<= 2
        patch_at = (_section_base(source, h) + ptr) & 0x7FFFFFFF
        addend = _section_base(target, h)
        cur = struct.unpack_from("<I", buf, patch_at)[0]
        struct.pack_into("<I", buf, patch_at, (cur + addend) & 0xFFFFFFFF)


def _u32(d, o):
    """Little-endian u32 at offset o."""
    return struct.unpack_from("<I", d, o)[0]


def _f32(d, o):
    """Little-endian float at offset o."""
    return struct.unpack_from("<f", d, o)[0]


def _cstr(d, o):
    """NUL-terminated ASCII string at offset o ("" for a null/out-of-range
    offset); undecodable bytes become replacement characters."""
    if o <= 0 or o >= len(d):
        return ""
    end = d.find(b"\x00", o)
    return d[o:end if end >= 0 else len(d)].decode("ascii", "replace")


# --------------------------------------------------------------------------
# Animation curves
# --------------------------------------------------------------------------

def _signed(value, bits):
    """Interpret the low `bits` bits of `value` as a two's-complement signed
    integer (used for the 12-bit packed slopes of the hermite32/48 keys)."""
    sign = 1 << (bits - 1)
    return (value & (sign - 1)) - (value & sign)


def _u24(d, at):
    """Little-endian 24-bit unsigned integer at offset `at`."""
    return d[at] | (d[at + 1] << 8) | (d[at + 2] << 16)


def read_key(d, at, quant):
    """Read one quantized key -> (frame, value, in_slope, out_slope).

    The eight `quant` layouts (see KEY_SIZE for their byte sizes) are the
    BCH quantized curve key formats: 0-2 are separate in/out tangents
    (hermite128/64/48), 3-5 a single unified tangent (unifiedHermite96/48/32),
    and 6-7 are plain step/linear pairs (stepLinear64/32) with zero slopes.
    Packed formats unpack frame, value and slopes from bitfields and rescale
    the slopes to slope units; the caller applies value/frame scale/offset.
    """
    if quant == 0:      # hermite128
        return struct.unpack_from("<4f", d, at)
    if quant == 1:      # hermite64
        packed, in_s, out_s = struct.unpack_from("<Ihh", d, at)
        return packed & 0xFFF, (packed >> 12) & 0xFFFFF, in_s / 256.0, out_s / 256.0
    if quant == 2:      # hermite48
        frame = d[at]
        value = struct.unpack_from("<H", d, at + 1)[0]
        slopes = _u24(d, at + 3)
        return (frame, value, _signed(slopes, 12) / 32.0,
                _signed(slopes >> 12, 12) / 32.0)
    if quant == 3:      # unifiedHermite96
        frame, value, slope = struct.unpack_from("<3f", d, at)
        return frame, value, slope, slope
    if quant == 4:      # unifiedHermite48
        frame, value, slope = struct.unpack_from("<HHh", d, at)
        return frame / 32.0, value, slope / 256.0, slope / 256.0
    if quant == 5:      # unifiedHermite32
        frame = d[at]
        packed = _u24(d, at + 1)
        slope = _signed(packed >> 12, 12) / 32.0
        return frame, packed & 0xFFF, slope, slope
    if quant == 6:      # stepLinear64
        frame, value = struct.unpack_from("<2f", d, at)
        return frame, value, 0.0, 0.0
    if quant == 7:      # stepLinear32
        packed = _u32(d, at)
        return packed & 0xFFF, (packed >> 12) & 0xFFFFF, 0.0, 0.0
    raise ValueError("unknown key quantization %d" % quant)


def read_group(d, at, version):
    """Read a curve group -> track dict {"interp": str, "keys": [[f, v(, slope)]]}.

    `at` is the group record.  Older BCH files (backward < 0x20) store a
    pointer at group+0x0C to the real curve header (interp u8, quant u8,
    count u16, valueScale/valueOffset/frameScale f32 x3, keys pointer u32);
    newer ones keep those fields inline starting at the group itself.  Each
    key's frame is multiplied by frameScale and its value by valueScale then
    shifted by valueOffset; hermite keys keep the average of the in and out
    slopes as their single JSON slope.  Raises ValueError on a truncated
    header, an unknown quantization, an implausible key count or keys that
    would read past the end of the buffer.
    """
    if version < MODERN_VERSION:
        inner = _u32(d, at + 0x0C)
        if inner + 0x20 > len(d):
            raise ValueError("curve header out of range")
        interp, quant = d[inner + 0x08], d[inner + 0x09]
        count = struct.unpack_from("<H", d, inner + 0x0A)[0]
        value_scale, value_offset, frame_scale = struct.unpack_from("<3f", d, inner + 0x10)
        keys_at = _u32(d, inner + 0x1C)
    else:
        if at + 0x24 > len(d):
            raise ValueError("curve header out of range")
        interp, quant = d[at + 0x0C], d[at + 0x0D]
        count = struct.unpack_from("<H", d, at + 0x0E)[0]
        value_scale, value_offset, frame_scale = struct.unpack_from("<3f", d, at + 0x10)
        keys_at = _u32(d, at + 0x20)
    if quant not in KEY_SIZE:
        raise ValueError("unknown key quantization %d" % quant)
    if count > MAX_KEYS:
        raise ValueError("implausible key count %d" % count)
    size = KEY_SIZE[quant]
    if keys_at + count * size > len(d):
        raise ValueError("keys run past end of file")
    name = INTERP_NAMES.get(interp, str(interp))
    keys = []
    for index in range(count):
        frame, value, in_s, out_s = read_key(d, keys_at + index * size, quant)
        frame = round(frame * frame_scale, 2)
        value = round(value * value_scale + value_offset, 4)
        if name == "hermite":
            keys.append([frame, value, round((in_s + out_s) * 0.5, 3)])
        else:
            keys.append([frame, value])
    return {"interp": name, "keys": keys}


def read_samples(d, at, width, is_constant):
    """Primitive-7 channel: constant pointer to a vector, or {ptr, count} samples.

    `at` is the channel's pointer field (0 = channel absent -> None).
    `width` is the number of floats per vector (3 for scale/translation, 4
    for the rotation quaternion).  With is_constant the pointer itself aims at
    one vector; otherwise `at` points to a descriptor whose u32s at +0x0C and
    +0x10 are the array address and the sample count.  Returns a list of
    rounded float lists, or None when the pointer/count is out of range (so
    a corrupt record drops the channel instead of reading past the buffer).
    """
    if not at:
        return None
    if is_constant:
        addr, count = at, 1
    else:
        if at + 0x14 > len(d):
            return None
        addr, count = struct.unpack_from("<II", d, at + 0x0C)
        if count > MAX_KEYS:
            return None
    size = width * 4
    if not addr or addr + count * size > len(d):
        return None
    return [[round(x, 5) for x in struct.unpack_from("<%df" % width, d, addr + i * size)]
            for i in range(count)]


# --------------------------------------------------------------------------
# Skeletal animation records
# --------------------------------------------------------------------------

def read_animation(b, at, version):
    """Decode one H3DSkeletalAnimation record at `at` -> clip dict.

    Header: name pointer, u32 flags (bit 0 = loop), f32 frameSize, bone-table
    pointer, bone count.  Each bone-table entry points to a bone record:
    name pointer, u16 target, u16 primitive, then the primitive payload.
    Records with a non-zero target (not targeting the model root) are skipped.
    """
    clip = {
        "name": _cstr(b, _u32(b, at)),
        "loop": bool(_u32(b, at + 4) & 1),
        "frameSize": _f32(b, at + 8),
        "bones": [],
    }
    bone_table = _u32(b, at + 12)
    bone_count = _u32(b, at + 16)
    for index in range(bone_count):
        bp = _u32(b, bone_table + index * 4)
        name = _cstr(b, _u32(b, bp))
        target = struct.unpack_from("<H", b, bp + 4)[0]
        primitive = struct.unpack_from("<H", b, bp + 6)[0]
        if target != 0:
            continue
        content = bp + 8
        if primitive == 4:
            # Primitive 4 ("transform"): 9 scalar channels in the order
            # scale xyz (slots 0-2), rotation xyz (3-5), translation xyz (6-8).
            # `flags` is a pair of bit masks walked in parallel: the
            # constant mask (from bit 6) says the slot holds one inline float
            # constant instead of a pointer, the absent mask (from bit 16)
            # says the channel is absent.  The constant mask reserves a slot
            # for a rotation W component: after the scale and rotation bits
            # it skips bit 11, because scalar Euler rotation has no W.
            flags = _u32(b, content)
            const_mask, absent_mask = 1 << 6, 1 << 16
            tracks = []
            for slot in range(9):
                track = None
                if not flags & absent_mask:
                    word_at = content + 4 + slot * 4
                    if flags & const_mask:
                        track = {"constant": round(_f32(b, word_at), 5)}
                    else:
                        group = _u32(b, word_at)
                        if group:
                            track = read_group(b, group, version)
                tracks.append(track)
                const_mask <<= 1
                absent_mask <<= 1
                if const_mask == (1 << 12):  # rotation W has no scalar track
                    const_mask <<= 1
            clip["bones"].append({
                "name": name, "primitive": "transform",
                "scale": tracks[0:3], "rotation": tracks[3:6],
                "translation": tracks[6:9],
            })
        elif primitive == 7:
            # Primitive 7 ("transformQuaternion"): per-frame vectors for
            # scale (3 floats), rotation quaternion xyzw (4 floats) and
            # translation (3 floats).  `flags` bits 2-4 mark constant channels
            # (one vector) and bits 5-7 mark absent ones; the three channel
            # pointers follow at content+4.  A single sample is written as
            # a constant, several samples as an array.
            flags = _u32(b, content)
            addrs = struct.unpack_from("<3I", b, content + 4)
            const_mask, absent_mask = 1 << 2, 1 << 5
            bone = {"name": name, "primitive": "transformQuaternion"}
            for slot, key in enumerate(("scale", "rotationQuaternion", "translation")):
                samples = None
                if not flags & absent_mask:
                    samples = read_samples(b, addrs[slot], 4 if slot == 1 else 3,
                                           bool(flags & const_mask))
                if samples is None:
                    bone[key] = None
                elif len(samples) == 1:
                    bone[key] = {"constant": samples[0]}
                else:
                    bone[key] = {"samples": samples}
                const_mask >>= 1
                absent_mask >>= 1
            clip["bones"].append(bone)
        # other primitives (colors, vectors, ...) are not used by these packages
    return clip


def read_bch_clips(data):
    """Return the skeletal animation clips of one BCH file (empty if none).

    Relocates a copy of the file first (field pointers are only valid after
    relocation), looks up the contents-table entry SKELETAL_DICT (an array of
    pointers to animation records with a count), and decodes each record.
    A missing/empty/absurd table (count <= 0 or > 0x1000) means the BCH has
    no skeletal animation (e.g. the model file) and yields [].
    """
    h = read_header(data)
    buf = bytearray(data)
    relocate(buf, h)
    b = bytes(buf)
    values_ptr = _u32(b, h["contents"] + SKELETAL_DICT * 12)
    count = struct.unpack_from("<i", b, h["contents"] + SKELETAL_DICT * 12 + 4)[0]
    if count <= 0 or values_ptr <= 0 or count > 0x1000:
        return []
    clips = []
    for index in range(count):
        anim_at = _u32(b, values_ptr + index * 4)
        clips.append(read_animation(b, anim_at, h["backward"]))
    return clips


def convert_package(path, package_id):
    """Convert one TM package file -> (JSON payload dict, skipped list).

    Every embedded BCH with skeletal animation contributes its clips, each
    tagged with the entry index it came from (sourceIndex).  Entries that
    are CGFX (camera/mesh graphics), unknown data, or BCH files without
    skeletal animation are recorded in `skipped` as (index, reason) for the
    summary line printed by main().
    """
    data = open(path, "rb").read()
    entries = split_package(data)
    clips = []
    skipped = []
    for index, sub in entries:
        if sub[:4] != b"BCH\x00":
            skipped.append((index, "CGFX" if sub[:4] == b"CGFX" else "unknown"))
            continue
        found = read_bch_clips(sub)
        if not found:
            skipped.append((index, "BCH without skeletal animation"))
            continue
        for clip in found:
            clips.append(dict([("sourceIndex", index)] + list(clip.items())))
    return {
        "format": "soaring-skytrip-anim",
        "version": 1,
        "package": package_id,
        "source": os.path.basename(path),
        "units": "BCH model units (same as models/<model>.obj); frames 0..frameSize",
        "clips": clips,
    }, skipped


def main(argv=None):
    """Command line: convert each TM .bin package to <out>/<name>.json.

    The output file is named after the package's file stem unless --names
    maps it (id=name), e.g. 00000000=latios to produce latios.json.  Prints
    one summary line per package: clips, bone records and what was skipped.
    """
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("packages", nargs="+", help="TM .bin packages")
    parser.add_argument("--out", default="skytrip/anim", help="output directory")
    parser.add_argument("--names", default="", help="comma list id=name, e.g. 00000000=latios")
    args = parser.parse_args(argv)

    names = {}
    for item in filter(None, args.names.split(",")):
        key, _, value = item.partition("=")
        names[key] = value
    os.makedirs(args.out, exist_ok=True)
    for path in args.packages:
        package_id = os.path.splitext(os.path.basename(path))[0]
        payload, skipped = convert_package(path, package_id)
        target = os.path.join(args.out, names.get(package_id, package_id) + ".json")
        with open(target, "w") as handle:
            json.dump(payload, handle, separators=(",", ":"))
            handle.write("\n")
        bones = sum(len(c["bones"]) for c in payload["clips"])
        print("%s -> %s: %d clips, %d bone records, skipped %s" % (
            os.path.basename(path), target, len(payload["clips"]), bones,
            ", ".join("%d:%s" % s for s in skipped)))


if __name__ == "__main__":
    sys.exit(main())
