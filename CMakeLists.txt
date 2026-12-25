# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# The core and its tests. The Android app has its own CMakeLists.txt.
cmake_minimum_required(VERSION 3.16)
project(kilobytepocket CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_library(core STATIC core/i8088.cpp core/lx200.cpp core/lx200_bios.cpp core/lx200_graphics.cpp core/pcdisk.cpp core/drives.cpp
    core/arm.cpp core/s1d13506.cpp core/jornada.cpp core/cfcard.cpp core/psion5mx.cpp
    core/internet.cpp core/ppp.cpp core/modem.cpp)
find_package(Threads REQUIRED)
target_link_libraries(core PUBLIC Threads::Threads)
target_compile_options(core PRIVATE -Wall -Wextra)
add_executable(headless tests/headless.cpp)
target_link_libraries(headless core)
target_compile_definitions(headless PRIVATE FREEDOS="${CMAKE_SOURCE_DIR}/assets/freedos.img")
add_executable(jornada tests/jornada.cpp)
target_link_libraries(jornada core)
enable_testing()
add_test(NAME boots COMMAND headless run 60 want "Kilobyte Pocket" want "C:\\>")
add_test(NAME graphics COMMAND headless files ${CMAKE_SOURCE_DIR}/tests/dos run 60 type "a:gfx\\n" run 120 want "INT 5F: OK")

add_executable(psion tests/psion.cpp)
target_link_libraries(psion core)
# A CompactFlash card: long names there and back.
add_executable(cards tests/cards.cpp)
target_link_libraries(cards core)
add_test(NAME cards COMMAND cards)
# The Jornada and the 5mx, with stand-ins for their ROMs.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME makerom COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/make-test-rom.py testrom.bin)
add_test(NAME jornada COMMAND jornada testrom.bin none run 30 colour 300 100 CEAA00 tap 300 100 colour 300 100 00BE00 swap colour 300 100 00BE00 run 10 colour 300 100 00BE00)
add_test(NAME makepsionrom COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/make-test-rom.py psionrom.bin psion)
add_test(NAME psion COMMAND psion psionrom.bin run 30 colour 300 100 353C30 tap 300 100 colour 300 100 3E4638 swap colour 300 100 3E4638 run 10 colour 300 100 3E4638)
set_tests_properties(makerom makepsionrom PROPERTIES FIXTURES_SETUP rom)
set_tests_properties(jornada psion PROPERTIES FIXTURES_REQUIRED rom)

# The Series 5mx's own DOS (pocket5mx) has a PC processor in ARM code: checked against ours, if there's an assembler.
find_program(ARM_GCC arm-none-eabi-gcc)
if(ARM_GCC AND UNIX)
    add_executable(core86 tests/core86.cpp core/arm.cpp)
    add_test(NAME makecore86 COMMAND sh ${CMAKE_SOURCE_DIR}/pocket5mx/core.sh ${CMAKE_BINARY_DIR}/core86.bin)
    add_test(NAME core86 COMMAND core86 core86.bin 3000000)
    set_tests_properties(makecore86 PROPERTIES FIXTURES_SETUP core86)
    set_tests_properties(core86 PROPERTIES FIXTURES_REQUIRED core86)
endif()

# What's on the bare 5mx besides DOS: its files and its notes.
add_executable(makecard pocket5mx/makecard.cpp)
target_link_libraries(makecard core)
add_executable(fat tests/fat.cpp pocket5mx/fat.cpp)
add_executable(notes tests/notes.cpp pocket5mx/ui.cpp pocket5mx/fat.cpp pocket5mx/calendar.cpp pocket5mx/alarms.cpp)
add_executable(apps tests/apps.cpp pocket5mx/notes.cpp pocket5mx/diary.cpp pocket5mx/contacts.cpp pocket5mx/vcard.cpp pocket5mx/sums.cpp pocket5mx/work.cpp pocket5mx/buttons.cpp pocket5mx/ui.cpp pocket5mx/fat.cpp pocket5mx/calendar.cpp pocket5mx/alarms.cpp)
add_test(NAME apps COMMAND apps card16.img 40000)
add_test(NAME makecard COMMAND makecard ${CMAKE_SOURCE_DIR}/assets/freedos.img ${CMAKE_SOURCE_DIR}/README.md ${CMAKE_SOURCE_DIR}/LICENSE 16 card16.img)
add_test(NAME fat COMMAND fat card16.img card16.out)
add_test(NAME notes COMMAND notes)
add_executable(calendar tests/calendar.cpp pocket5mx/calendar.cpp)
add_test(NAME calendar COMMAND calendar)
add_executable(cards5mx tests/vcard.cpp pocket5mx/vcard.cpp)
add_test(NAME vcard COMMAND cards5mx)
add_executable(work tests/work.cpp pocket5mx/work.cpp)
add_test(NAME sums COMMAND work)
add_test(NAME pocket COMMAND psion - image card16.img run 100 clock 1798222000 start ${CMAKE_SOURCE_DIR}/assets/pocket5mx.img 0x20000 run 60 colour 420 12 101410 colour 500 4 99AA88 key 0x30 run 30 type "Hello" run 300 colour 2 30 101410 eject)
set_tests_properties(makecard PROPERTIES FIXTURES_SETUP card16)
set_tests_properties(fat apps pocket PROPERTIES FIXTURES_REQUIRED card16)

# The 5mx's pretend WiFi modem.
add_executable(modem tests/modem.cpp)
target_link_libraries(modem core)
add_test(NAME modem COMMAND modem)
