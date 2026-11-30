# SPDX-License-Identifier: MIT
# desktop_theme — follow the desktop Qt / GTK color theme in FLTK applications.
# Usable standalone or with add_subdirectory().

cmake_minimum_required(VERSION 3.16)
project(desktop_theme LANGUAGES CXX)

option(DESKTOP_THEME_BUILD_TOOLS "Build the theme_dump and builtin_table tools" OFF)
option(DESKTOP_THEME_BUILD_TESTS "Build and register the tests (implies tools)" OFF)
# Developer machines only (THEMING_PLAN.md §14.1): programs built against the real
# toolkits, used to generate src/builtin_tables.inc and to compare the library with
# GTK / Qt (tests/oracle.sh). Each oracle is built only if its toolkit is found.
option(DESKTOP_THEME_BUILD_ORACLES "Build the oracle tools (needs GTK2/GTK3/Qt5/Qt6 dev files)" OFF)

# --- core library: C++17 standard library only, no FLTK -----------------------
add_library(desktop_theme_core STATIC
    src/builtin.cpp
    src/color.cpp
    src/css.cpp
    src/gtk2_reader.cpp
    src/gtk3_reader.cpp
    src/loader.cpp
    src/palette_map.cpp
    src/qt_reader.cpp
    src/util.cpp
)
add_library(desktop_theme::core ALIAS desktop_theme_core)
target_include_directories(desktop_theme_core
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(desktop_theme_core PUBLIC cxx_std_17)
set_target_properties(desktop_theme_core PROPERTIES CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(desktop_theme_core PRIVATE -Wall -Wextra -Wpedantic)
    # Qt arithmetic must be bit-exact (THEMING_PLAN.md Appendix A): no FMA contraction.
    set_source_files_properties(src/color.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()

# --- FLTK adapter (§10): desktop_theme::fltk ----------------------------------------
option(DESKTOP_THEME_BUILD_FLTK "Build the FLTK adapter (desktop_theme::fltk)" ON)
if(DESKTOP_THEME_BUILD_FLTK)
    if(NOT TARGET FLTK::FLTK AND NOT TARGET fltk::fltk AND NOT FLTK_FOUND)
        find_package(FLTK QUIET)
    endif()
    if(TARGET FLTK::FLTK OR TARGET fltk::fltk OR FLTK_FOUND)
        add_library(desktop_theme_fltk STATIC src/fltk.cpp src/fltk_x11.cpp)
        add_library(desktop_theme::fltk ALIAS desktop_theme_fltk)
        target_link_libraries(desktop_theme_fltk PUBLIC desktop_theme::core)
        if(TARGET fltk::fltk)  # FLTK 1.4's own CMake config
            target_link_libraries(desktop_theme_fltk PUBLIC fltk::fltk)
        elseif(TARGET FLTK::FLTK)
            target_link_libraries(desktop_theme_fltk PUBLIC FLTK::FLTK)
        else()  # CMake's FindFLTK module
            target_include_directories(desktop_theme_fltk PUBLIC ${FLTK_INCLUDE_DIR})
            target_link_libraries(desktop_theme_fltk PUBLIC ${FLTK_LIBRARIES})
        endif()
        # X resources (fltk.background, Text.selectBackground, …) on the X11 backend.
        find_package(X11 QUIET)
        if(X11_FOUND)
            target_compile_definitions(desktop_theme_fltk PRIVATE DESKTOP_THEME_HAVE_X11)
            target_link_libraries(desktop_theme_fltk PRIVATE X11::X11)
        endif()
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
            target_compile_options(desktop_theme_fltk PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    else()
        message(STATUS "desktop_theme: FLTK not found, desktop_theme::fltk not built")
    endif()
endif()

# --- tools ------------------------------------------------------------------------
if(DESKTOP_THEME_BUILD_TOOLS OR DESKTOP_THEME_BUILD_TESTS)
    add_executable(theme_dump tools/theme_dump.cpp)
    target_link_libraries(theme_dump PRIVATE desktop_theme::core)
    add_executable(builtin_table tools/builtin_table.cpp)
    target_link_libraries(builtin_table PRIVATE desktop_theme::core)
    target_include_directories(builtin_table PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()

# --- oracle tools -----------------------------------------------------------------
if(DESKTOP_THEME_BUILD_ORACLES)
    enable_language(C)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(DT_GTK3 IMPORTED_TARGET gtk+-3.0)
    if(DT_GTK3_FOUND)
        add_executable(gtk3_oracle tools/oracle/gtk3_oracle.c)
        target_link_libraries(gtk3_oracle PRIVATE PkgConfig::DT_GTK3)
    else()
        message(STATUS "desktop_theme: GTK3 not found, gtk3_oracle not built")
    endif()
    pkg_check_modules(DT_GTK2 IMPORTED_TARGET gtk+-2.0)
    if(DT_GTK2_FOUND)
        add_executable(gtk2_oracle tools/oracle/gtk2_oracle.c)
        target_link_libraries(gtk2_oracle PRIVATE PkgConfig::DT_GTK2)
    else()
        message(STATUS "desktop_theme: GTK2 not found, gtk2_oracle not built")
    endif()
    foreach(qtv 5 6)
        find_package(Qt${qtv} COMPONENTS Widgets QUIET)
        if(Qt${qtv}Widgets_FOUND)
            add_executable(qt${qtv}_palette_oracle tools/oracle/qt_palette_oracle.cpp)
            target_link_libraries(qt${qtv}_palette_oracle PRIVATE Qt${qtv}::Widgets)
        else()
            message(STATUS "desktop_theme: Qt${qtv}Widgets not found, qt${qtv}_palette_oracle not built")
        endif()
    endforeach()
endif()

# --- tests ------------------------------------------------------------------------
if(DESKTOP_THEME_BUILD_TESTS)
    enable_testing()
    add_executable(qt_arith_test tests/qt_arith_test.cpp)
    target_link_libraries(qt_arith_test PRIVATE desktop_theme::core)
    add_test(NAME qt_arith COMMAND qt_arith_test)
    add_executable(unit_test tests/unit_test.cpp)
    target_link_libraries(unit_test PRIVATE desktop_theme::core)
    add_test(NAME unit COMMAND unit_test)
    add_test(NAME fixtures
             COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/run.sh $<TARGET_FILE:theme_dump>)
    if(TARGET desktop_theme_fltk)
        # Real FLTK windows: needs a display, else skipped (exit 77).
        add_executable(fltk_adapter_test tests/fltk_adapter_test.cpp)
        target_link_libraries(fltk_adapter_test PRIVATE desktop_theme::fltk)
        foreach(case plain bg)
            add_test(NAME fltk_adapter_${case} COMMAND fltk_adapter_test ${case})
            set_tests_properties(fltk_adapter_${case} PROPERTIES SKIP_RETURN_CODE 77)
        endforeach()
    endif()
endif()
