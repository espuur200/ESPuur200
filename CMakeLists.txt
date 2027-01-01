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

# A build of its own that checks memory use while the tests run (see
# README, "Tests"): "address" for AddressSanitizer with
# UndefinedBehaviorSanitizer (bad reads and writes, use after free, leaks,
# undefined arithmetic), "thread" for ThreadSanitizer (the completion,
# SSH and currency workers). Empty for none.
set(E200_SANITIZE "" CACHE STRING "Sanitizers: address (ASan and UBSan), thread (TSan) or empty")
set_property(CACHE E200_SANITIZE PROPERTY STRINGS "" address thread)
if(E200_SANITIZE STREQUAL "address")
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
elseif(E200_SANITIZE STREQUAL "thread")
  add_compile_options(-fsanitize=thread)
  add_link_options(-fsanitize=thread)
elseif(NOT E200_SANITIZE STREQUAL "")
  message(FATAL_ERROR "E200_SANITIZE must be address, thread or empty, not '${E200_SANITIZE}'")
endif()

# ---- Core sources and fonts --------------------------------------------------

# The source list and the font generation are shared with the device port.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
include(cmake/e200core.cmake)
e200_core_sources(E200_CORE_SOURCES)
e200_core_fonts(${CMAKE_CURRENT_BINARY_DIR}/gen E200_FONT_SOURCES)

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

# ---- Smoothed fonts -------------------------------------------------------------

# The outline fonts are not checked in: tools/fetch_fonts.py downloads them,
# and tools/make_fonts.py renders them with Pillow into fonts.bin, which
# tools/device_fonts.py copies to a board. Without them, or without Pillow,
# everything still builds, with the bitmap fonts only.
set(E200_FONTS_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/noto CACHE PATH
    "Folder with Noto Sans Mono CJK JP (tools/fetch_fonts.py)")
set(E200_FONTS ${CMAKE_CURRENT_BINARY_DIR}/fonts.bin)
set(E200_FONT_OUTLINES ${E200_FONTS_SOURCE}/NotoSansMonoCJKjp-Regular.otf
                       ${E200_FONTS_SOURCE}/NotoSansMonoCJKjp-Bold.otf)
# The Python found above may lack Pillow where another has it: try it, then
# python3 on the PATH.
find_program(E200_PATH_PYTHON3 NAMES python3)
set(E200_FONTS_PYTHON "")
foreach(py ${Python3_EXECUTABLE} ${E200_PATH_PYTHON3})
  if(NOT E200_FONTS_PYTHON)
    execute_process(COMMAND ${py} -c "import PIL"
                    RESULT_VARIABLE no_pillow OUTPUT_QUIET ERROR_QUIET)
    if(no_pillow EQUAL 0)
      set(E200_FONTS_PYTHON ${py})
    endif()
  endif()
endforeach()
set(E200_HAVE_OUTLINES ON)
foreach(f ${E200_FONT_OUTLINES})
  if(NOT EXISTS ${f})
    set(E200_HAVE_OUTLINES OFF)
  endif()
endforeach()
if(E200_HAVE_OUTLINES AND E200_FONTS_PYTHON)
  set(shnm ${CMAKE_CURRENT_SOURCE_DIR}/third_party/shinonome/bdf)
  add_custom_command(
    OUTPUT ${E200_FONTS}
    COMMAND ${E200_FONTS_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tools/make_fonts.py
            --fonts ${E200_FONTS_SOURCE} --output ${E200_FONTS}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/make_fonts.py
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/bdf2c.py ${E200_FONT_OUTLINES}
            ${shnm}/shnm8x16a.bdf ${shnm}/shnm8x16r.bdf ${shnm}/shnmk16.bdf
    COMMENT "Rendering the smoothed fonts"
    VERBATIM)
  add_custom_target(e200fonts ALL DEPENDS ${E200_FONTS})
elseif(NOT E200_HAVE_OUTLINES)
  message(WARNING "The outline fonts are not in ${E200_FONTS_SOURCE}, so no "
                  "smoothed fonts are made and only the bitmap fonts are offered. "
                  "To get them: python3 tools/fetch_fonts.py")
else()
  message(WARNING "Python has no Pillow, so no smoothed fonts are made and only "
                  "the bitmap fonts are offered (pip install pillow)")
endif()

# ---- libopus ------------------------------------------------------------------

# Fixed point, as on the device (cmake/opus.cmake); its own warnings only.
include(cmake/opus.cmake)
e200_opus_sources(E200_OPUS_SOURCES)
add_library(e200opus STATIC ${E200_OPUS_SOURCES})
target_include_directories(e200opus PUBLIC ${E200_OPUS_DIR}/include
                           PRIVATE ${E200_OPUS_INCLUDE_DIRS})
target_compile_definitions(e200opus PRIVATE ${E200_OPUS_DEFINITIONS})
target_compile_options(e200opus PRIVATE -w)
find_library(E200_LIBM m)
if(E200_LIBM)
  target_link_libraries(e200opus PUBLIC ${E200_LIBM})
endif()

# ---- Portable core ----------------------------------------------------------

add_library(e200core STATIC ${E200_CORE_SOURCES} ${E200_FONT_SOURCES})
target_include_directories(e200core PUBLIC ${E200_CORE_INCLUDE_DIR})
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
target_link_libraries(e200core PUBLIC Threads::Threads e200opus)
target_compile_options(e200core PRIVATE ${E200_WARNINGS})
# Both framebuffer formats, for the simulator and the tests (ADR-0006,
# decision 6); a device build compiles only the one it chooses.
target_compile_definitions(e200core PUBLIC E200_FB_GREY2=1 E200_FB_RGB565=1)

# PNG files of the framebuffer through stb, on the desktop only: the
# simulator's screenshots and the render tests' golden images.
add_library(e200png STATIC sim/png.c)
target_include_directories(e200png PUBLIC sim PRIVATE third_party/stb)
target_link_libraries(e200png PUBLIC e200core)
target_compile_options(e200png PRIVATE ${E200_WARNINGS})

# ---- Desktop simulator ------------------------------------------------------

set(E200_HAVE_SIM OFF)
if(E200_BUILD_SIM)
  find_package(SDL2 QUIET)
  if(TARGET SDL2::SDL2)
    add_executable(esp200-sim sim/main.c sim/sim_hal.c)
    target_link_libraries(esp200-sim PRIVATE e200core e200png SDL2::SDL2)
    target_compile_options(esp200-sim PRIVATE ${E200_WARNINGS})
    target_compile_definitions(esp200-sim PRIVATE E200_SIM_DICT="${E200_DICT}"
                               E200_SIM_FONTS="${E200_FONTS}")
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
  target_link_libraries(test_core PRIVATE e200core e200png)
  target_compile_options(test_core PRIVATE ${E200_WARNINGS})
  add_test(NAME core COMMAND test_core)

  add_executable(test_calc tests/test_calc.c)
  target_link_libraries(test_calc PRIVATE e200core)
  target_compile_options(test_calc PRIVATE ${E200_WARNINGS})
  add_test(NAME calc COMMAND test_calc)
  add_executable(test_solve tests/test_solve.c)
  target_link_libraries(test_solve PRIVATE e200core)
  target_compile_options(test_solve PRIVATE ${E200_WARNINGS})
  add_test(NAME solve COMMAND test_solve)
  add_executable(test_lists tests/test_lists.c)
  target_link_libraries(test_lists PRIVATE e200core)
  target_compile_options(test_lists PRIVATE ${E200_WARNINGS})
  add_test(NAME lists COMMAND test_lists)
  add_executable(test_fx tests/test_fx.c)
  target_link_libraries(test_fx PRIVATE e200core)
  target_compile_options(test_fx PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_fx PRIVATE
    E200_FX_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/fx/eurofxref-daily.xml")
  add_test(NAME fx COMMAND test_fx)
  # Not a test: the decimal functions for tools/dec_check.py.
  add_executable(dec_oracle tests/dec_oracle.c)
  target_link_libraries(dec_oracle PRIVATE e200core)
  target_compile_options(dec_oracle PRIVATE ${E200_WARNINGS})
  # Not a test: Calc's applications for tools/hpcalc_compare.py.
  add_executable(calc_oracle tests/calc_oracle.c)
  target_link_libraries(calc_oracle PRIVATE e200core)
  target_compile_options(calc_oracle PRIVATE ${E200_WARNINGS})

  add_executable(test_editor tests/test_editor.c)
  target_link_libraries(test_editor PRIVATE e200core)
  target_compile_options(test_editor PRIVATE ${E200_WARNINGS})
  # The tests that write notes in their working folder each have their
  # own, so that one listing its notes never meets another's save in
  # progress when ctest runs them side by side.
  foreach(t editor vault complete)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-${t})
  endforeach()
  add_test(NAME editor COMMAND test_editor WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-editor)

  add_executable(test_term tests/test_term.c)
  target_link_libraries(test_term PRIVATE e200core)
  target_compile_options(test_term PRIVATE ${E200_WARNINGS})
  add_test(NAME term COMMAND test_term)

  add_executable(test_filer tests/test_filer.c)
  target_link_libraries(test_filer PRIVATE e200core)
  target_compile_options(test_filer PRIVATE ${E200_WARNINGS})
  add_test(NAME filer COMMAND test_filer)

  add_executable(test_settings tests/test_settings.c)
  target_link_libraries(test_settings PRIVATE e200core)
  target_compile_options(test_settings PRIVATE ${E200_WARNINGS})
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-settings)
  add_test(NAME settings COMMAND test_settings
           WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-settings)

  add_executable(test_capture tests/test_capture.c)
  target_link_libraries(test_capture PRIVATE e200core)
  target_compile_options(test_capture PRIVATE ${E200_WARNINGS})
  add_test(NAME capture COMMAND test_capture)

  # The Hub (server/hub), with Python's own unittest.
  add_test(NAME hub COMMAND ${Python3_EXECUTABLE} -m unittest test_hub
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/server/hub)
  # Hermes's read-only tools for the device's conversations (server/hermes/esp200-read).
  add_test(NAME hermes_read COMMAND ${Python3_EXECUTABLE} -m unittest test_esp200_read
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/server/hermes/esp200-read)

  add_executable(test_vault tests/test_vault.c)
  target_link_libraries(test_vault PRIVATE e200core)
  target_compile_options(test_vault PRIVATE ${E200_WARNINGS})
  add_test(NAME vault COMMAND test_vault WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-vault)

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

  # A small smoothed font for the tests, from text (no Pillow needed).
  set(E200_TEST_FONTS ${CMAKE_CURRENT_BINARY_DIR}/test_fonts.bin)
  add_custom_command(
    OUTPUT ${E200_TEST_FONTS}
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/make_fonts.py
            --text ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/font2/test.txt
            --output ${E200_TEST_FONTS}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/make_fonts.py
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/font2/test.txt
    COMMENT "Building the test font"
    VERBATIM)
  add_custom_target(e200_test_fonts DEPENDS ${E200_TEST_FONTS})

  # The fonts tool itself, with Python's own unittest (no Pillow needed).
  add_test(NAME make_fonts COMMAND ${Python3_EXECUTABLE} -m unittest test_make_fonts
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools)

  add_executable(test_complete tests/test_complete.c)
  target_link_libraries(test_complete PRIVATE e200core)
  target_compile_options(test_complete PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_complete PRIVATE E200_TEST_DICT="${E200_TEST_DICT}")
  add_dependencies(test_complete e200_test_dict)
  add_test(NAME complete COMMAND test_complete
           WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-complete)
  set_tests_properties(complete PROPERTIES TIMEOUT 60)

  add_executable(test_chat tests/test_chat.c)
  target_link_libraries(test_chat PRIVATE e200core)
  target_compile_options(test_chat PRIVATE ${E200_WARNINGS})
  add_test(NAME chat COMMAND test_chat)
  set_tests_properties(chat PROPERTIES TIMEOUT 60)

  add_executable(test_speech tests/test_speech.c)
  target_link_libraries(test_speech PRIVATE e200core)
  target_compile_options(test_speech PRIVATE ${E200_WARNINGS})
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-speech)
  add_test(NAME speech COMMAND test_speech
           WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/run-speech)
  set_tests_properties(speech PROPERTIES TIMEOUT 60)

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

  add_executable(test_font2 tests/test_font2.c)
  target_link_libraries(test_font2 PRIVATE e200core e200png)
  target_compile_options(test_font2 PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_font2 PRIVATE
    E200_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
    E200_TEST_FONTS="${E200_TEST_FONTS}"
    E200_TEST_FONTS_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/font2/test.txt")
  add_dependencies(test_font2 e200_test_fonts)
  add_test(NAME font2 COMMAND test_font2)

  add_executable(test_render tests/test_render.c)
  target_link_libraries(test_render PRIVATE e200core e200png)
  target_compile_options(test_render PRIVATE ${E200_WARNINGS})
  target_compile_definitions(test_render PRIVATE
    E200_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
    E200_TEST_DICT="${E200_TEST_DICT}"
    E200_TEST_FONTS="${E200_TEST_FONTS}")
  add_dependencies(test_render e200_test_dict e200_test_fonts)
  add_test(NAME render COMMAND test_render)

  if(E200_HAVE_SIM)
    # Opens a window on SDL's dummy video driver, so it needs no display.
    # --no-config keeps the tests away from the user's settings and API key.
    add_test(NAME sim_smoke COMMAND esp200-sim --no-config --no-dict --no-learn --no-session
      --exit-after-ms 200)
    add_test(NAME sim_smoke_demo COMMAND esp200-sim --no-config --demo --exit-after-ms 200)
    set_tests_properties(sim_smoke sim_smoke_demo PROPERTIES
      ENVIRONMENT "SDL_VIDEODRIVER=dummy;OPENROUTER_API_KEY=" TIMEOUT 20)

    # Key scripts: a good one writes an image, a bad one is refused.
    add_test(NAME sim_keys COMMAND esp200-sim --no-config --dict ${E200_TEST_DICT}
      --root ${CMAKE_CURRENT_BINARY_DIR}
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_keys.png
      --keys "\"some text\" Enter a Space Shift+Left*3 Ctrl+A Kana \"kisha\" Space*2 Enter F4 Down*2"
      ${CMAKE_CURRENT_BINARY_DIR}/sim_keys_missing.md)
    # The terminal over real SSH, against a private sshd started for the run.
    if(LIBSSH2_FOUND)
      add_executable(test_ssh_live tests/test_ssh_live.c sim/sim_ssh.c)
      target_include_directories(test_ssh_live PRIVATE sim)
      target_link_libraries(test_ssh_live PRIVATE e200core e200png PkgConfig::LIBSSH2)
      target_compile_options(test_ssh_live PRIVATE ${E200_WARNINGS})
      add_test(NAME ssh_live COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/ssh_live.sh
        $<TARGET_FILE:test_ssh_live>)
      set_tests_properties(ssh_live PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()

    # The conversation pane: opened, a question typed in kana, sent with no
    # Hub (it says so), into the transcript and back to the note.
    add_test(NAME sim_keys_chat COMMAND esp200-sim --no-config --dict ${E200_TEST_DICT}
      --display 320x240 --root ${CMAKE_CURRENT_BINARY_DIR}
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_keys_chat.pbm
      --keys "Ctrl+F7 \"What is \" Kana \"kisha\" Space F10 Up Ctrl+F7 App5 Esc"
      ${CMAKE_CURRENT_BINARY_DIR}/sim_keys_missing.md)
    set_tests_properties(sim_keys_chat PROPERTIES ENVIRONMENT "OPENROUTER_API_KEY=")

    # The same in full colour, and as the boards' black and white.
    add_test(NAME sim_colour COMMAND esp200-sim --no-config --no-dict --colour
      --root ${CMAKE_CURRENT_BINARY_DIR}
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_colour.png
      --keys "\"some text\" Enter Alt e"
      ${CMAKE_CURRENT_BINARY_DIR}/sim_keys_missing.md)
    add_test(NAME sim_pbm COMMAND esp200-sim --no-config --no-dict
      --root ${CMAKE_CURRENT_BINARY_DIR}
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_pbm.pbm --keys "Alt e"
      ${CMAKE_CURRENT_BINARY_DIR}/sim_keys_missing.md)
    set_tests_properties(sim_colour sim_pbm PROPERTIES ENVIRONMENT "OPENROUTER_API_KEY=")
    add_test(NAME sim_keys_bad COMMAND esp200-sim
      --screenshot ${CMAKE_CURRENT_BINARY_DIR}/sim_keys.pbm --keys "F4 Bogus")
    set_tests_properties(sim_keys_bad PROPERTIES WILL_FAIL TRUE)
    set_tests_properties(sim_keys PROPERTIES ENVIRONMENT "OPENROUTER_API_KEY=")
  endif()
endif()
