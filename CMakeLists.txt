cmake_minimum_required(VERSION 3.21)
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
