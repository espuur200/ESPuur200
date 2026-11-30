# libopus (third_party/opus, BSD 3-clause) for the desktop build and the
# ESP-IDF component: the source lists come from libopus's own .mk files, so
# a newer release drops in. Fixed point everywhere, so that the desktop
# encodes as the device does; no float API, no DNN extensions, no
# platform-specific code.
#
#   e200_opus_sources(<out-var>)     the .c files, absolute
#   E200_OPUS_INCLUDE_DIRS           include directories
#   E200_OPUS_DEFINITIONS            compile definitions

get_filename_component(E200_OPUS_DIR ${CMAKE_CURRENT_LIST_DIR}/../third_party/opus ABSOLUTE)

function(_e200_opus_list mk var out)
  file(READ ${E200_OPUS_DIR}/${mk} text)
  string(REGEX REPLACE "\\\\\n" " " text "${text}")
  string(REGEX MATCH "(^|\n)${var} = ([^\n]*)" m "${text}")
  string(REGEX REPLACE "[ \t]+" ";" files "${CMAKE_MATCH_2}")
  set(abs "")
  foreach(f ${files})
    if(f)
      list(APPEND abs ${E200_OPUS_DIR}/${f})
    endif()
  endforeach()
  set(${out} ${abs} PARENT_SCOPE)
endfunction()

function(e200_opus_sources out)
  _e200_opus_list(celt_sources.mk CELT_SOURCES celt)
  _e200_opus_list(silk_sources.mk SILK_SOURCES silk)
  _e200_opus_list(silk_sources.mk SILK_SOURCES_FIXED silk_fixed)
  _e200_opus_list(opus_sources.mk OPUS_SOURCES opus)
  set(${out} ${celt} ${silk} ${silk_fixed} ${opus} PARENT_SCOPE)
endfunction()

set(E200_OPUS_INCLUDE_DIRS
  ${E200_OPUS_DIR}/include ${E200_OPUS_DIR}/celt ${E200_OPUS_DIR}/silk
  ${E200_OPUS_DIR}/silk/fixed ${E200_OPUS_DIR}/src)
set(E200_OPUS_DEFINITIONS OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API USE_ALLOCA HAVE_ALLOCA_H
  "PACKAGE_VERSION=\"1.5.2\"")
