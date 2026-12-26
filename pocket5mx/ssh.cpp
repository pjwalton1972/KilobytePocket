// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// From RFCs 4250 to 4256, 8308, 8709 and 8731, and OpenSSH's PROTOCOL and PROTOCOL.chacha20poly1305.
#include "ssh.h"
#include "random.h"
#include "monocypher/monocypher-ed25519.h"
#include "monocypher/monocypher.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr const char* ME = "SSH-2.0-KilobytePocket_1.0";
constexpr uint32_t WINDOW = 32768, BIGGEST = 35000;  // it's never sent more than the serial port's ring has room for
enum { DISCONNECT = 1, IGNORE, UNIMPLEMENTED, DEBUG, SERVICE_REQUEST, SERVICE_ACCEPT, EXT_INFO, KEXINIT = 20, NEWKEYS, ECDH_INIT = 30, ECDH_REPLY,
       AUTH_REQUEST = 50, AUTH_FAILURE, AUTH_SUCCESS, AUTH_BANNER, INFO_REQUEST = 60, INFO_RESPONSE, GLOBAL_REQUEST = 80, REQUEST_SUCCESS, REQUEST_FAILURE,
       CHANNEL_OPEN = 90, OPEN_CONFIRMATION, OPEN_FAILURE, WINDOW_ADJUST, CHANNEL_DATA, EXTENDED_DATA, CHANNEL_EOF, CHANNEL_CLOSE, CHANNEL_REQUEST, CHANNEL_SUCCESS, CHANNEL_FAILURE };

void put32(std::string& s, uint32_t v) { for (int i = 24; i >= 0; i -= 8) s += char(v >> i); }
void putString(std::string& s, std::string_view v) { put32(s, uint32_t(v.size())); s += v; }
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
const uint8_t* bytes(std::string_view s) { return reinterpret_cast<const uint8_t*>(s.data()); }
uint8_t* bytes(std::string& s) { return reinterpret_cast<uint8_t*>(s.data()); }
void wipe(std::string& s) { if (!s.empty()) crypto_wipe(s.data(), s.size()); s.clear(); }

struct Reader {
    std::string_view s; bool ok = true;
    std::string_view take(size_t n) { if (n > s.size()) { ok = false; s = {}; return {}; } const auto v = s.substr(0, n); s.remove_prefix(n); return v; }
    uint32_t u32() { const auto v = take(4); return ok ? get32(bytes(v)) : 0; }
    std::string_view string() { const uint32_t n = u32(); return take(n); }
    uint8_t byte() { const auto v = take(1); return ok ? uint8_t(v[0]) : 0; }
};
// A number, as SSH writes them.
std::string number(std::string_view v) {
    while (!v.empty() && !v[0]) v.remove_prefix(1);
    std::string s;
    const bool sign = !v.empty() && (v[0] & 0x80);
    put32(s, uint32_t(v.size() + sign));
    if (sign) s += '\0';
    return s += v;
}
bool lists(std::string_view all, std::string_view one) {
    for (size_t i = 0; i <= all.size();) { const size_t e = std::min(all.find(',', i), all.size()); if (all.substr(i, e - i) == one) return true; i = e + 1; }
    return false;
}
std::string_view firstOf(std::string_view s) { return s.substr(0, s.find(',')); }
std::string base64(std::string_view s, bool pad) {
    static const char L[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < s.size(); i += 3) {
        uint32_t v = 0; int n = 0;
        for (size_t k = 0; k < 3; k++) { v <<= 8; if (i + k < s.size()) { v |= uint8_t(s[i + k]); n++; } }
        for (int k = 0; k < 4; k++) if (k <= n) o += L[v >> (18 - k * 6) & 63]; else if (pad) o += '=';
    }
    return o;
}
std::string plainly(std::string_view s) { std::string o; for (char c : s) if (uint8_t(c) >= 32 && c != 127) o += c; else if (c == '\n') o += ' '; return o; }

constexpr std::string_view KEX = "curve25519-sha256,curve25519-sha256@libssh.org,ext-info-c,kex-strict-c-v00@openssh.com", HOSTKEY = "ssh-ed25519", CIPHER = "chacha20-poly1305@openssh.com";
}

std::string Ssh::fingerprint(std::string_view blob) { return "SHA256:" + base64(sha256(blob), false); }
std::string Ssh::publicKey(const uint8_t secret[64]) {
    std::string b;
    putString(b, "ssh-ed25519");
    putString(b, {reinterpret_cast<const char*>(secret) + 32, 32});
    return "ssh-ed25519 " + base64(b, true) + " Psion-5mx";
}

Ssh::~Ssh() { crypto_wipe(keyIn, 64); crypto_wipe(keyOut, 64); crypto_wipe(nextIn, 64); crypto_wipe(key, 64); crypto_wipe(mine, 32); wipe(shared); for (auto& a : answers) wipe(a); }

bool Ssh::take(Event& e) {
    if (events.empty()) return false;
    e = std::move(events.front());
    events.erase(events.begin());
    return true;
}

void Ssh::end(const std::string& why) {
    if (state == DEAD) return;
    state = DEAD;
    shellOpen = false;
    events.push_back({Event::CLOSED, why});
}

void Ssh::begin(const std::string& who, int c, int r) {
    user = who; columns = c; rows = r;
    state = VERSION;
    out = std::string(ME) + "\r\n";
}

// ------------------------------------------------------------ packets

void Ssh::packet(const std::string& payload, size_t atLeast) {
    // The length isn't counted when it's sealed. Passwords are made as long as anything else, so that their length can't be seen.
    const size_t head = sealedOut ? 1 : 5;
    size_t pad = 8 - (payload.size() + head) % 8;
    if (pad < 4) pad += 8;
    while (payload.size() + pad < atLeast && pad + 8 < 256) pad += 8;
    std::string p;
    put32(p, uint32_t(payload.size() + pad + 1));
    p += char(pad);
    p += payload;
    const size_t at = p.size();
    p.resize(at + pad);
    rnd::bytes(bytes(p) + at, pad);
    if (sealedOut) {
        uint8_t nonce[8] = {}, once[64] = {};
        for (int i = 0; i < 4; i++) nonce[7 - i] = uint8_t(seqOut >> i * 8);
        crypto_chacha20_djb(bytes(p), bytes(p), 4, keyOut + 32, nonce, 0);
        crypto_chacha20_djb(once, nullptr, 64, keyOut, nonce, 0);
        crypto_chacha20_djb(bytes(p) + 4, bytes(p) + 4, p.size() - 4, keyOut, nonce, 1);
        uint8_t mac[16];
        crypto_poly1305(mac, bytes(p), p.size(), once);
        crypto_wipe(once, sizeof once);
        p.append(reinterpret_cast<char*>(mac), 16);
    }
    seqOut++;
    out += p;
}

void Ssh::send(const std::string& payload, size_t atLeast) {
    if (sentInit && !first) held.push_back(payload); else packet(payload, atLeast);
}

void Ssh::feed(const uint8_t* p, size_t n) {
    if (state == DEAD) return;
    in_.append(reinterpret_cast<const char*>(p), n);
    while (state == VERSION) {                       // it may say other things first
        const size_t e = in_.find('\n');
        if (e == std::string::npos) { if (in_.size() > 8000) end("That isn't an SSH server"); return; }
        std::string l = in_.substr(0, e);
        in_.erase(0, e + 1);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.compare(0, 4, "SSH-")) continue;
        if (l.compare(0, 8, "SSH-2.0-") && l.compare(0, 9, "SSH-1.99-")) { end("The server only has an old, unsafe kind of SSH"); return; }
        theirVersion = l;
        state = KEYS;
        startKeys();
    }
    size_t at = 0;
    while (state != DEAD && hostKey.empty()) {       // which is there while someone's deciding whether to trust it
        const uint8_t* q = bytes(std::string_view(in_)) + at;
        const size_t have = in_.size() - at;
        uint8_t nonce[8] = {};
        for (int i = 0; i < 4; i++) nonce[7 - i] = uint8_t(seqIn >> i * 8);
        if (have < 4) break;
        uint8_t l[4];
        if (sealedIn) crypto_chacha20_djb(l, q, 4, keyIn + 32, nonce, 0); else memcpy(l, q, 4);
        const uint32_t size = get32(l);
        if (size < 5 || size > BIGGEST || (sealedIn ? size : size + 4) % 8) { end(sealedIn ? "What came was damaged" : "That isn't an SSH server"); break; }
        const size_t all = 4 + size + (sealedIn ? 16 : 0);
        if (have < all) break;
        std::string body(reinterpret_cast<const char*>(q) + 4, size);
        if (sealedIn) {
            uint8_t once[64], mac[16];
            crypto_chacha20_djb(once, nullptr, 64, keyIn, nonce, 0);
            crypto_poly1305(mac, q, 4 + size, once);
            crypto_wipe(once, sizeof once);
            if (crypto_verify16(mac, q + 4 + size)) { end("What came was damaged, or tampered with"); break; }
            crypto_chacha20_djb(bytes(body), bytes(body), size, keyIn, nonce, 1);
        }
        at += all;
        seqIn++;
        const size_t pad = uint8_t(body[0]);
        if (pad + 1 >= size) { end("What came was damaged"); break; }
        handle(std::string_view(body).substr(1, size - 1 - pad));
        wipe(body);
    }
    in_.erase(0, at);
}

void Ssh::handle(std::string_view p) {
    const int type = uint8_t(p[0]);
    p.remove_prefix(1);
    Reader r{p};
    // Before the first keys, nothing's allowed but what makes them: something slipped in there is how such talks are attacked.
    if (first && strict && type != KEXINIT && type != ECDH_REPLY && type != NEWKEYS && type != DISCONNECT) { end("The server said something that it shouldn't have"); return; }
    if (skipNext && type != KEXINIT) { skipNext = false; return; }
    switch (type) {
        case DISCONNECT: { const uint32_t why = r.u32(); (void)why; end("The server said: " + plainly(r.string()).substr(0, 100)); return; }
        case IGNORE: case UNIMPLEMENTED: case DEBUG: case EXT_INFO: return;
        case KEXINIT: init(p); return;
        case ECDH_REPLY: reply(p); return;
        case NEWKEYS:
            if (!waitingForNew) { end("The server changed its keys out of turn"); return; }
            waitingForNew = false;
            memcpy(keyIn, nextIn, 64); crypto_wipe(nextIn, 64);
            sealedIn = true;
            if (strict) seqIn = 0;
            finishKeys();
            return;
    }
    if (!sealedIn || first) { end("The server spoke before it was safe to"); return; }
    if (state == SERVICE && type == SERVICE_ACCEPT) { state = LOGIN; std::string s{char(AUTH_REQUEST)}; putString(s, user); putString(s, "ssh-connection"); putString(s, "none"); send(s); return; }
    if (state == LOGIN) switch (type) {
        case AUTH_BANNER: events.push_back({Event::NOTE, std::string(r.string()).substr(0, 2000)}); return;
        case AUTH_FAILURE: {
            const auto ways = r.string();
            asking = false;
            if (hasKey && !keyTried && lists(ways, "publickey")) {
                keyTried = true;
                std::string blob;
                putString(blob, "ssh-ed25519"); putString(blob, {reinterpret_cast<const char*>(key) + 32, 32});
                std::string s{char(AUTH_REQUEST)};
                putString(s, user); putString(s, "ssh-connection"); putString(s, "publickey");
                s += char(1);
                putString(s, "ssh-ed25519"); putString(s, blob);
                std::string what;
                putString(what, session);
                what += s;
                std::string sig(64, 0);
                crypto_ed25519_sign(bytes(sig), key, bytes(what), what.size());
                std::string whole;
                putString(whole, "ssh-ed25519"); putString(whole, sig);
                putString(s, whole);
                send(s);
                return;
            }
            plain = !lists(ways, "keyboard-interactive");
            if (!plain) {
                std::string s{char(AUTH_REQUEST)};
                putString(s, user); putString(s, "ssh-connection"); putString(s, "keyboard-interactive"); putString(s, ""); putString(s, "");
                if (passwordTried) events.push_back({Event::NOTE, "That wasn't right."});
                passwordTried = false;
                send(s);
            } else if (lists(ways, "password")) {
                if (passwordTried) events.push_back({Event::NOTE, "That wasn't right."});
                asking = true;
                prompts = {{"Password for " + user, true}}; answers.clear();
                nextPrompt();
            } else end(hasKey ? "The server doesn't know this Psion's key" : "The server only lets keys in, and this Psion hasn't been given one");
            return;
        }
        case INFO_REQUEST: {
            const std::string name(r.string()), about(r.string());
            r.string();
            const uint32_t n = r.u32();
            if (!about.empty()) events.push_back({Event::NOTE, about.substr(0, 1000)});
            prompts.clear(); answers.clear();
            for (uint32_t i = 0; i < n && i < 10 && r.ok; i++) { const std::string q = plainly(r.string()); const bool echo = r.byte(); prompts.push_back({q.substr(0, 100), !echo}); }
            if (!r.ok) { end("What came was damaged"); return; }
            asking = true;
            nextPrompt();
            return;
        }
        case AUTH_SUCCESS: {
            state = OPEN;
            std::string s{char(CHANNEL_OPEN)};
            putString(s, "session"); put32(s, 0); put32(s, WINDOW); put32(s, 16384);
            shell.asked = true;
            send(s);
            return;
        }
    }
    if (type == GLOBAL_REQUEST) { r.string(); if (r.byte()) send(std::string{char(REQUEST_FAILURE)}); return; }
    if (state == OPEN && type >= CHANNEL_OPEN && type <= CHANNEL_FAILURE) { channel(type, p); return; }
    if (type == REQUEST_SUCCESS || type == REQUEST_FAILURE) return;
    std::string s{char(UNIMPLEMENTED)};
    put32(s, seqIn - 1);
    send(s);
}

// ------------------------------------------------------------ keys

void Ssh::startKeys() {
    if (sentInit) return;
    std::string s{char(KEXINIT)};
    s.resize(17);
    rnd::bytes(bytes(s) + 1, 16);
    putString(s, KEX); putString(s, HOSTKEY);
    putString(s, CIPHER); putString(s, CIPHER);
    putString(s, "hmac-sha2-256"); putString(s, "hmac-sha2-256");              // not used, as the cipher has its own, but there must be one
    putString(s, "none"); putString(s, "none"); putString(s, ""); putString(s, "");
    s += '\0'; put32(s, 0);
    myInit = s;
    packet(s);
    sentInit = true;
}

void Ssh::init(std::string_view p) {
    if (waitingForNew || !hostKey.empty()) { end("The server changed its keys out of turn"); return; }
    theirInit = std::string{char(KEXINIT)} + std::string(p);
    Reader r{p};
    r.take(16);
    std::string_view l[10];
    for (auto& x : l) x = r.string();
    const bool guessed = r.byte();
    if (!r.ok) { end("What came was damaged"); return; }
    if (!lists(l[0], "curve25519-sha256") && !lists(l[0], "curve25519-sha256@libssh.org")) { end("The server hasn't got the way of agreeing keys that this needs (Curve25519)"); return; }
    if (!lists(l[1], HOSTKEY)) { end("The server hasn't got an Ed25519 key, which this needs"); return; }
    if (!lists(l[2], CIPHER) || !lists(l[3], CIPHER)) { end("The server doesn't allow the encryption that this needs (ChaCha20-Poly1305)"); return; }
    if (first) {
        strict = lists(l[0], "kex-strict-s-v00@openssh.com");
        if (strict && seqIn != 1) { end("The server said something that it shouldn't have"); return; }
    }
    skipNext = guessed && (firstOf(l[0]) != firstOf(KEX) || firstOf(l[1]) != HOSTKEY);
    if (!sentInit) startKeys();
    rnd::bytes(mine, 32);
    std::string pub(32, 0);
    crypto_x25519_public_key(bytes(pub), mine);
    std::string s{char(ECDH_INIT)};
    putString(s, pub);
    shared = pub;                                    // for now
    packet(s);
}

void Ssh::reply(std::string_view p) {
    if (!sentInit || !hostKey.empty() || theirInit.empty() || shared.size() != 32 || waitingForNew) { end("The server changed its keys out of turn"); return; }
    Reader r{p};
    const std::string blob(r.string()), theirs(r.string());
    const auto signature = r.string();
    Reader b{blob}, g{signature};
    const auto kind = b.string(), pub = b.string(), kind2 = g.string(), sig = g.string();
    if (!r.ok || !b.ok || !g.ok || kind != HOSTKEY || kind2 != HOSTKEY || pub.size() != 32 || sig.size() != 64 || theirs.size() != 32) { end("The server's key is damaged"); return; }
    std::string secret(32, 0);
    crypto_x25519(bytes(secret), mine, bytes(std::string_view(theirs)));
    crypto_wipe(mine, 32);
    if (std::all_of(secret.begin(), secret.end(), [](char c) { return !c; })) { end("The server's keys aren't safe"); return; }
    const std::string K = number(secret);
    wipe(secret);
    std::string x;
    putString(x, ME); putString(x, theirVersion); putString(x, myInit); putString(x, theirInit); putString(x, blob); putString(x, shared); putString(x, theirs);
    x += K;
    hash = sha256(x);
    if (crypto_ed25519_check(bytes(sig), bytes(pub), bytes(std::string_view(hash)), hash.size())) { end("The server couldn't prove that the key it showed is its own"); return; }
    shared = K;
    if (session.empty()) session = hash;
    theirInit.clear(); myInit.clear();
    if (first) { hostKey = known = blob; events.push_back({Event::HOST, blob}); return; }         // and accept() goes on
    if (blob != known) { end("The server changed who it says it is"); return; }
    hostKey = blob;
    change();
}

std::string Ssh::derive(char letter) const {
    Sha256 a;
    a.add(shared); a.add(hash); a.add(&letter, 1); a.add(session);
    std::string k = a.done();
    Sha256 b;
    b.add(shared); b.add(hash); b.add(k);
    return k + b.done();
}

void Ssh::accept() {
    if (hostKey.empty() || state == DEAD) return;
    change();
    feed(nullptr, 0);                                // what's come since
}

void Ssh::change() {
    packet(std::string{char(NEWKEYS)});
    std::string o = derive('C'), i = derive('D');
    memcpy(keyOut, o.data(), 64); memcpy(nextIn, i.data(), 64);
    wipe(o); wipe(i); wipe(shared);
    hostKey.clear();
    sealedOut = true;
    if (strict) seqOut = 0;
    waitingForNew = true;
}

void Ssh::finishKeys() {
    sentInit = false;
    if (first) {
        first = false;
        state = SERVICE;
        std::string s{char(SERVICE_REQUEST)};
        putString(s, "ssh-userauth");
        send(s);
        return;
    }
    auto h = std::move(held);
    held.clear();
    for (auto& s : h) packet(s);
    flush(shell); flush(side);
}

// ------------------------------------------------------------ logging in

void Ssh::nextPrompt() {
    if (answers.size() < prompts.size()) { const auto& [q, secret] = prompts[answers.size()]; events.push_back({Event::ASK, q.empty() ? "Password" : q, secret}); return; }
    asking = false;
    std::string s;
    if (plain) { s += char(AUTH_REQUEST); putString(s, user); putString(s, "ssh-connection"); putString(s, "password"); s += '\0'; putString(s, answers[0]); }
    else { s += char(INFO_RESPONSE); put32(s, uint32_t(answers.size())); for (auto& a : answers) putString(s, a); }
    if (!prompts.empty()) passwordTried = true;
    send(s, 200);
    wipe(s);
    for (auto& a : answers) wipe(a);
    answers.clear();
}
void Ssh::answer(const std::string& a) { if (asking && state == LOGIN && answers.size() < prompts.size()) { answers.push_back(a); nextPrompt(); } }

// ------------------------------------------------------------ logged in

void Ssh::type(std::string_view s) { if (shellOpen) { shell.waiting += s; flush(shell); } }

void Ssh::flush(Channel& c) {
    while (c.open && !c.waiting.empty() && c.window && !sentInit) {
        const size_t n = std::min({c.waiting.size(), size_t(c.window), size_t(c.most), size_t(1024)});
        std::string s{char(CHANNEL_DATA)};
        put32(s, c.theirs); putString(s, std::string_view(c.waiting).substr(0, n));
        c.window -= uint32_t(n);
        c.waiting.erase(0, n);
        packet(s, 32);
    }
}

void Ssh::resize(int c, int r) {
    columns = c; rows = r;
    if (!shell.open) return;
    std::string s{char(CHANNEL_REQUEST)};
    put32(s, shell.theirs); putString(s, "window-change"); s += '\0';
    put32(s, uint32_t(columns)); put32(s, uint32_t(rows)); put32(s, 0); put32(s, 0);
    send(s);
}

void Ssh::run(const std::string& what) {
    if (!shellOpen || side.open || side.asked) return;
    side = Channel();
    side.asked = true;
    command = what;
    std::string s{char(CHANNEL_OPEN)};
    putString(s, "session"); put32(s, 1); put32(s, WINDOW); put32(s, 16384);
    send(s);
}

void Ssh::bye() {
    if (state == DEAD) return;
    if (sealedOut && !sentInit) { std::string s{char(DISCONNECT)}; put32(s, 11); putString(s, "Goodbye"); putString(s, ""); packet(s); }
    state = DEAD; shellOpen = false;
}

void Ssh::channel(int type, std::string_view p) {
    Reader r{p};
    if (type == CHANNEL_OPEN) { r.string(); const uint32_t who = r.u32(); std::string s{char(OPEN_FAILURE)}; put32(s, who); put32(s, 1); putString(s, "No"); putString(s, ""); send(s); return; }
    const uint32_t n = r.u32();
    if (!r.ok || n > 1) { end("What came was damaged"); return; }
    Channel& c = n ? side : shell;
    const bool one = &c == &shell;
    switch (type) {
        case OPEN_CONFIRMATION: {
            if (!c.asked || c.open) { end("What came was damaged"); return; }
            c.theirs = r.u32(); c.window = r.u32(); c.most = std::max<uint32_t>(r.u32(), 256);
            c.open = true; c.asked = false;
            std::string s{char(CHANNEL_REQUEST)};
            put32(s, c.theirs);
            if (one) {
                putString(s, "pty-req"); s += char(1); putString(s, "xterm");
                put32(s, uint32_t(columns)); put32(s, uint32_t(rows)); put32(s, 0); put32(s, 0);
                std::string modes{char(3)};          // Del rubs out
                put32(modes, 127); modes += '\0';
                putString(s, modes);
                send(s);
                s = std::string{char(CHANNEL_REQUEST)};
                put32(s, c.theirs); putString(s, "env"); s += '\0'; putString(s, "LANG"); putString(s, "C.UTF-8");
                send(s);
                s = std::string{char(CHANNEL_REQUEST)};
                put32(s, c.theirs); putString(s, "shell"); s += char(1);
                send(s);
                shellOpen = true;
                events.push_back({Event::IN, ""});
            } else { putString(s, "exec"); s += char(1); putString(s, command); send(s); }
            return;
        }
        case OPEN_FAILURE:
            c.asked = false;
            if (one) end("The server wouldn't open a terminal"); else events.push_back({Event::EXTRA, ""});
            return;
        case WINDOW_ADJUST: { const uint32_t more = r.u32(); c.window = more > ~0u - c.window ? ~0u : c.window + more; flush(c); return; }
        case CHANNEL_DATA: case EXTENDED_DATA: {
            if (type == EXTENDED_DATA) r.u32();
            const auto d = r.string();
            if (!r.ok || !c.open) { end("What came was damaged"); return; }
            c.had += uint32_t(d.size());
            if (c.had > WINDOW) { end("The server sent more than it was allowed to"); return; }
            if (one) { if (!events.empty() && events.back().kind == Event::DATA) events.back().text += d; else events.push_back({Event::DATA, std::string(d)}); }
            else if (c.said.size() < 4000) c.said += d;
            if (c.had >= WINDOW / 2) { std::string s{char(WINDOW_ADJUST)}; put32(s, c.theirs); put32(s, c.had); c.had = 0; send(s); }
            return;
        }
        case CHANNEL_CLOSE: {
            if (c.open) { std::string s{char(CHANNEL_CLOSE)}; put32(s, c.theirs); send(s); }
            c.open = false;
            if (one) end(""); else events.push_back({Event::EXTRA, c.said});
            return;
        }
        case CHANNEL_REQUEST: { r.string(); if (r.byte() && c.open) { std::string s{char(CHANNEL_FAILURE)}; put32(s, c.theirs); send(s); } return; }
        case CHANNEL_FAILURE: if (one) events.push_back({Event::NOTE, "The server wouldn't do something that was asked of it."}); return;
        default: return;                             // success, and the end of what's coming
    }
}
