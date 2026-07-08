cmake_minimum_required(VERSION 3.18)

project(AutoPiano)

set(CMAKE_SYSTEM_VERSION 10.0.19041.0 CACHE STRING "" FORCE)

include_directories(
    ${CMAKE_SOURCE_DIR}/src
)

add_executable (AutoPiano 
    src/AutoPiano/main.cpp

    src/MidiFile/Binasc.cpp
    src/MidiFile/MidiEvent.cpp
    src/MidiFile/MidiEventList.cpp
    src/MidiFile/MidiFile.cpp
    src/MidiFile/MidiMessage.cpp
    src/MidiFile/Options.cpp
)

target_link_directories(AutoPiano PRIVATE src/EasyX/)
