set(BUILD_SHARED_LIBS
    OFF
    CACHE BOOL "")
set(BUILD_TESTING
    OFF
    CACHE BOOL "")
set(ENABLE_SHARED_LIB
    OFF
    CACHE BOOL "")
set(ENABLE_LIB_ONLY
    ON
    CACHE BOOL "")
set(ENABLE_OPENSSL
    OFF
    CACHE BOOL "")
set(WOLFSSL_QUIC
    yes
    CACHE STRING "")
set(WOLFSSL_SESSION_TICKET
    yes
    CACHE STRING "")
set(WOLFSSL_AESECB
    yes
    CACHE STRING "")
set(WOLFSSL_EXAMPLES
    no
    CACHE STRING "")
set(WOLFSSL_CRYPT_TESTS
    no
    CACHE STRING "")
set(WOLFSSL_MLKEM
    no
    CACHE STRING "")
set(WOLFSSL_SINGLE_THREADED
    yes
    CACHE STRING "")
add_compile_options(-ffunction-sections -fdata-sections
                    -fstack-protector-strong)
add_subdirectory(vendor/wolfssl EXCLUDE_FROM_ALL)
add_subdirectory(vendor/ngtcp2 EXCLUDE_FROM_ALL)
# Both upstream projects define a global target named check.
set(PROJECT_VERSION 1.19.0)
set(PACKAGE_VERSION ${PROJECT_VERSION})
set(PACKAGE_VERSION_NUM 0x011300)
configure_file(vendor/nghttp3/lib/includes/nghttp3/version.h.in
               vendor/nghttp3/lib/includes/nghttp3/version.h @ONLY)
add_subdirectory(vendor/nghttp3/lib EXCLUDE_FROM_ALL)
target_compile_definitions(nghttp3_static PRIVATE HAVE_ARPA_INET_H)
unset(PROJECT_VERSION)
target_include_directories(
  nghttp3_static SYSTEM
  INTERFACE $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/vendor/nghttp3/lib/includes>
            $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/vendor/nghttp3/lib/includes>)
add_library(transport STATIC vendor/ngtcp2/crypto/shared.c
                             vendor/ngtcp2/crypto/wolfssl/wolfssl.c)
target_include_directories(
  transport
  PRIVATE vendor/ngtcp2/crypto vendor/ngtcp2/lib
  PUBLIC vendor/ngtcp2/crypto/includes)
target_link_libraries(transport PUBLIC ngtcp2_static wolfssl)
foreach(dep wolfssl ngtcp2_static nghttp3_static transport)
  target_compile_options(${dep} PRIVATE -Os -g0)
endforeach()
