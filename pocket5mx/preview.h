// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Shows a document's pages as they'd be on paper.
#pragma once
#include "document.h"
#include "pages.h"
// Which Key it was left with, if that's somewhere to go; or 0.
int preview(const Document& d, const std::string& date);
int preview(const pages::Source& s);
