add_executable(AiModelListTest
  AiModelListTest.cpp
  JsonStreamValidatorTest.cpp
  AiStreamDecoderTest.cpp
  MarkdownTextTest.cpp
  AiToolCallsTest.cpp
  ChatTranscriptTest.cpp
  AiProtocolTest.cpp
  AiPromptExplainTest.cpp
  ${REPO_ROOT}/lib/AiClient/ModelListParser.cpp
  ${REPO_ROOT}/lib/AiClient/JsonStreamValidator.cpp
  ${REPO_ROOT}/lib/AiClient/AiStreamDecoder.cpp
  ${REPO_ROOT}/lib/AiClient/MarkdownText.cpp
  ${REPO_ROOT}/lib/AiClient/AiToolCalls.cpp
  ${REPO_ROOT}/lib/AiClient/ChatTranscript.cpp
  ${REPO_ROOT}/lib/AiClient/AiProtocol.cpp
  ${REPO_ROOT}/lib/AiClient/AiPrompts.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
  ${REPO_ROOT}/lib/expat/xmlparse.c
  ${REPO_ROOT}/lib/expat/xmlrole.c
  ${REPO_ROOT}/lib/expat/xmltok.c
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/src/StreamingJsonParser.cpp
)
target_include_directories(AiModelListTest PRIVATE
  ${REPO_ROOT}/lib/AiClient
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/include
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/Utf8
  ${REPO_ROOT}/lib/expat
)
target_include_directories(AiModelListTest PRIVATE ${REPO_ROOT}/.pio/libdeps/x4pro/ArduinoJson/src)
target_compile_definitions(AiModelListTest PRIVATE XML_STATIC XML_GE=0 XML_CONTEXT_BYTES=0)
target_link_libraries(AiModelListTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(AiModelListTest)
