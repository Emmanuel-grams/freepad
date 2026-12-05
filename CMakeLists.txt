cmake_minimum_required(VERSION 3.21)
project(Freepad VERSION 3.6.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# the custom title bar needs one of Qt's private interfaces, PDFs are unpacked with its zlib
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui GuiPrivate ZlibPrivate Widgets Network PrintSupport Test)
find_package(KF6SyntaxHighlighting REQUIRED)

# where "Check for updates" looks unless it is told otherwise; nowhere, until somebody publishes it
set(FREEPAD_UPDATE_URL "" CACHE STRING "Address of the update feed")
# the public half of Freepad's release key (tools/release-key.ps1): updates are installed only when it signed them
set(FREEPAD_RELEASE_KEY "")
if(EXISTS "${CMAKE_SOURCE_DIR}/installer/release-key.txt")
  file(STRINGS "${CMAKE_SOURCE_DIR}/installer/release-key.txt" FREEPAD_RELEASE_KEY LIMIT_COUNT 1 REGEX "^[A-Za-z0-9+/=]+")
  string(STRIP "${FREEPAD_RELEASE_KEY}" FREEPAD_RELEASE_KEY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/installer/release-key.txt")
endif()
configure_file(src/version.h.in "${CMAKE_BINARY_DIR}/generated/version.h" @ONLY)
configure_file(src/app.rc.in "${CMAKE_BINARY_DIR}/generated/app.rc" @ONLY)
foreach(ico freepad freepad-light)
  configure_file(assets/${ico}.ico "${CMAKE_BINARY_DIR}/generated/${ico}.ico" COPYONLY)
endforeach()

set(SOURCES
  src/i18n.cpp src/i18n.h
  src/translator.cpp src/translator.h
  src/appcore.cpp src/appcore.h
  src/theme.cpp src/theme.h
  src/access.cpp src/access.h
  src/motion.cpp src/motion.h src/motionfx.cpp src/motionfx.h
  src/ai.cpp src/ai.h
  src/aipanel.cpp src/aipanel.h
  src/updates.cpp src/updates.h
  src/speech.cpp src/speech.h
  src/widgets.cpp src/widgets.h
  src/winapi.cpp src/winapi.h
  src/docking.cpp src/docking.h
  src/popups.cpp src/popups.h
  src/palette.cpp src/palette.h
  src/page.cpp src/page.h
  src/startpage.cpp src/startpage.h
  src/textio.cpp src/textio.h
  src/spell.cpp src/spell.h
  src/diff.cpp src/diff.h
  src/findbar.cpp src/findbar.h
  src/markdown.cpp src/markdown.h
  src/crypto.cpp src/crypto.h
  src/history.cpp src/history.h
  src/reminders.cpp src/reminders.h
  src/notes.cpp src/notes.h
  src/lockscreen.cpp src/lockscreen.h
  src/passworddialog.cpp src/passworddialog.h
  src/comparepage.cpp src/comparepage.h
  src/textpage.cpp src/textpage.h
  src/settingsdialog.cpp src/settingsdialog.h
  src/settingsfind.cpp src/settingssearch.cpp src/settingssearch.h
  src/ide/syntax.cpp src/ide/syntax.h
  src/ide/completion.cpp src/ide/completion.h
  src/ide/snippets.cpp src/ide/snippets.h src/ide/swatches.cpp src/ide/swatches.h
  src/ide/editor.cpp src/ide/editor.h
  src/ide/editor_extra.cpp src/ide/stickylines.h src/ide/spacedlayout.h
  src/ide/tools.cpp src/ide/tools.h
  src/ide/lsp.cpp src/ide/lsp.h
  src/ide/lsp_extra.cpp
  src/ide/terminal.cpp src/ide/terminal.h
  src/ide/git.cpp src/ide/git.h
  src/ide/panels.cpp src/ide/panels.h
  src/ide/tasks.cpp src/ide/tasks.h
  src/ide/dap.cpp src/ide/dap.h
  src/ide/debugger.cpp src/ide/debugger.h
  src/ide/debugpanel.cpp
  src/ide/testpanel.cpp src/ide/testpanel.h
  src/board/blend.cpp src/board/blend.h
  src/board/model.cpp src/board/model.h src/board/modelutil.h
  src/board/items.cpp
  src/board/adjust.cpp src/board/adjust.h
  src/board/canvas.cpp src/board/canvas.h
  src/board/canvas_extra.cpp src/board/ruler.cpp
  src/board/pdfpages.cpp src/board/pdfpages.h
  src/pdf/pdfobj.cpp src/pdf/pdfobj.h
  src/pdf/pdfmark.cpp src/pdf/pdfmark.h
  src/pdf/pdfdoc.cpp src/pdf/pdfwrite.cpp src/pdf/pdfdoc.h
  src/pdf/pdftext.cpp src/pdf/pdftext.h
  src/pdf/pdfrender.cpp src/pdf/pdfrender.h
  src/pdf/pdfview.cpp src/pdf/pdftools.cpp src/pdf/pdfview.h
  src/pdf/pdfpanels.cpp src/pdf/pdfpanels.h
  src/pdf/pdfdialogs.cpp src/pdf/pdfdialogs.h
  src/pdf/pdfpage.cpp src/pdf/pdfpage.h
  src/board/params.cpp src/board/params.h
  src/board/filterdialog.cpp src/board/filterdialog.h
  src/board/effectsdialog.cpp src/board/effectsdialog.h
  src/board/present.cpp src/board/present.h
  src/board/boardfind.cpp src/board/boardfind.h
  src/board/boardmath.cpp src/board/boardmath.h
  src/board/templates.cpp src/board/templates.h
  src/board/layerspanel.cpp src/board/layerspanel.h
  src/board/boardpage.cpp src/board/boardpage.h
  src/math/big.cpp src/math/big.h
  src/math/expr.cpp src/math/expr.h
  src/math/algebra.cpp src/math/algebra.h
  src/math/calculus.cpp src/math/calculus.h
  src/math/solve.cpp src/math/solve.h
  src/math/units.cpp src/math/units.h
  src/math/syntax.cpp src/math/syntax.h
  src/math/engine.cpp src/math/engine.h
  src/math/matrix.cpp src/math/matrix.h
  src/math/mathnet.cpp src/math/mathnet_avx2.cpp src/math/mathnet.h src/math/mathnet_kernels.inc
  src/math/formulamodel.cpp src/math/formulamodel.h
  src/math/winwords.cpp src/math/winwords.h
  src/math/reader.cpp src/math/reader.h
  src/math/mathview.cpp src/math/mathview.h
  src/math/plotview.cpp src/math/plotview.h
  src/math/mathcard.cpp src/math/mathcard.h
  src/math/screenbox.cpp src/math/screenbox.h
  src/screenwords.cpp src/screenwords.h
  src/screendraw.cpp src/screendraw.h
  src/stickynote.cpp src/stickynote.h
  src/todos.cpp src/todos.h
  src/notextras.cpp src/notextras.h
  src/dataviews.cpp src/dataviews.h
  src/math/notemath.cpp src/math/notemath.h
  src/mainwindow.cpp src/mainwindow.h)

add_library(freepadcore STATIC ${SOURCES})
target_include_directories(freepadcore PUBLIC src "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(freepadcore PUBLIC Qt6::Core Qt6::Gui Qt6::GuiPrivate Qt6::ZlibPrivate Qt6::Widgets Qt6::Network Qt6::PrintSupport
  KF6::SyntaxHighlighting dwmapi user32 ole32 oleaut32 uuid bcrypt advapi32 wintrust crypt32)
target_compile_options(freepadcore PUBLIC -Wall -Wextra -Wno-dangling-reference)
# formulas are worked out recursively
target_link_options(freepadcore INTERFACE -Wl,--stack,8388608)
# the blend loops are the only heavy number crunching in the app
set_source_files_properties(src/board/blend.cpp src/board/adjust.cpp src/math/mathnet.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
set_source_files_properties(src/math/mathnet_avx2.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-mavx2;-mfma")

# windres breaks on paths with spaces in them, so it gets relative ones
find_program(WINDRES NAMES windres REQUIRED)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/generated/app_res.o"
  COMMAND "${WINDRES}" -O coff app.rc app_res.o
  DEPENDS "${CMAKE_BINARY_DIR}/generated/app.rc" "${CMAKE_BINARY_DIR}/generated/freepad.ico" "${CMAKE_BINARY_DIR}/generated/freepad-light.ico"
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/generated" VERBATIM)
# EG Tessel, the EG apps' own typeface (Regular, Italic, SemiBold, Bold; static and hinted), built into the program.
# Its files aren't part of this repository: they're read from FREEPAD_FONTS, by default the EG font family folder next
# to it. Without them Freepad uses Segoe UI.
set(FREEPAD_FONTS "${CMAKE_SOURCE_DIR}/../EG font family/fonts/EG-Tessel/TTF" CACHE PATH "Folder with EGTessel-*.ttf")
set(FONTS_QRC "")
set(fontFiles "")
foreach(style Regular Italic SemiBold Bold)
  get_filename_component(file "${FREEPAD_FONTS}/EGTessel-${style}.ttf" ABSOLUTE)
  if(EXISTS "${file}")
    string(APPEND fontFiles "    <file alias=\"EGTessel-${style}.ttf\">${file}</file>\n")
  else()
    set(fontFiles "")
    break()
  endif()
endforeach()
if(fontFiles)
  # written only when it changes, so the program isn't rebuilt for nothing
  file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/generated/fonts.qrc" CONTENT "<RCC>\n  <qresource prefix=\"/fonts\">\n${fontFiles}  </qresource>\n</RCC>\n")
  set(FONTS_QRC "${CMAKE_BINARY_DIR}/generated/fonts.qrc")
  message(STATUS "EG Tessel built in, from ${FREEPAD_FONTS}")
else()
  message(STATUS "EG Tessel isn't in ${FREEPAD_FONTS}: Freepad will use Segoe UI")
endif()
add_executable(Freepad WIN32 src/main.cpp src/syntax/syntax.qrc src/ui/ui.qrc src/lang/lang.qrc src/math/math.qrc ${FONTS_QRC} "${CMAKE_BINARY_DIR}/generated/app_res.o")
target_link_libraries(Freepad PRIVATE freepadcore)

enable_testing()
foreach(t tests features moving maths sizes extras pdf)
  if(t STREQUAL "tests")
    set(exe freepadtests)
  else()
    set(exe freepad${t})
  endif()
  add_executable(${exe} tests/${t}.cpp tests/common.h src/syntax/syntax.qrc src/ui/ui.qrc src/lang/lang.qrc src/math/math.qrc ${FONTS_QRC})
  target_link_libraries(${exe} PRIVATE freepadcore Qt6::Test psapi)
  target_compile_definitions(${exe} PRIVATE FREEPAD_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_compile_options(${exe} PRIVATE -Wno-unused-function)
  add_test(NAME ${exe} COMMAND ${exe})
endforeach()
