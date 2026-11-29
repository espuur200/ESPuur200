# The abstraction layer and the enabled libraries, from research/decmath.
get_filename_component(R ${COMPONENT_DIR}/../../../.. ABSOLUTE)
set(TP ${R}/third_party)
set(CORE ${R}/../../core)

set(srcs ${R}/src/dm.c ${R}/src/generic.c ${R}/src/backends.c ${R}/src/dm_proto.c)
set(incs ${R}/include ${R}/benchmarks)
set(defs "")
set(lib_srcs "")

if(CONFIG_DM_E200)
  list(APPEND srcs ${R}/src/backends/backend_e200.c)
  list(APPEND lib_srcs ${CORE}/src/dec.c ${CORE}/src/decmath.c)
  list(APPEND incs ${CORE}/include)
  list(APPEND defs DM_HAVE_E200)
endif()
if(CONFIG_DM_DOUBLE)
  list(APPEND srcs ${R}/src/backends/backend_double.c)
  list(APPEND defs DM_HAVE_DOUBLE)
endif()
if(CONFIG_DM_DECNUMBER)
  list(APPEND srcs ${R}/src/backends/backend_decnumber.c)
  list(APPEND lib_srcs ${TP}/decnumber/decNumber.c ${TP}/decnumber/decContext.c)
  list(APPEND incs ${TP}/decnumber)
  list(APPEND defs DM_HAVE_DECNUMBER)
endif()
if(CONFIG_DM_INTEL)
  include(${R}/cmake/intel_sources.cmake)
  list(TRANSFORM INTEL_SRC_FILES PREPEND ${TP}/intel/LIBRARY/)
  list(TRANSFORM INTEL_F128_FILES PREPEND ${TP}/intel/LIBRARY/)
  list(APPEND srcs ${R}/src/backends/backend_intel.c)
  list(APPEND lib_srcs ${INTEL_SRC_FILES} ${INTEL_F128_FILES})
  list(APPEND incs ${TP}/intel/LIBRARY/src)
  list(APPEND defs DM_HAVE_INTEL)
endif()
if(CONFIG_DM_MPDEC)
  file(READ ${TP}/mpdecimal/libmpdec/mpdecimal.h.in MPD_H)
  string(REPLACE "@MPD_HEADER_CONFIG@"
    "#define MPD_CONFIG_32 1\n#ifndef CONFIG_32\n  #define CONFIG_32\n#endif\n#ifndef ANSI\n  #define ANSI\n#endif"
    MPD_H "${MPD_H}")
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/mpdec_gen/mpdecimal.h "${MPD_H}")
  foreach(f basearith context constants convolute crt mpdecimal mpsignal difradix2 fnt fourstep io mpalloc
            numbertheory sixstep transpose)
    list(APPEND lib_srcs ${TP}/mpdecimal/libmpdec/${f}.c)
  endforeach()
  list(APPEND srcs ${R}/src/backends/backend_mpdec.c)
  list(APPEND incs ${CMAKE_CURRENT_BINARY_DIR}/mpdec_gen ${TP}/mpdecimal/libmpdec)
  list(APPEND defs DM_HAVE_MPDEC)
endif()
if(CONFIG_DM_MAPM)
  file(GLOB mapm_srcs ${TP}/mapm/mapm*.c)
  list(APPEND srcs ${R}/src/backends/backend_mapm.c)
  list(APPEND lib_srcs ${mapm_srcs})
  list(APPEND incs ${TP}/mapm)
  list(APPEND defs DM_HAVE_MAPM)
endif()

idf_component_register(SRCS ${srcs} ${lib_srcs} INCLUDE_DIRS ${incs} PRIV_INCLUDE_DIRS ${R}/src)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${defs} DM_DECNUM_DIGITS=${CONFIG_DM_DECNUM_DIGITS})
# Third-party code is built as it comes, without the project's warnings.
# They predate C23 (ESP-IDF 6.1 builds gnu23 with GCC 15): gnu17.
set_source_files_properties(${lib_srcs} PROPERTIES COMPILE_OPTIONS "-w;-std=gnu17")
if(CONFIG_DM_INTEL)
  # 32-bit little-endian: DPML's ix86 settings (BITS_PER_LONG 32, 64-bit
  # words through long long). -fwrapv: see the host CMakeLists.
  target_compile_definitions(${COMPONENT_LIB} PRIVATE DECIMAL_CALL_BY_REFERENCE=0 DECIMAL_GLOBAL_ROUNDING=0
    DECIMAL_GLOBAL_EXCEPTION_FLAGS=0 USE_COMPILER_F128_TYPE=0 USE_COMPILER_F80_TYPE=0)
  set_source_files_properties(${INTEL_F128_FILES} PROPERTIES COMPILE_DEFINITIONS "USE_NATIVE_QUAD_TYPE=0;ia32;linux;gcc;MINIMAL_SILENT_MODE_EXCEPTION_HANDLER"
                              COMPILE_OPTIONS "-w;-std=gnu17;-fwrapv")
  # bid*_pow.c call abs() without <stdlib.h>: an error since GCC 14.
  set_source_files_properties(${INTEL_SRC_FILES} PROPERTIES COMPILE_OPTIONS "-w;-std=gnu17;-fwrapv;-include;stdlib.h")
endif()
