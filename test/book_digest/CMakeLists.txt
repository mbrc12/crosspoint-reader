add_executable(BookDigestTest
  BookDigestTest.cpp
  AiToolRunnerTest.cpp
  ChapterTextExtractorTest.cpp
  DeepBoundaryTest.cpp
  ${REPO_ROOT}/lib/BookDigest/BookDigest.cpp
  ${REPO_ROOT}/lib/AiClient/AiToolRunner.cpp
  ${REPO_ROOT}/lib/AiClient/AiToolCalls.cpp
  ${REPO_ROOT}/lib/BookDigest/ChapterTextExtractor.cpp
  ${REPO_ROOT}/lib/Epub/Epub/htmlEntities.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/lib/expat/xmlparse.c
  ${REPO_ROOT}/lib/expat/xmlrole.c
  ${REPO_ROOT}/lib/expat/xmltok.c
)
target_include_directories(BookDigestTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/BookDigest
  ${REPO_ROOT}/lib/AiClient
  ${REPO_ROOT}/.pio/libdeps/x4pro/ArduinoJson/src
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/Epub
  ${REPO_ROOT}/lib/expat
)
# The vendored expat 2.7 is what the firmware parses chapters with; the system
# copy differs in how it reports undeclared entities, so tests must use it too.
# Same defines the firmware build uses (platformio.ini).
target_compile_definitions(BookDigestTest PRIVATE XML_STATIC XML_GE=0 XML_CONTEXT_BYTES=0)
target_link_libraries(BookDigestTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(BookDigestTest)
