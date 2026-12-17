set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR armv7)
set(WOLFSSL_REPRODUCIBLE_BUILD
    yes
    CACHE STRING "")
include(${CMAKE_CURRENT_LIST_DIR}/musl.cmake)
set(CMAKE_C_COMPILER zig cc -target thumb-linux-musleabi -mcpu=cortex_a9
                     -mfloat-abi=soft)
# Keep the archiver and linker on Zig's LLVM version for LTO bitcode.
set(CMAKE_C_CREATE_STATIC_LIBRARY "<CMAKE_COMMAND> -E rm -f <TARGET>"
                                  "zig ar rcsD <TARGET> <LINK_FLAGS> <OBJECTS>")
add_compile_options($<$<CONFIG:MinSizeRel>:-flto>)
add_link_options($<$<CONFIG:MinSizeRel>:-flto>)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
