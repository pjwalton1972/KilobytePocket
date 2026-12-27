// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Link: a computer looks after the files on the card, by the cable or a WiFi modem. link/ is the computer's half.
#pragma once
class Fat;
int share(Fat& own, Fat& files);                     // returns where to go next. own: Pocket's part of the card, or files again
extern void (*diaryChanged)();                       // there's another one on the card now
