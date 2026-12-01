add_executable(AiModelListTest
  AiModelListTest.cpp
  JsonStreamValidatorTest.cpp
  AiStreamDecoderTest.cpp
  MarkdownTextTest.cpp
  ${REPO_ROOT}/lib/AiClient/ModelListParser.cpp
  ${REPO_ROOT}/lib/AiClient/JsonStreamValidator.cpp
  ${REPO_ROOT}/lib/AiClient/AiStreamDecoder.cpp
  ${REPO_ROOT}/lib/AiClient/MarkdownText.cpp
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/src/StreamingJsonParser.cpp
)
target_include_directories(AiModelListTest PRIVATE
  ${REPO_ROOT}/lib/AiClient
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/include
)
target_link_libraries(AiModelListTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(AiModelListTest)
