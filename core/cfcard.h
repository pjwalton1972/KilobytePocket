// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A CompactFlash memory card, as a PC Card slot sees it: its description (the CIS), its
// configuration registers, and an ATA drive's registers in memory or among the I/O ports.
#pragma once
#include <cstdint>
#include <vector>

class CfCard {
public:
    std::vector<uint8_t> image;                      // empty when there's no card
    uint64_t id = 0;                                 // which card it is
    bool dirty = false;                              // written to since this was last cleared

    bool present() const { return !image.empty(); }
    bool insert(std::vector<uint8_t> disk, uint64_t which);     // false if that can't be a card
    void remove() { image.clear(); image.shrink_to_fit(); id = 0; dirty = false; reset(); }
    void reset();

    enum Space { IO, ATTRIBUTE, COMMON };
    uint32_t read(Space s, uint32_t a, int bytes);
    void write(Space s, uint32_t a, uint32_t v, int bytes);

    bool asIo() const { return option & 0x3F; }
    bool interrupting() const { return asIo() && irq && !(control & 2); }

    template <class S> void state(S& s) {
        s(option); s(config); s(copyReg); s(error); s(feature); s(count); s(lba0); s(lba1); s(lba2); s(head); s(status); s(control);
        s(irq); s(buffer); s(at); s(left); s(total); s(sector); s(writing); s(multiple); s(heads); s(spt); s(second);
        at %= 512; if (!heads) heads = 16; if (!spt) spt = 63;
    }

private:
    uint8_t option = 0, config = 0, copyReg = 0;     // the configuration registers
    uint8_t error = 1, feature = 0, count = 1, lba0 = 1, lba1 = 0, lba2 = 0, head = 0, status = 0x50, control = 0;
    bool irq = false;
    uint8_t buffer[512] = {};
    uint32_t at = 0, left = 0, total = 0, sector = 0;// in the buffer, sectors to go, of how many, and which is next
    bool writing = false;
    uint8_t multiple = 0, heads = 16, spt = 63, second = 0;

    uint32_t sectors() const { return uint32_t(image.size() / 512); }
    uint8_t attribute(uint32_t a) const;
    int port(Space s, uint32_t a) const;             // 0-15, or -1
    uint8_t readPort(int p);
    void writePort(int p, uint8_t v);
    uint16_t readData(int bytes);
    void writeData(uint16_t v, int bytes);
    void command(uint8_t c);
    void done(uint8_t err = 0);
    bool where(uint32_t& s) const;
    void moved();                                    // the address registers follow the transfer
    void fetch();
    void identify();
};
