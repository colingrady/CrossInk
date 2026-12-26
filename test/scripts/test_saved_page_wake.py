#!/usr/bin/env python3
"""Save the reader's crash guard before a wake paints the page kept at sleep."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
main = (ROOT / "src/main.cpp").read_text()
wake = main[main.index("case BootResume::SplashlessWake: {"):main.index("case BootResume::Splash:")]
guard = wake.index("guardedReaderPath = APP_STATE.takeReaderResumePath();")

# A hang while painting must not bring the next boot back to the same page.
assert wake.index("APP_STATE.sleepPageSaved = false;") < guard < wake.index("showSavedPage();")

manager = (ROOT / "src/activities/ActivityManager.cpp").read_text()
sleep = manager[manager.index("bool ActivityManager::goToSleep("):]
# The copy must not include the sleep popup or the sleep screen.
assert sleep.index("SavedPage::save(renderer)") < sleep.index("sleepActivity->onEnter();")
assert sleep.index("SavedPage::save(renderer)") < sleep.index("sleepActivity->showSleepPopup();")
