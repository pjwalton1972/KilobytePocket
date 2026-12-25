// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// HP Jornada 720: a StrongARM SA-1110 at 206 MHz with its SA-1111 companion, 32 MB of
// memory and 32 MB of ROM with Windows CE in it, a 640x240 colour touchscreen, and a
// small controller of its own for the keyboard, the touchscreen and the battery.
#pragma once
#include "arm.h"
#include "cfcard.h"
#include "s1d13506.h"
#include "state.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class Jornada : public arm::Bus {
public:
    static constexpr int WIDTH = 640, HEIGHT = 240, FPS = 60, RATE = 44100;
    static constexpr uint32_t ROM_SIZE = 0x2000000, RAM_SIZE = 0x2000000, TICKS = 3686400;

    Jornada();
    // The 32 MB ROM and the 256-byte settings chip (which may be left out). False if it isn't one.
    bool setRom(std::vector<uint8_t> image, const std::vector<uint8_t>& settings);
    void reset();                                    // as new: memory is cleared
    void restart();                                  // the reset button: what's in memory is kept
    void passTime(uint32_t seconds);                 // it was paused for this long

    // Runs a sixtieth of a second. audio gets mono samples appended.
    void runFrame(std::vector<int16_t>& audio);
    const uint32_t* frame() const { return fb; }
    // How much of its real speed the processor runs at, in percent; the clocks always keep time.
    void setPace(int percent) { pace = percent < 5 ? 5 : percent > 400 ? 400 : percent; }
    bool idle() const { return idleShare > 60; }

    void key(int code, bool down);                   // the Jornada's own codes
    void type(char c);                               // presses whatever it takes to type it
    void pen(int x, int y, bool down);               // on the screen
    bool asleep() const { return sleeping; }

    // The CompactFlash slot. id says which card it is, so that a saved state knows its own.
    bool insertCard(std::vector<uint8_t> image, uint64_t id);
    void removeCard();
    CfCard card;

    // Everything, so that it can carry on where it was. seconds: how long it has been off.
    std::vector<uint8_t> save();
    bool load(const std::vector<uint8_t>& state, uint32_t seconds);

    uint32_t read(uint32_t pa, int bytes) override;
    void write(uint32_t pa, uint32_t v, int bytes) override;
    uint8_t* hostPage(uint32_t pa, bool forWrite) override;
    Timing timing(uint32_t) override { Timing t; t.read = t.next = t.write = t.fill = 0; return t; }
    uint64_t idleLimit() override { const bool c = clockRead; clockRead = false; return c ? 0 : ~0ull; }

    std::function<void(const std::string&)> log;     // things it doesn't know, for finding out why
    arm::Arm cpu;

    // What survives being switched off: memory and the settings chip.
    std::vector<uint8_t> rom, ram;
    uint8_t settings[256] = {};
    S1d13506 display;

private:
    template <class S> void state(S& s);
    uint32_t fb[WIDTH * HEIGHT];
    int pace = 100;
    int idleShare = 0;
    bool clockRead = false, sleeping = false;
    void note(const char* what, uint32_t pa, uint32_t v, bool wrote);
    std::vector<uint32_t> noted;

    // ---- time, in ticks of the 3.6864 MHz clock
    uint64_t now = 0;                                // at the start of the slice being run
    uint64_t sliceCycles = 0;                        // the processor's count then
    double cyclesPerTick = 56;
    uint64_t time() const { return now + uint64_t(double(cpu.cycles() - sliceCycles) / cyclesPerTick); }
    void advance(uint64_t ticks);
    uint64_t untilNext() const;

    // ---- SA-1110
    uint32_t match[4], timerStatus, timerEnable, clockBase;
    uint32_t oscr() { clockRead = true; return uint32_t(time()) + clockBase; }
    uint32_t rtc, rtcAlarm, rtcTrim, rtcStatus; uint64_t rtcNext;
    uint32_t pending, icmr, iclr, iccr;
    uint32_t gpioIn, gpioOut, gpioDir, gpioRise, gpioFall, gpioEdge, gpioAlt;
    uint32_t power[8], resetStatus, ppc[5], memory[32], dma[64], uart[3][16], mcp[16], udc[64], lcd[16];
    uint32_t sspControl[2], sspStatus; std::vector<uint16_t> sspIn;
    void setGpio(int pin, bool level);
    void gpioChanged(uint32_t before);
    uint32_t gpioLevels() const { return (gpioIn & ~gpioDir) | (gpioOut & gpioDir); }
    void interrupts();
    uint32_t readInternal(uint32_t pa);
    void writeInternal(uint32_t pa, uint32_t v);
    void goToSleep();
    void wake();

    // ---- the keyboard, touch and battery controller
    int mcuState = 0; size_t mcuAt = 0;
    std::vector<uint8_t> mcuReply, keyCodes;
    uint8_t contrast = 0x80, brightness = 0x80;
    uint8_t mcu(uint8_t v);
    bool penDown = false, penWas = false, penWant = false; int penX = 0, penY = 0, penFrames = 0;
    std::vector<std::pair<int, bool>> keyQueue;
    std::string typing; int typeWait = 0;

    // ---- SA-1111
    uint32_t companion[0x800];                       // by register / 4, for those that only remember
    uint32_t intStatus[2], intEnable[2], intPolarity[2];
    void companionInterrupt(int n);
    void companionUpdate();
    void slotChanged();
    void slotInterrupt();                            // after anything that may have changed the card's
    bool slotWas = false; int slotWait = 0;
    std::vector<uint8_t> cardWaiting; uint64_t cardWaitingId = 0;      // it goes in a moment after the last came out
    uint64_t stateCard = 0;
    uint32_t readCompanion(uint32_t a);
    void writeCompanion(uint32_t a, uint32_t v);
    std::vector<uint8_t> chipIn; int chipState = 0; uint8_t chipCommand = 0, chipAddress = 0; bool chipWritable = false;
    uint8_t settingsChip(uint8_t v);
    // sound
    uint32_t playStatus, playStart[2], playCount[2], playAt, playLeft; bool playing = false;
    double playNext = 0;                             // samples due
    int16_t playLast = 0; uint8_t codecMode = 0, codecVolume = 0; bool codecMute = false;
    std::vector<int16_t> played;
    double mixAt = 0;
    double playRate() const { return 147456000.0 / 256 / ((companion[0x208 / 4] & 0x7F) + 1); }
    void startPlaying();
    void play(uint64_t ticks);
};
