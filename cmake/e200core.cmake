# The portable core's sources and its generated fonts, shared by the desktop
# build (the top CMakeLists.txt) and the device port (port/*/components/
# e200core). Keeping one list means a new core file cannot be missed by
# either build.
#
# Include this file, then call
#   e200_core_sources(<out-var>)          core/src/*.c, as absolute paths
#   e200_core_fonts(<gen-dir> <out-var>)  custom commands making the font
#                                          sources under <gen-dir>
# The caller owns the target: a static library on the desktop, an ESP-IDF
# component on the device.

get_filename_component(E200_ROOT ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)

set(E200_CORE_FILES
  app_calc.c
  app_capture.c
  app_editor.c
  app_filer.c
  app_setup.c
  app_run.c
  app_term.c
  host.c
  launcher.c
  lock.c
  datefmt.c
  tzones.c
  buf.c
  calc.c
  calcapps.c
  capture.c
  solve.c
  solver.c
  plot.c
  stats.c
  lists.c
  conv.c
  fx.c
  app_solve.c
  app_plot.c
  app_lists.c
  chat.c
  chatlog.c
  chatpane.c
  complete.c
  speech.c
  editor.c
  demo_render.c
  demo_run.c
  dec.c
  decmath.c
  dict.c
  fb.c
  filer.c
  fs_local.c
  fsjob.c
  font.c
  ime.c
  ime_ui.c
  grid.c
  help.c
  help_text.c
  hidkbd.c
  indicator.c
  keys.c
  keyseq.c
  kkc.c
  llmconv.c
  layout.c
  markdown.c
  notesearch.c
  oggopus.c
  dialog.c
  menu.c
  net.c
  profile.c
  recorder.c
  remote.c
  rnote.c
  romaji.c
  safefile.c
  session.c
  settings.c
  ssh.c
  tab5kbd.c
  upload.c
  term.c
  tinfl.c
  utf8.c
  vault.c)

set(E200_CORE_INCLUDE_DIR ${E200_ROOT}/core/include)

function(e200_core_sources out)
  set(list "")
  foreach(f IN LISTS E200_CORE_FILES)
    list(APPEND list ${E200_ROOT}/core/src/${f})
  endforeach()
  set(${out} ${list} PARENT_SCOPE)
endfunction()

# Fonts are not checked in as C: tools/bdf2c.py makes them from the BDF
# files in third_party at build time. Needs Python3_EXECUTABLE.
function(e200_core_fonts gen_dir out)
  file(MAKE_DIRECTORY ${gen_dir})
  set(tool ${E200_ROOT}/tools/bdf2c.py)
  set(fonts "")

  # Shinonome 12, 14 and 16 dots: Latin, kana and kanji in three files each.
  set(bdf ${E200_ROOT}/third_party/shinonome/bdf)
  foreach(spec "12;shnm6x12a;shnm6x12r;shnmk12" "14;shnm7x14a;shnm7x14r;shnmk14"
               "16;shnm8x16a;shnm8x16r;shnmk16")
    list(GET spec 0 px)
    list(GET spec 1 latin)
    list(GET spec 2 kana)
    list(GET spec 3 kanji)
    set(o ${gen_dir}/font_shinonome${px}.c)
    add_custom_command(
      OUTPUT ${o}
      COMMAND ${Python3_EXECUTABLE} ${tool}
              --latin ${bdf}/${latin}.bdf --kana ${bdf}/${kana}.bdf --kanji ${bdf}/${kanji}.bdf
              --name e200_font_shinonome${px} --output ${o}
      DEPENDS ${tool} ${bdf}/${latin}.bdf ${bdf}/${kana}.bdf ${bdf}/${kanji}.bdf
      COMMENT "Generating the ${px}-dot font"
      VERBATIM)
    list(APPEND fonts ${o})
  endforeach()

  # The 10-dot font: M+, in the same three encodings as Shinonome. Its box is
  # 11 rows high; --height makes the cells 10.
  set(mplus ${E200_ROOT}/third_party/mplus/mplus_j10r)
  set(o ${gen_dir}/font_mplus10.c)
  add_custom_command(
    OUTPUT ${o}
    COMMAND ${Python3_EXECUTABLE} ${tool}
            --latin ${mplus}-iso.bdf --kana ${mplus}-jisx0201.bdf --kanji ${mplus}.bdf
            --height 10 --name e200_font_mplus10 --output ${o}
    DEPENDS ${tool} ${mplus}-iso.bdf ${mplus}-jisx0201.bdf ${mplus}.bdf
    COMMENT "Generating the 10-dot font"
    VERBATIM)
  list(APPEND fonts ${o})

  # The 8-dot font: Misaki Gothic 2nd, one Unicode BDF file holding both widths.
  set(misaki ${E200_ROOT}/third_party/misaki/misaki_gothic_2nd.bdf)
  set(o ${gen_dir}/font_misaki8.c)
  add_custom_command(
    OUTPUT ${o}
    COMMAND ${Python3_EXECUTABLE} ${tool} --unicode ${misaki} --name e200_font_misaki8
            --output ${o}
    DEPENDS ${tool} ${misaki}
    COMMENT "Generating the 8-dot font"
    VERBATIM)
  list(APPEND fonts ${o})

  set(${out} ${fonts} PARENT_SCOPE)
endfunction()
