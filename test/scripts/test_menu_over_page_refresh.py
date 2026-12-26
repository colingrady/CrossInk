"""Compile the production X4 Pro refresh choice for a drawer opened over a book."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "lib/hal/HalDisplay.cpp").read_text()


def method(name):
    match = re.search(rf"^\w[\w: ]* ?HalDisplay::{name}\(.*?^}}", source, re.M | re.S)
    assert match, name
    return match.group(0)


production = "\n".join(
    method(name)
    for name in ("displayBuffer", "displayMenuOverPage", "displayGrayscaleWindow", "rejectPlainUiBaseline",
                 "setReaderRefresh", "displayGrayBuffer", "setInverted"))

harness = r'''
#include <cassert>
#include <cstdint>
#include <string>
struct HalSpiBus { struct Lock { Lock() {} }; };
struct Gpio { bool deviceIsX3() const { return false; } } gpio;
struct EInkDisplay {
  enum RefreshMode { FULL_REFRESH, HALF_REFRESH, FAST_REFRESH };
  bool reading = false, smoothed = false, inverted = false;
  bool combined = true;
  bool combinesGrayscaleBase() const { return combined; }
  std::string log;
  void requestResync(int) {}
  void setInverted(bool value) { inverted = value; }
  bool isInverted() const { return inverted; }
  bool displayCommitted() const { return true; }
  // The X4 Pro drivers: the first Fast UI update after a smoothed page is a clean.
  void displayBuffer(RefreshMode mode, bool) {
    if (mode == FAST_REFRESH && smoothed && !reading) mode = HALF_REFRESH;
    smoothed = false;
    log += mode == HALF_REFRESH ? 'H' : mode == FAST_REFRESH ? 'F' : 'X';
  }
  void displayGrayBuffer(bool) { smoothed = combined && !inverted; }
  bool displayGrayscaleWindow(uint16_t, uint16_t, uint16_t, uint16_t) { return smoothed; }
};
void setReaderRefreshIfSupported(EInkDisplay& display, bool reading) { display.reading = reading; }
struct HalDisplay {
  enum RefreshMode { FULL_REFRESH, HALF_REFRESH, FAST_REFRESH };
  static EInkDisplay::RefreshMode convertRefreshMode(RefreshMode mode) {
    return static_cast<EInkDisplay::RefreshMode>(mode);
  }
  void displayBuffer(RefreshMode mode = FAST_REFRESH, bool turnOffScreen = false);
  void displayMenuOverPage(bool turnOffScreen = false);
  bool displayGrayscaleWindow(uint16_t x, uint16_t y, uint16_t width, uint16_t height);
  void displayGrayBuffer(bool turnOffScreen = false);
  void setReaderRefresh(bool reading);
  void setInverted(bool inverted);
  void rejectPlainUiBaseline();
  bool bootLogo = false, lastPaintWasPlainUi = false, readerRefresh = false;
  bool smoothedPageShown = false, pageCleanOwed = false;
  EInkDisplay einkDisplay;
};
'''
checks = r'''
void page(HalDisplay& d, bool smoothed = true) {
  d.setReaderRefresh(true);
  d.displayBuffer();
  if (smoothed) d.displayGrayBuffer();
  d.setReaderRefresh(false);
}
int main() {
  {  // The drawer opens without a clean. The next full screen gets the clean, once.
    HalDisplay d;
    page(d);
    d.displayMenuOverPage();
    d.displayMenuOverPage();  // A brightness step.
    d.displayBuffer();        // Home, Settings or any other screen.
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFFHF");
    assert(!d.readerRefresh && !d.einkDisplay.reading);
  }
  {  // Going back to the page needs no clean, and leaves none owed.
    HalDisplay d;
    page(d);
    d.displayMenuOverPage();
    page(d, false);
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFFF");
  }
  {  // A screen that asks for its own clean gets one, not two.
    HalDisplay d;
    page(d);
    d.displayMenuOverPage();
    d.displayBuffer(HalDisplay::HALF_REFRESH);
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFHF");
  }
  {  // Pages without smoothing never needed a clean.
    HalDisplay d;
    page(d, false);
    d.displayMenuOverPage();
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFF");
  }
  {  // Separate grayscale still works when the text AA buffers do not fit.
    HalDisplay d;
    d.einkDisplay.combined = false;
    page(d);
    d.displayMenuOverPage();
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFF");
  }
  {  // Dark Mode does not smooth text.
    HalDisplay d;
    d.einkDisplay.inverted = true;
    page(d);
    d.displayMenuOverPage();
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFF");
  }
  {  // Toggling Night Mode replaces the page and cancels any deferred clean.
    HalDisplay d;
    page(d);
    d.displayMenuOverPage();
    d.setInverted(true);
    d.displayMenuOverPage();
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFFF");
  }
  {  // A page count updated in place keeps the page smoothed.
    HalDisplay d;
    page(d);
    assert(d.displayGrayscaleWindow(0, 0, 8, 8));
    d.displayMenuOverPage();
    d.displayBuffer();
    assert(d.einkDisplay.log == "FFH");
  }
  {  // Menus that are not a drawer over the page keep the driver's clean.
    HalDisplay d;
    page(d);
    d.displayBuffer();
    d.displayBuffer();
    assert(d.einkDisplay.log == "FHF");
  }
}
'''
panel = (ROOT / "src/activities/util/FrontlightPanelActivity.cpp").read_text()
render = panel.split("void FrontlightPanelActivity::render(RenderLock&&) {", 1)[1].split("\n}", 1)[0]
assert re.search(r"if \(context\.activeReaderBook\) \{\s*#if CROSSINK_HAS_NATIVE_GRAY16\s*"
                 r"ReaderUtils::displayTextSelection\(renderer\);\s*#else\s*"
                 r"renderer\.displayMenuOverPage\(\);\s*#endif\s*\} else \{\s*"
                 r"renderer\.displayBuffer\(\);", render)

with tempfile.TemporaryDirectory(prefix="menu-over-page-refresh-") as directory:
    cpp = Path(directory) / "test.cpp"
    cpp.write_text(harness + production + checks)
    exe = Path(directory) / "test"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                    "-DFREEINK_DEVICE_X4PRO=1", "-DFREEINK_DEVICE_X4CLASSIC=0", "-DFREEINK_FB_PSRAM=1",
                    str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Drawer over a book: fast open, one clean on leaving, no extra cleans")
