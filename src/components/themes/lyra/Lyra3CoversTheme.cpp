#include "Lyra3CoversTheme.h"

#include <GfxRenderer.h>
#include <HalStorage.h>

#include <cstdint>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "components/TouchRegistry.h"
#include "components/UIScale.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

// Internal constants
namespace {
constexpr int cornerRadius = 6;
}  // namespace

void Lyra3CoversTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                           int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                           bool& bufferRestored, const std::function<bool()>& storeCoverBuffer,
                                           const BookReadingStats* /*stats*/, float /*progressPercent*/,
                                           const GlobalReadingStats* /*globalStats*/,
                                           const char* /*currentChapterTitle*/) const {
  const int tileWidth = (rect.width - 2 * Lyra3CoversMetrics::values.contentSidePadding) / 3;
  const int tileY = rect.y;
  const int coverHeight = device_ui::scaled ? rect.height - 2 * coverPadding - captionHeight(renderer)
                                            : Lyra3CoversMetrics::values.homeCoverHeight;
  const int coverWidth = device_ui::scaled ? (2 * coverHeight + 1) / 3 : tileWidth - 2 * coverPadding;
  const int coverX = (tileWidth - coverWidth) / 2;
  const int titleFont = renderer.filenameFontId(SMALL_FONT_ID);
  const bool hasContinueReading = !recentBooks.empty();

  // Draw book card regardless, fill with message based on `hasContinueReading`
  // Draw cover image as background if available (inside the box)
  // Only load from SD on first render, then use stored buffer
  if (hasContinueReading) {
    if (!coverRendered) {
      for (int i = 0;
           i < std::min(static_cast<int>(recentBooks.size()), Lyra3CoversMetrics::values.homeRecentBooksCount); i++) {
        const auto& coverPath = recentBooks[i].coverBmpPath;
        bool hasCover = false;
        const int tileX =
            (device_ui::scaled ? rect.x : 0) + Lyra3CoversMetrics::values.contentSidePadding + tileWidth * i;
        if (!coverPath.empty()) {
          const std::string coverBmpPath = UITheme::getCoverThumbPath(coverPath, coverHeight);

          // First time: load cover from SD and render
          HalFile file;
          if (Storage.openFileForRead("HOME", coverBmpPath, file)) {
            Bitmap bitmap(file);
            if (bitmap.parseHeaders() == BmpReaderError::Ok) {
              const float ratio = static_cast<float>(bitmap.getWidth()) / bitmap.getHeight();
              const float tileRatio = static_cast<float>(coverWidth) / static_cast<float>(coverHeight);
              const float cropX = device_ui::scaled ? 0.0f : 1.0f - (tileRatio / ratio);

              hasCover =
                  renderer.drawBitmap(bitmap, tileX + coverX, tileY + coverPadding, coverWidth, coverHeight, cropX);
            }
            file.close();
          }
        }
        // Draw either way
        renderer.drawRect(tileX + coverX, tileY + coverPadding, coverWidth, coverHeight, true);

        if (!hasCover) {
          // Render empty cover
          renderer.fillRect(tileX + coverX, tileY + coverPadding + (coverHeight / 3), coverWidth, 2 * coverHeight / 3,
                            true);
          const auto& icon = uiLucideIcon(icon_book_open_32, coverHeight / 3);
          drawLucideIcon(renderer, icon, tileX + (tileWidth - icon.w) / 2,
                         tileY + coverPadding + (coverHeight / 3 - icon.h) / 2);
        }
      }

      coverBufferStored = storeCoverBuffer();
      coverRendered = coverBufferStored;  // Only consider it rendered if we successfully stored the buffer
    }

    for (int i = 0; i < std::min(static_cast<int>(recentBooks.size()), Lyra3CoversMetrics::values.homeRecentBooksCount);
         i++) {
      bool bookSelected = (selectorIndex == i);

      const int tileX =
          (device_ui::scaled ? rect.x : 0) + Lyra3CoversMetrics::values.contentSidePadding + tileWidth * i;
      const int targetHeight =
          device_ui::scaled ? rect.height : coverHeight + coverPadding + renderer.getLineHeight(SMALL_FONT_ID) * 3;
      TouchRegistry::getInstance().add(Rect{tileX, tileY, tileWidth, targetHeight}, i, TouchRegistry::Cover);

      const int maxLineWidth = tileWidth - 2 * coverPadding;

      auto titleLines = renderer.wrappedText(titleFont, recentBooks[i].title.c_str(), maxLineWidth, 3);

      const int titleLineHeight = renderer.getLineHeight(titleFont);
      const int dynamicBlockHeight = static_cast<int>(titleLines.size()) * titleLineHeight;
      // Add a little padding below the text inside the selection box just like the top padding (5 + hPaddingSelection)
      const int dynamicTitleBoxHeight = dynamicBlockHeight + coverPadding + titleInsetY;

      if (bookSelected) {
        // Draw selection box
        renderer.fillRoundedRect(tileX, tileY, tileWidth, coverPadding, cornerRadius, true, true, false, false,
                                 Color::LightGray);
        renderer.fillRectDither(tileX, tileY + coverPadding, coverX, coverHeight, Color::LightGray);
        renderer.fillRectDither(tileX + coverX + coverWidth, tileY + coverPadding, tileWidth - coverX - coverWidth,
                                coverHeight, Color::LightGray);
        renderer.fillRoundedRect(tileX, tileY + coverHeight + coverPadding, tileWidth, dynamicTitleBoxHeight,
                                 cornerRadius, false, false, true, true, Color::LightGray);
      }

      int currentY = tileY + coverHeight + coverPadding + titleInsetY;
      for (const auto& line : titleLines) {
        renderer.drawText(titleFont, tileX + coverPadding, currentY, line.c_str(), true);
        currentY += titleLineHeight;
      }
    }
  } else {
    drawEmptyRecents(renderer, rect);
  }
}
