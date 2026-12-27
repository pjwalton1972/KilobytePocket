// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The bare Series 5mx: its screen, keys, clocks, sleep and card.
#pragma once
#include <cstdint>

inline volatile uint32_t& reg(uint32_t offset) { return *reinterpret_cast<volatile uint32_t*>(0x80000000u + offset); }
inline volatile uint8_t& reg8(uint32_t offset) { return *reinterpret_cast<volatile uint8_t*>(0x80000000u + offset); }

namespace hw {
constexpr int WIDTH = 640, HEIGHT = 240, LINE = WIDTH / 4;       // two bits a dot
extern uint8_t* screen;
constexpr uint32_t TIMER = 512000;               // how fast ticks() counts

void start();
uint32_t ticks();                                // look at least every 100 ms
void rest();                                     // stops the processor until something happens
bool tick();                                     // has another 64th of a second gone by?
void beats(bool on);                             // lets the clock interrupt whatever's going on, for programs that never ask. See pascal/tick.S
uint32_t clock();                                // local time, in seconds since 2000
void setClock(uint32_t t);
void keys(uint8_t columns[8]);
bool off(uint32_t until = 0);                    // sleeps until a key is pressed, or till then (as clock() counts): true if it was that
void beep(uint32_t hertz);                       // 0 is quiet
bool charging();
bool penDown();
bool pen(int& x, int& y);                        // what the panel says, 0 to 4095, if it's still down

// The serial port. It uses power, and lets interrupts in, so it's off unless there's something to do with it.
void serialOn(uint32_t baud);
void serialOff();
uint32_t serialWaiting();                        // how many bytes there are to read
void serialBaud(uint32_t baud);                  // changes it, without hanging up
int serialLines();                               // 1: clear to send, 2: ready, 4: it has a carrier
bool serialLive();                               // off() turns it off as well
int serialRead();                                // a byte, or -1
void serialWrite(const uint8_t* p, uint32_t n);

bool cardThere();                                // is there one in the slot?
bool cardStart();                                // finds the card and makes it ready
uint32_t cardSectors();
bool cardSector(uint32_t n, uint8_t* p, bool write);
void cardRest();                                 // lets it sleep
}
