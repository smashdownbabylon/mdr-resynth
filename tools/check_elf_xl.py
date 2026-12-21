#!/usr/bin/env python3
"""MPC XL: check a plugin .so against inMusic SDK docs/plugin-folder-format.md "The binaries" rules.
   usage: check_elf_xl.py <so>   exit 0 = all pass. Needs pyelftools."""
import sys, re
from elftools.elf.elffile import ELFFile
from elftools.elf.dynamic import DynamicSection
from elftools.elf.gnuversions import GNUVerNeedSection
ok = True
def chk(cond, msg):
    global ok; ok &= bool(cond); print(("PASS " if cond else "FAIL ") + msg)
f = ELFFile(open(sys.argv[1], "rb"))
chk(f.elfclass == 64 and f["e_machine"] == "EM_AARCH64", f"ELF64 AArch64 (class {f.elfclass}, {f['e_machine']})")
chk(f["e_type"] == "ET_DYN", f"shared object ({f['e_type']})")
needed = [t.needed for s in f.iter_sections() if isinstance(s, DynamicSection) for t in s.iter_tags() if t.entry.d_tag == "DT_NEEDED"]
allowed = re.compile(r"^lib(c|m|pthread|dl)\.so\.\d+$|^ld-linux-aarch64\.so\.1$")
chk(all(allowed.match(n) for n in needed), f"DT_NEEDED only libc/libm/libpthread/libdl: {needed}")
dyn = f.get_section_by_name(".dynsym")
exp = sorted(s.name for s in dyn.iter_symbols() if s.name and s["st_shndx"] != "SHN_UNDEF" and s["st_info"]["bind"] in ("STB_GLOBAL", "STB_WEAK"))
chk(exp == ["VSTPluginMain"], f"exports only VSTPluginMain: {exp}")
vers = set()
for s in f.iter_sections():
    if isinstance(s, GNUVerNeedSection):
        for _, auxs in s.iter_versions():
            for a in auxs: vers.add(a.name)
gl = sorted((tuple(int(x) for x in v.split("_")[1].split(".")), v) for v in vers if v.startswith("GLIBC_"))
mx = gl[-1][1] if gl else None
chk(not gl or gl[-1][0] <= (2, 39), f"glibc symbol versions <= 2.39 (max {mx}; all {[v for _, v in gl]})")
print("RESULT", "PASS" if ok else "FAIL"); sys.exit(0 if ok else 1)
