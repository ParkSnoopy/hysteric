cmake_minimum_required(VERSION 3.21)

# Stop before packaging if a prerequisite fails.
function(run)
  execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

foreach(dep ngtcp2 nghttp3 wolfssl)
  if(NOT EXISTS "vendor/${dep}/CMakeLists.txt")
    run(git submodule update --init vendor/${dep})
  endif()
endforeach()
if(NOT EXISTS vendor/nghttp3/lib/sfparse/sfparse.c)
  run(git
      -C
      vendor/nghttp3
      submodule
      update
      --init
      lib/sfparse)
endif()

set(BUILD_DIR build/openwrt-armv7)
run(${CMAKE_COMMAND}
    -S
    .
    -B
    ${BUILD_DIR}
    -G
    Ninja
    --toolchain
    cmake/openwrt-armv7.cmake
    -DCMAKE_BUILD_TYPE=MinSizeRel)
run(${CMAKE_COMMAND} --build ${BUILD_DIR} --target hysteric)

if(NOT DEFINED ENV{IMAGEBUILDER})
  set(VERSION 25.12.6)
  set(ARCHIVE openwrt-imagebuilder-${VERSION}-armsr-armv7.Linux-x86_64.tar.zst)
  set(URL https://downloads.openwrt.org/releases/${VERSION}/targets/armsr/armv7)
  set(HASH 6109c6719b04a62dfc244e0a9754ed7e06dfb7d45f9dad8bdd40d57d08527ee2)
  file(MAKE_DIRECTORY build/25/ib)
  file(
    DOWNLOAD "${URL}/${ARCHIVE}" "build/25/${ARCHIVE}"
    EXPECTED_HASH SHA256=${HASH}
    TLS_VERIFY ON)
  run(tar -xf build/25/${ARCHIVE} -C build/25/ib --strip-components=1)
endif()
run(make -C openwrt all)
