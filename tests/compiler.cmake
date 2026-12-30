# The flags that differ between compilers. Include this after project().
#   VIBES_ARCH      the -march of the vector builds. With MSVC, AVX2 or AVX512, and anything else is its default
#   VIBES_VECTOR    the flags for that
#   VIBES_WARNINGS  the warnings to ask for
set(VIBES_ARCH native CACHE STRING "The -march of the vector builds")
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  add_compile_options(/EHsc /bigobj /utf-8 /Zc:preprocessor /Zc:__cplusplus)
  add_link_options(/STACK:8388608) # As under Linux. Some tests nest calls thousands deep.
  set(VIBES_WARNINGS "")
  set(VIBES_VECTOR "")
  if(VIBES_ARCH MATCHES "^AVX(2|512)$")
    set(VIBES_VECTOR /arch:${VIBES_ARCH})
  endif()
else()
  set(VIBES_WARNINGS -Wall -Wextra)
  set(VIBES_VECTOR -march=${VIBES_ARCH})
endif()
