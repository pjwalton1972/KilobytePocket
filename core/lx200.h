// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// HP 200LX: Intel's "Hornet" (an 80186 at 7.91 MHz with the PC's 8259, 8253 and
// 8255 around it), 640K, and a 640x200 LCD that works like a CGA in four greys.
// It runs on our own BIOS (bios/bios.asm and lx200_bios.cpp), so no HP ROM is
// needed; HP's built-in programs are in that ROM, so they aren't here yet.
#pragma once
#include "i8088.h"
#include "netcard.h"
#include "uart.h"
#include <cstdint>
#include <string>
#include <vector>

class Lx200 : public Bus8088 {
public:
    static constexpr int WIDTH = 640, HEIGHT = 200;
    static constexpr int CLOCK = 7910000, PIT_CLOCK = 1193182, FPS = 60, RATE = 44100;

    Lx200();
    void reset();

    // Disks: 0 is the card (A:), 1 the internal drive (C:), 2 a large card (D:).
    enum { CARD = 0, INTERNAL = 1, BIGCARD = 2 };
    bool setDisk(int n, std::vector<uint8_t> image);
    void eject(int n) { disks[n] = Disk(); if (n == CARD) cardChanged = true; }
    const std::vector<uint8_t>& disk(int n) const { return disks[n].data; }
    bool dirty(int n) const { return disks[n].dirty; }
    void setDirty(int n, bool d) { disks[n].dirty = d; }
    static bool isHardDisk(const std::vector<uint8_t>& image);

    // Runs a sixtieth of a second. audio gets mono samples appended.
    void runFrame(std::vector<int16_t>& audio);
    const uint32_t* frame() const { return fb; }     // 0xAARRGGBB
    void setSpeed(int times) { speed = times < 1 ? 1 : times > 16 ? 16 : times; }
    // The four shades of the LCD, lightest first, as 0xRRGGBB.
    void setShades(const uint32_t s[4]) { for (int i = 0; i < 4; i++) shades[i] = 0xFF000000u | s[i]; }

    // PC scan codes (set 1); 0x100 is added for the separate cursor keys.
    void key(int code, bool down);
    // Types a character, whatever state the Shift key is in.
    void type(char c);
    void plug(SerialPlug* p) { cable = p; net.plug(p); com.plug(p); }           // into its serial port, or null
    bool started() const { return !booting; }

    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    bool intr() override;
    uint8_t inta() override;

    // Where the text cursor is, in pixels; false if it can't be seen.
    bool cursor(int& x, int& y) const;

    // For the tests: the screen's text.
    std::string text() const;

protected:
    // For a machine with real drives: a sector to or from disk n, if its Disk says it's outside.
    virtual bool driveSector(int n, uint32_t at, uint8_t* p, bool write) { (void)n; (void)at; (void)p; (void)write; return false; }
    bool geometry(int n, const uint8_t* mbr, uint32_t sectors);
    struct Disk;
    static bool floppy(Disk& d, uint32_t sectors);   // the shape of one that size
    virtual bool boot();
    bool bootFrom(int n);
    virtual const char* nothing() const { return "\r\nThere is nothing to start on the internal drive or the card.\r\n"; }
    I8088 cpu;
#ifdef I8088_FLAT
    alignas(4096) uint8_t space[0x110000];           // and what's past the end, which there's no time to check for
#else
    uint8_t space[0x100000];                         // all that the processor can see
#endif
    uint8_t (&ram)[0xA0000] = reinterpret_cast<uint8_t (&)[0xA0000]>(space[0]);
    uint8_t (&vram)[0x4000] = reinterpret_cast<uint8_t (&)[0x4000]>(space[0xB8000]);
    uint8_t (&rom)[0x10000] = reinterpret_cast<uint8_t (&)[0x10000]>(space[0xF0000]);
    uint8_t* bda = ram + 0x400;                      // the BIOS's data area
    uint32_t fb[WIDTH * HEIGHT];
    uint32_t shades[4] = {0xFFA3A67C, 0xFF7E8161, 0xFF575A45, 0xFF23261D};
    int speed = 1;
    int frames = 0;

    struct Disk {
        std::vector<uint8_t> data;
        uint32_t outside = 0;                        // or it's elsewhere, and has this many sectors
        bool there() const { return outside || !data.empty(); }
        bool plain = false;                          // outside, but can be formatted
        uint32_t sectors() const { return outside ? outside : uint32_t(data.size() / 512); }
        int cyls = 0, heads = 0, spt = 0;
        bool dirty = false;
    } disks[3];
    bool cardChanged = false;
    uint8_t diskStatus = 0;

    struct Pic { uint8_t irr, isr, imr, vector, step, icw1, readIsr, lines; } pic{};
    void irq(int n, bool level);
    void picWrite(uint16_t port, uint8_t v);
#ifdef I8088_FLAT
    void noticed() { attention = intr(); }
#else
    void noticed() {}
#endif
    struct Pit { uint16_t reload, count, latch; uint8_t mode, rw, low; bool high, readHigh, latched, gate, out, on; } pit[3]{};
    int64_t pitFrac = 0;
    void pitWrite(int port, uint8_t v);
    uint8_t pitRead(int ch);
    void pitTick(int ch, int n);
    void pitOut(int ch, bool v);

    SerialPlug* cable = nullptr;
    Uart com{CLOCK};                                 // COM1, on IRQ 4
    void serialService();
    NetCard net;                                     // INT 60h, on IRQ 3
    struct Handle { uint8_t type[8]; int size; uint16_t seg, at; bool used; } handles[6]{};
    int packetFor = -1;
    void packetService();
    bool netWaiting();
    void ports(int64_t t) { com.poll(t); const bool on = com.interrupt(); if (on != bool(pic.lines & 16)) irq(4, on); if (net.active()) { net.poll(t / (CLOCK / 1000)); if (net.waiting() && netWaiting() != bool(pic.lines & 8)) irq(3, !(pic.lines & 8)); } }

    uint8_t portB = 0, kbLatch = 0;
    bool kbFull = false;
    int kbGap = 0;
    std::vector<uint8_t> kbQueue;
    bool shiftHeld[2] = {};

    uint8_t crtcIndex = 0, crtc[18] = {}, cgaMode = 0, cgaColour = 0;
    int64_t frameCycles = 0;                         // into the frame, at the normal speed
    void render();

    double level = 0, sampleAt = 0, dcIn = 0, dcOut = 0;
    std::vector<int16_t>* sound = nullptr;
    void devices(int cycles);

    // ---- the BIOS's services
    bool booting = true;
    bool waited = false;                             // a program has asked for a key
    bool asked = false; int askedFor = 0;            // or kept looking for one, frame after frame
    int64_t now = 0, waitUntil = -1;                 // cycles at the normal speed
    void service(int n);
    void start();
    void video();
    void setMode(int mode);
    void scroll(int lines, uint8_t attr, int top, int left, int bottom, int right);
    void teletype(uint8_t c, int page, int colour, bool useColour);
    void moveCursor(int page, int row, int col);
    void showCursor();
    void put(int page, int row, int col, uint8_t c, int attr, bool keepAttr);
    void drawChar(int row, int col, uint8_t c, int colour);
    void plot(int x, int y, int colour);
    int pixel(int x, int y) const;
    // HP's graphics calls, INT 5Fh (lx200_graphics.cpp)
    struct Graphics {
        int x, y, colour, rule, line, originX, originY, left, top, right, bottom, font;
        uint8_t mask[8];
    } g{};
    void graphics();
    void graphicsReset();
    void ruled(int x, int y, int bit, int rule);     // one dot, by a replacement rule, inside the clip region
    void graphicsText(uint16_t seg, uint16_t at, bool rotated);
    void diskService();
    void keyInterrupt();
    void keyService();
    void clockService();
    uint8_t ah() const { return uint8_t(cpu.r[I8088::AX] >> 8); }
    uint8_t al() const { return uint8_t(cpu.r[I8088::AX]); }
    void setAh(uint8_t v) { cpu.setR8(4, v); }
    void setAl(uint8_t v) { cpu.setR8(0, v); }
    void callerFlag(uint16_t f, bool on);            // in the flags the IRET will restore
    uint16_t word(uint32_t a) const { return uint16_t(ram[a] | ram[a + 1] << 8); }
    void setWord(uint32_t a, unsigned v) { ram[a] = uint8_t(v); ram[a + 1] = uint8_t(v >> 8); }
};
