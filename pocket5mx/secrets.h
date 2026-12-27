// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
class Fat;
bool secrets(Fat& card);                             // sees that numbers can't be guessed, with someone's help if need be. False if they'd rather not
bool secretsReady(Fat& card);                        // whether they can be already, with no one asked
void keepSecrets(Fat& card);                         // what's happened since goes towards the next time
