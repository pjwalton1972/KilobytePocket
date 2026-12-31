// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Psion Series 5mx: an ARM710T at 36.864 MHz inside Psion's Windermere chip, 16 MB of memory, up to
// 16 MB of ROM with EPOC in it, a 640x240 touchscreen in sixteen greys, and the ETNA chip, which looks
// after the CompactFlash slot and a little memory that knows which machine it is.
#pragma once
#include "arm.h"
#include "cfcard.h"
#include "serial.h"
#include "state.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class Psion5mx : public arm::Bus {
public:
    static constexpr int WIDTH = 640, HEIGHT = 240, FPS = 60, RATE = 44100, CLOCK = 36864000;
    static constexpr uint32_t RAM_SIZE = 0x1000000;

    Psion5mx();
    bool setRom(const std::vector<uint8_t>& image);  // 10, 12 or 16 MB. False if it isn't one
    void reset();                                    // as new: memory is cleared
    void restart();                                  // the reset button: what's in memory is kept
    void setClock(uint32_t secondsSince1970);        // local time, for when it's new and makes one up
    void passTime(uint32_t seconds);                 // it was paused for this long

    void runFrame(std::vector<int16_t>& audio);      // a sixtieth of a second, adding mono samples
    const uint32_t* frame() const { return fb; }
    void setShades(uint32_t light, uint32_t dark);
    void setPace(int percent) { pace = percent < 5 ? 5 : percent > 800 ? 800 : percent; }
    void unplug() { power &= ~(1u << 7); }            // from the mains
    bool idle() const { return idleShare > 60; }
    bool asleep() const { return sleeping; }

    void key(int code, bool down);                   // column << 4 | bit, as it's wired
    void type(char c);
    // Dots of the screen; the touch panel goes on past its left and bottom edges, to the printed icons.
    void pen(int x, int y, bool down);
    static constexpr int PEN_LEFT = -45, PEN_TOP = -5, PEN_RIGHT = 650, PEN_BOTTOM = 275;

    bool insertCard(std::vector<uint8_t> image, uint64_t id);
    void removeCard();
    CfCard card;

    bool serialOn() const { return ports[2] & 8; }   // the power for its cable's chip
    void plug(SerialPlug* p) { cable = p; wires(); }          // into its serial port, or null

    std::vector<uint8_t> save();
    bool load(const std::vector<uint8_t>& state, uint32_t seconds);

    uint32_t read(uint32_t pa, int bytes) override;
    void write(uint32_t pa, uint32_t v, int bytes) override;
    uint8_t* hostPage(uint32_t pa, bool forWrite) override;
    // In clocks at 36 MHz; the bus is half that. The manuals for the chip aren't public, so these are
    // what its kind of memory usually managed: a word, a word written, and a line of four.
    Timing timing(uint32_t pa) override {
        Timing t;
        if (pa >> 28 >= 12) { t.read = t.next = 8; t.write = 6; t.fill = 18; }
        else if (pa >> 28 < 2) { t.read = t.next = 10; t.write = 10; t.fill = 28; }
        else { t.read = t.next = 4; t.write = 4; t.fill = 16; }
        return t;
    }
    // Starts something of our own instead of EPOC: it's put in memory, and begun with the MMU off.
    bool startImage(const std::vector<uint8_t>& image, uint32_t offset);

    std::function<void(const std::string&)> log;
    std::function<void(uint32_t, uint32_t, bool)> slotLog;
    arm::Arm cpu;
    std::vector<uint8_t> rom, ram;

private:
    template <class S> void state(S& s);
    uint32_t fb[WIDTH * HEIGHT];
    uint32_t shades[16];
    int pace = 100, idleShare = 0;
    bool sleeping = false, lcdLost = false;         // lcdLost: the screen has to be set up again, after that
    void note(const char* what, uint32_t pa, uint32_t v, bool wrote);
    std::vector<uint32_t> noted;

    // ---- time, in clocks at full speed
    uint64_t now = 0, sliceCycles = 0;
    uint64_t time() const { return now + (cpu.cycles() - sliceCycles) * 100 / uint64_t(pace); }
    uint64_t tickAt = 0, codecAt = 0;
    void advance(uint64_t to);
    uint64_t nextEvent() const;

    // ---- Windermere
    uint32_t regs[0x400];                            // those that only remember
    uint32_t pending = 0, enabled = 0;
    void interrupts();
    void interrupt(int n) { pending |= 1u << n; interrupts(); }
    uint32_t readChip(uint32_t r);
    void writeChip(uint32_t r, uint32_t v);
    struct Timer { uint32_t load, value, control; uint64_t next; } timer[2];
    static uint64_t period(const Timer& t) { return t.control & 8 ? 72 : 18432; }
    void count(int n, uint64_t to);
    uint32_t power = 0, rtc = 0, rtcMatch = 0, lcdBase = 0;
    uint32_t today = 0; uint64_t todayAt = 0;        // the time to use when EPOC first makes one up, or 0
    uint8_t ports[5], directions[5], scan = 0, columns[8];
    uint16_t adcRequest = 0; int adcStep = 0;
    struct { uint64_t at; uint8_t v; } adcIn[8] = {}; int adcIns = 0; uint64_t adcAt = 0;                // what's come back from it, and when it does
    uint8_t charge = 0; uint64_t chargeAt = 0;       // what the keyboard's wires still have from the last column
    uint8_t keyWires() const;
    int penX = 0, penY = 0, penFrames = 0; bool penDown = false, penWas = false, penWant = false;
    std::vector<std::pair<int, bool>> keyQueue; int keyWait = 0;
    std::string typing;
    void draw();
    void wake();

    // ---- the serial ports: infrared, then the one with a cable
    struct Uart { uint8_t data, frame, control, mask; uint16_t divide; uint8_t in[16], out[16]; int ins, outs; uint64_t inAt, outAt, quietAt; uint8_t lines; bool changed; } uart[2];
    SerialPlug* cable = nullptr;
    uint64_t charTime(const Uart& u) const { return 800 * (uint64_t(u.divide) + 1); }
    int room(const Uart& u) const { return u.frame & 0x10 ? 16 : 1; }
    uint32_t uartWants(const Uart& u, uint64_t t) const;
    void wires();
    void serial(uint64_t to);
    uint32_t readUart(int n, uint32_t r);
    void writeUart(int n, uint32_t r, uint32_t v);

    // ---- sound
    std::vector<uint8_t> codecOut;
    uint8_t codecControl = 0, codecCount = 0, buzzer = 0; bool buzz = false;
    struct Edge { uint64_t at; int16_t level; };
    std::vector<Edge> edges;                         // what the speaker does, as it happens
    int16_t voice = 0, level = 0;
    void sound() { const int16_t l = int16_t(voice + ((buzzer & 2 ? buzz : (buzzer & 1) != 0) ? 12000 : 0)); if (l != level) { level = l; edges.push_back({time(), l}); } }
    int16_t heard = 0; double smooth = 0, steady = 0;

    // ---- ETNA
    uint8_t etna[16];
    uint8_t prom[128];
    int promBits = 0; uint16_t promAddress = 0, promValue = 0; bool promOut = false;
    uint8_t readEtna(uint32_t r);
    void writeEtna(uint32_t r, uint8_t v);
    uint8_t slotPending = 0;
    // The slot's door: opening it, or closing it, is what tells EPOC that a card has changed.
    void door(bool open);
    int doorWait = 0, stayOn = 0;
    std::vector<uint8_t> cardWaiting; uint64_t cardWaitingId = 0, stateCard = 0;
    static CfCard::Space space(uint32_t pa);
    void slotInterrupt();
};
