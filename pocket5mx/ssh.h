// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// An SSH client: what goes in and out of it is bytes, and someone else carries them. It has one good way of doing each
// thing (Curve25519, Ed25519, ChaCha20-Poly1305), all of which OpenSSH has had since 2014. The encryption is Monocypher's.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class Ssh {
public:
    struct Event {
        enum Kind { HOST, ASK, IN, DATA, EXTRA, NOTE, CLOSED } kind;
        // HOST: text is the server's key: say accept(). ASK: something to answer, a password if it's secret. IN: logged in, and
        // the shell's ready. DATA: for the screen. EXTRA: what a command run on the side said, once it's finished. NOTE: words from
        // the server, before logging in. CLOSED: text is why, or "" if that's as it should be.
        std::string text;
        bool secret = false;
    };
    void begin(const std::string& user, int columns, int rows);
    void useKey(const uint8_t secret[64]) { hasKey = true; for (int i = 0; i < 64; i++) key[i] = secret[i]; }
    void feed(const uint8_t* p, size_t n);           // from the server
    std::string out;                                 // for the server
    bool take(Event& e);
    void accept();                                   // the server's key is the right one
    void answer(const std::string& s);
    void type(std::string_view s);
    void resize(int columns, int rows);
    void run(const std::string& command);            // on the side, once logged in
    void bye();
    bool in() const { return shellOpen; }
    ~Ssh();

    static std::string fingerprint(std::string_view blob);           // as OpenSSH shows it: SHA256:...
    static std::string publicKey(const uint8_t secret[64]);          // for authorized_keys

private:
    enum { VERSION, KEYS, SERVICE, LOGIN, OPEN, DEAD } state = DEAD;
    std::vector<Event> events;
    std::string in_, user, theirVersion, myInit, theirInit, session, known;
    std::string hostKey, hash, shared;               // while keys are being agreed
    uint8_t mine[32];
    bool sentInit = false, waitingForNew = false, strict = false, skipNext = false, first = true;
    uint8_t keyIn[64], keyOut[64], nextIn[64];
    bool sealedIn = false, sealedOut = false;
    uint32_t seqIn = 0, seqOut = 0;
    bool hasKey = false, keyTried = false, passwordTried = false; uint8_t key[64];
    std::vector<std::pair<std::string, bool>> prompts; std::vector<std::string> answers; bool asking = false, plain = false;
    std::vector<std::string> held;                   // what's to be sent when the keys have been changed
    int columns = 80, rows = 24;
    struct Channel { bool open = false, asked = false; uint32_t theirs = 0, window = 0, most = 0; uint32_t had = 0; std::string said, waiting; bool closed = false; } shell, side;
    bool shellOpen = false; std::string command;

    void end(const std::string& why);
    void packet(const std::string& payload, size_t atLeast = 0);
    void send(const std::string& payload, size_t atLeast = 0);       // or keeps it, while the keys are being changed
    void handle(std::string_view p);
    void startKeys();
    void init(std::string_view p);
    void reply(std::string_view p);
    void change();
    void finishKeys();
    std::string derive(char letter) const;
    void nextPrompt();
    void channel(int type, std::string_view p);
    void flush(Channel& c);
};
