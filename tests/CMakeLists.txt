find_package(GTest CONFIG REQUIRED)

# Add a test: create tests/<name>_test.cpp and list it here.
add_executable(dantes_tests
  bar_store_test.cpp
  broker_test.cpp
  data_source_test.cpp
  engine_test.cpp
  fixed_test.cpp
  hello_test.cpp
  lookahead_test.cpp
  metrics_test.cpp
  portfolio_test.cpp
  sma_cross_test.cpp)

target_compile_definitions(dantes_tests PRIVATE
  DANTES_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
target_link_libraries(dantes_tests PRIVATE
  dantes_options
  dantes::core
  GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(dantes_tests)
