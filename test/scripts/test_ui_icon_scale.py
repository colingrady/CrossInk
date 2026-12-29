"""Keep generated firmware icons paired and routed through the density selector."""

import re
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[2] / "src"
ICONS = SRC / "components/icons"


class UiIconScaleTest(unittest.TestCase):
    def test_native_pairs(self):
        symbols = set()
        for header in ICONS.glob("*.h"):
            symbols.update(re.findall(r"freeink::Icon (icon_\w+_\d+) =", header.read_text()))
        selector = (SRC / "components/UiIconScale.h").read_text()
        mapped = set()
        for name, base, dense in re.findall(r"DENSE_ICON\((\w+), (\d+), (\d+)\)", selector):
            self.assertEqual(int(base) * 3, int(dense) * 2, name)
            mapped.update((f"icon_{name}_{base}", f"icon_{name}_{dense}"))
        self.assertTrue(symbols)
        self.assertSetEqual(symbols, mapped)

    def test_no_direct_fixed_size_draws(self):
        direct = re.compile(r"\b(?:bitmapFromIcon\(\s*|drawLucide(?:Ui)?Icon\(\s*\w+,\s*)icon_\w+_\d+\b")
        for path in SRC.rglob("*"):
            if path.suffix in (".cpp", ".h") and "simulator" not in path.parts:
                self.assertNotRegex(path.read_text(), direct, str(path))


if __name__ == "__main__":
    unittest.main()
