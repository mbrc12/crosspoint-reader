add_executable(AiModelClientTest
  AiModelClientTest.cpp
  ${REPO_ROOT}/src/network/AiModelClient.cpp
  ${REPO_ROOT}/lib/AiClient/ModelListParser.cpp
  ${REPO_ROOT}/lib/AiClient/JsonStreamValidator.cpp
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/src/StreamingJsonParser.cpp
)
target_include_directories(AiModelClientTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/src/network
  ${REPO_ROOT}/lib/AiClient
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/include
)
# ArduinoJson is installed by the x4pro PlatformIO build. Keep the model-list
# host suite usable on hosts that have not installed the firmware toolchain.
set(ARDUINOJSON_DIR ${REPO_ROOT}/.pio/libdeps/x4pro/ArduinoJson/src)
if(EXISTS ${ARDUINOJSON_DIR}/ArduinoJson.h)
  target_sources(AiModelClientTest PRIVATE
    AiChatClientTest.cpp
    ${REPO_ROOT}/src/network/AiChatClient.cpp
    ${REPO_ROOT}/lib/AiClient/AiStreamDecoder.cpp
    ${REPO_ROOT}/lib/AiClient/AiProtocol.cpp
    ${REPO_ROOT}/lib/AiClient/AiToolCalls.cpp
  )
  target_include_directories(AiModelClientTest PRIVATE ${ARDUINOJSON_DIR})
endif()
target_link_libraries(AiModelClientTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(AiModelClientTest)
