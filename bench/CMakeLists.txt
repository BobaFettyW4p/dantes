add_executable(bar_store_bench bar_store_bench.cpp)
target_link_libraries(bar_store_bench PRIVATE dantes::core dantes_options)
