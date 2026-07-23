cmake_minimum_required(VERSION 3.18)

project(AutoPiano)

set(CMAKE_SYSTEM_VERSION 10.0.19041.0 CACHE STRING "" FORCE)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(
    ${CMAKE_SOURCE_DIR}/src
)

add_executable (AutoPiano
    src/AutoPiano/main.cpp
    src/AutoPiano/app.manifest

    src/MidiFile/Binasc.cpp
    src/MidiFile/MidiEvent.cpp
    src/MidiFile/MidiEventList.cpp
    src/MidiFile/MidiFile.cpp
    src/MidiFile/MidiMessage.cpp
    src/MidiFile/Options.cpp
)

set_target_properties(AutoPiano PROPERTIES
    WIN32_EXECUTABLE TRUE
)

target_link_libraries(AutoPiano PRIVATE
    comctl32
    comdlg32
    dwmapi
    winmm
)

target_link_options(AutoPiano PRIVATE /MANIFESTUAC:NO)

target_compile_options(AutoPiano PRIVATE /utf-8)
