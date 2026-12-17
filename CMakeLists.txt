# Coded Messaging System
# Build file for Visual Studio 2022 ("File > Open > Folder..." on this repo).
#
# Any .cpp file under src/ is picked up automatically.

cmake_minimum_required(VERSION 3.16)
project(CodedMessagingSystem LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Link the C runtime into the .exe, so cms.exe can be copied to another PC
# (e.g. the second station) and run without installing Visual Studio there.
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Collect every .cpp file under src/ (re-checked each build, so new files just work)
file(GLOB_RECURSE CMS_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.cpp")

add_executable(cms ${CMS_SOURCES})

# Lets every file write #include "comms/comms.h", "audio/audio.h", etc.
target_include_directories(cms PRIVATE "${CMAKE_SOURCE_DIR}/src")

target_compile_definitions(cms PRIVATE
    _CRT_SECURE_NO_WARNINGS   # allow fopen/strcpy without the Microsoft "_s" warnings
    NOMINMAX                  # stop windows.h from defining min() and max() macros
)

# winmm = Windows sound API (waveIn / waveOut) used by src/audio
# setupapi = Device Manager's device list, used by src/comms/portlist.cpp (COM port names)
target_link_libraries(cms PRIVATE winmm setupapi)

if(MSVC)
    target_compile_options(cms PRIVATE /W3 /utf-8)
endif()

# ---------------------------------------------------------------------------------------
# Home station prototype in C (written by Aaron), built as its own program: home_station.exe
# Its cms.cfg and fortunes.txt are copied next to the .exe, where it looks for them.
# ---------------------------------------------------------------------------------------
add_executable(home_station "${CMAKE_SOURCE_DIR}/prototypes/home_station/home_station.c")
target_compile_definitions(home_station PRIVATE HOME_STATION_STANDALONE _CRT_SECURE_NO_WARNINGS)
configure_file("${CMAKE_SOURCE_DIR}/prototypes/home_station/cms.cfg"      "${CMAKE_BINARY_DIR}/cms.cfg"      COPYONLY)
configure_file("${CMAKE_SOURCE_DIR}/prototypes/home_station/fortunes.txt" "${CMAKE_BINARY_DIR}/fortunes.txt" COPYONLY)

# ---------------------------------------------------------------------------------------
# Window version, cms_gui.exe. Same modules as cms.exe (everything under src/ except the
# console main.cpp) plus gui/gui_main.cpp. Plain Win32, so nothing extra to install.
# ---------------------------------------------------------------------------------------
set(CMS_GUI_SOURCES ${CMS_SOURCES})
list(REMOVE_ITEM CMS_GUI_SOURCES "${CMAKE_SOURCE_DIR}/src/main.cpp")
add_executable(cms_gui WIN32 ${CMS_GUI_SOURCES} "${CMAKE_SOURCE_DIR}/gui/gui_main.cpp")
target_include_directories(cms_gui PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(cms_gui PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_link_libraries(cms_gui PRIVATE winmm setupapi comctl32 comdlg32 shell32)
if(MSVC)
    target_compile_options(cms_gui PRIVATE /W3 /utf-8)
endif()
