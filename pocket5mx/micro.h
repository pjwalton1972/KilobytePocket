// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// RetroBeeb Mini: a BBC Micro Model B, with discs from the card.
#pragma once
class Fat;
int micro(Fat& card, const char* disc = nullptr);    // disc: one to start straight away. Returns where to go next
