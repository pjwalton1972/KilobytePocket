// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
class Fat;
int web(Fat& card);                                  // returns where to go next
void webServer(Fat& card);                           // asks where the web server is
