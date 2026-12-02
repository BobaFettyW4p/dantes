# Placeholder translation unit so the static library has a source; real code starts in D2.
add_library(dantes_core STATIC dantes_core.cpp)
add_library(dantes::core ALIAS dantes_core)

target_include_directories(dantes_core PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dantes_core
  PUBLIC cratchet::core
  PRIVATE dantes_options)
