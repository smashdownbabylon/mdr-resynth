#!/usr/bin/env python3
"""Copy the framework's vst3_wrap.c into the build with MDR's three changes (the pinned framework itself is not touched):
  1. the song position the engine gets is that of the next frame it renders. At rates other than 44.1 kHz the wrapper renders
     a little ahead (the converter's look-ahead), so the host's block start would put every slice about 0.4 ms late.
  2. a zone's place and length as text for any value ("2.4.1", "1 BAR"), not only the current one: automation lanes.
  3. the same text typed into the host is read back.
and vst3_abi.h with one: on Windows VST3 uses COM's byte order for interface IDs and COM's error codes; the framework's header
has the other systems' there too, so no Windows host would find an interface. The class ID is swapped alike, which makes it the
same plugin to a project moved between systems.
Fails if the framework's text is not what it was written for.   patch_wrap.py <wrapper folder> <out folder>"""
import sys
s = open(sys.argv[1] + "/vst3_wrap.c").read()
def sub(a, b):
    global s
    if s.count(a) != 1: sys.exit(f"patch_wrap: expected once, found {s.count(a)}: {a[:60]}")
    s = s.replace(a, b)
sub("static void update_context(", '#include "mdr_wrap.h"\nstatic void update_context(')
sub("ppq_ok && tempo_ok ? c->projectTimeMusic : -1.0", "ppq_ok && tempo_ok ? c->projectTimeMusic + mdr_ahead(w) * c->tempo / 60 / ENGINE_RATE : -1.0")
sub("    const param_t *p = &PARAMS[id];\n    char k2[96], tmp[128];\n", "    const param_t *p = &PARAMS[id];\n    if (mdr_zone_text(p, v, buf, len)) return;\n    char k2[96], tmp[128];\n")
sub("    *v = str_to_norm(p, buf, 1);\n", "    if (mdr_zone_parse(p, buf, v)) return kResultOk;\n    *v = str_to_norm(p, buf, 1);\n")
sub("    for (int i = 0; i < 8; i++) g_cid[8 + i] = (uint8_t)(h >> (56 - 8 * i));\n", """    for (int i = 0; i < 8; i++) g_cid[8 + i] = (uint8_t)(h >> (56 - 8 * i));
#ifdef _WIN32
    static const int O[8] = { 3, 2, 1, 0, 5, 4, 7, 6 };
    uint8_t t[8]; memcpy(t, g_cid, 8);
    for (int i = 0; i < 8; i++) g_cid[i] = t[O[i]];
#endif
""")
open(sys.argv[2] + "/vst3_wrap.c", "w").write(s)

s = open(sys.argv[1] + "/vst3_abi.h").read()
sub("enum { kNoInterface = -1, kResultOk = 0, kResultFalse = 1, kInvalidArgument = 2, kNotImplemented = 3 };\n#define IID(a, b, c, d) {", """#ifdef _WIN32
enum { kNoInterface = (int)0x80004002, kResultOk = 0, kResultFalse = 1, kInvalidArgument = (int)0x80070057, kNotImplemented = (int)0x80004001 };
#define IID(a, b, c, d) { (a) & 255, ((a) >> 8) & 255, ((a) >> 16) & 255, (a) >> 24, ((b) >> 16) & 255, (b) >> 24, (b) & 255, ((b) >> 8) & 255, \\
                          (c) >> 24, ((c) >> 16) & 255, ((c) >> 8) & 255, (c) & 255, (d) >> 24, ((d) >> 16) & 255, ((d) >> 8) & 255, (d) & 255 }
#else
enum { kNoInterface = -1, kResultOk = 0, kResultFalse = 1, kInvalidArgument = 2, kNotImplemented = 3 };
#define IID(a, b, c, d) {""")
sub("static const TUID iid_FUnknown", "#endif\nstatic const TUID iid_FUnknown")
open(sys.argv[2] + "/vst3_abi.h", "w").write(s)
