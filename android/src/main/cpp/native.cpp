// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// JNI bridge: runs the computer on its own thread, paced by the sound card, and
// draws straight into the app's Surface. (From GPem's.)
#include "../../../../core/drives.h"
#include "../../../../core/jornada.h"
#include "../../../../core/lx200.h"
#include "../../../../core/modem.h"
#include "../../../../core/psion5mx.h"
#include "../../../../pocket5mx/bring.h"
#include <aaudio/AAudio.h>
#include <algorithm>
#include <android/native_window_jni.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <zlib.h>

using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;

namespace {

static_assert(Lx200::RATE == Jornada::RATE && Lx200::RATE == Psion5mx::RATE);
static_assert(Jornada::WIDTH == 640 && Jornada::HEIGHT == 240 && Psion5mx::WIDTH == 640 && Psion5mx::HEIGHT == 240);

// The machines that need their own ROM and keep everything in their memory.
struct Whole {
    enum Kind { JORNADA = 1, PSION5MX = 2, POCKET = 3 };
    virtual ~Whole() = default;
    virtual void frame(std::vector<int16_t>& audio) = 0;
    virtual const uint32_t* picture() const = 0;
    virtual void setPace(int percent) = 0;
    virtual bool idle() const = 0;
    virtual bool asleep() const = 0;
    virtual void key(int code, bool down) = 0;       // its own codes
    virtual void pcKey(int code, bool down) = 0;     // a PC keyboard's
    virtual void type(char c) = 0;
    virtual void pen(int x, int y, bool down) = 0;
    virtual void restart(bool clear) = 0;
    virtual void passTime(uint32_t seconds) = 0;
    virtual void setShades(uint32_t light, uint32_t dark) = 0;
    virtual void setModem(bool) {}
    virtual CfCard& card() = 0;
    virtual bool insertCard(Bytes image, uint64_t id) = 0;
    virtual void removeCard() = 0;
    virtual Bytes save() = 0;
    virtual bool load(const Bytes& state, uint32_t seconds) = 0;
};

template <class M> struct WholeOf : Whole {
    M m;
    void frame(std::vector<int16_t>& audio) override { m.runFrame(audio); }
    const uint32_t* picture() const override { return m.frame(); }
    void setPace(int percent) override { m.setPace(percent); }
    bool idle() const override { return m.idle(); }
    bool asleep() const override { return m.asleep(); }
    void key(int code, bool down) override { m.key(code, down); }
    void type(char c) override { m.type(c); }
    void pen(int x, int y, bool down) override { m.pen(x, y, down); }
    void restart(bool clear) override { if (clear) m.reset(); else m.restart(); }
    void passTime(uint32_t seconds) override { m.passTime(seconds); }
    void setShades(uint32_t, uint32_t) override {}
    CfCard& card() override { return m.card; }
    bool insertCard(Bytes image, uint64_t id) override { return m.insertCard(std::move(image), id); }
    void removeCard() override { m.removeCard(); }
    Bytes save() override { return m.save(); }
    bool load(const Bytes& state, uint32_t seconds) override { return m.load(state, seconds); }
    // By PC scan code. Home, End, Page Up and Page Down are another key and an arrow.
    void mapped(const uint8_t (&keys)[0x54], uint8_t none, int with, int code, bool down) {
        if (code < 0 || code >= 0x54 || keys[code] == none) return;
        const bool two = code == 0x47 || code == 0x49 || code == 0x4F || code == 0x51;
        if (two && down) m.key(with, true);
        m.key(keys[code], down);
        if (two && !down) m.key(with, false);
    }
};

struct JornadaWhole : WholeOf<Jornada> {
    void pcKey(int code, bool down) override {
        static const uint8_t KEYS[0x54] = {
            0, 0x01, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x2C, 0x51,
            0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0, 0, 0x4C, 0x72, 0x31, 0x32,
            0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x4B, 0, 0x53, 0x2B, 0x41, 0x42, 0x43, 0x44,
            0x45, 0x46, 0x47, 0x48, 0x49, 0x78, 0x5C, 0, 0x65, 0x74, 0, 0x02, 0x03, 0x04, 0x05, 0x06,
            0x07, 0x08, 0x09, 0x0A, 0x0B, 0, 0, 0x69, 0x5A, 0x5A, 0, 0x69, 0, 0x6B, 0, 0x6B,
            0x6A, 0x6A, 0, 0x79};
        mapped(KEYS, 0, 0x65, code, down);
    }
};

// The local time, as if it were UTC: what a pocket computer's clock says.
uint32_t localTime() {
    const time_t t = std::time(nullptr);
    tm l{};
    localtime_r(&t, &l);
    return uint32_t(t + l.tm_gmtoff);
}

struct PsionWhole : WholeOf<Psion5mx> {
    std::unique_ptr<WifiModem> modem;
    void setModem(bool on) override {
        if (on == bool(modem)) return;
        m.plug(nullptr);
        modem = on ? std::make_unique<WifiModem>() : nullptr;
        m.plug(modem.get());
    }
    void restart(bool clear) override { WholeOf::restart(clear); if (clear) m.setClock(localTime()); }
    void setShades(uint32_t light, uint32_t dark) override { m.setShades(light, dark); }
    void pcKey(int code, bool down) override {
        static const uint8_t KEYS[0x54] = {
            255, 0x26, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00, 0x15, 0x14, 0x13, 0x12, 255, 255, 0x11, 0x45,
            0x25, 0x24, 0x23, 0x22, 0x21, 0x20, 0x35, 0x34, 0x33, 0x32, 255, 255, 0x30, 0x46, 0x44, 0x43,
            0x42, 0x41, 0x40, 0x55, 0x54, 0x53, 0x31, 255, 0x10, 255, 0x76, 255, 0x65, 0x64, 0x63, 0x62,
            0x61, 0x60, 0x52, 0x72, 0x51, 255, 0x66, 255, 0x36, 0x74, 255, 255, 255, 255, 255, 255,
            255, 255, 255, 255, 255, 255, 255, 0x71, 0x73, 0x73, 255, 0x71, 255, 0x70, 255, 0x70,
            0x50, 0x50, 255, 255};
        if (code == 0x53) {                          // forward delete is Shift and Del
            if (down) { m.key(0x76, true); m.key(0x11, true); } else { m.key(0x11, false); m.key(0x76, false); }
        } else mapped(KEYS, 255, 0x56, code, down);
    }
};

// A 5mx with our own system in its memory instead of EPOC. What's saved is on its card.
struct PocketWhole : PsionWhole {
    static constexpr uint32_t AT = 0x20000;
    Bytes image;
    bool start() { return image.size() > 16 && !std::memcmp(&image[4], "KBPOCKET", 8) && m.startImage(image, AT); }
    void restart(bool) override { m.setClock(localTime()); start(); }
    // A state from before the app was updated has the old one in it.
    bool load(const Bytes& state, uint32_t seconds) override {
        if (!PsionWhole::load(state, seconds) || std::memcmp(&m.ram[AT], image.data(), 16)) restart(true);
        return true;
    }
};

struct Picture { std::vector<uint32_t> dots; int w, h; };

Bytes slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

bool spit(const std::string& p, const Bytes& d) {
    const std::string tmp = p + ".tmp"; // so that a crash can't leave half a disk
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size();
    ok = std::fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    ok = std::fclose(f) == 0 && ok;
    return ok && std::rename(tmp.c_str(), p.c_str()) == 0;
}

// A state's file: a mark, when it's from, its size, and then it's compressed.
constexpr uint64_t STATE_MARK = 0x3156532D50424BULL;

Bytes pack(const Bytes& d, uint64_t when) {
    uLongf n = compressBound(uLong(d.size()));
    Bytes out(24 + n);
    const uint64_t head[3] = {STATE_MARK, when, d.size()};
    std::memcpy(out.data(), head, sizeof head);
    if (compress2(&out[24], &n, d.data(), uLong(d.size()), 1) != Z_OK) return {};
    out.resize(24 + n);
    return out;
}

Bytes unpack(const Bytes& in, uint64_t& when) {
    uint64_t head[3] = {};
    if (in.size() < 24) return {};
    std::memcpy(head, in.data(), sizeof head);
    if (head[0] != STATE_MARK || head[2] > (128u << 20)) return {};
    when = head[1];
    Bytes d(head[2]);
    uLongf n = uLongf(d.size());
    if (uncompress(d.data(), &n, &in[24], uLong(in.size() - 24)) != Z_OK || n != d.size()) return {};
    return d;
}

uint64_t wallClock() { return uint64_t(std::time(nullptr)); }
uint32_t since(uint64_t when) { const uint64_t t = wallClock(); return t > when ? uint32_t(std::min<uint64_t>(t - when, 0x7FFFFFFF)) : 0; }

// Single producer (emulator), single consumer (audio callback).
class Ring {
public:
    static constexpr uint32_t SIZE = 16384;
    uint32_t queued() const { return head.load(std::memory_order_acquire) - tail.load(std::memory_order_acquire); }
    void push(const std::vector<int16_t>& s) {
        const uint32_t n = std::min(uint32_t(s.size()), SIZE - queued()), h = head.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; i++) data[(h + i) % SIZE] = s[i];
        head.store(h + n, std::memory_order_release);
    }
    void pull(int16_t* out, uint32_t n) {
        const uint32_t have = std::min(n, queued()), t = tail.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; i++) out[i] = i < have ? data[(t + i) % SIZE] : int16_t(0);
        tail.store(t + have, std::memory_order_release);
    }
private:
    int16_t data[SIZE] = {};
    std::atomic<uint32_t> head{0}, tail{0};
};

struct Engine {
    std::unique_ptr<Lx200> pc = std::make_unique<Lx200>();
    std::mutex machine;                       // guards pc and the paths
    std::string paths[3];
    std::unique_ptr<Whole> whole;             // when it's one of those, instead of pc
    std::string wholeRom, wholeState, wholeCard;
    bool modem = true;
    std::unique_ptr<WifiModem> pcModem;       // in pc's serial port
    void plugPc() {
        if (modem == bool(pcModem)) return;
        pc->plug(nullptr);
        pcModem = modem ? std::make_unique<WifiModem>() : nullptr;
        pc->plug(pcModem.get());
    }
    uint32_t light = 0x99AA88, dark = 0x101410;
    bool wholeRan = false;                  // since it was last saved
    uint64_t pausedAt = 0;                    // or 0 when it's running
    int topPace = 100;
    double pace = 100;
    std::mutex saving;

    std::mutex state;
    std::condition_variable wake;
    bool running = false;

    std::mutex windowLock;
    ANativeWindow* window = nullptr;
    int madeX = 0, madeY = 0, madeZoom = -1;
    std::atomic<int> scaleX{1}, scaleY{1}, zoom{0}, sizeX{1}, sizeY{1};
    std::atomic<bool> tall{false};            // their screens
    std::atomic<int> panX{0}, panY{0};        // the corner of what's shown, when zoomed

    std::atomic<bool> audioLost{false};
    Ring ring;
    AAudioStream* stream = nullptr;

    Engine() { std::thread([this] { loop(); }).detach(); }

    static aaudio_data_callback_result_t onAudio(AAudioStream*, void* self, void* out, int32_t n) {
        static_cast<Engine*>(self)->ring.pull(static_cast<int16_t*>(out), uint32_t(n));
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    static void onError(AAudioStream*, void* self, aaudio_result_t) { static_cast<Engine*>(self)->audioLost = true; }

    void openAudio() {
        AAudioStreamBuilder* b = nullptr;
        if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(b, 1);
        AAudioStreamBuilder_setSampleRate(b, Lx200::RATE);
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setDataCallback(b, onAudio, this);
        AAudioStreamBuilder_setErrorCallback(b, onError, this);
        if (AAudioStreamBuilder_openStream(b, &stream) != AAUDIO_OK) stream = nullptr;
        else if (AAudioStream_requestStart(stream) != AAUDIO_OK) closeAudio();
        AAudioStreamBuilder_delete(b);
    }
    void closeAudio() {
        if (stream) { AAudioStream_requestStop(stream); AAudioStream_close(stream); }
        stream = nullptr;
    }

    // What's shown: all of it, or on the 200LX 53 columns by 16 lines, or 40 by 12.
    int fullW() const { return tall ? 640 : int(Lx200::WIDTH); }
    int fullH() const { return tall ? 240 : int(Lx200::HEIGHT); }
    int zoomNow() const { return tall ? 0 : zoom.load(); }
    int shownW() const { const int z = zoomNow(); return z == 0 ? fullW() : z == 1 ? 424 : 320; }
    int shownH() const { const int z = zoomNow(); return z == 0 ? fullH() : z == 1 ? 132 : 100; }
    void rescale() {
        auto times = [](int a, int b) { return std::clamp((a + b - 1) / b, 1, 8); };
        scaleX = times(sizeX, shownW());
        scaleY = times(sizeY, shownH());
    }

    void present(const Picture& frame) {
        std::lock_guard<std::mutex> l(windowLock);
        const int W = fullW(), H = fullH();
        if (!window || frame.w != W || frame.h != H) return;
        const int z = zoomNow() + (tall ? 10 : 0), kx = scaleX, ky = scaleY, w = shownW(), h = shownH();
        if (kx != madeX || ky != madeY || z != madeZoom) {
            ANativeWindow_setBuffersGeometry(window, w * kx, h * ky, WINDOW_FORMAT_RGBX_8888);
            madeX = kx; madeY = ky; madeZoom = z;
        }
        const int x0 = std::clamp(panX.load(), 0, W - w), y0 = std::clamp(panY.load(), 0, H - h);
        ANativeWindow_Buffer b;
        if (ANativeWindow_lock(window, &b, nullptr) != 0) return;
        if (b.width >= w * kx && b.height >= h * ky) {
            uint32_t* out = static_cast<uint32_t*>(b.bits);
            for (int y = 0; y < h; y++) {
                uint32_t* o = out;
                const uint32_t* in = &frame.dots[size_t(y0 + y) * W + size_t(x0)];
                for (int x = 0; x < w; x++) {
                    const uint32_t c = in[x], v = (c & 0xFF00FF00u) | (c & 0xFF) << 16 | (c >> 16 & 0xFF);
                    for (int i = 0; i < kx; i++) *o++ = v;
                }
                for (int i = 1; i < ky; i++) std::memcpy(out + size_t(i) * size_t(b.stride), out, size_t(w * kx) * 4);
                out += size_t(b.stride) * size_t(ky);
            }
        }
        ANativeWindow_unlockAndPost(window);
    }

    // Keeps the cursor in view as it moves.
    int lastX = -1, lastY = -1;
    void follow() {
        int x, y;
        const int W = fullW(), H = fullH();
        if (whole || !pc->cursor(x, y) || (x == lastX && y == lastY)) return;
        lastX = x; lastY = y;
        const int w = shownW(), h = shownH();
        if (!zoomNow()) return;
        int px = std::clamp(panX.load(), 0, W - w), py = std::clamp(panY.load(), 0, H - h);
        if (x < px + 16) px = x - 64; else if (x + 24 > px + w) px = x + 64 - w;
        if (x + 24 <= w) px = 0;              // back to the margin when the line starts again
        if (y < py) py = y; else if (y + 8 > py + h) py = y + 8 - h;
        panX = std::clamp(px, 0, W - w); panY = std::clamp(py, 0, H - h);
    }

    Picture copy() {
        const uint32_t* f = whole ? whole->picture() : pc->frame();
        const int w = fullW(), h = fullH();
        return {{f, f + w * h}, w, h};
    }

    // A frame of one of those. Its processor runs as fast as this device can manage, up to the
    // real one's speed; its clocks keep time whatever happens.
    void runWhole(std::vector<int16_t>& audio) {
        whole->setPace(int(pace));
        const auto t = Clock::now();
        whole->frame(audio);
        wholeRan = true;
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t).count();
        if (ms > 13) pace *= std::max(0.8, 12.5 / ms);
        else if (!whole->idle() && ms < 11) pace *= 1.02;
        pace = std::clamp(pace, 20.0, double(topPace));
    }

    void loop() {
        const auto period = std::chrono::nanoseconds(16666667);
        auto due = Clock::now();
        std::vector<int16_t> audio;
        Picture picture;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(state);
                if (!running) {
                    l.unlock(); closeAudio(); l.lock();
                    if (!running) {
                        l.unlock();
                        { std::lock_guard<std::mutex> m(machine); if (!pausedAt) pausedAt = wallClock(); }
                        l.lock();
                    }
                    wake.wait(l, [this] { return running; });
                    l.unlock();
                    {
                        std::lock_guard<std::mutex> m(machine);
                        if (whole && pausedAt) whole->passTime(since(pausedAt));
                        pausedAt = 0;
                    }
                    openAudio();
                    due = Clock::now();
                }
            }
            if (audioLost.exchange(false)) { closeAudio(); openAudio(); }
            if (stream) {
                // The sound card is the clock: keep about 45 ms queued.
                for (int i = 0; i < 100 && ring.queued() > uint32_t(Lx200::RATE) * 45 / 1000; i++)
                    std::this_thread::sleep_for(std::chrono::microseconds(500));
            } else {
                due += period;
                if (due < Clock::now() - period * 4) due = Clock::now();
                std::this_thread::sleep_until(due);
            }
            {
                std::lock_guard<std::mutex> l(machine);
                audio.clear();
                if (whole) runWhole(audio); else pc->runFrame(audio);
                follow();
                picture = copy();
            }
            ring.push(audio);
            present(picture);
        }
    }

    // Writes the disks that have changed.
    bool save() {
        std::lock_guard<std::mutex> s(saving);
        bool ok = true;
        Bytes d;
        std::string to;
        uint64_t when = 0;
        {
            std::lock_guard<std::mutex> l(machine);
            if (whole && wholeRan) { d = whole->save(); to = wholeState; when = pausedAt ? pausedAt : wallClock(); wholeRan = false; }
        }
        if (!d.empty()) {
            d = pack(d, when);
            if (d.empty() || !spit(to, d)) { ok = false; std::lock_guard<std::mutex> l(machine); wholeRan = true; }
        }
        d.clear();
        {
            std::lock_guard<std::mutex> l(machine);
            if (whole && whole->card().dirty && !wholeCard.empty()) { d = whole->card().image; to = wholeCard; whole->card().dirty = false; }
        }
        if (!d.empty() && !spit(to, d)) { ok = false; std::lock_guard<std::mutex> l(machine); if (whole && wholeCard == to) whole->card().dirty = true; }
        for (int n = 0; n < 3; n++) {
            Bytes d;
            std::string p;
            {
                std::lock_guard<std::mutex> l(machine);
                if (!pc->dirty(n) || paths[n].empty()) continue;
                d = pc->disk(n);
                p = paths[n];
                pc->setDirty(n, false);
            }
            if (spit(p, d)) continue;
            ok = false;
            std::lock_guard<std::mutex> l(machine);
            if (paths[n] == p) pc->setDirty(n, true);
        }
        return ok;
    }
};

Engine& engine() { static Engine* e = new Engine; return *e; }

std::string text(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r(c);
    env->ReleaseStringUTFChars(s, c);
    return r;
}

} // namespace

#define JNI(type, name) extern "C" JNIEXPORT type JNICALL Java_uk_kilobyte_pocket_Native_##name

// The internal drive: made new from the FreeDOS disk if there isn't one at path.
JNI(jboolean, openInternal)(JNIEnv* env, jobject, jstring path, jbyteArray freedos) {
    Engine& e = engine();
    e.save();
    const std::string p = text(env, path);
    Bytes d = slurp(p);
    if (d.empty()) {
        Bytes f(size_t(env->GetArrayLength(freedos)));
        env->GetByteArrayRegion(freedos, 0, jsize(f.size()), reinterpret_cast<jbyte*>(f.data()));
        std::string err;
        d = drives::internal(f, err);
        if (d.empty() || !spit(p, d)) return false;
    }
    std::lock_guard<std::mutex> l(e.machine);
    e.whole.reset();
    e.tall = false;
    e.rescale();
    e.paths[Lx200::INTERNAL] = p;
    return e.pc->setDisk(Lx200::INTERNAL, std::move(d));
}

// Switches to a computer that needs its ROM (Whole::Kind), where it was left. False if that isn't its ROM.
JNI(jboolean, openWhole)(JNIEnv* env, jobject, jint kind, jstring rom, jstring settings, jstring state) {
    Engine& e = engine();
    const std::string r = text(env, rom), st = text(env, state);
    e.save();
    {
        std::lock_guard<std::mutex> l(e.machine);
        if (e.whole && e.wholeRom == r && e.wholeState == st) return true;
    }
    std::unique_ptr<Whole> j;
    if (kind == Whole::JORNADA) {
        auto m = std::make_unique<JornadaWhole>();
        if (!m->m.setRom(slurp(r), slurp(text(env, settings)))) return false;
        j = std::move(m);
    } else if (kind == Whole::POCKET) {
        auto m = std::make_unique<PocketWhole>();
        m->image = slurp(r);
        m->m.setClock(localTime());
        if (!m->start()) return false;
        m->m.setShades(e.light, e.dark);
        j = std::move(m);
    } else {
        auto m = std::make_unique<PsionWhole>();
        if (!m->m.setRom(slurp(r))) return false;
        m->m.setShades(e.light, e.dark);
        m->m.setClock(localTime());
        j = std::move(m);
    }
    const Bytes kept = slurp(st);
    if (!kept.empty()) {
        uint64_t when = 0;
        const Bytes d = unpack(kept, when);
        // One that won't load is put aside, not written over.
        if (d.empty() || !j->load(d, since(when))) { std::rename(st.c_str(), (st + ".unreadable").c_str()); j->restart(true); }
    }
    std::lock_guard<std::mutex> l(e.machine);
    j->setModem(e.modem);
    e.whole = std::move(j);
    e.wholeRom = r;
    e.wholeState = st;
    e.wholeCard.clear();
    e.wholeRan = false;
    e.pausedAt = wallClock();
    e.tall = true;
    e.rescale();
    return true;
}

// A card for the 5mx with our own system. False if there's no room.
JNI(jboolean, makePocketCard)(JNIEnv* env, jobject, jbyteArray freedos, jstring out) {
    Bytes f(size_t(env->GetArrayLength(freedos)));
    env->GetByteArrayRegion(freedos, 0, jsize(f.size()), reinterpret_cast<jbyte*>(f.data()));
    std::string err;
    const Bytes d = drives::pocket(f, {{"POCKET.EXE", Bytes(1)}}, 10, err, 54);
    return !d.empty() && spit(text(env, out), d);
}

// Something new for a card that may be older than it is.
JNI(jboolean, bringFolder)(JNIEnv* env, jobject, jstring card, jstring folder, jobjectArray names, jobjectArray files) {
    std::vector<std::pair<std::string, std::string>> l;
    for (jsize i = 0; i < env->GetArrayLength(names); i++) {
        const auto name = static_cast<jstring>(env->GetObjectArrayElement(names, i));
        const auto data = static_cast<jbyteArray>(env->GetObjectArrayElement(files, i));
        std::string s(size_t(env->GetArrayLength(data)), char(0));
        env->GetByteArrayRegion(data, 0, jsize(s.size()), reinterpret_cast<jbyte*>(s.data()));
        l.emplace_back(text(env, name), std::move(s));
        env->DeleteLocalRef(name); env->DeleteLocalRef(data);
    }
    return bringFolder(text(env, card), text(env, folder), l);
}

// The reset button, or its memory cleared as well.
JNI(void, restartWhole)(JNIEnv*, jobject, jboolean clear) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    if (!e.whole) return;
    e.whole->restart(clear);
}
JNI(void, setModem)(JNIEnv*, jobject, jboolean on) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.modem = on; if (e.whole) e.whole->setModem(on); e.plugPc(); }
JNI(void, ownKey)(JNIEnv*, jobject, jint code, jboolean down) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); if (e.whole) e.whole->key(code, down); }
JNI(jboolean, asleep)(JNIEnv*, jobject) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); return e.whole && e.whole->asleep(); }
JNI(void, pen)(JNIEnv*, jobject, jfloat x, jfloat y, jboolean down) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    if (e.whole) e.whole->pen(int(std::floor(x * 640)), int(std::floor(y * 240)), down);
}

// Makes a card from files; names[i] is where files[i] goes. For the Jornada, it has
// long names and room to spare; with no files it's a blank one. "" if it worked, or what went wrong.
JNI(jstring, makeCard)(JNIEnv* env, jobject, jobjectArray names, jobjectArray files, jstring out, jboolean flash) {
    std::vector<pcdisk::File> list;
    for (jsize i = 0; i < env->GetArrayLength(names); i++) {
        auto n = static_cast<jstring>(env->GetObjectArrayElement(names, i));
        auto f = static_cast<jstring>(env->GetObjectArrayElement(files, i));
        list.push_back({text(env, n), slurp(text(env, f))});
        env->DeleteLocalRef(n);
        env->DeleteLocalRef(f);
    }
    std::string err;
    const Bytes d = flash ? drives::compactFlash(list, list.empty() ? 32 : 8, err) : drives::card(list, err);
    if (d.empty()) return env->NewStringUTF(err.c_str());
    return env->NewStringUTF(spit(text(env, out), d) ? "" : "There's no room to save the card");
}

// Puts a card in; it's saved back to the same file. Returns 'A' or 'D' (after which it needs a restart), or 0.
JNI(jint, insertCard)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    e.save();
    const std::string p = text(env, path);
    Bytes d = slurp(p);
    if (e.tall) {
        std::lock_guard<std::mutex> l(e.machine);
        const uint64_t id = std::hash<std::string>{}(p) | 1;
        if (!e.whole || !e.whole->insertCard(std::move(d), id)) return 0;
        e.wholeCard = p;
        return 'S';
    }
    const bool big = Lx200::isHardDisk(d);
    const int n = big ? Lx200::BIGCARD : Lx200::CARD, other = big ? Lx200::CARD : Lx200::BIGCARD;
    std::lock_guard<std::mutex> l(e.machine);
    if (!e.pc->setDisk(n, std::move(d))) return 0;
    e.paths[n] = p;
    if (!e.pc->disk(other).empty()) { e.pc->eject(other); e.paths[other].clear(); }
    return big ? 'D' : 'A';
}

// Puts the files on the Jornada's card in a folder, as 0, 1, 2..., and returns their names (as hex, being
// UTF-8). Null if it can't.
JNI(jobjectArray, cardFiles)(JNIEnv* env, jobject, jstring to) {
    Engine& e = engine();
    Bytes d;
    { std::lock_guard<std::mutex> l(e.machine); if (e.whole) d = e.whole->card().image; }
    std::vector<pcdisk::File> files;
    if (d.empty() || !pcdisk::listFiles(d, files, true, true)) return nullptr;
    const std::string dir = text(env, to);
    jobjectArray names = env->NewObjectArray(jsize(files.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < files.size(); i++) {
        if (!spit(dir + "/" + std::to_string(i), files[i].data)) return nullptr;
        // Bytes, as Java's own idea of UTF-8 is different.
        std::string safe;
        for (char c : files[i].path) { static const char* H = "0123456789ABCDEF"; safe += H[uint8_t(c) >> 4]; safe += H[c & 15]; }
        jstring n = env->NewStringUTF(safe.c_str());
        env->SetObjectArrayElement(names, jsize(i), n);
        env->DeleteLocalRef(n);
    }
    return names;
}

JNI(void, eject)(JNIEnv*, jobject) {
    Engine& e = engine();
    e.save();
    std::lock_guard<std::mutex> l(e.machine);
    if (e.whole) { e.whole->removeCard(); e.wholeCard.clear(); return; }
    for (int n : {int(Lx200::CARD), int(Lx200::BIGCARD)}) { e.pc->eject(n); e.paths[n].clear(); }
}

JNI(void, reset)(JNIEnv*, jobject) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.pc->reset(); }
JNI(jboolean, save)(JNIEnv*, jobject) { return engine().save(); }
JNI(void, key)(JNIEnv*, jobject, jint code, jboolean down) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); if (e.whole) e.whole->pcKey(code, down); else e.pc->key(code, down); }
JNI(void, type)(JNIEnv*, jobject, jint c) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); if (c > 0 && c < 128) { if (e.whole) e.whole->type(char(c)); else e.pc->type(char(c)); } }
JNI(void, setSpeed)(JNIEnv*, jobject, jint n) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.pc->setSpeed(n); }
JNI(void, setPace)(JNIEnv*, jobject, jint percent) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.topPace = percent; e.pace = percent; }

JNI(void, setShades)(JNIEnv* env, jobject, jintArray shades) {
    Engine& e = engine();
    jint s[4];
    env->GetIntArrayRegion(shades, 0, 4, s);
    std::lock_guard<std::mutex> l(e.machine);
    e.pc->setShades(reinterpret_cast<uint32_t*>(s));
    e.light = uint32_t(s[0]); e.dark = uint32_t(s[3]);
    if (e.whole) e.whole->setShades(e.light, e.dark);
}

JNI(void, setRunning)(JNIEnv*, jobject, jboolean on) {
    Engine& e = engine();
    { std::lock_guard<std::mutex> l(e.state); e.running = on; }
    e.wake.notify_all();
}

JNI(void, setSurface)(JNIEnv* env, jobject, jobject surface) {
    Engine& e = engine();
    Picture picture;
    { std::lock_guard<std::mutex> l(e.machine); picture = e.copy(); }
    {
        std::lock_guard<std::mutex> l(e.windowLock);
        if (e.window) ANativeWindow_release(e.window);
        e.window = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
        e.madeZoom = -1;
    }
    e.present(picture); // so the picture is there even when paused
}

// How big the picture is on the display, so that it's drawn at whole multiples and barely softened.
JNI(void, setSize)(JNIEnv*, jobject, jint w, jint h) { Engine& e = engine(); e.sizeX = w; e.sizeY = h; e.rescale(); }
JNI(void, setZoom)(JNIEnv*, jobject, jint z) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.zoom = z; e.lastX = -1; e.rescale(); }
JNI(void, pan)(JNIEnv*, jobject, jfloat dx, jfloat dy) {
    Engine& e = engine();
    const int w = e.shownW(), h = e.shownH();
    e.panX = std::clamp(int(e.panX + dx * float(w)), 0, e.fullW() - w);
    e.panY = std::clamp(int(e.panY + dy * float(h)), 0, e.fullH() - h);
}
