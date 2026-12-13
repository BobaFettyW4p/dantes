add_library(dantes_core STATIC
  binary_bar_store.cpp
  broker.cpp
  data_source.cpp
  engine.cpp
  fixed.cpp
  metrics.cpp
  portfolio.cpp
  strategy.cpp
  strategies/sma_cross.cpp)
add_library(dantes::core ALIAS dantes_core)

target_include_directories(dantes_core PUBLIC ${PROJECT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dantes_core
  PUBLIC cratchet::core
  PRIVATE dantes_options)
