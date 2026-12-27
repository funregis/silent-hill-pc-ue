# Build on a Mac for the other CPU: SH_MACOS_ARCH in the environment names it (arm64 or x86_64). Apple's compiler
# and SDK hold both.
#
#   export SH_MACOS_ARCH=arm64
#   tools/macos-deps/build.sh
#   cmake -G Ninja -B build -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/macos.cmake -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON

if(NOT DEFINED ENV{SH_MACOS_ARCH})
    message(FATAL_ERROR "SH_MACOS_ARCH is not set (arm64 or x86_64)")
endif()

set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_VERSION "${CMAKE_HOST_SYSTEM_VERSION}")
set(CMAKE_SYSTEM_PROCESSOR "$ENV{SH_MACOS_ARCH}")
set(CMAKE_OSX_ARCHITECTURES "$ENV{SH_MACOS_ARCH}" CACHE STRING "")
