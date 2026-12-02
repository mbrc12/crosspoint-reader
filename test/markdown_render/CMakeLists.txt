add_executable(MarkdownRenderTest
  MarkdownDocumentTest.cpp
  MarkdownListTest.cpp
  ${REPO_ROOT}/lib/MarkdownRender/MarkdownDocument.cpp
  ${REPO_ROOT}/lib/MarkdownRender/MarkdownLayout.cpp
  ${REPO_ROOT}/lib/md4c/md4c.c
)
target_include_directories(MarkdownRenderTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/MarkdownRender
  ${REPO_ROOT}/lib/md4c
)
target_compile_definitions(MarkdownRenderTest PRIVATE MD4C_USE_UTF8)
target_link_libraries(MarkdownRenderTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(MarkdownRenderTest)
