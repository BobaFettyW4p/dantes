find_package(GTest CONFIG REQUIRED)

# Add a test: create tests/<name>_test.cpp and list it here.
add_executable(dantes_tests
  aggregate_test.cpp
  bar_builder_test.cpp
  bar_store_test.cpp
  book_health_test.cpp
  bars_test.cpp
  breakout_test.cpp
  bt_test.cpp
  capture_inspect_test.cpp
  broker_test.cpp
  coinbase_rest_test.cpp
  data_source_test.cpp
  engine_test.cpp
  fixed_test.cpp
  hello_test.cpp
  lookahead_test.cpp
  manifest_test.cpp
  mean_reversion_test.cpp
  metrics_test.cpp
  portfolio_test.cpp
  product_table_test.cpp
  result_writer_test.cpp
  sma_cross_test.cpp)

target_compile_definitions(dantes_tests PRIVATE
  DANTES_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
  DANTES_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs"
  DANTES_BARS_EXE="$<TARGET_FILE:dantes-bars>"
  DANTES_BT_EXE="$<TARGET_FILE:dantes-bt>"
  DANTES_AGGREGATE_EXE="$<TARGET_FILE:dantes-aggregate>")
# bt_test, aggregate_test and bars_test run the real binaries.
add_dependencies(dantes_tests dantes-bt dantes-aggregate dantes-bars)
target_link_libraries(dantes_tests PRIVATE
  dantes_options
  dantes::core
  GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(dantes_tests)
