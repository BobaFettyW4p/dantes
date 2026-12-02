cmake_minimum_required(VERSION 3.25)

project(dantes
  VERSION 0.1.0
  DESCRIPTION "Crypto backtester built on cratchet::core"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(DANTES_BUILD_TESTS "Build unit tests" ON)
option(DANTES_BUILD_BENCH "Build microbenchmarks" ON)
option(DANTES_WERROR "Treat compiler warnings as errors" OFF)
set(DANTES_SANITIZERS "" CACHE STRING
    "Comma-separated sanitizers to enable, e.g. address,undefined or thread")

# Deliberately no -march=native: dev runs on aarch64, CI on x86_64.

# Interface target carrying warnings and sanitizer flags for every dantes target.
add_library(dantes_options INTERFACE)
target_compile_options(dantes_options INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
if(DANTES_WERROR)
  target_compile_options(dantes_options INTERFACE -Werror)
endif()
if(DANTES_SANITIZERS)
  target_compile_options(dantes_options INTERFACE
    -fsanitize=${DANTES_SANITIZERS} -fno-omit-frame-pointer)
  target_link_options(dantes_options INTERFACE -fsanitize=${DANTES_SANITIZERS})
  if(DANTES_SANITIZERS MATCHES "undefined")
    target_compile_options(dantes_options INTERFACE -fno-sanitize-recover=undefined)
  endif()
endif()

find_package(cratchet CONFIG REQUIRED)

add_subdirectory(src)
add_subdirectory(apps)

if(DANTES_BUILD_BENCH)
  add_subdirectory(bench)
endif()

if(DANTES_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
