// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The bare 5mx's contacts, with files as Android phones (2.1) and iPhones (3.0) make them.
#include "../pocket5mx/vcard.h"
#include <cstdio>

using namespace vcard;
static const char FILES[] =
    "BEGIN:VCARD\r\n"
    "VERSION:2.1\r\n"
    "N:Smith;John;;;\r\n"
    "FN:John Smith\r\n"
    "TEL;CELL:07700 900123\r\n"
    "TEL;HOME:01632 960001\r\n"
    "TEL;WORK;FAX:01632 960009\r\n"
    "EMAIL;HOME:john@example.com\r\n"
    "ADR;HOME:;;1 High Street;Hull;;HU1 1AA;UK\r\n"
    "BDAY:1970-05-04\r\n"
    "PHOTO;ENCODING=BASE64;JPEG:/9j/4AAQSk\r\n"
    " ZJRgABAQ==\r\n"
    "\r\n"
    "END:VCARD\r\n"
    "BEGIN:VCARD\r\n"
    "VERSION:2.1\r\n"
    "N;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=4D=C3=BC=6C=6C=65=72;=5A=6F=C3=AB;;;\r\n"
    "FN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=5A=6F=C3=AB=20=\r\n"
    "=4D=C3=BC=6C=6C=65=72\r\n"
    "TEL;CELL;PREF:+447700900456\r\n"
    "NOTE;ENCODING=QUOTED-PRINTABLE:Line one=0D=0Aline two\r\n"
    "END:VCARD\r\n"
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "PRODID:-//Apple Inc.//iPhone OS 26.2//EN\r\n"
    "N:Walton;Mum;;;\r\n"
    "FN:Mum Walton\r\n"
    "ORG:Home;\r\n"
    "item1.EMAIL;type=INTERNET;type=pref:mum@example.com\r\n"
    "item1.X-ABLabel:_$!<Other>!$_\r\n"
    "TEL;type=CELL;type=VOICE;type=pref:07700 900789\r\n"
    "item2.ADR;type=HOME;type=pref:;;2 Low Road\\, Flat 3;Hull;East Yorkshire;HU2 2BB;United Kingdom\r\n"
    "item2.X-ABADR:gb\r\n"
    "BDAY;value=date:1604-03-09\r\n"
    "NOTE:Rings on Sundays\\nafter\\, say\\, seven\r\n"
    "END:VCARD\r\n"
    "BEGIN:VCARD\r\n"
    "VERSION:4.0\r\n"
    "FN:\303\211lodie\r\n"
    "TEL;TYPE=\"voice,work\";VALUE=uri:tel:+33-1-23\r\n"
    "BDAY:--0412\r\n"
    "END:VCARD\r\n"
    "";

int main() {
    int wrong = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { wrong++; printf("wrong: %s\n", what); } };
    Book b;
    check(b.parse(FILES) && b.cards.size() == 4, "four people");
    if (wrong) return 1;
    // Sorted without minding accents: Elodie, John, Mum, Zoe
    check(b.cards[0].get(BIRTHDAY) == "12/4" && b.cards[0].get(WORK) == "+33-1-23", "Elodie");
    check(b.cards[1].get(HOME) == "01632 960001" && b.cards[1].get(WORK).empty() && b.cards[1].get(ADDRESS) == "1 High Street, Hull, HU1 1AA, UK", "John");
    check(b.cards[2].get(MOBILE) == "07700 900789" && b.cards[2].get(BIRTHDAY) == "9/3" && b.cards[2].get(NOTE) == "Rings on Sundays\nafter, say, seven", "Mum");
    check(b.cards[3].shown == "Zo\xC3\xAB M\xC3\xBCller" && b.cards[3].has("mul") && b.cards[3].has("0456") && !b.cards[3].has("oe"), "Zoe");
    // Nothing that hasn't been changed is any different.
    const std::string same = b.format(), all = FILES;
    check(same.size() == all.size(), "kept as they were");
    for (size_t at = 0; at < all.size();) { const size_t e = all.find('\n', at) + 1; check(same.find(all.substr(at, e - at)) != std::string::npos, "a line that was there"); at = e; }
    // And what has can be read back.
    static const char* const NEW[SLOTS] = {"Zo\xC3\xAB O'Brien", "Smith, Jones; Co", "07700 900999", "", "01632 960111", "1/2/1980", "new@example.org", "1 New Road; Flat 2, Hull", "Likes caf\xC3\xA9 cr\xC3\xA8me = good, in a note that's long enough to be folded over several lines"};
    for (Card& c : b.cards) { for (int i = 0; i < SLOTS; i++) check(c.set(Slot(i), NEW[i]), "a change"); c.tidy(); }
    Book again;
    check(again.parse(b.format()) && again.cards.size() == 4, "read back");
    for (Card& c : again.cards) for (int i = 0; i < SLOTS; i++) check(c.get(Slot(i)) == NEW[i], NEW[i]);
    check(b.format().find("X-ABADR:gb") != std::string::npos && b.format().find("PHOTO;") != std::string::npos, "what it doesn't show is kept");
    check(!again.cards[0].set(BIRTHDAY, "31/2") && !again.cards[0].set(BIRTHDAY, "May") && !again.cards[0].set(NAME, ""), "what isn't right");
    if (!wrong) puts("the contacts are right");
    return wrong != 0;
}
