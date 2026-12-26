// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Small things of ours that go on DOS's drive: a terminal, and what mTCP needs to use the network card.
#pragma once
#include "extras.inc"

static const char NET_BAT[] =
    "@ECHO OFF\r\n"
    "REM Gets mTCP ready: http://www.brutman.com/mTCP. Have it in C:\\MTCP, or C:\\DOWNLOAD.\r\n"
    "SET MTCPCFG=C:\\MTCP.CFG\r\n"
    "FOR %%D IN (MTCP MTCP_202 MTCP_2~1 DOWNLOAD) DO IF EXIST C:\\%%D\\DHCP.EXE SET PATH=C:\\;C:\\%%D\r\n"
    "IF EXIST C:\\DHCP.EXE SET PATH=C:\\\r\n"
    "DHCP\r\n"
    "IF ERRORLEVEL 1 ECHO Is the modem on? And is mTCP in C:\\MTCP?\r\n";
static const char MTCP_CFG[] = "PACKETINT 0x60\r\nHOSTNAME POCKET\r\n";
