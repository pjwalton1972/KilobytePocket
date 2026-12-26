// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Asking for a file's password, and giving it one. For Words and Sheet.
#pragma once
#include "lock.h"
class Fat;
// Makes raw what's inside, if it's locked. False if it can't be, with why; which is nullptr if they'd rather not.
bool unlock(std::string& raw, Lock& l, const std::string& name, const char*& why);
// Gives it a password, changes it or takes it away. Whether it did.
bool choosePassword(Fat& card, Lock& l);
std::string lockUp(std::string plain, Lock& l);      // with its password, if it has one
