cmake_minimum_required(VERSION 3.20)
# Keep PROJECT_VERSION in sync with PLUGIN_VERSION in src/ComparePlus.cpp.
project(ComparePlus VERSION 1.0.8 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(NPP_LINUX_DIR "${CMAKE_SOURCE_DIR}/../../nextpad-plus-plus-gtk4")
set(SCINTILLA_INCLUDE "${NPP_LINUX_DIR}/scintilla/include")

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK REQUIRED IMPORTED_TARGET gtk4 glib-2.0 gio-2.0 json-glib-1.0)

add_library(ComparePlus SHARED
    src/ComparePlus.cpp
    src/Engine/Engine.cpp
    src/CompareSettings.cpp
    src/CompareHelpers.cpp
    src/CompareTools.cpp
    src/EngineBridge.cpp
    src/LinuxViewBridge.cpp
    src/NavBarPanel.cpp
)
set_target_properties(ComparePlus PROPERTIES PREFIX "" OUTPUT_NAME "ComparePlus")

target_include_directories(ComparePlus PRIVATE
    ${NPP_LINUX_DIR}/src        # plugin.h
    ${SCINTILLA_INCLUDE}        # Scintilla.h, ScintillaStructures.h
    src
    src/Engine
)

target_compile_definitions(ComparePlus PRIVATE MULTITHREAD=1)
target_link_libraries(ComparePlus PRIVATE PkgConfig::GTK)
# scintilla_view_send_message resolves at dlopen from the host's libscintilla.so.
target_link_options(ComparePlus PRIVATE -Wl,--allow-shlib-undefined)

# ── install (folder layout: ComparePlus/ComparePlus.so + toolbar icons) ─────
set(COMPAREPLUS_INSTALL_DIR "$ENV{HOME}/.local/share/nextpad++/plugins/ComparePlus"
    CACHE PATH "Where to install the plugin folder")
install(TARGETS ComparePlus DESTINATION "${COMPAREPLUS_INSTALL_DIR}")

# Toolbar icons — the plugin passes bare filenames (e.g. "Compare.png") to
# NPPM_ADDTOOLBARICON_FORDARKMODE; the host resolves them relative to the plugin
# dir and probes a "<stem>_dark.<ext>" sibling in dark mode. Install both sets
# flat at the plugin root (the light set under its bare name, the dark set under
# "<stem>_dark.png" — already named that way in res/icons/dark).
file(GLOB COMPAREPLUS_LIGHT_ICONS "${CMAKE_SOURCE_DIR}/res/icons/light/*.png")
file(GLOB COMPAREPLUS_DARK_ICONS  "${CMAKE_SOURCE_DIR}/res/icons/dark/*.png")
install(FILES ${COMPAREPLUS_LIGHT_ICONS} ${COMPAREPLUS_DARK_ICONS}
        DESTINATION "${COMPAREPLUS_INSTALL_DIR}")

# distributable zip
set(COMPAREPLUS_STAGE "${CMAKE_BINARY_DIR}/pkg/ComparePlus")
file(MAKE_DIRECTORY "${COMPAREPLUS_STAGE}")
add_custom_target(package_zip
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ComparePlus> "${COMPAREPLUS_STAGE}/ComparePlus.so"
    COMMAND ${CMAKE_COMMAND} -E copy ${COMPAREPLUS_LIGHT_ICONS} ${COMPAREPLUS_DARK_ICONS} "${COMPAREPLUS_STAGE}/"
    COMMAND ${CMAKE_COMMAND} -E chdir "${CMAKE_BINARY_DIR}/pkg"
            ${CMAKE_COMMAND} -E tar cf "${CMAKE_BINARY_DIR}/ComparePlus.linux.zip" --format=zip ComparePlus
    DEPENDS ComparePlus
    COMMENT "Packaging ComparePlus.linux.zip")
