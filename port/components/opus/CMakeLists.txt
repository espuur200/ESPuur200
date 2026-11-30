# libopus (third_party/opus) as an ESP-IDF component, with the desktop
# build's settings (cmake/opus.cmake): fixed point, no float API. Its
# scratch arrays are on the caller's stack (USE_ALLOCA): the thread that
# encodes needs room for them (recorder.c, E200_RECORDER_STACK).
set(opus_srcs "")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
  include(${CMAKE_CURRENT_LIST_DIR}/../../../cmake/opus.cmake)
  e200_opus_sources(opus_srcs)
endif()

idf_component_register(
  SRCS ${opus_srcs}
  INCLUDE_DIRS ../../../third_party/opus/include)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
  target_include_directories(${COMPONENT_LIB} PRIVATE ${E200_OPUS_INCLUDE_DIRS})
  target_compile_definitions(${COMPONENT_LIB} PRIVATE ${E200_OPUS_DEFINITIONS})
  # libopus's own code, not held to the project's warnings; speed over size.
  target_compile_options(${COMPONENT_LIB} PRIVATE -w -O2)
endif()
