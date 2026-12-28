# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
cmake_minimum_required(VERSION 3.22)
project(pocket_android CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CORE ${CMAKE_SOURCE_DIR}/../../../../core)
add_library(pocket SHARED native.cpp ${CORE}/i8088.cpp ${CORE}/lx200.cpp ${CORE}/uart.cpp ${CORE}/netcard.cpp ${CORE}/pppline.cpp ${CORE}/lx200_bios.cpp ${CORE}/lx200_graphics.cpp ${CORE}/pcdisk.cpp ${CORE}/drives.cpp
    ${CORE}/arm.cpp ${CORE}/s1d13506.cpp ${CORE}/jornada.cpp ${CORE}/cfcard.cpp ${CORE}/psion5mx.cpp
    ${CORE}/internet.cpp ${CORE}/ppp.cpp ${CORE}/modem.cpp
    ${CORE}/../pocket5mx/bring.cpp ${CORE}/../pocket5mx/disks.cpp ${CORE}/../pocket5mx/fat.cpp)
target_compile_options(pocket PRIVATE -O2 -Wall -Wextra)
target_link_options(pocket PRIVATE -Wl,-z,max-page-size=16384)
target_link_libraries(pocket android aaudio log z)
