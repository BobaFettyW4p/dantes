find_package(GTest CONFIG REQUIRED)

# Add a test: create tests/<name>_test.cpp and list it here.
add_executable(dantes_tests
  bar_store_test.cpp
  coinbase_rest_test.cpp
  fixed_test.cpp
  hello_test.cpp)

target_link_libraries(dantes_tests PRIVATE
  dantes_options
  dantes::core
  GTest::gtest_main)

target_compile_definitions(dantes_tests PRIVATE
  DANTES_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

include(GoogleTest)
gtest_discover_tests(dantes_tests)
