find_package(EXPAT REQUIRED)

add_executable(ChapterOutlineTest
  ChapterOutlineTest.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/TocNavParser.cpp
)
target_include_directories(ChapterOutlineTest PRIVATE
  ${REPO_ROOT}/test/content_opf_parser/stubs
  ${REPO_ROOT}/lib/Epub/Epub/parsers
  ${REPO_ROOT}/lib/XmlParserUtils
  ${REPO_ROOT}/lib/Memory
)
target_link_libraries(ChapterOutlineTest PRIVATE crosspoint_test_common EXPAT::EXPAT GTest::gtest_main)
gtest_discover_tests(ChapterOutlineTest)
