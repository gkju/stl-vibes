# Applies the shim to a whole project without editing it:
#
#   cmake -S project -B build -DCMAKE_PROJECT_INCLUDE=/path/to/stl-vibes/shim/inject.cmake
#
# CMake runs this after every project() call. It builds the kernels once, then
# adds the headers and the archive to everything compiled or linked as C++. No
# target is involved, so nothing leaks into the project's exported targets.
if(NOT CMAKE_CXX_COMPILER)
  return() # C only so far. A later project() call may enable C++.
endif()

set(vibes_shim_build "${CMAKE_BINARY_DIR}/vibes-shim")
set(vibes_shim_archive "${vibes_shim_build}/libvibes_shim.a")

get_property(vibes_shim_ready GLOBAL PROPERTY VIBES_SHIM_READY)
if(NOT vibes_shim_ready)
  set_property(GLOBAL PROPERTY VIBES_SHIM_READY 1)
  message(STATUS "vibes shim: building the kernels in ${vibes_shim_build}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}" -B "${vibes_shim_build}"
      -G "${CMAKE_GENERATOR}" "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
      "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
    RESULT_VARIABLE vibes_shim_result OUTPUT_VARIABLE vibes_shim_output ERROR_VARIABLE vibes_shim_output)
  if(vibes_shim_result EQUAL 0)
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${vibes_shim_build}" --config Release
      RESULT_VARIABLE vibes_shim_result OUTPUT_VARIABLE vibes_shim_output ERROR_VARIABLE vibes_shim_output)
  endif()
  if(NOT vibes_shim_result EQUAL 0)
    message(WARNING "vibes shim: the kernels did not build, so nothing is replaced\n${vibes_shim_output}")
  elseif(NOT EXISTS "${vibes_shim_archive}")
    message(STATUS "vibes shim: this compiler or target is not supported, so nothing is replaced")
  endif()
endif()

if(EXISTS "${vibes_shim_archive}" AND NOT "${CMAKE_CXX_STANDARD_LIBRARIES}" MATCHES "libvibes_shim")
  list(APPEND CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/include")
  string(APPEND CMAKE_CXX_STANDARD_LIBRARIES " \"${vibes_shim_archive}\"")
endif()
