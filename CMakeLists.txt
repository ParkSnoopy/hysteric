cmake_minimum_required(VERSION 3.21)
# Project license: GPL-3.0-only. The hysteria submodule retains its MIT license.
project(hysteric LANGUAGES C)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE
      Debug
      CACHE STRING "Build type" FORCE)
endif()

add_executable(hysteric src/main.c)
set_target_properties(
  hysteric
  PROPERTIES C_STANDARD 23
             C_STANDARD_REQUIRED YES
             C_EXTENSIONS NO)

target_compile_options(
  hysteric
  PRIVATE -Wall
          -Wextra
          -Wpedantic
          -Wconversion
          -Wformat=2
          -Werror=format-security
          -fstack-protector-strong
          $<$<CONFIG:Debug>:-fsanitize=address,undefined>
          $<$<CONFIG:Debug>:-fno-sanitize-recover=all>
          $<$<CONFIG:Debug>:-fno-omit-frame-pointer>)
target_link_options(hysteric PRIVATE
                    $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
target_compile_definitions(
  hysteric
  PRIVATE $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:_FORTIFY_SOURCE=3>)

if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} -print-resource-dir
    OUTPUT_VARIABLE clang_resources
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  set_property(
    TARGET hysteric
    APPEND
    PROPERTY BUILD_RPATH "$<$<CONFIG:Debug>:${clang_resources}/lib/linux>")
  target_link_options(hysteric PRIVATE $<$<CONFIG:Debug>:-shared-libsan>
                      $<$<CONFIG:Debug>:-frtlib-add-rpath>)
endif()

add_custom_command(
  TARGET hysteric
  POST_BUILD
  COMMENT "Check executable size"
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/size.cmake
          $<TARGET_FILE:hysteric>
  VERBATIM)
