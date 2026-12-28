#pragma once

#include <cstdint>
#include <string>
#include <vector>

class BookMetadataCache {
 public:
  std::vector<std::string> spine;
  void createTocEntry(const std::string&, const std::string&, const std::string&, uint8_t) {}
  void createSpineEntry(const std::string& href) { spine.push_back(href); }
};
