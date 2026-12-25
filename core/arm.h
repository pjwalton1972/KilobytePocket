// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// ARMv4 CPU core, from GPem: StrongARM SA-1110 and ARM710T here, and the ARM920T and ARM940T it was written for.
#pragma once
#include <cstdint>
#include <vector>

namespace arm {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s32 = int32_t;
using s64 = int64_t;

// What a CPU sees on its physical side. Each console supplies one of these.
struct Bus {
    virtual ~Bus() = default;
    virtual u32 read(u32 pa, int bytes) = 0;
    virtual void write(u32 pa, u32 value, int bytes) = 0;
    // Host address of the 1 KB page holding pa, or nullptr if accesses must go
    // through read()/write() (I/O, or writes to ROM).
    virtual u8* hostPage(u32 pa, bool forWrite) { (void)pa; (void)forWrite; return nullptr; }
    // What an access costs, in bus clocks. Memory that can be cached says which of
    // memoryPages() 1 KB pages it is; the rest gives -1.
    struct Timing { int page = -1; u8 read = 1, next = 1, write = 1, fill = 1; }; // next: in a burst
    virtual Timing timing(u32 pa) { (void)pa; return {}; }
    virtual u32 memoryPages() const { return 0; }
    // The CPU is in a loop that only waits. Returns how many cycles may pass before
    // anything the loop has read (since the last call) could change by itself.
    virtual u64 idleLimit() { return 0; }
    // For consoles whose operating system is emulated from outside. Each returns true if it
    // dealt with the matter: the call was carried out, the instruction was emulated, or the
    // page is mapped now and the access can be tried again.
    virtual bool softwareInterrupt(u32 number) { (void)number; return false; }
    virtual bool undefinedInstruction(u32 op) { (void)op; return false; }
    virtual bool pageFault(u32 va, bool write) { (void)va; (void)write; return false; }
};

class Arm {
public:
    enum class Model { ARM920T, ARM940T, SA1110, ARM710T };
    enum Mode : u32 { USR = 0x10, FIQ = 0x11, IRQ = 0x12, SVC = 0x13, ABT = 0x17, UND = 0x1B, SYS = 0x1F };

    Arm(Bus& bus, Model model);

    void reset();
    // Runs for at least `count` CPU clocks.
    void run(u64 count);
    void step() { run(1); }
    // CPU clocks in each bus clock.
    void setBusRatio(u32 n) { ratio_ = n; }
    // Makes run() return after the current instruction (called by devices from inside the bus).
    void stop() { stopAt_ = 0; }

    void halt() { halted_ = true; stopAt_ = 0; }     // until there's an interrupt
    void unhalt() { halted_ = false; }
    void setIrq(bool level) { irqLine_ = level; updateInterrupts(); }
    void setFiq(bool level) { fiqLine_ = level; updateInterrupts(); }

    u32 reg(int n) const { return n == 15 ? next_ : r_[n]; } // r15 = next instruction
    void setReg(int n, u32 v) { if (n == 15) next_ = v; else r_[n] = v; }
    u32 cpsr() const;
    void setCpsr(u32 v);
    u32 spsr() const { return spsr_[bank_]; }
    void setSpsr(u32 v) { spsr_[bank_] = v; }
    u32 current() const { return cur_; } // the instruction being carried out
    // Switches to another set of page tables, with the MMU and caches on.
    void setPageTables(u32 ttb) { ttb_ = ttb; dacr_ = 1; control_ |= 0x1005; flushTlb(); }
    void spend(u32 clocks) { cycles_ += clocks; }
    u64 cycles() const { return cycles_; }
    u64 rested() const { return rested_; }           // of those, how many were spent halted
    bool halted() const { return halted_; }
    u32 faultStatus() const { return dfsr_; }
    u32 faultAddress() const { return far_; }

    template <class S> void state(S& s) {
        s(r_); s(next_); s(cur_); s(n_); s(z_); s(c_); s(v_); s(thumb_); s(halted_); s(irqLine_); s(fiqLine_);
        s(ifMask_); s(mode_); s(cycles_); s(bank13_); s(bank14_); s(spsr_); s(usr8_); s(fiq8_);
        s(control_); s(ttb_); s(dacr_); s(dfsr_); s(ifsr_); s(far_); s(pid_);
        s(lockdown_); s(cacheable_); s(bufferable_); s(mpuPerm_); s(mpuRegion_);
        s(loopTo_); s(loopFrom_); s(loopCount_); s(loopRegs_); s(walks_); s(nextWalk_);
        nextWalk_[0] &= 31; nextWalk_[1] &= 31;
    }
    template <class S> void cacheState(S& s) { s.block(lines_.data(), lines_.size()); s(victims_); s(next_way_); s(fetchLine_); }
    // After loading: whatever a file says, every position has to be a real one.
    void checkCaches() {
        for (auto& c : victims_) for (auto& set : c) for (int& v : set) if (v < -1 || v >= static_cast<int>(lines_.size())) v = -1;
        for (auto& c : next_way_) for (u8& w : c) w &= 63;
    }
    void forgetCaches() { emptyCaches(true, true); }
    void stateLoaded() { bank_ = bankOf(mode_); flushTlb(); updateInterrupts(); }

    // Call if a device changes what hostPage() returns.
    void flushTlb();

private:
    using ArmFn = void (*)(Arm&, u32);
    friend struct Ops;

    enum Access { READ = 0, WRITE = 1, EXEC = 2 };
    enum Vector { V_UND = 0x04, V_SWI = 0x08, V_PABT = 0x0C, V_DABT = 0x10, V_IRQ = 0x18, V_FIQ = 0x1C };
    struct TlbEntry {
        u32 tag = ~0u, pa = 0;
        u8* host = nullptr;
        int line = -1;       // its first line in lines_, or -1 if not cached
        u8 read = 1, next = 1, write = 1, fill = 1;
        bool back = false;   // write-back, rather than write-through
    };
    static constexpr u32 TLB_SIZE = 1024;
    // Entries carry the generation they were made in, so that emptying a TLB is only a count.
    // Data and code have one each.
    u32 generation_[2] = {};
    u32 tagOf(u32 va, bool code = false) const { return va >> 10 | generation_[code]; }
    void flushSide(bool code);
    void forgetWalks(bool code) { for (auto& w : walks_[code]) w.page = ~0u; }
    // The real TLBs: the last 32 page-table entries used, for data and for code. Windows CE
    // keeps only one page in each megabyte in its tables and relies on these for the others.
    struct Walk { u32 page = ~0u, l1 = 0, l2 = 0; } walks_[2][32];
    u32 nextWalk_[2] = {};
    void flushEntry(u32 va);

    bool privileged() const { return mode_ != USR; }
    static int bankOf(u32 mode);
    void switchMode(u32 mode);
    void updateInterrupts() { intr_ = (irqLine_ && !(ifMask_ & 0x80)) || (fiqLine_ && !(ifMask_ & 0x40)); }
    void raise(Vector v, u32 mode, u32 lr);
    void undefined();
    void branch(u32 a) { next_ = a & (thumb_ ? ~1u : ~3u); }
    void restoreCpsr() { if (bank_) setCpsr(spsr_[bank_]); }
    u32 userReg(int n) const;
    void setUserReg(int n, u32 v);

    bool translate(u32 va, Access kind, bool priv, u32& pa, u32& status, u32& cb);
    bool translateMmu(u32 mva, Access kind, bool priv, u32& pa, u32& status, u32& cb);
    bool checkMpu(u32 va, Access kind, bool priv, u32& cb) const;
    void describe(TlbEntry& e, u32 va, u32 pa, Access kind, u32 cb);
    void cacheMiss(int line, bool data, u32 fill);
    void emptyCaches(bool code, bool data);
    void loadUse(u32 rd, u32 stall);
    bool fill(TlbEntry& e, u32 va, Access kind, bool priv);
    void dataAbort(u32 va, u32 status);
    template <int B, bool Burst = false> bool load(u32 va, u32& out, bool priv);
    template <int B> bool store(u32 va, u32 v, bool priv);
    template <bool Burst> bool load32(u32 va, u32& out) { return load<4, Burst>(va, out, privileged()); }
    bool store32(u32 va, u32 v) { return store<4>(va, v, privileged()); }
    bool refillFetch(u32 va);
    void loopedBack();
    bool onlyWaits(u32 from, u32 to) const;

    void execThumb(u32 op);
    u32 cp15Read(u32 op);
    void cp15Write(u32 op, u32 v);

    Bus& bus_;
    const Model model_;

    u32 r_[16] = {};
    u32 next_ = 0, cur_ = 0;
    u32 n_ = 0, z_ = 0, c_ = 0, v_ = 0;
    bool thumb_ = false, intr_ = false, halted_ = false, irqLine_ = false, fiqLine_ = false;
    u32 ifMask_ = 0xC0, mode_ = SVC;
    int bank_ = 0;
    u64 cycles_ = 0, stopAt_ = 0, rested_ = 0;

    // Banks: 0 usr/sys, 1 fiq, 2 irq, 3 svc, 4 abt, 5 und
    u32 bank13_[6] = {}, bank14_[6] = {}, spsr_[6] = {};
    u32 usr8_[5] = {}, fiq8_[5] = {};

    // CP15
    u32 control_ = 0, ttb_ = 0, dacr_ = 0, dfsr_ = 0, ifsr_ = 0, far_ = 0, pid_ = 0;
    u32 lockdown_[2] = {}, cacheable_[2] = {}, bufferable_ = 0, mpuPerm_[2] = {}, mpuRegion_[2][8] = {};

    // Idle-loop detection (loopedBack)
    u32 loopTo_ = ~0u, loopFrom_ = 0, loopCount_ = 0, loopRegs_[16] = {};

    u32 fetchTag_ = ~0u, fetchPa_ = 0;
    u8* fetchHost_ = nullptr;
    TlbEntry tlb_[2][3][TLB_SIZE];

    // Caches, for timing only (memory is always up to date): 8 sets of 64 lines each,
    // replaced in turn. lines_ has flags for every 32 bytes of cacheable memory.
    enum : u8 { IN_CODE = 1, IN_DATA = 2, DIRTY = 4 };
    std::vector<u8> lines_;
    int victims_[2][8][64];
    u8 next_way_[2][8] = {};
    u32 fetchLine_ = ~0u, ratio_ = 1;

    // The ARM710T's own timings: three clocks for a load and two for a store, one 8 KB cache for
    // code and data (128 sets of four 16-byte lines), and a write buffer. Memory's part of it comes
    // from Bus::timing: fill for a line, read and write for a word.
    const bool arm7_;
    u32 small_[128][4];
    u32 smallNext_ = 0;
    u64 writesDone_ = 0;
    void smallAccess(u32 va, bool cached, u32 read, u32 fill);
    void smallWrite(u32 write);
    bool fetchBack_ = false;
    int fetchCached_ = -1;
    u8 fetchRead_ = 1, fetchFill_ = 1;
};

} // namespace arm
