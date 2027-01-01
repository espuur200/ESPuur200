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
  REQUIRES lwip pthread vfs opus)

# The framebuffer's format, which a board's build chooses (its own
# Kconfig, ADR-0006): only that one is compiled. Public, so that every
# component including fb.h sees the same.
if(CONFIG_ESP200_FB_RGB565)
  target_compile_definitions(${COMPONENT_LIB} PUBLIC E200_FB_RGB565=1)
else()
  target_compile_definitions(${COMPONENT_LIB} PUBLIC E200_FB_GREY2=1)
endif()

# The desktop build's warnings, so that the core stays clean on both
# compilers; ESP-IDF already adds -Wall and -Werror. -Wpedantic is left out
# because ESP-IDF's own libc headers use #include_next. C11 as on the
# desktop; the GNU flavour because those headers need it.
target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)

# One log line per completion or conversion request, with its timings
# (complete.c), and per conversion with the dictionary's reads (kkc.c, dict.c),
# for the measurements of steps 13f and 13g; per Filer listing and job
# (app_filer.c), counts and times only, for step 19.
target_compile_definitions(${COMPONENT_LIB} PRIVATE E200_COMPLETE_TRACE E200_CHAT_TRACE E200_SPEECH_TRACE E200_KKC_TRACE E200_FILER_TRACE E200_CALC_TRACE)

# The SSH worker's stack (ssh.c), in internal RAM, as it writes the
# known-hosts file to flash. The pthread default (8 KB, sdkconfig.defaults)
# is sized for TLS; libssh2's key exchange and login go deeper. A first
# figure, to be set from the margin hal_ssh.c logs.
target_compile_definitions(${COMPONENT_LIB} PRIVATE E200_SSH_STACK=16384)
# The currency rates' worker (fx.c): one GET over TLS, whose handshake with
# the ECB took 6.5 KB of the 8 KB default (2026-11-28). Only while a fetch
# runs.
target_compile_definitions(${COMPONENT_LIB} PRIVATE E200_FX_STACK=12288)
# The capture sender (upload.c) keeps the pthread default: plain http to the
# Hub inside the tailnet needs little. A Hub over https would want the rate
# fetch's 12 KB (E200_UPLOAD_STACK).
# A key that ends idle brings Wi-Fi back (power.c), and the tailnet joins
# again some 15 s later: Enter on the connect screen keeps trying that long.
target_compile_definitions(${COMPONENT_LIB} PRIVATE E200_SSH_CONNECT_RETRY_MS=30000)
