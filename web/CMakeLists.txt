# The web demo: the core and a hardware layer for the browser, built with
# Emscripten into one folder that any static web server can serve (README.md).
#
#   emcmake cmake -S web -B build-web && cmake --build build-web -j
cmake_minimum_required(VERSION 3.16)
project(esp200_web C)

if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "Configure this folder with Emscripten: emcmake cmake -S web -B build-web")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON) # EM_JS
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
include(../cmake/e200core.cmake)
include(../cmake/opus.cmake)
e200_core_sources(E200_CORE_SOURCES)
e200_core_fonts(${CMAKE_CURRENT_BINARY_DIR}/gen E200_FONT_SOURCES)

e200_opus_sources(E200_OPUS_SOURCES)
add_library(e200opus STATIC ${E200_OPUS_SOURCES})
target_include_directories(e200opus PUBLIC ${E200_OPUS_DIR}/include
                           PRIVATE ${E200_OPUS_INCLUDE_DIRS})
target_compile_definitions(e200opus PRIVATE ${E200_OPUS_DEFINITIONS})
target_compile_options(e200opus PRIVATE -w)

# (Emscripten warns about <sys/poll.h>, which ESP-IDF needs.)
set(E200_WARNINGS -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion "-Wno-#warnings")
add_library(e200core STATIC ${E200_CORE_SOURCES} ${E200_FONT_SOURCES})
target_include_directories(e200core PUBLIC ${E200_CORE_INCLUDE_DIR})
target_compile_definitions(e200core PUBLIC E200_FB_GREY2=1)
target_compile_options(e200core PRIVATE ${E200_WARNINGS})
target_link_libraries(e200core PUBLIC e200opus)

# No -pthread: threads in a page need response headers that static hosts
# such as GitHub Pages cannot send. Emscripten's pthread_create then fails,
# which the core takes as "cannot start" for its network and audio workers.
add_executable(espuur200 web_hal.c)
target_link_libraries(espuur200 PRIVATE e200core)
target_compile_options(espuur200 PRIVATE ${E200_WARNINGS})
# Names in ASCII only: the embedder makes assembler symbols of them.
set(NOTES ${CMAKE_CURRENT_SOURCE_DIR}/notes)
target_link_options(espuur200 PRIVATE
  -sMODULARIZE -sEXPORT_ES6 -sEXPORT_NAME=createESPuur200 -sENVIRONMENT=web,node
  -sALLOW_MEMORY_GROWTH -sSTACK_SIZE=1MB -sFORCE_FILESYSTEM
  -sEXPORTED_RUNTIME_METHODS=ccall,FS,HEAPU8
  "SHELL:--embed-file ${NOTES}@/notes")
file(GLOB_RECURSE NOTE_FILES CONFIGURE_DEPENDS ${NOTES}/*)
set_target_properties(espuur200 PROPERTIES SUFFIX .mjs LINK_DEPENDS "${NOTE_FILES}"
                      RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/site)

# The page beside it, with the licences of all that is in the site, and the
# dictionary, compressed, when the desktop build has made one (without it
# Japanese input gives kana only).
set(E200_DICT ${CMAKE_CURRENT_SOURCE_DIR}/../build/dict.bin CACHE FILEPATH
    "The conversion dictionary the desktop build made")
set(LICENCES ${CMAKE_CURRENT_BINARY_DIR}/gen/licences.html)
set(LICENCES_ARGS --emscripten ${EMSCRIPTEN_ROOT_PATH})
if(NOT EXISTS ${E200_DICT} AND NOT EXISTS ${CMAKE_CURRENT_BINARY_DIR}/site/dict.bin.gz)
  list(APPEND LICENCES_ARGS --no-dictionary)
endif()
add_custom_target(webpage ALL
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/licences.py ${LICENCES_ARGS} ${LICENCES}
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR} -DSITE=${CMAKE_CURRENT_BINARY_DIR}/site
          -DLICENCES=${LICENCES} -P ${CMAKE_CURRENT_SOURCE_DIR}/page.cmake
  COMMENT "Copying the page"
  VERBATIM)
add_dependencies(webpage espuur200)
if(EXISTS ${E200_DICT})
  set(DICT_GZ ${CMAKE_CURRENT_BINARY_DIR}/site/dict.bin.gz)
  add_custom_command(
    OUTPUT ${DICT_GZ}
    COMMAND ${Python3_EXECUTABLE} -c
            "import gzip,sys;open(sys.argv[2],'wb').write(gzip.compress(open(sys.argv[1],'rb').read(),9,mtime=0))"
            ${E200_DICT} ${DICT_GZ}
    DEPENDS ${E200_DICT}
    COMMENT "Compressing the conversion dictionary"
    VERBATIM)
  add_custom_target(webdict ALL DEPENDS ${DICT_GZ})
else()
  message(WARNING "No dictionary at ${E200_DICT}: Japanese input will give kana only. "
                  "Build the desktop version first, with tools/fetch_mozc.py's sources.")
endif()
