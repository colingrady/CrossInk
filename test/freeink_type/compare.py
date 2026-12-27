"""Run with uv run --with fonttools test/freeink_type/compare.py OUT [--prefix riscv32-esp-elf-].

Build a test-only Inter UI face from the exact source of CrossInk's 8/10 pt
regular strikes. The compiled object totals are standalone code and data,
not linked firmware savings. The host loop includes lookup, rasterization and
pixel writes, without kerning, layout, caching or panel refresh.
"""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
sdk = root / "freeink-sdk/libs/font/FreeInkType"
fonts = root / "lib/EpdFont/builtinFonts"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("output", type=Path)
parser.add_argument("--prefix", help="Optional toolchain path and prefix through the trailing dash")
args = parser.parse_args()
out = args.output.resolve()
out.mkdir(exist_ok=True, parents=True)


def run(*cmd):
    subprocess.run(cmd, cwd=out, check=True)


# Apply the same packed glyph and shared-table transforms as the C3 build.
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp)
    names = ["inter_8_regular.h", "inter_10_regular.h"]
    for name in names:
        (source / name).symlink_to(fonts / name)
    (source / "all_faces.h").write_text("".join(f"#include <builtinFonts/{name}>\n" for name in names))
    run(sys.executable, fonts.parent / "scripts/share_builtin_tables.py", source, out)

# Keep unsupported codepoints in the coverage denominator. The shipping
# strikes also include fallback fonts, which an Inter-only face cannot replace.
chars = set()
for pt in (8, 10):
    header = (fonts / f"inter_{pt}_regular.h").read_text()
    ranges = header.split(f"inter_{pt}_regularIntervals[] = {{", 1)[1].split("};", 1)[0]
    chars.update(f"{first}-{last}" for first, last in re.findall(
        r"\{\s*0x([0-9a-fA-F]+),\s*0x([0-9a-fA-F]+),", ranges))
if not chars:
    raise ValueError("No bitmap glyphs found")
run(sys.executable, sdk / "tools/inktype_font.py", "InterProbe.h",
    "regular=" + str(fonts / "source/Inter/Inter-UI-650.ttf"),
    "--chars", ",".join(sorted(chars)), "--skip-unsupported")
flags = ["-std=c++17", "-Os", "-I.", "-I" + str(fonts.parent), "-I" + str(sdk / "include")]
for kind in ("bitmap", "outline"):
    src = [*flags, "-DOUTLINE=" + str(int(kind == "outline")), here / "Compare.cpp"]
    run("c++", *src, "-o", kind)
    run(out / kind)
    if args.prefix:
        run(args.prefix + "g++", *src, "-DOBJECT_ONLY", "-fno-exceptions", "-fno-rtti",
            "-march=rv32imc_zicsr_zifencei", "-mabi=ilp32", "-c", "-o", kind + ".o")
if args.prefix:
    run(args.prefix + "size", "bitmap.o", "outline.o")
