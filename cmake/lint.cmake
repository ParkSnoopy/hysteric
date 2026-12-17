cmake_minimum_required(VERSION 3.21)

find_program(CLANG clang REQUIRED)
find_program(TIDY clang-tidy REQUIRED)
find_program(FORMAT clang-format REQUIRED)
execute_process(COMMAND ${TIDY} --verify-config COMMAND_ERROR_IS_FATAL ANY)

# Generate native compile commands and dependency headers without linking.
set(BUILD_DIR build/lint)
execute_process(
  COMMAND
    ${CMAKE_COMMAND} -S . -B ${BUILD_DIR} -G Ninja -DCMAKE_C_COMPILER=${CLANG}
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON COMMAND_ERROR_IS_FATAL ANY)

file(GLOB SOURCES src/*.c)
file(GLOB HEADERS src/*.h)
execute_process(COMMAND ${FORMAT} --dry-run --Werror ${SOURCES} ${HEADERS}
                        COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${TIDY} -p ${BUILD_DIR} ${SOURCES}
                        COMMAND_ERROR_IS_FATAL ANY)
