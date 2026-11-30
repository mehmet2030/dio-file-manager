cmake_minimum_required(VERSION 3.14)
project(dio_file_manager C RC)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE MinSizeRel)
endif()

include(FetchContent)
set(CUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CUI_TEXT_SHAPING ON CACHE BOOL "" FORCE)
# CUI is pinned in cmake/cui-pin.cmake, which tools/update_cui.py writes: omid3098's fork of yappologistic/CUI, branch dfm-rtl-input
# (upstream plus pull request #12, right-to-left text fields). Move CUI only with `python tools/update_cui.py <upstream-commit>`;
# a hand edit to upstream drops the Persian text box fix. See docs/architecture.md.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/cui-pin.cmake)
set(DFM_CUI_FORK "https://github.com/omid3098/CUI-yappologistic.git")
FetchContent_Declare(cui GIT_REPOSITORY ${DFM_CUI_REPOSITORY} GIT_TAG ${DFM_CUI_COMMIT})
FetchContent_MakeAvailable(cui)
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
target_include_directories(dio-file-manager PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set(DFM_LOCAL_UPDATE_FEED "" CACHE STRING "Loopback-only local bootstrap feed (never for releases)")
if(DFM_LOCAL_UPDATE_FEED)
  target_compile_definitions(dio-file-manager PRIVATE "DFM_LOCAL_UPDATE_FEED=L\"${DFM_LOCAL_UPDATE_FEED}\"")
endif()
set(DFM_RELEASE_VERSION "" CACHE STRING "Release tag selected by the release workflow")
add_custom_target(dfm-version
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/dfm-version.h
          -DRELEASE_VERSION=${DFM_RELEASE_VERSION} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.cmake
  BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/dfm-version.h VERBATIM)
add_dependencies(dio-file-manager dfm-version)
target_include_directories(dio-file-manager PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
# The file views use the pinned CUI internals for their row layout, popup input and sidebar hit strip.
# The internal context layout must match the text-shaping build of CUI.
set_source_files_properties(src/ui_ctxmenu.c src/ui_chrome.c src/ui_list.c src/ui_update.c PROPERTIES INCLUDE_DIRECTORIES ${cui_SOURCE_DIR}/src
  COMPILE_DEFINITIONS CUI_TEXT_SHAPING)
target_compile_definitions(dio-file-manager PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(dio-file-manager PRIVATE cui::cui shell32 ole32 oleaut32 uuid shlwapi propsys advapi32 comctl32 dwmapi setupapi cfgmgr32 winhttp bcrypt)
# Whole-program optimization keeps the updater inside the existing 800 KB budget.
set_property(TARGET dio-file-manager cui PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL TRUE)
target_compile_options(dio-file-manager PRIVATE /Gw /Zc:inline $<$<CONFIG:MinSizeRel>:/Oi> $<$<CONFIG:MinSizeRel>:/Zi>)
target_compile_options(cui PRIVATE /Gw /Zc:inline $<$<CONFIG:MinSizeRel>:/Oi> $<$<CONFIG:MinSizeRel>:/Zi>)
set_source_files_properties(src/update.c src/ui_update.c src/defaultfm.c src/resident.c src/agent.c
  src/crash.c src/ui_crash.c src/ui_ghost.c src/ui_what.c src/ui_compare.c src/ui_actions.c src/ui_views.c
  src/ui_growth.c src/growth.c src/ops.c src/trash.c src/recent.c src/shell.c src/shortcut.c src/clip.c src/sidebar.c src/starred.c src/folderview.c src/dlgtext.c
  PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:MinSizeRel>:/Ob0>")
target_link_options(dio-file-manager PRIVATE $<$<CONFIG:MinSizeRel>:/DEBUG:FULL> $<$<CONFIG:MinSizeRel>:/PDBALTPATH:dio-file-manager.pdb> $<$<CONFIG:MinSizeRel>:/NOCOFFGRPINFO> $<$<CONFIG:MinSizeRel>:/EMITTOOLVERSIONINFO:NO> $<$<CONFIG:MinSizeRel>:/INCREMENTAL:NO> $<$<CONFIG:MinSizeRel>:/OPT:REF> $<$<CONFIG:MinSizeRel>:/OPT:ICF>)
cui_app_target(dio-file-manager)

# The release exe stays within the size budget of docs/design.md (800 KB).
add_custom_command(TARGET dio-file-manager POST_BUILD
  COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:dio-file-manager> -DCONFIG=$<CONFIG>
          -DMAX_BYTES=819200 -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/size_check.cmake
  VERBATIM)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
  enable_testing()
  add_subdirectory(tests)
endif()
