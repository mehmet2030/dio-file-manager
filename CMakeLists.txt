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

# Only the Details grid needs variable row heights. Patch a build-local copy of
# the pinned source so other checkouts can share the read-only CUI tree.
find_package(Git REQUIRED)
set(grid_offsets_patch "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cui-grid-offsets.patch")
set(grid_source_dir "${CMAKE_CURRENT_BINARY_DIR}/dfm-cui")
file(MAKE_DIRECTORY "${grid_source_dir}")
configure_file("${cui_SOURCE_DIR}/src/cui_grid.c" "${grid_source_dir}/cui_grid.c" COPYONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${grid_offsets_patch}")
execute_process(COMMAND "${GIT_EXECUTABLE}" apply --no-index --ignore-space-change "${grid_offsets_patch}"
                WORKING_DIRECTORY "${grid_source_dir}" RESULT_VARIABLE grid_patch_result)
if(NOT grid_patch_result STREQUAL "0")
  message(FATAL_ERROR "The Details grid height patch does not apply to the pinned CUI source")
endif()
get_target_property(cui_sources cui SOURCES)
list(FILTER cui_sources EXCLUDE REGEX "(^|/)cui_grid[.]c$")
set_property(TARGET cui PROPERTY SOURCES ${cui_sources} "${grid_source_dir}/cui_grid.c")
target_include_directories(cui PRIVATE "${cui_SOURCE_DIR}/src")

file(GLOB DFM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c)
# The .rc embeds the icon (resource id 1: CUI loads it as the window class icon).
add_executable(dio-file-manager ${DFM_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/src/dio-file-manager.rc)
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
set_source_files_properties(src/ui_ctxmenu.c src/ui_chrome.c src/ui_list.c src/ui_about.c PROPERTIES INCLUDE_DIRECTORIES ${cui_SOURCE_DIR}/src
  COMPILE_DEFINITIONS CUI_TEXT_SHAPING)
target_compile_definitions(dio-file-manager PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(dio-file-manager PRIVATE cui::cui shell32 ole32 oleaut32 uuid shlwapi propsys advapi32 comctl32 dwmapi setupapi cfgmgr32)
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
