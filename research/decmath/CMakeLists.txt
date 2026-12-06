# Decimal math engine study: a project of its own, not part of the ESPuur200
# build. Run research/decmath/fetch.py first.
#
#   cmake -S research/decmath -B research/decmath/build
#   cmake --build research/decmath/build -j
#   ctest --test-dir research/decmath/build --output-on-failure
cmake_minimum_required(VERSION 3.16)
project(decmath C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(DM_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
option(DM_SANITIZE_THREAD "Build with ThreadSanitizer" OFF)
if(DM_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
if(DM_SANITIZE_THREAD)
  add_compile_options(-fsanitize=thread)
  add_link_options(-fsanitize=thread)
endif()

set(TP ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../core)
if(NOT EXISTS ${TP}/decnumber/decNumber.c)
  message(FATAL_ERROR "Run python3 research/decmath/fetch.py first")
endif()

# Our own code is held to the project's warnings; third-party code is not.
set(DM_WARN -Wall -Wextra -Wshadow)

# ---- incumbent: ESPuur200's engine, straight from core/src ------------------
add_library(e200dec STATIC ${CORE}/src/dec.c ${CORE}/src/decmath.c)
target_include_directories(e200dec PUBLIC ${CORE}/include)

# ---- decNumber -----------------------------------------------------------
add_library(decnumber STATIC ${TP}/decnumber/decNumber.c ${TP}/decnumber/decContext.c
                             ${TP}/decnumber/decDouble.c ${TP}/decnumber/decQuad.c)
target_include_directories(decnumber PUBLIC ${TP}/decnumber)
target_compile_options(decnumber PRIVATE -w)

# ---- libmpdec: the configured header for this target ---------------------
file(READ ${TP}/mpdecimal/libmpdec/mpdecimal.h.in MPD_H)
string(REPLACE "@MPD_HEADER_CONFIG@"
  "#if UINTPTR_MAX == UINT64_MAX\n  #define MPD_CONFIG_64 1\n  #ifndef CONFIG_64\n    #define CONFIG_64\n  #endif\n#else\n  #define MPD_CONFIG_32 1\n  #ifndef CONFIG_32\n    #define CONFIG_32\n  #endif\n#endif\n#ifndef ANSI\n  #define ANSI\n#endif"
  MPD_H "${MPD_H}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/mpdec_gen/mpdecimal.h "${MPD_H}")
set(MPD_SRC basearith context constants convolute crt mpdecimal mpsignal difradix2 fnt fourstep io
            mpalloc numbertheory sixstep transpose)
list(TRANSFORM MPD_SRC PREPEND ${TP}/mpdecimal/libmpdec/)
list(TRANSFORM MPD_SRC APPEND .c)
add_library(mpdec STATIC ${MPD_SRC})
target_include_directories(mpdec PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/mpdec_gen ${TP}/mpdecimal/libmpdec)
target_compile_options(mpdec PRIVATE -w)

# ---- Intel BID -----------------------------------------------------------
include(cmake/intel_sources.cmake)
set(INTEL_DIR ${TP}/intel/LIBRARY)
list(TRANSFORM INTEL_SRC_FILES PREPEND ${INTEL_DIR}/)
list(TRANSFORM INTEL_F128_FILES PREPEND ${INTEL_DIR}/)
add_library(intelbid STATIC ${INTEL_SRC_FILES} ${INTEL_F128_FILES})
target_include_directories(intelbid PUBLIC ${INTEL_DIR}/src)
set(INTEL_DEFS DECIMAL_CALL_BY_REFERENCE=0 DECIMAL_GLOBAL_ROUNDING=0 DECIMAL_GLOBAL_EXCEPTION_FLAGS=0
               USE_COMPILER_F128_TYPE=0 USE_COMPILER_F80_TYPE=0 LINUX efi2)
target_compile_definitions(intelbid PUBLIC ${INTEL_DEFS})
set_source_files_properties(${INTEL_F128_FILES} PROPERTIES COMPILE_DEFINITIONS "USE_NATIVE_QUAD_TYPE=0;linux;gcc;MINIMAL_SILENT_MODE_EXCEPTION_HANDLER")
# -fwrapv: bid*_pow.c negates INT_MIN (signed overflow, undefined); GCC 13 at
# -O2 and above turns that into an endless loop in bid64_pow. With -fwrapv
# the official readtest passes at -O3 (see docs/research.md).
target_compile_options(intelbid PRIVATE -w -fwrapv)

# ---- MAPM ----------------------------------------------------------------
file(GLOB MAPM_SRC ${TP}/mapm/mapm*.c)
add_library(mapm STATIC ${MAPM_SRC})
target_include_directories(mapm PUBLIC ${TP}/mapm)
target_compile_options(mapm PRIVATE -w)
target_link_libraries(mapm PUBLIC m)

# ---- the abstraction layer and its backends ------------------------------
add_library(dm STATIC
  src/dm.c src/generic.c src/backends.c src/dm_proto.c
  src/backends/backend_e200.c src/backends/backend_double.c src/backends/backend_decnumber.c
  src/backends/backend_intel.c src/backends/backend_mpdec.c src/backends/backend_mapm.c)
target_include_directories(dm PUBLIC include PRIVATE src)
target_compile_options(dm PRIVATE ${DM_WARN})
target_compile_definitions(dm PRIVATE DM_HAVE_E200 DM_HAVE_DOUBLE DM_HAVE_DECNUMBER DM_HAVE_INTEL
                                      DM_HAVE_MPDEC DM_HAVE_MAPM)
target_link_libraries(dm PUBLIC e200dec decnumber intelbid mpdec mapm m)

add_executable(dm_run tests/dm_run.c)
target_link_libraries(dm_run dm)
target_compile_options(dm_run PRIVATE ${DM_WARN})

add_executable(dm_bench benchmarks/bench.c benchmarks/bench_host.c)
target_link_libraries(dm_bench dm)
target_include_directories(dm_bench PRIVATE benchmarks)
target_compile_options(dm_bench PRIVATE ${DM_WARN})

find_package(Threads REQUIRED)
add_executable(thread_test tests/thread_test.c)
target_link_libraries(thread_test dm Threads::Threads)

enable_testing()
# The smoke test needs mpmath (the oracle): pass -DPython3_EXECUTABLE=... for a venv that has it.
find_package(Python3 COMPONENTS Interpreter)
execute_process(COMMAND ${Python3_EXECUTABLE} -c "import mpmath" RESULT_VARIABLE NO_MPMATH OUTPUT_QUIET ERROR_QUIET)
if(NO_MPMATH)
  message(WARNING "${Python3_EXECUTABLE} has no mpmath: the smoke test is not registered")
else()
  add_test(NAME smoke COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py
           --runner $<TARGET_FILE:dm_run> --smoke)
endif()
