add_library(dantes_core STATIC
  binary_bar_store.cpp
  coinbase_rest.cpp
  fixed.cpp)
add_library(dantes::core ALIAS dantes_core)

target_include_directories(dantes_core PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dantes_core
  PUBLIC cratchet::core
  PRIVATE dantes_options)
