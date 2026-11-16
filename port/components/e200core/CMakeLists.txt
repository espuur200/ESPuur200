# The portable core as an ESP-IDF component. The source list and the font
# generation come from cmake/e200core.cmake, the same file the desktop build
# uses, so both builds compile exactly the same core.

set(e200_srcs "")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
  # ESP-IDF's own Python, which has nothing extra installed; bdf2c.py only
  # needs the standard library.
  set(Python3_EXECUTABLE ${PYTHON})
  include(${CMAKE_CURRENT_LIST_DIR}/../../../cmake/e200core.cmake)
  e200_core_sources(core_srcs)
  e200_core_fonts(${CMAKE_CURRENT_BINARY_DIR}/gen font_srcs)
  set(e200_srcs ${core_srcs} ${font_srcs})
endif()

idf_component_register(
  SRCS ${e200_srcs}
  INCLUDE_DIRS ../../../core/include
  # Sockets and name lookup (net.c), threads (complete.c, ssh.c), files,
  # folders and poll() (buf.c, vault.c, net.c).
  REQUIRES lwip pthread vfs)

# The desktop build's warnings, so that the core stays clean on both
# compilers; ESP-IDF already adds -Wall and -Werror. -Wpedantic is left out
# because ESP-IDF's own libc headers use #include_next. C11 as on the
# desktop; the GNU flavour because those headers need it.
target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)

# One log line per completion or conversion request, with its timings
# (complete.c), and per conversion with the dictionary's reads (kkc.c, dict.c),
# for the measurements of steps 13f and 13g.
target_compile_definitions(${COMPONENT_LIB} PRIVATE E200_COMPLETE_TRACE E200_KKC_TRACE)
