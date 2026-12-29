#include "EpubReaderChapterSelectionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "FilenameFontSystem.h"
#include "MappedInputManager.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "util/InputReleaseGuard.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;
// Retain sufficient contiguous internal memory for the reader when PSRAM is
// absent. Even 4,000 entries consume only 12.5 KiB in the outline.
constexpr size_t INTERNAL_RESERVE = 48 * 1024;
constexpr size_t INTERNAL_BLOCK_RESERVE = 16 * 1024;
constexpr size_t INTERNAL_OUTLINE_LIMIT = 16 * 1024;
}  // namespace

EpubReaderChapterSelectionActivity::EpubReaderChapterSelectionActivity(GfxRenderer& renderer,
                                                                       MappedInputManager& mappedInput,
                                                                       const std::shared_ptr<Epub>& epub,
                                                                       const std::string& epubPath,
                                                                       const int currentTocIndex)
    : Activity("EpubReaderChapterSelection", renderer, mappedInput),
      epub(epub),
      epubPath(epubPath),
      currentTocIndex(currentTocIndex),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()) {}

int EpubReaderChapterSelectionActivity::getTotalItems() const {
  if (epub->getTocItemsCount() == 0) return 0;
  return outline.active() ? outline.count() : epub->getTocItemsCount();
}

int EpubReaderChapterSelectionActivity::tocIndexForRow(int row) const {
  return outline.active() ? outline.tocIndex(row) : row;
}

void EpubReaderChapterSelectionActivity::buildOutline() {
  const int count = epub->getTocItemsCount();
  const size_t bytes = ChapterOutline::bytesFor(count);
  if (!bytes) return;
  auto buffer = psramHeapAvailable() ? makePsramByteBufferNoThrow(bytes) : HeapByteBuffer{};
  if (!buffer && bytes <= INTERNAL_OUTLINE_LIMIT) {
    const auto heap = byteHeapSnapshot(MemoryPool::Internal);
    if (heap.free >= bytes + INTERNAL_RESERVE && heap.largest >= bytes + INTERNAL_BLOCK_RESERVE)
      buffer = makeInternalByteBufferNoThrow(bytes);
  }
  auto* levels = outline.begin(count, std::move(buffer));
  if (!levels) {
    LOG_DBG("TOC", "Outline unavailable: %u bytes; retaining flat list", static_cast<unsigned>(bytes));
    return;
  }
  [[maybe_unused]] const auto started = millis();
  if (!epub->readTocLevels(levels, count) || !outline.finish(currentTocIndex)) {
    outline.clear();
    return;
  }
  const int current = outline.rowFor(currentTocIndex);
  selectorIndex = current >= 0 ? current : 0;
  LOG_DBG("TOC", "Outline: %d of %d entries, %u bytes, %lu ms", outline.count(), count, static_cast<unsigned>(bytes),
          millis() - started);
}

void EpubReaderChapterSelectionActivity::toggleGroup(int tocIndex) {
  {
    RenderLock lock(*this);
    if (!outline.toggle(tocIndex)) return;
    // Published touch rows refer to the previous view. Wait for the new
    // generation and keep the group that was just toggled highlighted.
    uiReady = false;
    selectorIndex = outline.rowFor(tocIndex);
    followSelectionPending = true;
    topIndex = followListSelection(selectorIndex, topIndex, visibleRows, getTotalItems());
    app.clearTapFlash();
  }
  requestUpdate();
}

void EpubReaderChapterSelectionActivity::onEnter() {
  Activity::onEnter();
  {
    RenderLock lock(*this);
    filenameFontSystem.refreshIfLoaded(renderer);
  }
  ignoreInitialUpRelease = mappedInput.isPhysicalPressed(MappedInputManager::Button::Up);
  ignoreInitialDownRelease = mappedInput.isPhysicalPressed(MappedInputManager::Button::Down);
  ignoreInitialConfirmRelease = mappedInput.isPressed(MappedInputManager::Button::Confirm);
  mappedInput.setReaderTouchscreenOverride(true);

  // epub is a required collaborator: the caller dereferences it before constructing
  // this activity, and loop()/render() use it unguarded on every frame.
  selectorIndex = currentTocIndex;
  selectorIndex = std::clamp(selectorIndex, 0, std::max(0, epub->getTocItemsCount() - 1));
  {
    RenderLock lock(*this);
    buildOutline();
  }
  expandIcon = fui::bitmapFromIcon(uiLucideIcon(icon_chevron_down_24));
  collapseIcon = fui::bitmapFromIcon(uiLucideIcon(icon_chevron_up_24));
  topIndex = 0;
  visibleRows = 1;
  initialViewportPending = true;
  uiReady = false;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &EpubReaderChapterSelectionActivity::onRowEvent, this);
  app.setScreen(&EpubReaderChapterSelectionActivity::chapterScreen, this);
  requestUpdate();
}

void EpubReaderChapterSelectionActivity::onExit() {
  outline.clear();
  mappedInput.setReaderTouchscreenOverride(false);
  Activity::onExit();
}

void EpubReaderChapterSelectionActivity::selectChapter(int tocIndex) {
  if (tocIndex < 0 || tocIndex >= epub->getTocItemsCount()) return;
  const auto tocItem = epub->getTocItem(tocIndex);
  if (tocItem.spineIndex < 0 && outline.hasChildren(tocIndex)) {
    toggleGroup(tocIndex);
    return;
  }
  if (tocItem.spineIndex < 0) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
  } else {
    setResult(ChapterResult{tocItem.spineIndex, tocItem.anchor});
  }
  finish();
}

void EpubReaderChapterSelectionActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<EpubReaderChapterSelectionActivity*>(user);
  const int tocIndex = static_cast<uint16_t>(event.value);
  if (tocIndex >= self->epub->getTocItemsCount()) return;
  const int row = self->outline.active() ? self->outline.rowFor(tocIndex) : tocIndex;
  if (row < 0) return;
  self->app.clearTapFlash();
  if (self->outline.hasChildren(tocIndex) && self->touchRegionMismatch) return;
  if (self->outline.hasChildren(tocIndex) && self->releasedToggle) {
    self->toggleGroup(tocIndex);
    return;
  }
  self->selectorIndex = row;
  self->selectChapter(tocIndex);
}

void EpubReaderChapterSelectionActivity::loop() {
  // A held shortcut opens this list before its release. Keep that hold
  // from scrolling the new list or selecting a different chapter.
  if (InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Up, ignoreInitialUpRelease) ||
      InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Down,
                                               ignoreInitialDownRelease) ||
      InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Confirm,
                                               ignoreInitialConfirmRelease)) {
    return;
  }

  const int totalItems = getTotalItems();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput, safe);
  if (TouchHeaderBackButton::wasTapped(mappedInput, header) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      fui::Interaction rowHit;
      const int width = toggleTouchWidth.load();
      const bool inToggle = width > 0 && app.hitPublished(snap.touchX, snap.touchY, ACTION_ROW, rowHit) &&
                            snap.touchX >= rowHit.rect.right() - width;
      if (snap.touchPressed) {
        hasTouchDown = true;
        pressedToggle = inToggle;
      }
      if (snap.touchReleased) {
        releasedToggle = inToggle;
        touchRegionMismatch = hasTouchDown && pressedToggle != releasedToggle;
        hasTouchDown = false;
      }
      const auto event = routeUiWithHaptics(app, snap);
      if (app.invalidated()) requestUpdate();
      if (event) return;
    }
  }

  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    const int delta = swipe == MappedInputManager::SwipeDir::Up ? visibleRows : -visibleRows;
    const int next = scrollListBy(topIndex, delta, visibleRows, totalItems);
    if (next != topIndex) {
      topIndex = next;
      followSelectionPending = false;
      uiReady = false;
      requestUpdate();
    }
    return;
  }

  if (totalItems <= 0) return;
  const auto moveSelection = [this, totalItems](const int index) {
    selectorIndex = index;
    followSelectionPending = true;
    topIndex = followListSelection(selectorIndex, topIndex, visibleRows, totalItems);
    requestUpdate();
  };
  buttonNavigator.onNextRelease(
      [this, totalItems, &moveSelection] { moveSelection(ButtonNavigator::nextIndex(selectorIndex, totalItems)); });
  buttonNavigator.onPreviousRelease(
      [this, totalItems, &moveSelection] { moveSelection(ButtonNavigator::previousIndex(selectorIndex, totalItems)); });
  buttonNavigator.onNextContinuous([this, totalItems, &moveSelection] {
    moveSelection(ButtonNavigator::nextPageIndex(selectorIndex, totalItems, visibleRows));
  });
  buttonNavigator.onPreviousContinuous([this, totalItems, &moveSelection] {
    moveSelection(ButtonNavigator::previousPageIndex(selectorIndex, totalItems, visibleRows));
  });

  const auto now = mappedInput.buttonSampleTime();
  // Passive sampling avoids claiming Power presses in a release-driven list.
  // Power-as-Confirm and injected releases retain the ordinary short action.
  const bool physicalConfirm = mappedInput.isPhysicalPressed(MappedInputManager::Button::Confirm);
  if (physicalConfirm) confirmPress.press(now);
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    const int tocIndex = tocIndexForRow(selectorIndex);
    const bool wasHeld = confirmPress.release(now, SETTINGS.getReaderButtonLongPressDuration());
    const bool held =
        wasHeld && !physicalConfirm && !mappedInput.hasInjectedRelease(MappedInputManager::Button::Confirm);
    if (outline.hasChildren(tocIndex) && held) {
      toggleGroup(tocIndex);
    } else {
      selectChapter(tocIndex);
    }
  } else if (!physicalConfirm) {
    confirmPress.cancel();
  }
}

void EpubReaderChapterSelectionActivity::chapterScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<EpubReaderChapterSelectionActivity*>(user)->buildChapterScreen(screen);
}

void EpubReaderChapterSelectionActivity::buildChapterScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  setUiContentMargin(screen, renderer,
                     fui::Insets{static_cast<int16_t>(TouchHeaderBackButton::contentTop(renderer, mappedInput, safe.y)),
                                 static_cast<int16_t>(renderer.getScreenWidth() - safe.x - safe.width),
                                 static_cast<int16_t>(renderer.getScreenHeight() - safe.y - safe.height),
                                 static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  const int totalItems = getTotalItems();
  FilenameUiFontScope fonts(uiTarget, renderer);
  auto props = makeUiListProps();
  props.labelText = screen.theme().bodyText;
  // The list itself determines row hit regions (including variable-height
  // text). Inside a parent row, reserve the trailing value slot for the
  // chevron rather than guessing the row height from touch coordinates.
  if (outline.active() && !mappedInput.hasTouchHardware()) {
    auto hint = screen.theme().smallText;
    hint.align = fui::TextAlign::Center;
    hint.maxLines = 3;
    const auto h = fui::measureWrappedText(screen.target(), tr(STR_CHAPTER_OUTLINE_HINT), hint, screen.body().width);
    screen.target().text(screen.takeTop(h.height, metrics.verticalSpacing), tr(STR_CHAPTER_OUTLINE_HINT), hint);
  }
  props.scrollIndicator = false;
  const auto rows = configureUiList(props, screen.theme(), screen.body());
  if (outline.active()) {
    const auto resolved = screen.resolveListProps(props);
    const int minTouch = screen.device().minTouchSize;
    const int iconWidth = expandIcon.width;
    const int targetWidth = std::max(iconWidth + resolved.sidePadding, minTouch);
    props.valueInset = std::max<int>(0, (targetWidth - iconWidth) / 2 - resolved.sidePadding);
    props.textGap = std::max<int>(props.textGap, targetWidth - iconWidth - resolved.sidePadding - props.valueInset);
    toggleTouchWidth.store(targetWidth);
  } else {
    toggleTouchWidth = 0;
  }
  visibleRows = rows > 0 ? rows : 1;
  topIndex = initialViewportPending ? followListSelection(selectorIndex, 0, visibleRows, totalItems)
                                    : std::clamp(topIndex, 0, std::max(0, totalItems - 1));
  initialViewportPending = false;

  const size_t drawCount = std::min(
      {static_cast<size_t>(visibleRows), CHAPTER_WINDOW_SIZE, static_cast<size_t>(std::max(0, totalItems - topIndex))});
  for (size_t i = 0; i < drawCount; ++i) {
    const int tocIndex = tocIndexForRow(topIndex + static_cast<int>(i));
    const auto item = epub->getTocItem(tocIndex);
    const int level = outline.active() ? outline.level(tocIndex) : item.level;
    const size_t indent = level > 0 ? static_cast<size_t>(std::min(level - 1, 8)) * 2 : 0;
    labelWindow[i].assign(indent, ' ');
    labelWindow[i] += item.title;
    itemWindow[i] = fui::ListItem{};
    itemWindow[i].label = labelWindow[i].c_str();
    itemWindow[i].actionValue = static_cast<int16_t>(tocIndex);
    if (outline.hasChildren(tocIndex)) {
      itemWindow[i].valueIcon = outline.expanded(tocIndex) ? &collapseIcon : &expandIcon;
    }
  }

  props.items = itemWindow.data();
  props.count = static_cast<uint16_t>(drawCount);
  props.selectedIndex = static_cast<int16_t>(selectorIndex - topIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.topIndex = 0;
  // The SDK reports the number of rows it actually drew (including wrapped
  // titles). Use this for page-sized swipes, not the nominal height estimate.
  fui::ListNav measured;
  props.nav = &measured;
  screen.list(props);
  visibleRows = measured.drawnRows > 0 ? measured.drawnRows : 1;
  fui::drawListScrollIndicator(screen.target(), screen.body(), static_cast<size_t>(totalItems), visibleRows, topIndex,
                               screen.theme().listScrollWidth, screen.theme().listScrollSide,
                               screen.theme().listScrollInset);
}

void EpubReaderChapterSelectionActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput, safe);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, uiTarget, header, tr(STR_SELECT_CHAPTER), true);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_SELECT_CHAPTER), nullptr, true);
  }
  uiReady = false;
  renderUiApp(app, uiTarget);
  if (followSelectionPending.exchange(false) && selectorIndex >= topIndex + visibleRows &&
      selectorIndex < getTotalItems()) {
    // A wrapped row may have pushed the selection off the first layout.
    // Correct before sending pixels to the panel, not with another refresh.
    topIndex = selectorIndex;
    renderer.clearScreen();
    if (mappedInput.hasTouchHardware()) {
      TouchHeaderBackButton::draw(renderer, uiTarget, header, tr(STR_SELECT_CHAPTER), true);
    } else {
      GUI.drawHeader(renderer, header, tr(STR_SELECT_CHAPTER), nullptr, true);
    }
    renderUiApp(app, uiTarget);
  }
  uiReady = true;
  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
  renderer.displayBuffer();
}
