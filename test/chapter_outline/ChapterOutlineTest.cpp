#include <TocManifestProbe.h>
#include <TocNavParser.h>
#include <gtest/gtest.h>

#include <initializer_list>
#include <vector>

#include "src/activities/reader/ChapterOutline.h"

namespace {
std::vector<int> visible(const ChapterOutline& outline) {
  std::vector<int> rows;
  for (int i = 0; i < outline.count(); ++i) rows.push_back(outline.tocIndex(i));
  return rows;
}

bool load(ChapterOutline& outline, const std::vector<uint8_t>& levels, int current = -1) {
  const int count = static_cast<int>(levels.size());
  auto* out = outline.begin(count, makeHeapByteBufferNoThrow(ChapterOutline::bytesFor(count)));
  if (!out) return false;
  std::copy(levels.begin(), levels.end(), out);
  return outline.finish(current);
}

std::vector<uint8_t> navLevels(const std::string& body) {
  const std::string xml = "<html xmlns:epub=\"http://www.idpf.org/2007/ops\"><body><nav epub:type=\"toc\"><ol>" + body +
                          "</ol></nav></body></html>";
  const std::string base;
  TocNavParser parser(base, xml.size(), nullptr);
  std::vector<uint8_t> result;
  parser.setLevelVisitor(
      [](void* context, uint8_t, uint8_t linked) {
        static_cast<std::vector<uint8_t>*>(context)->push_back(linked);
        return true;
      },
      &result);
  EXPECT_TRUE(parser.setup());
  // Split XML tokens across reads, just as a compressed ZIP stream does.
  for (size_t pos = 0; pos < xml.size(); pos += 7) {
    const size_t n = std::min<size_t>(7, xml.size() - pos);
    EXPECT_EQ(parser.write(reinterpret_cast<const uint8_t*>(xml.data() + pos), n), n);
  }
  EXPECT_TRUE(parser.levelScanSucceeded());
  return result;
}
}  // namespace

TEST(ChapterOutline, IndividualExpansionAndNestedState) {
  ChapterOutline outline;
  ASSERT_TRUE(load(outline, {1, 2, 3, 2, 1, 2, 1}));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 4, 6}));
  EXPECT_TRUE(outline.toggle(0));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 1, 3, 4, 6}));
  EXPECT_TRUE(outline.toggle(1));
  EXPECT_TRUE(outline.toggle(4));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 1, 2, 3, 4, 5, 6}));
  EXPECT_TRUE(outline.toggle(0));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 4, 5, 6}));
  EXPECT_EQ(outline.rowFor(2), -1);
  EXPECT_FALSE(outline.toggle(1));
  EXPECT_TRUE(outline.toggle(0));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 1, 2, 3, 4, 5, 6}));
}

TEST(ChapterOutline, CurrentPathOnlyAndFlatFallback) {
  ChapterOutline outline;
  ASSERT_TRUE(load(outline, {1, 2, 3, 2, 1, 2, 1}, 2));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 1, 2, 3, 4, 6}));
  EXPECT_EQ(outline.rowFor(2), 2);
  EXPECT_FALSE(outline.toggle(2));
  EXPECT_FALSE(load(outline, {1, 1, 1}, 1));
  EXPECT_FALSE(outline.active());
  EXPECT_FALSE(load(outline, {2, 1}, 0));
  EXPECT_FALSE(outline.active());
  EXPECT_EQ(outline.tocIndex(-1), -1);
  EXPECT_EQ(ChapterOutline::bytesFor(65536), 0);
}

TEST(ChapterOutline, LargeOutlineWithoutTruncation) {
  ChapterOutline outline;
  std::vector<uint8_t> levels(65535, 2);
  levels[0] = 1;
  levels[65533] = 1;
  ASSERT_TRUE(load(outline, levels, 65534));
  EXPECT_EQ(visible(outline), (std::vector<int>{0, 65533, 65534}));
  EXPECT_TRUE(outline.toggle(0));
  EXPECT_EQ(outline.count(), 65535);
  EXPECT_EQ(outline.rowFor(65534), 65534);
  EXPECT_EQ(outline.tocIndex(65534), 65534);
  EXPECT_FALSE(outline.toggle(65534));
}

TEST(ChapterOutline, LinkedAndUnlinkedGroups) {
  const auto linked = navLevels(
      "<li><a href=\"c#A\">A</a><ol><li><a href=\"c#X\">X</a></li></ol></li>"
      "<li><a href=\"c#Y\">Y</a></li>");
  const auto unlinked = navLevels(
      "<li><a href=\"c#A\">A</a></li>"
      "<li><span>Group</span><ol><li><a href=\"c#X\">X</a></li></ol></li>"
      "<li><a href=\"c#Y\">Y</a></li>");
  EXPECT_EQ(linked, (std::vector<uint8_t>{1, 2, 1}));
  EXPECT_EQ(unlinked, (std::vector<uint8_t>{1, 1, 1}));
  EXPECT_EQ(navLevels("<li><a href=\"c#A\">A</a><ol><li><span>Group</span><ol>"
                      "<li><a href=\"c#X\">X</a></li></ol></li></ol></li>"
                      "<li><a href=\"c#Y\">Y</a></li>"),
            (std::vector<uint8_t>{1, 2, 1}));
}

TEST(ChapterOutline, WarmManifestProbeAvoidsEntireSpine) {
  const std::string prefix =
      "<opf:package xmlns:opf=\"http://www.idpf.org/2007/opf\">"
      "<opf:metadata><opf:item href=\"ignored.xhtml\" properties=\"nav\"/></opf:metadata>"
      "<opf:manifest>";
  const std::string nav = prefix +
                          "<opf:item href=\"ncx.ncx\" media-type=\"application/x-dtbncx+xml\"/>"
                          "<opf:item href=\"nested/nav.xhtml\" properties=\"nav\"/>" +
                          std::string(10000, ' ');
  TocManifestProbe probe;
  ASSERT_TRUE(probe.setup());
  size_t supplied = 0;
  for (; supplied < nav.size(); supplied += 64) {
    auto n = std::min<size_t>(64, nav.size() - supplied);
    if (probe.write(reinterpret_cast<const uint8_t*>(nav.data() + supplied), n) != n) break;
  }
  EXPECT_LT(supplied, 512);
  EXPECT_TRUE(probe.succeeded());
  EXPECT_TRUE(probe.ncxFound);
  EXPECT_EQ(probe.navHref, "nested/nav.xhtml");

  const std::string ncx = prefix +
                          "<opf:item href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>"
                          "</opf:manifest>";
  TocManifestProbe old;
  ASSERT_TRUE(old.setup());
  EXPECT_EQ(old.write(reinterpret_cast<const uint8_t*>(ncx.data()), ncx.size()), 0U);
  EXPECT_TRUE(old.succeeded());
  EXPECT_TRUE(old.ncxFound);
  EXPECT_TRUE(old.navHref.empty());

  TocManifestProbe incomplete;
  ASSERT_TRUE(incomplete.setup());
  EXPECT_EQ(incomplete.write(reinterpret_cast<const uint8_t*>(prefix.data()), prefix.size()), prefix.size());
  EXPECT_FALSE(incomplete.succeeded());
}

TEST(ChapterOutline, ConfirmUsesItsOwnPressAndRelease) {
  ChapterConfirmPress press;
  EXPECT_FALSE(press.release(5000, 600));  // injected or opening release
  press.press(10000);
  EXPECT_FALSE(press.release(10050, 600));  // another held key is irrelevant
  press.press(20000);
  press.press(20590);  // passive polling must not reset the original down time
  EXPECT_TRUE(press.release(20600, 600));
  EXPECT_FALSE(press.release(20601, 600));
  press.press(UINT32_MAX - 300);
  EXPECT_TRUE(press.release(300, 600));
  press.press(1000);
  press.cancel();
  EXPECT_FALSE(press.release(8000, 600));
}
