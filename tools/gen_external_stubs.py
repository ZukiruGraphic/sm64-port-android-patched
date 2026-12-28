#!/usr/bin/env python3
"""Generate ROM-less EXTERNAL_DATA build stubs from assets.json metadata only.

No baserom is read.  Everything emitted is a *name string* (the same format
the EXTERNAL_DATA Makefile rules produce via tools/zeroterm.py + hexdump),
plus structural tables whose sizes come from assets.json / demo_data.json:

  <out>/<texture>.inc.c          for every assets.json PNG of the version
                                  (+ the two custom touchcontrols PNGs)
  <out>/sound/*.inc.c            16 sound name-string includes
  <out>/bin/<name>_skybox.c      skybox name tables, IDENTITY tile mapping
  <out>/levels/ending/cake.inc.c (+ cake_eu.inc.c for eu)
  <out>/assets/demo_data.c       zeroed demo struct + external loader

Skybox identity mapping (important contract):
  tools/skyconv.c deduplicates identical tiles based on pixel content, so
  its output (unique-tile count, ptrlist mapping) cannot be reproduced
  without the ROM.  For a ROM-less build the compiled table must therefore
  use identity mapping: ptrlist[row*10+col] -> tile (row*8 + col%8), and
  the runtime extractor MUST write all 64 tiles per skybox named
  gfx/textures/skybox_tiles/<name>.<0..63>.rgba16.png (expanded 32x32,
  edge-duplicated like skyconv expand_tiles), plus cake.<0..47> tiles.
  This differs from a skyconv golden build only by duplicate tile files
  on disk; rendering is identical.

Demo data:
  The attract-mode demo inputs are ROM data, so they are not embedded.
  demo_data.c is generated zeroed (same struct/sizes) with
  demo_data_load_external(), which pc_main calls after fs_init(); it loads
  demos/<name>.bin from the processed res dir if the extractor wrote them.
  Missing files leave the zeroed stub (demo Mario idles, then times out).

Usage: gen_external_stubs.py [--version us] [--assets assets.json]
                             [--demo-json assets/demo_data.json] --out build/us_pc
"""
import argparse
import json
import os
import re
import sys

# Custom (non-ROM) textures referenced by name from native code.
# Verified 2026-12-28: these are the only entries in a golden base.zip that
# are neither in assets.json, sound/, nor skybox_tiles/.  They ship in the
# APK under assets/gfx/... and Java copies them into the processed res dir.
CUSTOM_TEXTURES = [
    "textures/touchcontrols/touch_button.rgba16.png",
    "textures/touchcontrols/touch_button_dark.rgba16.png",
]

SOUND_FILES = [
    "%s.%s.%s" % (base, endian, bits)
    for base in ("bank_sets", "sequences.bin", "sound_data.ctl", "sound_data.tbl")
    for endian in ("be", "le")
    for bits in ("64", "32")
]

SKYBOXES = ["bbh", "bidw", "bitfs", "bits", "ccm", "cloud_floor",
            "clouds", "ssl", "water", "wdw"]


def name_inc_c(name):
    """Byte-identical to: zeroterm.py "<name>" | hexdump -v -e '1/1 "0x%X,"'
    (Makefile texture rule adds a trailing newline via `echo >> $@`;
    the sound rule does not -- handled by caller)."""
    return "".join("0x%X," % b for b in name.encode("ascii") + b"\x00")


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def gen_textures(assets, version, out):
    n = 0
    for asset, data in sorted(assets.items()):
        if asset.startswith("@") or not asset.endswith(".png"):
            continue
        regions = data[-1]
        if not isinstance(regions, dict) or version not in regions:
            continue
        if asset.startswith("textures/skyboxes/") or asset in (
                "levels/ending/cake.png", "levels/ending/cake_eu.png"):
            continue  # handled by skybox/cake tables below
        stem = asset[:-4]  # strip .png -> "actors/amp/amp_body.rgba16"
        write(os.path.join(out, stem + ".inc.c"), name_inc_c(stem) + "\n")
        n += 1
    for asset in CUSTOM_TEXTURES:
        stem = asset[:-4]
        write(os.path.join(out, stem + ".inc.c"), name_inc_c(stem) + "\n")
        n += 1
    return n


def gen_sound(out):
    for name in SOUND_FILES:
        write(os.path.join(out, "sound", name + ".inc.c"),
              name_inc_c("sound/" + name))
    return len(SOUND_FILES)


def gen_skybox(name, out):
    lines = ['#include "sm64.h"', "", '#include "make_const_nonconst.h"', ""]
    for i in range(64):
        lines.append(
            'ALIGNED8 static const u8 %s_skybox_texture_%05X[] = '
            '"textures/skybox_tiles/%s.%d.rgba16";' % (name, i, name, i))
        lines.append("")
    lines.append("const u8 *const %s_skybox_ptrlist[] = {" % name)
    for row in range(8):
        for col in range(10):
            lines.append("%s_skybox_texture_%05X," % (name, row * 8 + col % 8))
    lines.append("};")
    lines.append("")
    write(os.path.join(out, "bin", name + "_skybox.c"), "\n".join(lines) + "\n")


def gen_cake(version, out):
    if version == "eu":
        # CakeEU: 5x7=35 tiles, names cake_eu.<pos>; skyconv optimize=false
        # for cake, so identity == golden.
        lines = []
        for i in range(35):
            lines.append(
                'ALIGNED8 static const u8 cake_end_texture_eu_%d[] = '
                '"textures/skybox_tiles/cake_eu.%d.rgba16";' % (i, i))
            lines.append("")
        write(os.path.join(out, "levels/ending/cake_eu.inc.c"),
              "\n".join(lines) + "\n")
    else:
        lines = []
        for i in range(48):  # Cake: 4x12
            lines.append(
                'ALIGNED8 static const u8 cake_end_texture_%d[] = '
                '"textures/skybox_tiles/cake.%d.rgba16";' % (i, i))
            lines.append("")
        write(os.path.join(out, "levels/ending/cake.inc.c"), "\n".join(lines) + "\n")


def gen_demo(assets, demo_json_path, version, out):
    with open(demo_json_path) as f:
        descr = json.loads(re.sub(r"/\*[\w\W]*?\*/", "", f.read()))
    define = "VERSION_" + version.upper()
    table = [t for t in descr["table"]
             if "ifdef" not in t or define in t["ifdef"]]
    demofiles = [d for d in descr["demofiles"]
                 if "ifdef" not in d or define in d["ifdef"]]
    sizes = {}
    for d in demofiles:
        key = "assets/demos/%s.bin" % d["name"]
        sizes[d["name"]] = assets[key][0]  # size metadata only, no ROM data

    lines = ['#include "types.h"', "#include <stddef.h>",
             "#include <string.h>", "#include <stdint.h>", "",
             "/* ROM-less stub: demo inputs are loaded at runtime from",
             " * demos/<name>.bin in the processed res dir (see",
             " * demo_data_load_external below); zeroed if absent. */",
             "struct DemoInputsObj {",
             "u32 numEntries;",
             "const void *addrPlaceholder;",
             "struct OffsetSizePair entries[%d];" % len(table)]
    for d in demofiles:
        lines.append("u8 %s[%d];" % (d["name"], sizes[d["name"]]))
    lines.append("} gDemoInputs = {")
    lines.append("%d," % len(table))
    lines.append("NULL,")
    lines.append("{")
    for t in table:
        size = "sizeof(gDemoInputs.%s)" % t["demofile"]
        if "extraSize" in t:
            size += " + %d" % t["extraSize"]
        lines.append("{offsetof(struct DemoInputsObj, %s), %s},"
                     % (t["demofile"], size))
    lines.append("},")
    for d in demofiles:
        lines.append("{0},")
    lines.append("};")
    lines.append("")
    lines.append("/* Called from pc_main after fs_init(). */")
    lines.append("void demo_data_load_external(void) {")
    lines.append("    extern void *fs_load_file(const char *vpath, "
                 "uint64_t *outsize);")
    lines.append("    static const struct { const char *name; "
                 "unsigned int ofs; unsigned int size; } files[] = {")
    for d in demofiles:
        lines.append('        { "demos/%s.bin", '
                     "offsetof(struct DemoInputsObj, %s), %d },"
                     % (d["name"], d["name"], sizes[d["name"]]))
    lines.append("    };")
    lines.append("    for (unsigned int i = 0; i < sizeof(files) / "
                 "sizeof(files[0]); i++) {")
    lines.append("        uint64_t size = 0;")
    lines.append("        void *buf = fs_load_file(files[i].name, &size);")
    lines.append("        if (buf && size >= files[i].size)")
    lines.append("            memcpy((char *)&gDemoInputs + files[i].ofs, "
                 "buf, files[i].size);")
    lines.append("    }")
    lines.append("}")
    lines.append("")
    write(os.path.join(out, "assets/demo_data.c"), "\n".join(lines))
    return len(demofiles)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", default="us")
    ap.add_argument("--assets", default="assets.json")
    ap.add_argument("--demo-json", default="assets/demo_data.json")
    ap.add_argument("--out", required=True, help="BUILD_DIR, e.g. build/us_pc")
    args = ap.parse_args()

    with open(args.assets) as f:
        assets = json.load(f)

    n_tex = gen_textures(assets, args.version, args.out)
    n_snd = gen_sound(args.out)
    for name in SKYBOXES:
        gen_skybox(name, args.out)
    gen_cake(args.version, args.out)
    n_demo = gen_demo(assets, args.demo_json, args.version, args.out)
    print("gen_external_stubs: %d texture .inc.c, %d sound .inc.c, "
          "%d skybox .c, cake, %d demo stubs -> %s"
          % (n_tex, n_snd, len(SKYBOXES), n_demo, args.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
