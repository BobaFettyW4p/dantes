add_library(dantes_core STATIC
  bar_builder.cpp
  bar_diff.cpp
  binary_bar_store.cpp
  book_health.cpp
  broker.cpp
  capture_inspect.cpp
  capture_trades.cpp
  coinbase_rest.cpp
  data_source.cpp
  engine.cpp
  fixed.cpp
  json.cpp
  manifest.cpp
  metrics.cpp
  portfolio.cpp
  product_table.cpp
  result_writer.cpp
  strategy.cpp
  strategies/breakout.cpp
  strategies/mean_reversion.cpp
  strategies/sma_cross.cpp)
add_library(dantes::core ALIAS dantes_core)

target_include_directories(dantes_core PUBLIC ${PROJECT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dantes_core
  PUBLIC cratchet::core
  PRIVATE dantes_options)

find_package(simdjson CONFIG REQUIRED)
target_link_libraries(dantes_core PRIVATE simdjson::simdjson)

# DANTES_GIT_SHA is recorded in every result. Pass -DDANTES_GIT_SHA=<sha> when building without a
# .git directory (e.g. in a Docker build); otherwise it is read from git at configure time.
set(DANTES_GIT_SHA "" CACHE STRING "Commit recorded as dantes_version in results")
if(NOT DANTES_GIT_SHA)
  find_package(Git QUIET)
  if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse HEAD
      WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
      OUTPUT_VARIABLE dantes_sha OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE dantes_sha_rc ERROR_QUIET)
    if(dantes_sha_rc EQUAL 0)
      set(DANTES_GIT_SHA "${dantes_sha}")
    endif()
  endif()
endif()
if(NOT DANTES_GIT_SHA)
  set(DANTES_GIT_SHA "unknown")
endif()
set_source_files_properties(result_writer.cpp PROPERTIES
  COMPILE_DEFINITIONS "DANTES_GIT_SHA=\"${DANTES_GIT_SHA}\"")
# Re-run configure when HEAD moves so the recorded commit does not go stale.
if(EXISTS ${PROJECT_SOURCE_DIR}/.git/HEAD)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/.git/HEAD)
endif()
