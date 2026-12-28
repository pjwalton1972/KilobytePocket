# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# The core and its tests. The Android app has its own CMakeLists.txt.
cmake_minimum_required(VERSION 3.16)
project(kilobytepocket CXX ASM)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_library(core STATIC core/i8088.cpp core/lx200.cpp core/uart.cpp core/netcard.cpp core/pppline.cpp core/lx200_bios.cpp core/lx200_graphics.cpp core/pcdisk.cpp core/drives.cpp
    core/arm.cpp core/s1d13506.cpp core/jornada.cpp core/cfcard.cpp core/psion5mx.cpp
    core/internet.cpp core/ppp.cpp core/modem.cpp)
find_package(Threads REQUIRED)
target_link_libraries(core PUBLIC Threads::Threads)
target_compile_options(core PRIVATE -Wall -Wextra)
# These are what Psiren (https://github.com/pjwalton1972/Psiren) is tried on, and all it needs from here.
add_executable(psion tests/psion.cpp)
target_link_libraries(psion core)
add_executable(modem tests/modem.cpp)
target_link_libraries(modem core)
target_include_directories(core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/core)
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    return()
endif()
add_executable(headless tests/headless.cpp)
target_link_libraries(headless core)
target_compile_definitions(headless PRIVATE FREEDOS="${CMAKE_SOURCE_DIR}/assets/freedos.img")
add_executable(jornada tests/jornada.cpp)
target_link_libraries(jornada core)
enable_testing()
add_test(NAME boots COMMAND headless run 60 want "Kilobyte Pocket" want "C:\\>")
add_test(NAME graphics COMMAND headless files ${CMAKE_SOURCE_DIR}/tests/dos run 60 type "a:gfx\\n" run 120 want "INT 5F: OK")
add_test(NAME comport COMMAND headless modem run 60 type "term\\n" run 30 type "ati\\n" run 30 want "Kilobyte Pocket WiFi modem")
add_test(NAME netcard COMMAND headless files ${CMAKE_SOURCE_DIR}/tests/dos modem run 60 type "a:ping\\n" run 500 want "PING: OK")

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

# Psiren (assets/psiren.img, from https://github.com/pjwalton1972/Psiren by way of tools/psiren.sh) starts here, with a card that has two parts, and games are put on that.
add_executable(bring tests/bring.cpp psiren/bring.cpp psiren/disks.cpp psiren/fat.cpp)
target_link_libraries(bring core)
add_test(NAME psirencard COMMAND bring ${CMAKE_SOURCE_DIR}/assets/freedos.img psiren-card.img ${CMAKE_SOURCE_DIR}/assets/stories/ZORK1.Z3)
add_test(NAME psiren COMMAND psion - image psiren-card.img run 100 clock 1798222000 start ${CMAKE_SOURCE_DIR}/assets/psiren.img 0x20000 run 60 colour 330 5 101410 colour 470 100 99AA88 key 0x30 run 30 type "Hello" run 300 colour 2 30 101410 files)
set_tests_properties(psiren PROPERTIES PASS_REGULAR_EXPRESSION "STORIES/ZORK1.Z3")
set_tests_properties(psirencard PROPERTIES FIXTURES_SETUP psirencard)
set_tests_properties(psiren PROPERTIES FIXTURES_REQUIRED psirencard)

# The 5mx's pretend WiFi modem.
add_test(NAME modem COMMAND modem)
