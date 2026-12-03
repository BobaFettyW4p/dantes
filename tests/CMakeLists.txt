find_package(GTest CONFIG REQUIRED)

# Add a test: create tests/<name>_test.cpp and list it here.
add_executable(dantes_tests
  bar_store_test.cpp
  fixed_test.cpp
  hello_test.cpp)

target_link_libraries(dantes_tests PRIVATE
  dantes_options
  dantes::core
  GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(dantes_tests)
