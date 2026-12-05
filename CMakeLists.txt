cmake_minimum_required(VERSION 3.14)
project(dio_file_manager C RC)

# Test builds only: the DFM_TEST_* doubles wired in main.c. Off by default, so release builds never
# honour them; the merge queue and the use checks configure with -DDFM_TEST_HOOKS=ON.
option(DFM_TEST_HOOKS "Enable the DFM_TEST_* test hooks (test builds only)" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE MinSizeRel)
endif()

set(CUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CUI_TEXT_SHAPING ON CACHE BOOL "" FORCE)
# Text uses Windows fonts; retain only Lucide from CUI's embedded fonts.
set(CUI_DEFAULT_FONTS OFF CACHE BOOL "" FORCE)
# CUI is vendored in third_party/cui at the commit cmake/cui-pin.cmake pins: omid3098's fork of yappologistic/CUI, branch dfm-rtl-input
# (upstream plus pull request #12, right-to-left text fields). The build never downloads it; the vendored copy is
# the build's CUI, and third_party/cui/COMMIT names its commit. Move CUI only with `python tools/update_cui.py <upstream-commit>`;
# a hand edit to upstream drops the Persian text box fix. See docs/architecture.md.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/cui-pin.cmake)
set(DFM_CUI_FORK "https://github.com/omid3098/CUI-yappologistic.git")
set(cui_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cui)
add_subdirectory(third_party/cui)
# Stops a CUI without the right-to-left text field editing before it builds an app that types Persian wrong.
file(STRINGS ${cui_SOURCE_DIR}/src/cui_textedit.c DFM_CUI_RTL LIMIT_COUNT 1 REGEX "cui__paint_edit_shaped")
if(NOT DFM_CUI_RTL)
  if(NOT DFM_CUI_REPOSITORY STREQUAL DFM_CUI_FORK)
    message(FATAL_ERROR "cmake/cui-pin.cmake points CUI at ${DFM_CUI_REPOSITORY}, not at the fork ${DFM_CUI_FORK}, and that CUI "
      "lacks right-to-left text field editing (function cui__paint_edit_shaped in src/cui_textedit.c), so Persian typed into the "
      "text boxes would draw unjoined and left to right. Do not edit the pin by hand. Run: python tools/update_cui.py <upstream-commit>")
  endif()
  message(FATAL_ERROR "The CUI at ${cui_SOURCE_DIR} lacks right-to-left text field editing (function cui__paint_edit_shaped in "
    "src/cui_textedit.c), so Persian typed into the text boxes would draw unjoined and left to right. Do not edit the pin by hand. "
    "Run: python tools/update_cui.py <upstream-commit>, which rebases the fork's branch dfm-rtl-input onto that commit, pushes it "
    "and writes cmake/cui-pin.cmake.")
endif()

file(GLOB DFM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c)
# The .rc embeds the icon (resource id 1: CUI loads it as the window class icon).
add_executable(dio-file-manager ${DFM_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/src/dio-file-manager.rc)
target_sources(dio-file-manager PRIVATE ${cui_SOURCE_DIR}/src/cui_font_data.c ${cui_SOURCE_DIR}/src/cui_inflate.c)
target_include_directories(dio-file-manager PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set(DFM_RELEASE_VERSION "" CACHE STRING "Release tag selected by the release workflow")
add_custom_target(dfm-version
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/dfm-version.h
          -DRELEASE_VERSION=${DFM_RELEASE_VERSION} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.cmake
  BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/dfm-version.h VERBATIM)
add_dependencies(dio-file-manager dfm-version)
target_include_directories(dio-file-manager PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
# The file views use the pinned CUI internals for their row layout, popup input and sidebar hit strip.
# The internal context layout must match the text-shaping build of CUI.
set_source_files_properties(src/ui_ctxmenu.c src/ui_chrome.c src/ui_list.c src/ui_dialog.c src/ui_motion.c src/ui_ghost.c PROPERTIES INCLUDE_DIRECTORIES ${cui_SOURCE_DIR}/src
  COMPILE_DEFINITIONS CUI_TEXT_SHAPING)
target_compile_definitions(dio-file-manager PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_definitions(dio-file-manager PRIVATE $<$<BOOL:${DFM_TEST_HOOKS}>:DFM_TEST_HOOKS>)
target_link_libraries(dio-file-manager PRIVATE cui::cui shell32 ole32 oleaut32 uuid shlwapi propsys advapi32 comctl32 dwmapi setupapi cfgmgr32)
# Whole-program optimization keeps the app inside the existing 800 KB budget.
set_property(TARGET dio-file-manager cui PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL TRUE)
target_compile_options(dio-file-manager PRIVATE /Gw /Zc:inline $<$<CONFIG:MinSizeRel>:/Ob2> $<$<CONFIG:MinSizeRel>:/Oi> $<$<CONFIG:MinSizeRel>:/Zi>)
# These inlining levels help keep the MinSizeRel executable within the size cap.
set_property(SOURCE src/main.c src/ui_motion.c APPEND PROPERTY COMPILE_OPTIONS $<$<CONFIG:MinSizeRel>:/Ob0>)
target_compile_options(cui PRIVATE /Gw /Zc:inline $<$<CONFIG:MinSizeRel>:/Ob0> $<$<CONFIG:MinSizeRel>:/Oi> $<$<CONFIG:MinSizeRel>:/Zi>)
target_link_options(dio-file-manager PRIVATE $<$<CONFIG:MinSizeRel>:/DEBUG:FULL> $<$<CONFIG:MinSizeRel>:/PDBALTPATH:dio-file-manager.pdb> $<$<CONFIG:MinSizeRel>:/NOCOFFGRPINFO> $<$<CONFIG:MinSizeRel>:/EMITTOOLVERSIONINFO:NO> $<$<CONFIG:MinSizeRel>:/INCREMENTAL:NO> $<$<CONFIG:MinSizeRel>:/OPT:REF> $<$<CONFIG:MinSizeRel>:/OPT:ICF=5>)
cui_app_target(dio-file-manager)

# Keep Release and MinSizeRel executables under 819,200 bytes (docs/design.md).
add_custom_command(TARGET dio-file-manager POST_BUILD
  COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:dio-file-manager> -DCONFIG=$<CONFIG>
          -DMAX_BYTES=819199 -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/size_check.cmake
  VERBATIM)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
  enable_testing()
  add_subdirectory(tests)
endif()
