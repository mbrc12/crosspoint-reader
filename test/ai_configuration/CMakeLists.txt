add_executable(AiConfigurationTest
  AiConfigurationTest.cpp
  ${REPO_ROOT}/lib/AiClient/AiConfiguration.cpp
)
target_include_directories(AiConfigurationTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/AiClient
)
target_link_libraries(AiConfigurationTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(AiConfigurationTest)
