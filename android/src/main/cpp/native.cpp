// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// JNI bridge: runs the computer on its own thread, paced by the sound card, and
// draws straight into the app's Surface. (From GPem's.)
#include "../../../../core/drives.h"
#include "../../../../core/lx200.h"
#include <aaudio/AAudio.h>
#include <algorithm>
#include <android/native_window_jni.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;

namespace {

constexpr int W = Lx200::WIDTH, H = Lx200::HEIGHT;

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
    std::mutex saving;

    std::mutex state;
    std::condition_variable wake;
    bool running = false;

    std::mutex windowLock;
    ANativeWindow* window = nullptr;
    int madeX = 0, madeY = 0, madeZoom = -1;
    std::atomic<int> scaleX{1}, scaleY{1}, zoom{0};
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

    // What's shown: all of it, 53 columns by 16 lines, or 40 by 12.
    static int shownW(int z) { return z == 0 ? W : z == 1 ? 424 : 320; }
    static int shownH(int z) { return z == 0 ? H : z == 1 ? 132 : 100; }

    void present(const std::vector<uint32_t>& frame) {
        std::lock_guard<std::mutex> l(windowLock);
        if (!window) return;
        const int z = zoom, kx = scaleX, ky = scaleY, w = shownW(z), h = shownH(z);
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
                const uint32_t* in = &frame[size_t(y0 + y) * W + size_t(x0)];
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
        if (!pc->cursor(x, y) || (x == lastX && y == lastY)) return;
        lastX = x; lastY = y;
        const int z = zoom, w = shownW(z), h = shownH(z);
        if (!z) return;
        int px = std::clamp(panX.load(), 0, W - w), py = std::clamp(panY.load(), 0, H - h);
        if (x < px + 16) px = x - 64; else if (x + 24 > px + w) px = x + 64 - w;
        if (x + 24 <= w) px = 0;              // back to the margin when the line starts again
        if (y < py) py = y; else if (y + 8 > py + h) py = y + 8 - h;
        panX = std::clamp(px, 0, W - w); panY = std::clamp(py, 0, H - h);
    }

    std::vector<uint32_t> copy() { return {pc->frame(), pc->frame() + W * H}; }

    void loop() {
        const auto period = std::chrono::nanoseconds(16666667);
        auto due = Clock::now();
        std::vector<int16_t> audio;
        std::vector<uint32_t> picture;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(state);
                if (!running) {
                    l.unlock(); closeAudio(); l.lock();
                    wake.wait(l, [this] { return running; });
                    l.unlock();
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
                pc->runFrame(audio);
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
    e.paths[Lx200::INTERNAL] = p;
    return e.pc->setDisk(Lx200::INTERNAL, std::move(d));
}

// Makes a card from files; names[i] is where files[i] goes. "" if it worked, or what went wrong.
JNI(jstring, makeCard)(JNIEnv* env, jobject, jobjectArray names, jobjectArray files, jstring out) {
    std::vector<pcdisk::File> list;
    for (jsize i = 0; i < env->GetArrayLength(names); i++) {
        auto n = static_cast<jstring>(env->GetObjectArrayElement(names, i));
        auto f = static_cast<jstring>(env->GetObjectArrayElement(files, i));
        list.push_back({text(env, n), slurp(text(env, f))});
        env->DeleteLocalRef(n);
        env->DeleteLocalRef(f);
    }
    std::string err;
    const Bytes d = drives::card(list, err);
    if (d.empty()) return env->NewStringUTF(err.c_str());
    return env->NewStringUTF(spit(text(env, out), d) ? "" : "There's no room to save the card");
}

// Puts a card in; it's saved back to the same file. Returns 'A' or 'D' (after which it needs a restart), or 0.
JNI(jint, insertCard)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    e.save();
    const std::string p = text(env, path);
    Bytes d = slurp(p);
    const bool big = Lx200::isHardDisk(d);
    const int n = big ? Lx200::BIGCARD : Lx200::CARD, other = big ? Lx200::CARD : Lx200::BIGCARD;
    std::lock_guard<std::mutex> l(e.machine);
    if (!e.pc->setDisk(n, std::move(d))) return 0;
    e.paths[n] = p;
    if (!e.pc->disk(other).empty()) { e.pc->eject(other); e.paths[other].clear(); }
    return big ? 'D' : 'A';
}

JNI(void, eject)(JNIEnv*, jobject) {
    Engine& e = engine();
    e.save();
    std::lock_guard<std::mutex> l(e.machine);
    for (int n : {int(Lx200::CARD), int(Lx200::BIGCARD)}) { e.pc->eject(n); e.paths[n].clear(); }
}

JNI(void, reset)(JNIEnv*, jobject) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.pc->reset(); }
JNI(jboolean, save)(JNIEnv*, jobject) { return engine().save(); }
JNI(void, key)(JNIEnv*, jobject, jint code, jboolean down) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.pc->key(code, down); }
JNI(void, type)(JNIEnv*, jobject, jint c) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); if (c > 0 && c < 128) e.pc->type(char(c)); }
JNI(void, setSpeed)(JNIEnv*, jobject, jint n) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.pc->setSpeed(n); }

JNI(void, setShades)(JNIEnv* env, jobject, jintArray shades) {
    Engine& e = engine();
    jint s[4];
    env->GetIntArrayRegion(shades, 0, 4, s);
    std::lock_guard<std::mutex> l(e.machine);
    e.pc->setShades(reinterpret_cast<uint32_t*>(s));
}

JNI(void, setRunning)(JNIEnv*, jobject, jboolean on) {
    Engine& e = engine();
    { std::lock_guard<std::mutex> l(e.state); e.running = on; }
    e.wake.notify_all();
}

JNI(void, setSurface)(JNIEnv* env, jobject, jobject surface) {
    Engine& e = engine();
    std::vector<uint32_t> picture;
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
JNI(void, setSize)(JNIEnv*, jobject, jint w, jint h) {
    Engine& e = engine();
    const int z = e.zoom;
    auto times = [](int a, int b) { return std::clamp((a + b - 1) / b, 1, 8); };
    e.scaleX = times(w, Engine::shownW(z));
    e.scaleY = times(h, Engine::shownH(z));
}
JNI(void, setZoom)(JNIEnv*, jobject, jint z) { Engine& e = engine(); std::lock_guard<std::mutex> l(e.machine); e.zoom = z; e.lastX = -1; }
JNI(void, pan)(JNIEnv*, jobject, jfloat dx, jfloat dy) {
    Engine& e = engine();
    const int z = e.zoom, w = Engine::shownW(z), h = Engine::shownH(z);
    e.panX = std::clamp(int(e.panX + dx * float(w)), 0, W - w);
    e.panY = std::clamp(int(e.panY + dy * float(h)), 0, H - h);
}
