"""Route PNGdec 1.1.6's zlib CRC-32 to the ESP ROM on firmware builds.

Adapted from CrossPoint #4960 (Uri Tauber). Keep host builds and the NULL
initialization convention unchanged. Patch only the active dependency copy.
"""

from pathlib import Path
from shutil import copymode
from tempfile import NamedTemporaryFile

INCLUDE = '#include "zutil.h"'
NULL_GUARD = "    if (buf == Z_NULL) return 0UL;"
ROM_DECL = """
#ifdef ESP_PLATFORM
#include <stdint.h>
/* Match esp_rom_crc.h without requiring IDF include paths in PNGdec. */
uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len);
#endif
"""
ROM_CALL = """
#ifdef ESP_PLATFORM
    /* Same reflected CRC-32 and initial/final inversion as zlib. ESP
       size_t is 32-bit; preserve incremental CRC and zero-length semantics. */
    return esp_rom_crc32_le((uint32_t)crc, (const uint8_t *)buf, (uint32_t)len);
#endif
"""


def patch_crc32(libdeps):
    libdeps = Path(libdeps).resolve()
    path = libdeps / "PNGdec" / "src" / "crc32.c"
    if not path.is_file():
        return False
    if libdeps not in path.resolve().parents:
        raise RuntimeError(f"PNGdec source is outside the active dependency folder: {path}")
    text = path.read_text(encoding="utf-8")
    if ROM_DECL in text and ROM_CALL in text:
        return False
    # A different library version or pre-patched copy must never be half-edited.
    if "esp_rom_crc32_le" in text or text.count(INCLUDE) != 1 or text.count(NULL_GUARD) != 1:
        return False
    line_end = text.index("\n", text.index(INCLUDE))
    text = text[:line_end + 1] + ROM_DECL + text[line_end + 1:]
    text = text.replace(NULL_GUARD, NULL_GUARD + ROM_CALL, 1)
    # Atomic replacement also breaks hard links to other copies.
    with NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False) as temporary:
        tmp = Path(temporary.name)
        temporary.write(text)
    try:
        copymode(path, tmp)
        tmp.replace(path)
    finally:
        tmp.unlink(missing_ok=True)
    print(f"Routed PNGdec zlib CRC-32 to ESP ROM: {path}")
    return True


try:
    Import("env")  # noqa: F821 (SCons-injected global)
except NameError:
    pass
else:
    patch_crc32(Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env["PIOENV"])  # noqa: F821
