// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
class Fat;
int notes(Fat& card);                                // returns when it's left, with where to go next (a ui::Key)
