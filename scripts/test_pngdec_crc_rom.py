#!/usr/bin/env python3
"""Exercise PNGdec 1.1.6 CRC patch on a disposable dependency copy.

Pass an installed PNGdec library directory. The host test supplies an
independent bitwise implementation of the ROM's documented CRC contract;
it does not claim to emulate Espressif ROM. The actual PNG decoder is used.
"""
import argparse
import ctypes
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import tempfile
import zlib

from patch_pngdec import patch_crc32


def run(*cmd):
    subprocess.run([str(arg) for arg in cmd], check=True)


def png():
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", 2, 2, 8, 0, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(b"\0\0\xff\0\xff\0")) +
            chunk(b"IEND", b""))


def main(source):
    with tempfile.TemporaryDirectory(prefix="crossink-png-crc-") as scratch:
        work = Path(scratch)
        dep = work / "PNGdec"
        shutil.copytree(source, dep)
        crc = dep / "src" / "crc32.c"
        original = crc.read_bytes()
        assert b"esp_rom_crc32_le" not in original
        assert patch_crc32(work)
        patched = crc.read_bytes()
        assert patch_crc32(work) is False and crc.read_bytes() == patched
        # Host compilation, even with patch applied, must retain the ordinary zlib path.
        stub = work / "rom.c"
        stub.write_text("""#include <stdint.h>
uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *data, uint32_t len) {
    crc = ~crc;
    while (len--) {
        crc ^= *data++;
        for (int bit=0; bit<8; bit++) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}
""")
        cc = os.environ.get("CC", "cc")
        for name, flags in (("host", []), ("rom", ["-DESP_PLATFORM", stub])):
            lib = work / (name + ".so")
            run(cc, "-O2", "-shared", "-fPIC", crc, *flags, "-o", lib)
            f = ctypes.CDLL(str(lib)).crc32_z
            f.argtypes = [ctypes.c_ulong, ctypes.c_void_p, ctypes.c_size_t]
            f.restype = ctypes.c_ulong
            assert f(42, None, 0) == 0
            assert f(42, ctypes.create_string_buffer(b""), 0) == 42
            rng = random.Random(4960)
            for _ in range(20_000):
                data = rng.randbytes(rng.randrange(0, 1025))
                seed = rng.getrandbits(32)
                mid = len(data) // 2
                assert f(seed, data, len(data)) == zlib.crc32(data, seed)
                assert f(f(seed, data[:mid], mid), data[mid:], len(data) - mid) == zlib.crc32(data, seed)
            print(name + ": 20,000 seeded buffers + chained CRC + NULL/empty passed")

        # Link actual PNGdec's C++ decoder and bundled inflate sources. Only the
        # CRC TU sees ESP_PLATFORM; every other source is built as native host.
        image = png()
        bad = bytearray(image)
        bad[29] ^= 1  # IHDR CRC, not image pixel data
        case = work / "case.cpp"
        case.write_text(
            '#include <cassert>\n#include "PNGdec.h"\n'
            'static int rows;\nstatic int draw(PNGDRAW*) { rows++; return 1; }\n'
            'static uint8_t good[] = {' + ','.join(map(str, image)) + '};\n'
            'static uint8_t bad[] = {' + ','.join(map(str, bad)) + '};\n'
            'int main() { PNG p; assert(p.openRAM(good,sizeof(good),draw)==PNG_SUCCESS);'
            'assert(p.decode(nullptr,0)==PNG_SUCCESS && rows==2); p.close();'
            'assert(p.openRAM(bad,sizeof(bad),draw)==PNG_INVALID_FILE); }\n')
        src = dep / "src"
        objs = []
        for c in sorted(src.glob("*.c")):
            obj = work / (c.stem + ".o")
            run(cc, "-O2", "-I" + str(src), "-c", c, "-o", obj,
                *(["-DESP_PLATFORM"] if c == crc else []))
            objs.append(obj)
        rom_obj = work / "rom.o"
        run(cc, "-O2", "-c", stub, "-o", rom_obj)
        run(os.environ.get("CXX", "c++"), "-O2", "-I" + str(src), case,
            src / "PNGdec.cpp", rom_obj, *objs, "-o", work / "decode")
        run(work / "decode")
        print("Actual PNGdec: valid 2x2 decoded, corrupt IHDR rejected")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    main(parser.parse_args().source)
