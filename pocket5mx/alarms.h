// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The diary's alarms, whatever else is going on, and when it's switched off.
#pragma once
namespace calendar { class Diary; }

namespace alarms {
void plan(const calendar::Diary& diary);             // after it's been read or changed. It has to stay where it is
void forget();                                       // the clock's being set
bool due();                                          // look every second or so
void attend();                                       // rings, until someone answers. What was on the screen is put back
extern bool attending;
void off();                                          // switches off until a key's pressed, ringing if it's time to
}
