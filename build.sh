#!/bin/bash
# SDUpgrade/build.sh
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
OUTPUT_DIR="${SCRIPT_DIR}/output"

PROJECT_NAME="SDUpgrade"

TOOLCHAIN_PATH="${SCRIPT_DIR}/toolchain-sunxi-musl/toolchain/bin"
TOOLCHAIN_PREFIX="arm-openwrt-linux-muslgnueabi-"

if [ "$1" = "clean" ]; then
    echo "Cleaning build directory..."
    rm -rf ${BUILD_DIR} ${OUTPUT_DIR}
    exit 0
fi

mkdir -p ${BUILD_DIR}
mkdir -p ${OUTPUT_DIR}

cd ${BUILD_DIR}

echo "Configuring CMake with cross-compilation..."
cmake .. \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=${OUTPUT_DIR} \
    -DCMAKE_C_COMPILER=${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}gcc \
    -DCMAKE_CXX_COMPILER=${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}g++

echo "Building project..."
make -j$(nproc)

echo "Installing to ${OUTPUT_DIR}..."
make install

if [ -f "${OUTPUT_DIR}/bin/${PROJECT_NAME}" ]; then
    echo "Creating stripped version..."
    ${TOOLCHAIN_PATH}/${TOOLCHAIN_PREFIX}strip \
        "${OUTPUT_DIR}/bin/${PROJECT_NAME}" \
        -o "${OUTPUT_DIR}/bin/${PROJECT_NAME}_stripped"
fi

echo "Build completed!"
echo "Binary location: ${OUTPUT_DIR}/bin/${PROJECT_NAME}"