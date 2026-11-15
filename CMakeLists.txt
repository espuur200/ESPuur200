cmake_minimum_required(VERSION 3.16)
project(esp200 C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(E200_BUILD_SIM "Build the SDL2 desktop simulator" ON)
option(E200_BUILD_TESTS "Build the tests" ON)
option(E200_WERROR "Treat compiler warnings as errors" OFF)

set(E200_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
if(E200_WERROR)
  list(APPEND E200_WARNINGS -Werror)
endif()

# ---- Fonts: generate C sources from the Shinonome BDF files ----------------

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(E200_BDF_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/shinonome/bdf)
set(E200_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${E200_GEN_DIR})

function(e200_font px latin kana kanji)
  set(out ${E200_GEN_DIR}/font_shinonome${px}.c)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py
            --latin ${E200_BDF_DIR}/${latin}
            --kana ${E200_BDF_DIR}/${kana}
            --kanji ${E200_BDF_DIR}/${kanji}
            --name e200_font_shinonome${px}
            --output ${out}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py
            ${E200_BDF_DIR}/${latin} ${E200_BDF_DIR}/${kana} ${E200_BDF_DIR}/${kanji}
    COMMENT "Generating the ${px}-dot font"
    VERBATIM)
  set(E200_FONT_SOURCES ${E200_FONT_SOURCES} ${out} PARENT_SCOPE)
endfunction()

e200_font(12 shnm6x12a.bdf shnm6x12r.bdf shnmk12.bdf)
e200_font(14 shnm7x14a.bdf shnm7x14r.bdf shnmk14.bdf)
e200_font(16 shnm8x16a.bdf shnm8x16r.bdf shnmk16.bdf)

# The 10-dot font: Naga10, in the same three encodings as Shinonome. It has
# its own licence terms; see third_party/naga10/README.md.
set(out ${E200_GEN_DIR}/font_naga10.c)
set(E200_NAGA_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/naga10/knj10-1.1)
add_custom_command(
  OUTPUT ${out}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py
          --latin ${E200_NAGA_DIR}/5x10a.bdf --kana ${E200_NAGA_DIR}/5x10rk.bdf
          --kanji ${E200_NAGA_DIR}/knj10.bdf
          --name e200_font_naga10 --output ${out}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py ${E200_NAGA_DIR}/5x10a.bdf
          ${E200_NAGA_DIR}/5x10rk.bdf ${E200_NAGA_DIR}/knj10.bdf
  COMMENT "Generating the 10-dot font"
  VERBATIM)
list(APPEND E200_FONT_SOURCES ${out})

# The 8-dot font: Misaki Gothic 2nd, one Unicode BDF file holding both widths.
set(out ${E200_GEN_DIR}/font_misaki8.c)
set(E200_MISAKI_BDF ${CMAKE_CURRENT_SOURCE_DIR}/third_party/misaki/misaki_gothic_2nd.bdf)
add_custom_command(
  OUTPUT ${out}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py
          --unicode ${E200_MISAKI_BDF} --name e200_font_misaki8 --output ${out}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py ${E200_MISAKI_BDF}
  COMMENT "Generating the 8-dot font"
  VERBATIM)
list(APPEND E200_FONT_SOURCES ${out})

# ---- Dictionary for Japanese input -------------------------------------------

# The sources are not checked in: tools/fetch_mozc.py downloads them. Without
# them everything still builds, and Japanese input gives kana only.
set(E200_DICT_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mozc CACHE PATH
    "Folder with the Mozc-format dictionary sources")
set(E200_DICT ${CMAKE_CURRENT_BINARY_DIR}/dict.bin)
if(EXISTS ${E200_DICT_SOURCE}/connection_single_column.txt)
  file(GLOB E200_DICT_FILES CONFIGURE_DEPENDS
       ${E200_DICT_SOURCE}/dictionary*.txt ${E200_DICT_SOURCE}/suffix.txt)
  add_custom_command(
    OUTPUT ${E200_DICT}
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/mkdict.py
            --source ${E200_DICT_SOURCE} --output ${E200_DICT}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/mkdict.py ${E200_DICT_FILES}
            ${E200_DICT_SOURCE}/id.def ${E200_DICT_SOURCE}/connection_single_column.txt
    COMMENT "Building the conversion dictionary"
    VERBATIM)
  add_custom_target(e200dict ALL DEPENDS ${E200_DICT})
else()
  message(WARNING "The dictionary sources are not in ${E200_DICT_SOURCE}, so no "
                  "conversion dictionary is built and Japanese input gives kana "
                  "only. To get them: python3 tools/fetch_mozc.py")
endif()

# ---- Portable core ----------------------------------------------------------

add_library(e200core STATIC
  core/src/app_editor.c
  core/src/app_run.c
  core/src/app_term.c
  core/src/buf.c
  core/src/complete.c
  core/src/editor.c
  core/src/demo_render.c
  core/src/demo_run.c
  core/src/dict.c
  core/src/fb.c
  core/src/font.c
  core/src/ime.c
  core/src/ime_ui.c
  core/src/grid.c
  core/src/keys.c
  core/src/kkc.c
  core/src/llmconv.c
  core/src/layout.c
  core/src/markdown.c
  core/src/net.c
  core/src/profile.c
  core/src/romaji.c
  core/src/settings.c
  core/src/ssh.c
  core/src/term.c
  core/src/utf8.c
  core/src/vault.c
  ${E200_FONT_SOURCES})
target_include_directories(e200core PUBLIC core/include)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
target_link_libraries(e200core PUBLIC Threads::Threads)
target_compile_options(e200core PRIVATE ${E200_WARNINGS})

# ---- Desktop simulator ------------------------------------------------------

set(E200_HAVE_SIM OFF)
if(E200_BUILD_SIM)
  find_package(SDL2 QUIET)
  if(TARGET SDL2::SDL2)
    add_executable(esp200-sim sim/main.c sim/sim_hal.c)
    target_link_libraries(esp200-sim PRIVATE e200core SDL2::SDL2)
    target_compile_options(esp200-sim PRIVATE ${E200_WARNINGS})
    target_compile_definitions(esp200-sim PRIVATE E200_SIM_DICT="${E200_DICT}")
    set(E200_HAVE_SIM ON)

    # TLS for the completion requests. Without it the simulator still runs,
    # but it cannot reach an https endpoint such as OpenRouter.
    find_package(OpenSSL QUIET)
    if(TARGET OpenSSL::SSL)
      target_sources(esp200-sim PRIVATE sim/sim_tls.c)
      target_link_libraries(esp200-sim PRIVATE OpenSSL::SSL)
      target_compile_definitions(esp200-sim PRIVATE E200_SIM_TLS)
    else()
      message(WARNING "OpenSSL was not found, so the simulator is built without "
                      "https and text completion cannot reach OpenRouter. "
                      "On Ubuntu: sudo apt install libssl-dev")
    endif()

    # SSH for the terminal. Without it the terminal cannot connect.
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(LIBSSH2 QUIET IMPORTED_TARGET libssh2)
    endif()
    if(LIBSSH2_FOUND)
      target_sources(esp200-sim PRIVATE sim/sim_ssh.c)
      target_link_libraries(esp200-sim PRIVATE PkgConfig::LIBSSH2)
      target_compile_definitions(esp200-sim PRIVATE E200_SIM_SSH)
    else()
      message(WARNING "libssh2 was not found, so the simulator's terminal cannot "
                      "connect. On Ubuntu: sudo apt install libssh2-1-dev")
    endif()
  else()
    message(WARNING "SDL2 was not found, so the simulator will not be built. "
                    "On Ubuntu: sudo apt install libsdl2-dev")
  endif()
endif()

# ---- Tests ------------------------------------------------------------------

if(E200_BUILD_TESTS)
  enable_testing()

  add_executable(test_core tests/test_core.c)
  target_link_libraries(test_core PRIVATE e200core)
  target_compile_options(test_core PRIVATE ${E200_WARNINGS})
  add_test(NAME core COMMAND test_core)

  add_executable(test_editor tests/test_editor.c)
  target_link_libraries(test_editor PRIVATE e200core)
  target_compile_options(test_editor PRIVATE ${E200_WARNINGS})
  add_test(NAME editor COMMAND test_editor)

  add_executable(test_term tests/test_term.c)
  target_link_libraries(test_term PRIVATE e200core)
  target_compile_options(test_term PRIVATE ${E200_WARNINGS})
  add_test(NAME term COMMAND test_term)

  add_executable(test_vault tests/test_vault.c)
  target_link_libraries(test_vault PRIVATE e200core)
  target_compile_options(test_vault PRIVATE ${E200_WARNINGS})
  add_test(NAME vault COMMAND test_vault)

  # A small dictionary for the tests, made from tests/data/dict with blocks
  # small enough that it has several.
  set(E200_TEST_DICT ${CMAKE_CURRENT_BINARY_DIR}/test_dict.bin)
  set(E200_TEST_DICT_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/dict)
  add_custom_command(
    OUTPUT ${E200_TEST_DICT}
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/mkdict.py
            --source ${E200_TEST_DICT_SOURCE} --output ${E200_TEST_DICT} --block-size 96
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/mkdict.py
            ${E200_TEST_DICT_SOURCE}/dictionary00.txt ${E200_TEST_DICT_SOURCE}/id.def
            ${E200_TEST_DICT_SOURCE}/connection_single_column.txt
    COMMENT "Building the test dictionary"
    VERBATIM)
  add_custom_target(e200_test_dict DEPENDS ${E200_TEST_DICT})

  add_executable(test_complete tests/test_complete.c)
  target_link_libraries(test_complete PRIVATE e200core)
  target_compile_options(test_complete PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_complete PRIVATE E200_TEST_DICT="${E200_TEST_DICT}")
  add_dependencies(test_complete e200_test_dict)
  add_test(NAME complete COMMAND test_complete)
  set_tests_properties(complete PROPERTIES TIMEOUT 60)

  add_executable(test_ssh tests/test_ssh.c)
  target_link_libraries(test_ssh PRIVATE e200core)
  target_compile_options(test_ssh PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_ssh PRIVATE E200_TEST_DICT="${E200_TEST_DICT}")
  add_dependencies(test_ssh e200_test_dict)
  add_test(NAME ssh COMMAND test_ssh)
  set_tests_properties(ssh PROPERTIES TIMEOUT 60)

  add_executable(test_ime tests/test_ime.c)
  target_link_libraries(test_ime PRIVATE e200core)
  target_compile_options(test_ime PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_ime PRIVATE E200_TEST_DICT="${E200_TEST_DICT}")
  add_dependencies(test_ime e200_test_dict)
  add_test(NAME ime COMMAND test_ime)

  add_executable(test_render tests/test_render.c)
  target_link_libraries(test_render PRIVATE e200core)
  target_compile_options(test_render PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_render PRIVATE
    E200_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
    E200_TEST_DICT="${E200_TEST_DICT}")
  add_dependencies(test_render e200_test_dict)
  add_test(NAME render COMMAND test_render)

  if(E200_HAVE_SIM)
    # Opens a window on SDL's dummy video driver, so it needs no display.
    # --no-config keeps the tests away from the user's settings and API key.
    add_test(NAME sim_smoke COMMAND esp200-sim --no-config --no-dict --no-learn
      --exit-after-ms 200)
    add_test(NAME sim_smoke_demo COMMAND esp200-sim --no-config --demo --exit-after-ms 200)
    set_tests_properties(sim_smoke sim_smoke_demo PROPERTIES
      ENVIRONMENT "SDL_VIDEODRIVER=dummy;OPENROUTER_API_KEY=" TIMEOUT 20)

    # Key scripts: a good one writes an image, a bad one is refused.
    add_test(NAME sim_keys COMMAND esp200-sim --no-config --dict ${E200_TEST_DICT}
      --root ${CMAKE_CURRENT_BINARY_DIR}
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_keys.pbm
      --keys "\"some text\" Enter a Space Shift+Left*3 Ctrl+A Kana \"kisha\" Space*2 Enter F4 Down*2"
      ${CMAKE_CURRENT_BINARY_DIR}/sim_keys_missing.md)
    # The terminal over real SSH, against a private sshd started for the run.
    if(LIBSSH2_FOUND)
      add_executable(test_ssh_live tests/test_ssh_live.c sim/sim_ssh.c)
      target_include_directories(test_ssh_live PRIVATE sim)
      target_link_libraries(test_ssh_live PRIVATE e200core PkgConfig::LIBSSH2)
      target_compile_options(test_ssh_live PRIVATE ${E200_WARNINGS})
      add_test(NAME ssh_live COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/ssh_live.sh
        $<TARGET_FILE:test_ssh_live>)
      set_tests_properties(ssh_live PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()

    add_test(NAME sim_keys_bad COMMAND esp200-sim
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_keys.pbm --keys "F4 Bogus")
    set_tests_properties(sim_keys_bad PROPERTIES WILL_FAIL TRUE)
    set_tests_properties(sim_keys PROPERTIES ENVIRONMENT "OPENROUTER_API_KEY=")
  endif()
endif()
