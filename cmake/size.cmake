# Never exceed 1.5MiB in any configuration without explicit user permission.
file(SIZE "${CMAKE_ARGV3}" bytes)
if(bytes GREATER 1572864)
  file(REMOVE "${CMAKE_ARGV3}")
  message(FATAL_ERROR "Executable exceeds 1.5MiB (${bytes} bytes).")
elseif(bytes GREATER_EQUAL 1048576)
  message(WARNING "Executable size is ${bytes} bytes. Aim for under 1MiB.")
endif()
