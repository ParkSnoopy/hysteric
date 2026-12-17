set(CMAKE_C_COMPILER musl-gcc)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
set(CMAKE_BUILD_TYPE
    MinSizeRel
    CACHE STRING "Build type")
