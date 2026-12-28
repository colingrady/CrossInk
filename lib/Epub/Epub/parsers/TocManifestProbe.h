#pragma once

#include <Print.h>
#include <XmlParserUtils.h>

#include <climits>
#include <cstring>
#include <string>
#include <string_view>

// A warm metadata cache has chapter links but not the package's navigation
// paths. Look only in the OPF manifest, without rebuilding the manifest index
// or writing temporary files. NAV takes precedence over NCX.
class TocManifestProbe final : public Print {
  XML_Parser parser = nullptr;
  int depth = 0;
  int packageDepth = -1;
  int manifestDepth = -1;
  bool complete = false;
  bool failed = false;

  static bool opfElement(const char* name, std::string_view local) {
    const std::string_view full(name);
    constexpr std::string_view prefix = "http://www.idpf.org/2007/opf|";
    return full == local || (full.starts_with(prefix) && full.substr(prefix.size()) == local);
  }

  static void XMLCALL start(void* ctx, const XML_Char* name, const XML_Char** attrs) {
    auto& self = *static_cast<TocManifestProbe*>(ctx);
    ++self.depth;
    if (self.complete || self.failed) return;
    if (self.depth == 1 && opfElement(name, "package")) self.packageDepth = self.depth;
    if (self.packageDepth >= 0 && self.depth == self.packageDepth + 1 && opfElement(name, "manifest")) {
      self.manifestDepth = self.depth;
      return;
    }
    if (self.manifestDepth < 0 || self.depth != self.manifestDepth + 1 || !opfElement(name, "item")) return;

    std::string_view href;
    std::string_view properties;
    std::string_view media;
    for (size_t i = 0; attrs[i]; i += 2) {
      if (strcmp(attrs[i], "href") == 0) href = attrs[i + 1];
      if (strcmp(attrs[i], "properties") == 0) properties = attrs[i + 1];
      if (strcmp(attrs[i], "media-type") == 0) media = attrs[i + 1];
    }
    if (href.empty()) return;
    if (media == "application/x-dtbncx+xml") self.ncxFound = true;
    // Match the full metadata parser's choice of the first NAV item.
    if (properties == "nav" || properties.starts_with("nav ") || properties.find(" nav") != std::string_view::npos) {
      if (href.size() > 4096) {
        self.failed = true;
        return;
      }
      self.navHref.assign(href);
      self.complete = true;
    }
  }

  static void XMLCALL end(void* ctx, const XML_Char*) {
    auto& self = *static_cast<TocManifestProbe*>(ctx);
    if (self.depth == self.manifestDepth) self.complete = true;
    --self.depth;
  }

 public:
  std::string navHref;
  bool ncxFound = false;
  ~TocManifestProbe() override { destroyXmlParser(parser); }

  bool setup() {
    parser = XML_ParserCreateNS(nullptr, '|');
    if (!parser) return false;
    XML_SetUserData(parser, this);
    XML_SetElementHandler(parser, start, end);
    return true;
  }

  size_t write(uint8_t data) override { return write(&data, 1); }
  size_t write(const uint8_t* buffer, size_t size) override {
    if (failed || complete) return 0;
    if (!parser || size > INT_MAX ||
        XML_Parse(parser, reinterpret_cast<const char*>(buffer), static_cast<int>(size), XML_FALSE) != XML_STATUS_OK) {
      failed = true;
      return 0;
    }
    return complete || failed ? 0 : size;
  }

  bool succeeded() const { return complete && !failed; }
};
