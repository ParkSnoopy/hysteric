set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR armv7)
set(WOLFSSL_REPRODUCIBLE_BUILD
    yes
    CACHE STRING "")
include(${CMAKE_CURRENT_LIST_DIR}/musl.cmake)
set(CMAKE_C_COMPILER zig cc -target arm-linux-musleabi -mcpu=cortex_a9
                     -mfloat-abi=soft)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
