# CPCSyntaxError — an Amstrad CPC / CPC Plus / GX4000 emulator.
#
# Targets:
#   cpcse-core   the emulation core (static library; the host's sockets and voices only)
#   imgui        Dear ImGui, docking branch (third_party/imgui)
#   rasm         the RASM assembler, built in (third_party/rasm)
#   cpcse        the desktop emulator (SDL2 + OpenGL + Dear ImGui)
#
# SDL2 is not bundled. On Windows point SDL2_ROOT at an SDL2 MinGW development
# package (the folder holding include/, lib/ and bin/) -- see third_party/SDL2/README.md.
# On Linux the system SDL2 is used: apt install libsdl2-dev libgl-dev.

cmake_minimum_required(VERSION 3.16)
project(CPCSyntaxError C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# C17 for the C files. GCC 15 and later take C23 when nothing is said, and there fmul and fdiv
# (the Ultraboost's fixed-point functions) are names of <math.h>.
set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
                      $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-parameter>)
  set(CMAKE_CXX_FLAGS_RELEASE "-O2")
  # The emulator is full of deliberate integer wrap (8- and 16-bit counters that
  # MUST wrap exactly as the hardware does), so signed-overflow UB assumptions
  # are not wanted anywhere near it.
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fwrapv>)
endif()

# Link-time optimisation in Release: the per-pixel monitor path crosses several source
# files, and only the linker can inline across them (about 10% faster, same output).
# -DCPCSE_LTO=OFF to build without.
option(CPCSE_LTO "Link-time optimisation in Release builds" ON)
if(CPCSE_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
  include(CheckIPOSupported)
  check_ipo_supported(RESULT cpcseIpo OUTPUT cpcseIpoWhy LANGUAGES CXX)
  if(cpcseIpo)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
  else()
    message(STATUS "LTO not available: ${cpcseIpoWhy}")
  endif()
endif()

# --------------------------------------------------------------- the core
file(GLOB CPCSE_CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp)
add_library(cpcse-core STATIC ${CPCSE_CORE_SOURCES})
target_include_directories(cpcse-core PUBLIC src src/core)
# THE ULTRABOOST CARD (preview). Its device code is the card firmware's own code: src/ultraboost
# is a copy of the firmware's device files (github.com/WacKEDmaN/Ultraboost, firmware/src). It is
# built here with the host bus + HAL in src/core/ultraboost.cpp. The card has its OWN V9990: the
# firmware's core, in namespace ub. The GFX9000 is a separate device with the emulator's own
# V9990 (src/core/v9990.cpp, namespace cpcse).
set(CPCSE_ULTRABOOST_FW "${CMAKE_CURRENT_SOURCE_DIR}/src/ultraboost" CACHE PATH "Ultraboost firmware device files")
target_sources(cpcse-core PRIVATE
  ${CPCSE_ULTRABOOST_FW}/rom.c
  ${CPCSE_ULTRABOOST_FW}/devices.c
  ${CPCSE_ULTRABOOST_FW}/copro.c
  ${CPCSE_ULTRABOOST_FW}/font_ub8.c
  ${CPCSE_ULTRABOOST_FW}/help_text.c
  ${CPCSE_ULTRABOOST_FW}/splash.c
  ${CPCSE_ULTRABOOST_FW}/sound.c
  ${CPCSE_ULTRABOOST_FW}/scope.c
  ${CPCSE_ULTRABOOST_FW}/opl4.c
  ${CPCSE_ULTRABOOST_FW}/opl4io.c
  ${CPCSE_ULTRABOOST_FW}/song.c
  ${CPCSE_ULTRABOOST_FW}/film.c
  ${CPCSE_ULTRABOOST_FW}/pict.c
  ${CPCSE_ULTRABOOST_FW}/prog.c
  ${CPCSE_ULTRABOOST_FW}/m33.c
  ${CPCSE_ULTRABOOST_FW}/film_hot.c
  ${CPCSE_ULTRABOOST_FW}/film_hot_e.c
  ${CPCSE_ULTRABOOST_FW}/engine.c
  ${CPCSE_ULTRABOOST_FW}/cpcbus.c
  ${CPCSE_ULTRABOOST_FW}/splash_art.c
  ${CPCSE_ULTRABOOST_FW}/v9990_core.cpp
  ${CPCSE_ULTRABOOST_FW}/v9990_port.cpp
  ${CPCSE_ULTRABOOST_FW}/cpcvid.c)
target_include_directories(cpcse-core PUBLIC ${CPCSE_ULTRABOOST_FW})
# The card programs' processor: a multiplication and an addition are two, each rounded, as on the card
set_source_files_properties(${CPCSE_ULTRABOOST_FW}/m33.c PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
# The card at its own speed: each coprocessor command takes the time the card's bench measured
# (copro_timing.h). CPCSE_ULTRABOOST_FAST=1 at run time makes the card instant.
target_compile_definitions(cpcse-core PUBLIC UB_TIMING_MODEL=1)
# The card's V9990 core in its own namespace (not the GFX9000's cpcse::V9990).
target_compile_definitions(cpcse-core PUBLIC UB_V9990_NS=ub)

# ymfm (Aaron Giles, BSD-3; third_party/ymfm) -- the YMF278B (OPL4) inside the OPL4 card.
add_library(ymfm STATIC
  third_party/ymfm/ymfm_opl.cpp
  third_party/ymfm/ymfm_pcm.cpp
  third_party/ymfm/ymfm_adpcm.cpp
)
target_include_directories(ymfm PUBLIC third_party/ymfm)
target_compile_options(ymfm PRIVATE -w)
target_link_libraries(cpcse-core PUBLIC ymfm)
# The GI SP0256 (MAME's, Joseph Zbiciak and Tim Lindner, BSD-3; third_party/sp0256) -- the
# SSA-1 / dk'tronics / LambdaSpeak 3 speech chip.
add_library(sp0256 STATIC third_party/sp0256/sp0256.cpp)
target_include_directories(sp0256 PUBLIC third_party/sp0256)
target_compile_options(sp0256 PRIVATE -w)
target_link_libraries(cpcse-core PUBLIC sp0256)
# minimp3 (lieff, CC0; third_party/minimp3) -- the LambdaSpeak 3 MP3 module's decoder.
add_library(minimp3 STATIC third_party/minimp3/minimp3_impl.cpp)
target_include_directories(minimp3 PUBLIC third_party/minimp3)
target_compile_options(minimp3 PRIVATE -w)
target_link_libraries(cpcse-core PUBLIC minimp3)
# UnRAR 7.3.3 (Alexander Roshal, RARLAB; freeware, third_party/unrar/license.txt; from
# www.rarlab.com/rar/unrarsrc-7.3.3.tar.gz) -- a dropped .rar's disc, cartridge, snapshot or
# tape (src/gui/rar_read.cpp). Built as its library (RARDLL), as UnRAR.dll is.
set(UNRAR_SOURCES rar strlist strfn pathfn smallfn global file filefn filcreat archive arcread unicode
    system crypt crc rawread encname resource match timefn rdwrfn consio options errhnd rarvm
    secpassword rijndael getbits sha1 sha256 blake2s hash extinfo extract volume list find unpack
    headers threadpool rs16 cmddata ui largepage filestr scantree dll qopen)
list(TRANSFORM UNRAR_SOURCES PREPEND third_party/unrar/)
list(TRANSFORM UNRAR_SOURCES APPEND .cpp)
if(WIN32)   # the Windows parts UnRARDll.vcxproj adds
  list(APPEND UNRAR_SOURCES third_party/unrar/isnt.cpp third_party/unrar/motw.cpp)
endif()
add_library(unrar STATIC ${UNRAR_SOURCES})
target_include_directories(unrar PUBLIC third_party/unrar)
target_compile_definitions(unrar PRIVATE RARDLL UNRAR SILENT)
target_compile_options(unrar PRIVATE -w)
if(WIN32)
  target_link_libraries(unrar PUBLIC advapi32 shell32)
else()
  target_compile_definitions(unrar PRIVATE _FILE_OFFSET_BITS=64 _LARGEFILE_SOURCE)
endif()
target_link_libraries(cpcse-core PUBLIC unrar)
# The SPS decoder library 5.1 (CAPSImage; Istvan Fabian, KryoFlux Products & Services; its
# licence, third_party/capsimage/LICENCE.txt, is for non-commercial use only) -- IPF disc images.
file(GLOB CAPSIMAGE_SOURCES third_party/capsimage/src/Core/*.cpp third_party/capsimage/src/CAPSImg/*.cpp third_party/capsimage/src/Codec/*.cpp)
list(FILTER CAPSIMAGE_SOURCES EXCLUDE REGEX "dllmain\\.cpp$")
set(CAPSIMAGE_GENERATED ${CMAKE_CURRENT_BINARY_DIR}/capsimage)
set(MAJOR_VERSION 5)
set(MINOR_VERSION 1)
set(HAVE_STRUCT_DIRENT_D_TYPE 1)
if(WIN32)
  set(HAVE_STRUCT_DIRENT_D_TYPE 0)
endif()
configure_file(third_party/capsimage/src/config.h.in ${CAPSIMAGE_GENERATED}/config.h)
configure_file(third_party/capsimage/src/LibIPF/CapsLibVersion.h.in ${CAPSIMAGE_GENERATED}/CapsLibVersion.h)
add_library(capsimage STATIC ${CAPSIMAGE_SOURCES})
target_include_directories(capsimage PRIVATE third_party/capsimage/src/CAPSImg third_party/capsimage/src/Codec third_party/capsimage/src/Device)
target_include_directories(capsimage PUBLIC ${CAPSIMAGE_GENERATED} third_party/capsimage/src/LibIPF third_party/capsimage/src/Core)
target_compile_definitions(capsimage PRIVATE HAVE_CONFIG_H=1)
target_compile_options(capsimage PRIVATE -w)
target_link_libraries(cpcse-core PUBLIC capsimage)

# The M4's WiFi is the host's network (its sockets; DNS and downloads on threads), and
# LambdaSpeak 3's Epson / DECtalk speech is the host's voices (SAPI on Windows).
find_package(Threads REQUIRED)
target_link_libraries(cpcse-core PUBLIC Threads::Threads)
# The host MIDI out (host_midi.cpp): AudioToolbox on macOS; dlopen of libasound on Linux.
if(APPLE)
  target_link_libraries(cpcse-core PUBLIC "-framework AudioToolbox" "-framework AudioUnit" "-framework CoreAudio" "-framework CoreFoundation")
elseif(UNIX)
  target_link_libraries(cpcse-core PUBLIC ${CMAKE_DL_LIBS})
endif()
if(WIN32)
  target_link_libraries(cpcse-core PUBLIC ws2_32 winhttp sapi ole32 uuid winmm)   # winmm: the host MIDI out (host_midi)
endif()

# --------------------------------------------------------------- SDL2
# cpcse-sdl carries SDL2 + OpenGL for every target that needs them.
add_library(cpcse-sdl INTERFACE)
if(WIN32)
  # Windows: an SDL2 MinGW development package. (The default is not cached as
  # SDL2_ROOT: CMake reads <Package>_ROOT as a find_package search prefix.)
  if(DEFINED SDL2_ROOT)
    set(SDL2_LOCAL ${SDL2_ROOT})
  else()
    set(SDL2_LOCAL ${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2)
  endif()
  if(NOT EXISTS "${SDL2_LOCAL}/include/SDL2/SDL.h")
    message(FATAL_ERROR "SDL2 not found in ${SDL2_LOCAL}. Download the SDL2 MinGW development "
                        "package and pass -DSDL2_ROOT=<its x86_64-w64-mingw32 folder>, or unpack "
                        "it into third_party/SDL2 (see third_party/SDL2/README.md).")
  endif()
  target_include_directories(cpcse-sdl INTERFACE ${SDL2_LOCAL}/include/SDL2)
  # Link order matters on MinGW: mingw32, SDL2main, then the SDL2 DLL import library.
  target_link_libraries(cpcse-sdl INTERFACE
    mingw32 ${SDL2_LOCAL}/lib/libSDL2main.a ${SDL2_LOCAL}/lib/libSDL2.dll.a
    opengl32 gdi32 winmm imm32 urlmon ole32)
else()
  # Linux and friends: the system SDL2 (apt install libsdl2-dev libgl-dev).
  set(OpenGL_GL_PREFERENCE GLVND)
  find_package(OpenGL REQUIRED)
  find_package(Threads REQUIRED)
  find_package(SDL2 CONFIG QUIET)
  if(TARGET SDL2::SDL2)
    target_link_libraries(cpcse-sdl INTERFACE SDL2::SDL2)
  else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2PC REQUIRED IMPORTED_TARGET sdl2)
    target_link_libraries(cpcse-sdl INTERFACE PkgConfig::SDL2PC)
  endif()
  target_link_libraries(cpcse-sdl INTERFACE OpenGL::GL Threads::Threads ${CMAKE_DL_LIBS})
  if(APPLE)
    # macOS marks OpenGL deprecated (it still works, as a 3.2 Core context: src/gui/main.cpp)
    target_compile_definitions(cpcse-sdl INTERFACE GL_SILENCE_DEPRECATION)
  endif()
endif()

# --------------------------------------------------------------- Dear ImGui
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/imgui_demo.cpp
  ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
  ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_link_libraries(imgui PUBLIC cpcse-sdl)

# --------------------------------------------------------------- RASM
# RASM (Edouard BERGE, MIT) with every cruncher it ships. Each cruncher keeps its
# own include path: apultra, LZSA and salvador all have a matchfinder.h. exit()
# is renamed so a fatal assembly returns to the emulator (src/gui/rasm_bridge.c).
set(RASM_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/rasm)
set(RASM_DSS ${RASM_DIR}/apultra-master/src/libdivsufsort)
add_library(rasm-crunchers OBJECT
  ${RASM_DSS}/lib/divsufsort.c ${RASM_DSS}/lib/divsufsort_utils.c
  ${RASM_DSS}/lib/sssort.c ${RASM_DSS}/lib/trsort.c)
target_include_directories(rasm-crunchers PRIVATE ${RASM_DSS}/include)
add_library(rasm-apultra OBJECT
  ${RASM_DIR}/apultra-master/src/expand.c ${RASM_DIR}/apultra-master/src/matchfinder.c
  ${RASM_DIR}/apultra-master/src/shrink.c)
target_include_directories(rasm-apultra PRIVATE ${RASM_DSS}/include ${RASM_DIR}/apultra-master/src)
set(LZSA_SRC ${RASM_DIR}/lzsa-master/src)
add_library(rasm-lzsa OBJECT
  ${LZSA_SRC}/dictionary.c ${LZSA_SRC}/expand_block_v1.c ${LZSA_SRC}/expand_block_v2.c
  ${LZSA_SRC}/expand_context.c ${LZSA_SRC}/expand_inmem.c ${LZSA_SRC}/frame.c
  ${LZSA_SRC}/matchfinder.c ${LZSA_SRC}/shrink_block_v1.c ${LZSA_SRC}/shrink_block_v2.c
  ${LZSA_SRC}/shrink_context.c ${LZSA_SRC}/shrink_inmem.c ${LZSA_SRC}/stream.c)
target_include_directories(rasm-lzsa PRIVATE ${RASM_DSS}/include ${LZSA_SRC})
add_library(rasm-salvador OBJECT
  ${RASM_DIR}/salvador/src/expand.c ${RASM_DIR}/salvador/src/matchfinder.c
  ${RASM_DIR}/salvador/src/shrink.c)
target_include_directories(rasm-salvador PRIVATE ${RASM_DSS}/include ${RASM_DIR}/salvador/src)
add_library(rasm STATIC
  ${RASM_DIR}/rasm.c
  src/gui/rasm_bridge.c
  $<TARGET_OBJECTS:rasm-crunchers> $<TARGET_OBJECTS:rasm-apultra>
  $<TARGET_OBJECTS:rasm-lzsa> $<TARGET_OBJECTS:rasm-salvador>)
target_include_directories(rasm PUBLIC ${RASM_DIR})
set_source_files_properties(${RASM_DIR}/rasm.c PROPERTIES
  COMPILE_DEFINITIONS "INTEGRATED_ASSEMBLY;RASM_PRODUCTION_WITHOUT_AUTOTEST;exit=rasm_bridge_exit")
if(MINGW)   # salvador's declarations, which rasm.c hides from _WIN32 (src/gui/rasm_mingw.h)
  set_source_files_properties(${RASM_DIR}/rasm.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/src/gui/rasm_mingw.h")
endif()
# ...and without link-time optimisation: rasm.c declares salvador_compress and
# salvador_get_max_compressed_size with other types than salvador's sources define them.
foreach(t rasm rasm-crunchers rasm-apultra rasm-lzsa rasm-salvador)
  target_compile_options(${t} PRIVATE -w -O2)
  set_target_properties(${t} PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
endforeach()
if(WIN32)
  target_link_libraries(rasm PUBLIC ws2_32)   # rasm's web directives
endif()

# --------------------------------------------------------------- the emulator
add_executable(cpcse
  src/gui/main.cpp
  src/gui/crash_report.cpp
  src/gui/emuhost.cpp
  src/gui/crt_filter.cpp
  src/gui/gui_shell.cpp
  src/gui/gui_debug_tools.cpp
  src/gui/disasm_export.cpp
  src/gui/gui_shell_tools.cpp
  src/gui/gui_update.cpp
  src/gui/updater.cpp
  src/gui/gui_shell_theme.cpp
  src/gui/gui_theme.cpp
  src/gui/gui_picogx.cpp
  src/gui/gui_panels.cpp
  src/gui/gui_widgets.cpp
  src/gui/gui_debugger.cpp
  src/gui/gui_debug_views.cpp
  src/gui/gui_memory_views.cpp
  src/gui/gui_dsk_editor.cpp
  src/gui/gui_cheats.cpp
  src/gui/gui_logic.cpp
  src/gui/gui_expansion.cpp
  src/gui/gui_profiler.cpp
  src/gui/gui_gfx_finder.cpp
  src/gui/gui_cro.cpp
  src/gui/gui_keyboard.cpp
  src/gui/gui_assembler.cpp
  src/gui/gui_assembler_edit.cpp
  src/gui/asm_nops.cpp
  src/gui/c_build.cpp
  src/gui/rasm_external.cpp
  src/gui/cpct_assets.cpp
  src/gui/cpct_media.cpp
  src/gui/cpct_img.cpp
  src/gui/png_decode.cpp
  src/gui/zip_read.cpp
  src/gui/rar_read.cpp
  src/gui/zx_compress.cpp
  src/gui/gui_basic.cpp
  src/gui/asm_highlight.cpp
  src/gui/devserver.cpp
  src/gui/png_encode.cpp
  src/gui/devnet.cpp
)
# A GUI-subsystem executable: no console window. SDL2main provides the WinMain
# and forwards to main() (renamed SDL_main).
set_target_properties(cpcse PROPERTIES WIN32_EXECUTABLE TRUE)
target_include_directories(cpcse PRIVATE src)
target_link_libraries(cpcse PRIVATE cpcse-core imgui rasm cpcse-sdl)
if(MINGW)
  # Ship one DLL (SDL2.dll), not the GCC runtime as well.
  target_link_options(cpcse PRIVATE -static-libgcc -static-libstdc++ -static)
endif()
if(WIN32)
  target_link_libraries(cpcse PRIVATE ws2_32)   # the GDB server and command API
  target_sources(cpcse PRIVATE src/gui/cpcse.rc)   # the manifest: UTF-8 file names (Windows 10 1903+)
  # SDL2.dll must sit next to the executable at runtime.
  add_custom_command(TARGET cpcse POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL2_LOCAL}/bin/SDL2.dll $<TARGET_FILE_DIR:cpcse>)
endif()
# The firmware in roms/ and the drive/keyboard recordings in sounds/ go beside the
# executable: that is where the emulator looks for them.
add_custom_command(TARGET cpcse POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/roms $<TARGET_FILE_DIR:cpcse>/roms
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/sounds $<TARGET_FILE_DIR:cpcse>/sounds)

# --------------------------------------------------------------- cpcse-ctl
# The command API's client (docs/external-debugging.md): cpcse-ctl load game.bin 0x4000 entry
add_executable(cpcse-ctl tools/ctl/ctl.cpp src/gui/devnet.cpp)
target_include_directories(cpcse-ctl PRIVATE src)
if(MINGW)
  target_link_options(cpcse-ctl PRIVATE -static-libgcc -static-libstdc++ -static)
endif()
if(WIN32)
  target_link_libraries(cpcse-ctl PRIVATE ws2_32)
  target_sources(cpcse-ctl PRIVATE src/gui/cpcse.rc)   # UTF-8 arguments: the paths it passes on
endif()
