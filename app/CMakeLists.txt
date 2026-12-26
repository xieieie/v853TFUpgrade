file(GLOB_RECURSE NEWUPGRADE_SOURCES "*.cpp" "*.c")
add_library(newUpgrade_lib STATIC ${NEWUPGRADE_SOURCES})