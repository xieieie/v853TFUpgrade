file(GLOB_RECURSE DEPENDENCIES_SOURCES "*.cpp" "*.c")
add_library(dependencies_lib STATIC ${DEPENDENCIES_SOURCES})