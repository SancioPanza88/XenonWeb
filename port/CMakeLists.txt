# XenonWeb: OrbisWeb's three programs for the Xbox 360, built from OrbisWeb's own sources (orbisweb/app/src)
# on the compat library (port/compat) and WPE WebKit 2.54.2 as a shared library (one copy of its code in
# memory for the three processes, which matters with 512 MiB).
#
#   eboot.bin     the UI: the browser, WebKit's UI side, the WPE platform (as on the PS4)
#   wisp-web.bin  WebKit's web process (CPU rendering)
#   wisp-net.bin  WebKit's network process
#
# Built by scripts/build-app.sh with the Buildroot SDK's toolchain file and pkg-config.
cmake_minimum_required(VERSION 3.20)
project(xenonweb C CXX)

set(XENONWEB_VERSION "0.1.0" CACHE STRING "XenonWeb's version")
set(ORBISWEB ${CMAKE_CURRENT_LIST_DIR}/../orbisweb CACHE PATH "OrbisWeb's sources")
set(SRC ${ORBISWEB}/app/src)
set(COMPAT ${CMAKE_CURRENT_LIST_DIR}/compat)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WEBKIT REQUIRED IMPORTED_TARGET wpe-webkit-2.0 wpe-platform-2.0)
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET gio-2.0 gio-unix-2.0 gmodule-2.0 libsoup-3.0 libxml-2.0 sqlite3
    harfbuzz harfbuzz-icu icu-uc icu-i18n fontconfig freetype2 libpng libjpeg libwebp xkbcommon)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
pkg_check_modules(GST IMPORTED_TARGET gstreamer-1.0 gstreamer-base-1.0 gstreamer-audio-1.0)
pkg_check_modules(FFMPEG IMPORTED_TARGET libavformat libavcodec libswscale libswresample libavutil)
pkg_check_modules(ARIA2 IMPORTED_TARGET libaria2)
pkg_check_modules(ARCHIVE IMPORTED_TARGET libarchive)
find_path(FMT_INCLUDE fmt/format.h REQUIRED)

find_package(Threads REQUIRED)
set(XW_CXX_FLAGS -std=c++20 -O2 -fno-strict-aliasing)
# OrbisWeb's sources see the compat headers (orbis/*.h, ps4_kit.h) and its forced include first
set(XW_INCLUDE_FIRST -include ${COMPAT}/include/xw_force.h)
# What OrbisWeb's WebKit link gave its sources (app/CMakeLists.txt: wisp_link_webkit)
set(XW_WEBKIT_DEFS ENABLE_2022_GLIB_API=1 WTF_PLATFORM_WPE=1 ENABLE_WPE_PLATFORM=1)

# --- The compat library ------------------------------------------------------------------------------------
add_library(xwcompat STATIC ${COMPAT}/src/config.cpp ${COMPAT}/src/kit.cpp ${COMPAT}/src/kernel.cpp
    ${COMPAT}/src/system.cpp ${COMPAT}/src/audio_out.cpp ${COMPAT}/src/input.cpp ${COMPAT}/src/video_out.cpp
    ${COMPAT}/src/ime_dialog.cpp ${COMPAT}/src/glib_networking.cpp)
target_include_directories(xwcompat PRIVATE ${COMPAT}/include ${SRC}/ui/shell/third_party)
target_compile_options(xwcompat PRIVATE ${XW_CXX_FLAGS})
target_link_libraries(xwcompat PUBLIC PkgConfig::ALSA Threads::Threads)

# --- Shared by the three ----------------------------------------------------------------------------------
add_library(wisp_common OBJECT ${SRC}/common/wisp_log.cpp ${SRC}/common/wisp_settings.cpp
    ${SRC}/common/wisp_memory.cpp ${SRC}/common/wisp_handoff.cpp ${SRC}/common/wisp_icu.cpp)
target_include_directories(wisp_common BEFORE PRIVATE ${COMPAT}/include)
target_compile_options(wisp_common PRIVATE ${XW_INCLUDE_FIRST} ${XW_CXX_FLAGS})
target_compile_definitions(wisp_common PRIVATE WISP_VERSION="${XENONWEB_VERSION}")
target_link_libraries(wisp_common PRIVATE PkgConfig::DEPS)

function(xw_program target)
    target_include_directories(${target} BEFORE PRIVATE ${COMPAT}/include)
    target_compile_options(${target} PRIVATE ${XW_INCLUDE_FIRST} $<$<COMPILE_LANGUAGE:CXX>:${XW_CXX_FLAGS}>)
    target_compile_definitions(${target} PRIVATE WISP_VERSION="${XENONWEB_VERSION}" ${XW_WEBKIT_DEFS})
    target_link_libraries(${target} PRIVATE xwcompat PkgConfig::WEBKIT PkgConfig::DEPS)
    # (ps4_kit_configure_heap, the web process's wisp_gl_lookup, ...: defined for the PS4's runtime, unused here)
    target_link_options(${target} PRIVATE -Wl,--as-needed)
    install(TARGETS ${target} RUNTIME DESTINATION .)
endfunction()

# --- The UI (eboot.bin) ------------------------------------------------------------------------------------
add_executable(eboot.bin ${SRC}/ui/main.cpp ${SRC}/ui/browser.cpp ${SRC}/ui/cursor.cpp ${SRC}/ui/platform.cpp
    ${SRC}/ui/process_manager.cpp ${SRC}/ui/audio_out.cpp ${SRC}/ui/logins.cpp ${SRC}/ui/upload_server.cpp
    ${SRC}/ui/ext/extensions.cpp ${SRC}/ui/ext/package.cpp ${SRC}/ui/files/files.cpp ${SRC}/ui/pages.cpp
    ${SRC}/ui/shell/screen.cpp ${SRC}/ui/shell/input.cpp ${SRC}/ui/shell/keyboard.cpp ${SRC}/ui/shell/hwkeyboard.cpp
    ${SRC}/ui/shell/ps4_canvas.cpp ${SRC}/ui/shell/fileops.cpp ${SRC}/ui/shell/stb_impl.c ${SRC}/ui/dm/dm.cpp
    ${SRC}/ui/files/archives.cpp ${SRC}/ui/player/player.cpp $<TARGET_OBJECTS:wisp_common>)
target_include_directories(eboot.bin PRIVATE ${SRC}/ui/shell ${SRC}/ui/shell/compat ${SRC}/ui/shell/third_party ${FMT_INCLUDE})
target_compile_definitions(eboot.bin PRIVATE FMT_HEADER_ONLY)
xw_program(eboot.bin)
if (ARIA2_FOUND)
    target_link_libraries(eboot.bin PRIVATE PkgConfig::ARIA2)
    target_compile_definitions(eboot.bin PRIVATE WISP_HAVE_ARIA2=1)
endif ()
if (ARCHIVE_FOUND)
    target_link_libraries(eboot.bin PRIVATE PkgConfig::ARCHIVE)
    target_compile_definitions(eboot.bin PRIVATE WISP_HAVE_LIBARCHIVE=1)
endif ()
if (FFMPEG_FOUND)
    target_link_libraries(eboot.bin PRIVATE PkgConfig::FFMPEG)
    target_compile_definitions(eboot.bin PRIVATE WISP_HAVE_FFMPEG=1)
endif ()

# --- WebKit's processes ------------------------------------------------------------------------------------
add_executable(wisp-web.bin ${SRC}/child/child_main.cpp $<TARGET_OBJECTS:wisp_common>)
target_compile_definitions(wisp-web.bin PRIVATE WISP_CHILD_WEB)
xw_program(wisp-web.bin)
if (GST_FOUND)
    # GStreamer's start, and the sink that plays pages' sound through the UI (as on the PS4)
    target_sources(wisp-web.bin PRIVATE ${SRC}/child/gst_ps4_audiosink.c)
    target_compile_definitions(wisp-web.bin PRIVATE WISP_HAVE_GSTREAMER=1)
    target_link_libraries(wisp-web.bin PRIVATE PkgConfig::GST)
endif ()

add_executable(wisp-net.bin ${SRC}/child/child_main.cpp $<TARGET_OBJECTS:wisp_common>)
target_compile_definitions(wisp-net.bin PRIVATE WISP_CHILD_NETWORK)
xw_program(wisp-net.bin)
