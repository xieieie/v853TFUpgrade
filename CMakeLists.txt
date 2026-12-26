if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

cmake_minimum_required(VERSION 3.10)
project(SDUpgrade VERSION 1.0.0 LANGUAGES C CXX)

set(TOOLCHAIN_PATH "${CMAKE_SOURCE_DIR}/toolchain-sunxi-musl/toolchain/bin")
set(TOOLCHAIN_PREFIX "arm-openwrt-linux-muslgnueabi-")

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER "${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}gcc")
set(CMAKE_CXX_COMPILER "${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}g++")
set(CMAKE_AR "${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}ar")
set(CMAKE_STRIP "${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}strip")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_options(
    -flto
    -Os
    -pipe
    -march=armv7-a
    -mtune=cortex-a7
    -mfpu=neon
    -fno-caller-saves
    -Wno-unused-result
    -mfloat-abi=hard
    -Wformat
    -Werror=format-security
    -fstack-protector
    -ffunction-sections
    -fdata-sections
    -Wl,-z,now
    -Wl,-z,relro
    -Wl,-z,stack-size=10485760
    -Wno-implicit-function-declaration
    -Wno-int-conversion
)

add_link_options(
    -flto
    -Wl,--gc-sections
    -Wl,-z,stack-size=10485760
)

add_definitions(-DAWCHIP=0x1886)

include_directories(
    ${CMAKE_SOURCE_DIR}/main
    ${CMAKE_SOURCE_DIR}/lvgl-gui
    ${CMAKE_SOURCE_DIR}/dependencies
    ${CMAKE_SOURCE_DIR}/app
    # ${CMAKE_SOURCE_DIR}/toolchain-sunxi-musl/toolchain/include/video
    # ${CMAKE_SOURCE_DIR}/toolchain-sunxi-musl/toolchain/include/linux
)

file(GLOB_RECURSE APP_SOURCES
    "${CMAKE_SOURCE_DIR}/main/*.cpp"
    "${CMAKE_SOURCE_DIR}/main/*.c"
    "${CMAKE_SOURCE_DIR}/dependencies/*.cpp"
    "${CMAKE_SOURCE_DIR}/dependencies/*.c"
    "${CMAKE_SOURCE_DIR}/app/*.c"
    # "${CMAKE_SOURCE_DIR}/app/*.cpp"
)

file(GLOB_RECURSE LVGL_CORE_SOURCES "${CMAKE_SOURCE_DIR}/lvgl-gui/lvgl/src/*.c")

set(LVGL_DRIVER_SOURCES
    ${CMAKE_SOURCE_DIR}/lvgl-gui/lv_drivers/display/sunxifb.c
    ${CMAKE_SOURCE_DIR}/lvgl-gui/lv_drivers/display/sunxig2d.c
    ${CMAKE_SOURCE_DIR}/lvgl-gui/lv_drivers/display/sunximem.c
)

set(LVGL_APP_SOURCES ${CMAKE_SOURCE_DIR}/lvgl-gui/lvgl_main.c)

list(APPEND APP_SOURCES ${LVGL_CORE_SOURCES} ${LVGL_DRIVER_SOURCES} ${LVGL_APP_SOURCES})

add_executable(${PROJECT_NAME} ${APP_SOURCES})

link_directories(
    ${CMAKE_SOURCE_DIR}/share_lib
)

message(STATUS "xxxxxxxChecking library directory: ${CMAKE_SOURCE_DIR}/share_lib")
file(GLOB SHARED_LIBS "${CMAKE_SOURCE_DIR}/share_lib/*.so")
message(STATUS "xxxxxxxFound shared libraries: ${SHARED_LIBS}")

target_link_libraries(${PROJECT_NAME} PRIVATE
    -lpthread
    -lrt
    -ldl
    -lm
    -lz
    ${CMAKE_SOURCE_DIR}/share_lib/libawion.so
)

install(TARGETS ${PROJECT_NAME} DESTINATION bin)