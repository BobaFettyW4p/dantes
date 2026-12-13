# Add an app: create apps/<name>/main.cpp and add one line here:
#   dantes_add_app(<name>)
# The binary is named dantes-<name>. Link extra libraries with target_link_libraries afterwards.
function(dantes_add_app name)
  add_executable(dantes-${name} ${name}/main.cpp)
  target_link_libraries(dantes-${name} PRIVATE dantes::core dantes_options)
endfunction()

dantes_add_app(bt)
dantes_add_app(aggregate)
# dantes-backfill and dantes-bars arrive in D3 and D4.
