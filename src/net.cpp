// src/net.cpp - a direct link between two games (see net.h).
//
// libjuice does the ICE part: it asks a STUN server for our public address, sends connectivity
// checks to every address the other game listed (which opens a path through both NATs) and then
// hands us plain UDP datagrams to and from the other game. On top of those this file runs a small
// reliable, ordered message channel: sequence numbers, selective acks, retransmission, fragments.
#include "net.h"
#include "lang.h"

#include <juice/juice.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <mutex>
#include <random>
#include <thread>

int g_netLossPercent = 0;

namespace {

// ---------------------------------------------------------------- tuning
const double GATHER_TIMEOUT = 5.0;   // s: hand out the code with what we have if the STUN server is slow
const double CONNECT_TIMEOUT = 40.0; // s of connectivity checks once both codes are in
const double GUEST_WAIT = 120.0;     // s the guest keeps checking while the host pastes the reply code
const double RESTART_GAP = 10.0;     // s: at most one guest restart per this long
const double KEEPALIVE = 0.5;        // s between pings while connected
const double LINK_TIMEOUT = 15.0;    // s of silence = connection lost
const double RTO_INIT = 0.3, RTO_MIN = 0.08, RTO_MAX = 2.0; // retransmission timeout (s)
const size_t MAX_PAYLOAD = 1150;     // message bytes per datagram: with all headers well under 1280 (IPv6 minimum MTU)
const uint32_t WINDOW = 256;         // datagrams in flight, also the receiver's reorder buffer (a power of two)
const uint64_t REORDER = 3;          // a datagram counts as lost once 3 sent after it were acknowledged
const int MAX_BURST = 64;            // datagrams per poll, so a big message doesn't flood the path at once
const int BYE_COPIES = 5;            // the goodbye is not acknowledged, so send a few
const size_t INBOX_MAX = 8192;       // datagrams queued between two polls before we drop (they get resent)

// datagram types; the top bits keep them apart from STUN (00) and TURN channel data (01)
enum : uint8_t { P_DATA = 0xA1, P_ACK = 0xA2, P_PING = 0xA3, P_PONG = 0xA4, P_BYE = 0xA5 };
const uint8_t F_LAST = 1; // DATA flag: the last fragment of a message

// error texts: English, the caller translates error() when it shows it
const char* const E_BAD_CODE = N_("That code is not a valid Iron Arsenal code.");
const char* const E_VERSION = N_("That code is from a different version of the game.");
const char* const E_IS_REPLY = N_("That is a reply code. Paste the host code the other player sent you.");
const char* const E_IS_HOST = N_("That is a host code. Paste the reply code the other player sent you.");
const char* const E_OWN = N_("That is your own code. Paste the code the other player sent you.");
const char* const E_OTHER_HOST = N_("That reply code answers a different host code.");
const char* const E_NOT_WAITING = N_("Start hosting first, then paste the reply code.");
const char* const E_SOCKET = N_("Could not open a network connection.");
const char* const E_NO_NETWORK = N_("No network connection was found.");
const char* const E_CONNECT = N_("Could not connect. The two networks may block direct connections.");
const char* const E_LEFT = N_("The other player left the game.");
const char* const E_LOST = N_("Connection lost.");

std::string g_stunHost = "stun.l.google.com";
int g_stunPort = 19302;
std::atomic<bool> g_stunAnswered{false};
bool g_testSrflxOnly = false; // test: leave our own addresses out of the codes, to try the way through the router
double g_testRestartAt = 0;   // test: the guest restarts its checks this long after its code is ready

// ---------------------------------------------------------------- log (test mode writes it to a file)
std::mutex g_logMu;
FILE* g_logFile = nullptr;
double g_logStart = -1;

double secondsNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void logLine(const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(g_logMu);
    if (!g_logFile) return;
    double t = secondsNow();
    if (g_logStart < 0) g_logStart = t;
    fprintf(g_logFile, "[%7.3f] ", t - g_logStart);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_logFile, fmt, ap);
    va_end(ap);
    fputc('\n', g_logFile);
    fflush(g_logFile);
}

void juiceLog(juice_log_level_t level, const char* message) {
    // INFO only gets through to notice the STUN answer: an IPv6 answer equal to one of our own
    // addresses adds no candidate, so the description alone can't tell
    if (level < JUICE_LOG_LEVEL_WARN) {
        if (std::strstr(message, "STUN server binding successful")) g_stunAnswered = true;
        return;
    }
    logLine("libjuice %s: %s", level == JUICE_LOG_LEVEL_WARN ? "warning" : "error", message);
}

void initJuiceLog() {
    static std::once_flag once;
    std::call_once(once, [] {
        juice_set_log_handler(juiceLog);
        juice_set_log_level(JUICE_LOG_LEVEL_INFO);
    });
}

void put16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back((uint8_t)(v >> 8));
    b.push_back((uint8_t)v);
}
void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// CRC-8 (polynomial 0x07): catches every error burst up to 8 bits, so any one mistyped
// base32 character (5 bits)
uint8_t crc8(const uint8_t* p, size_t n) {
    uint8_t c = 0;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

// ---------------------------------------------------------------- codes
// A code is our ICE description (credentials and candidate addresses) packed into bytes:
//   version; flags (bit 0: reply code, bits 4-7: candidate count); 20 bytes of ICE credentials;
//   reply codes only: 1 byte tag of the host code it answers; 2 bytes base port;
//   per candidate: 1 byte (bits 0-1 type: 0 host, 1 server reflexive; bit 2 IPv6; bit 3 own port
//   follows; bit 4 IPv6 sharing the /64 prefix of the previous IPv6 one, so only 8 bytes follow),
//   the address (4, 16 or 8 bytes), [2 bytes port];
//   CRC-8 of all of that.
// It is written as "IA1-" + Crockford base32: digits and letters only, case doesn't matter.
const uint8_t CODE_VERSION = 1;
const char* const CODE_PREFIX = "IA1-";
const int CRED_CHARS = 26; // ICE ufrag (4) + password (22) characters, 6 bits each ...
const int CRED_BYTES = 20; // ... packed into 20 bytes
const char ICE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const char B32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

struct Cand {
    uint8_t type = 0; // 0 host, 1 server reflexive
    bool v6 = false;
    uint8_t addr[16] = {};
    uint16_t port = 0;
};

struct Code {
    bool reply = false;
    uint8_t cred[CRED_BYTES] = {};
    uint8_t hostTag = 0;
    std::vector<Cand> cands;
};

void randomCred(uint8_t* cred) {
    std::random_device rd;
    for (int i = 0; i < CRED_BYTES; i++) cred[i] = (uint8_t)(rd() & 0xFF);
    cred[CRED_BYTES - 1] &= 0xF0; // 26 x 6 bits = 156: the last 4 bits are unused
}

void credStrings(const uint8_t* cred, std::string& ufrag, std::string& pwd) {
    ufrag.clear();
    pwd.clear();
    uint32_t acc = 0;
    int bits = 0;
    const uint8_t* p = cred;
    for (int i = 0; i < CRED_CHARS; i++) {
        while (bits < 6) { acc = (acc << 8) | *p++; bits += 8; }
        char ch = ICE64[(acc >> (bits - 6)) & 63];
        bits -= 6;
        acc &= (1u << bits) - 1;
        (i < 4 ? ufrag : pwd) += ch;
    }
}

std::string b32encode(const std::vector<uint8_t>& b) {
    std::string s;
    uint32_t acc = 0;
    int bits = 0;
    for (uint8_t x : b) {
        acc = (acc << 8) | x;
        bits += 8;
        while (bits >= 5) {
            s += B32[(acc >> (bits - 5)) & 31];
            bits -= 5;
        }
        acc &= (1u << bits) - 1;
    }
    if (bits > 0) s += B32[(acc << (5 - bits)) & 31];
    return s;
}

int b32value(char c) { // c is upper case; Crockford reads O as 0 and I, L as 1
    if (c >= '0' && c <= '9') return c - '0';
    if (c == 'O') return 0;
    if (c == 'I' || c == 'L') return 1;
    const char* p = c ? std::strchr(B32 + 10, c) : nullptr;
    return p ? (int)(p - B32) : -1;
}

bool b32decode(const std::string& s, std::vector<uint8_t>& out) {
    uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        int v = b32value(c);
        if (v < 0) return false;
        acc = (acc << 5) | (uint32_t)v;
        bits += 5;
        if (bits >= 8) {
            out.push_back((uint8_t)(acc >> (bits - 8)));
            bits -= 8;
        }
        acc &= (1u << bits) - 1;
    }
    return bits < 5 && acc == 0; // the padding bits of the last character must be zero
}

bool parseV4(const char* s, uint8_t* out) {
    for (int i = 0; i < 4; i++) {
        if (!std::isdigit((unsigned char)*s)) return false;
        int v = 0, n = 0;
        while (std::isdigit((unsigned char)*s)) {
            v = v * 10 + (*s++ - '0');
            if (++n > 3 || v > 255) return false;
        }
        out[i] = (uint8_t)v;
        if (i < 3 && *s++ != '.') return false;
    }
    return *s == 0;
}

// numeric IPv6 as libjuice writes it (no zone, no embedded IPv4: it never lists such addresses)
bool parseV6(const char* s, uint8_t* out) {
    uint16_t head[8], tail[8];
    int nh = 0, nt = 0;
    bool gap = false;
    if (s[0] == ':' && s[1] == ':') { gap = true; s += 2; }
    while (*s) {
        if (!std::isxdigit((unsigned char)*s) || nh + nt >= 8) return false;
        unsigned v = 0;
        int n = 0;
        while (std::isxdigit((unsigned char)*s)) {
            char c = (char)std::tolower((unsigned char)*s++);
            v = v * 16 + (unsigned)(c <= '9' ? c - '0' : c - 'a' + 10);
            if (++n > 4) return false;
        }
        (gap ? tail[nt++] : head[nh++]) = (uint16_t)v;
        if (*s == ':') {
            s++;
            if (*s == ':') {
                if (gap) return false;
                gap = true;
                s++;
            } else if (!*s) {
                return false;
            }
        } else if (*s) {
            return false;
        }
    }
    if (gap ? nh + nt > 7 : nh + nt != 8) return false;
    uint16_t g[8] = {};
    for (int i = 0; i < nh; i++) g[i] = head[i];
    for (int i = 0; i < nt; i++) g[8 - nt + i] = tail[i];
    for (int i = 0; i < 8; i++) { out[2 * i] = (uint8_t)(g[i] >> 8); out[2 * i + 1] = (uint8_t)g[i]; }
    return true;
}

std::string addrText(const Cand& k) {
    char s[64];
    const uint8_t* a = k.addr;
    if (!k.v6) {
        snprintf(s, sizeof s, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    } else {
        snprintf(s, sizeof s, "%x:%x:%x:%x:%x:%x:%x:%x", a[0] << 8 | a[1], a[2] << 8 | a[3], a[4] << 8 | a[5],
                 a[6] << 8 | a[7], a[8] << 8 | a[9], a[10] << 8 | a[11], a[12] << 8 | a[13], a[14] << 8 | a[15]);
    }
    return s;
}

// the host and server reflexive UDP candidates of libjuice's local description, in its order
std::vector<Cand> localCandidates(const char* sdp) {
    std::vector<Cand> all;
    const char* p = sdp;
    while (*p) {
        const char* e = std::strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : std::strlen(p);
        std::string line(p, len);
        p += len + (e ? 1 : 0);
        char transport[16], addr[64], type[16];
        unsigned port = 0;
        if (sscanf(line.c_str(), "a=candidate:%*s %*d %15s %*u %63s %u typ %15s", transport, addr, &port, type) != 4)
            continue;
        if (std::strcmp(transport, "UDP") != 0 || port == 0 || port > 65535) continue;
        Cand k;
        if (std::strcmp(type, "host") == 0) k.type = 0;
        else if (std::strcmp(type, "srflx") == 0) k.type = 1;
        else continue;
        if (parseV4(addr, k.addr)) k.v6 = false;
        else if (parseV6(addr, k.addr)) k.v6 = true;
        else continue;
        k.port = (uint16_t)port;
        all.push_back(k);
    }
    return all;
}

// keep the code short: a machine with VPNs, virtual adapters and IPv6 privacy addresses lists many
std::vector<Cand> pickCandidates(const std::vector<Cand>& all) {
    std::vector<Cand> out;
    int v4 = 0, v6 = 0, refl = 0;
    for (const Cand& k : all) {
        int& n = k.type ? refl : k.v6 ? v6 : v4;
        int cap = k.type ? 2 : k.v6 ? 2 : 4;
        if (n < cap) {
            out.push_back(k);
            n++;
        }
    }
    return out;
}

std::string encodeCode(const Code& c) {
    std::vector<uint8_t> b;
    b.push_back(CODE_VERSION);
    b.push_back((uint8_t)((c.reply ? 1 : 0) | (c.cands.size() << 4)));
    b.insert(b.end(), c.cred, c.cred + CRED_BYTES);
    if (c.reply) b.push_back(c.hostTag);
    uint16_t port = c.cands.empty() ? 0 : c.cands[0].port; // host candidates all share our one socket's port
    put16(b, port);
    int prev6 = -1;
    for (size_t i = 0; i < c.cands.size(); i++) {
        const Cand& k = c.cands[i];
        bool share = k.v6 && prev6 >= 0 && std::memcmp(c.cands[prev6].addr, k.addr, 8) == 0;
        b.push_back((uint8_t)(k.type | (k.v6 ? 4 : 0) | (k.port != port ? 8 : 0) | (share ? 16 : 0)));
        if (!k.v6) b.insert(b.end(), k.addr, k.addr + 4);
        else if (share) b.insert(b.end(), k.addr + 8, k.addr + 16);
        else b.insert(b.end(), k.addr, k.addr + 16);
        if (k.port != port) put16(b, k.port);
        if (k.v6) prev6 = (int)i;
    }
    b.push_back(crc8(b.data(), b.size()));
    return CODE_PREFIX + b32encode(b);
}

// nullptr if the code is fine, else the error text
const char* decodeCode(const std::string& text, Code& c) {
    std::string s;
    for (char ch : text) {
        unsigned char u = (unsigned char)ch;
        if (u >= 0x80 || std::isspace(u) || u == '-') continue; // chat apps add line breaks, odd spaces and dashes
        s += (char)std::toupper(u);
    }
    if (s.size() >= 3 && s[0] == 'I' && s[1] == 'A' && std::isdigit((unsigned char)s[2])) {
        if (s[2] != '1') return E_VERSION;
        s.erase(0, 3);
    } // without the prefix is fine too: double-clicking the code in a chat selects only the part after the dash
    std::vector<uint8_t> b;
    if (s.empty() || !b32decode(s, b) || b.size() < 2 + CRED_BYTES + 2 + 1) return E_BAD_CODE;
    if (crc8(b.data(), b.size() - 1) != b.back()) return E_BAD_CODE;
    if (b[0] != CODE_VERSION) return E_VERSION;
    const size_t end = b.size() - 1;
    size_t p = 1;
    uint8_t flags = b[p++];
    if (flags & 0x0E) return E_BAD_CODE;
    c.reply = (flags & 1) != 0;
    int count = flags >> 4;
    std::memcpy(c.cred, &b[p], CRED_BYTES);
    p += CRED_BYTES;
    if (c.reply) {
        if (p >= end) return E_BAD_CODE;
        c.hostTag = b[p++];
    }
    if (p + 2 > end) return E_BAD_CODE;
    uint16_t port = (uint16_t)(b[p] << 8 | b[p + 1]);
    p += 2;
    c.cands.clear();
    int prev6 = -1;
    for (int i = 0; i < count; i++) {
        if (p >= end) return E_BAD_CODE;
        uint8_t f = b[p++];
        if ((f & 0xE0) || (f & 3) > 1) return E_BAD_CODE;
        Cand k;
        k.type = f & 3;
        k.v6 = (f & 4) != 0;
        bool share = (f & 16) != 0;
        if (share && (!k.v6 || prev6 < 0)) return E_BAD_CODE;
        size_t n = !k.v6 ? 4 : share ? 8 : 16;
        if (p + n > end) return E_BAD_CODE;
        if (share) {
            std::memcpy(k.addr, c.cands[prev6].addr, 8);
            std::memcpy(k.addr + 8, &b[p], 8);
        } else {
            std::memcpy(k.addr, &b[p], n);
        }
        p += n;
        k.port = port;
        if (f & 8) {
            if (p + 2 > end) return E_BAD_CODE;
            k.port = (uint16_t)(b[p] << 8 | b[p + 1]);
            p += 2;
        }
        if (k.port == 0) return E_BAD_CODE;
        if (k.v6) prev6 = (int)c.cands.size();
        c.cands.push_back(k);
    }
    if (p != end || c.cands.empty()) return E_BAD_CODE;
    return nullptr;
}

// the SDP-like description libjuice reads, rebuilt from a decoded code
std::string buildSdp(const Code& c) {
    std::string ufrag, pwd;
    credStrings(c.cred, ufrag, pwd);
    std::string s = "a=ice-ufrag:" + ufrag + "\r\na=ice-pwd:" + pwd + "\r\n";
    for (size_t i = 0; i < c.cands.size(); i++) {
        const Cand& k = c.cands[i];
        // RFC 8445 priority: type preference, then the order in the code as local preference
        uint32_t prio = (k.type == 0 ? 126u : 100u) << 24 | (65535u - (uint32_t)i) << 8 | 255u;
        char line[160];
        snprintf(line, sizeof line, "a=candidate:%u 1 UDP %u %s %u typ %s\r\n", (unsigned)(i + 1), prio,
                 addrText(k).c_str(), (unsigned)k.port, k.type == 0 ? "host" : "srflx");
        s += line;
    }
    s += "a=end-of-candidates\r\n";
    return s;
}

} // namespace

// ---------------------------------------------------------------- the link
struct NetLink::Impl {
    // ---- shared with libjuice's thread, guarded by mu. Never call libjuice while holding it:
    //      libjuice calls back into us with its own locks held. ----
    std::mutex mu;
    juice_agent_t* cbAgent = nullptr; // callbacks of any other (old) agent are ignored
    juice_state_t jstate = JUICE_STATE_DISCONNECTED;
    bool gathered = false;
    std::deque<std::vector<uint8_t>> inbox;

    // ---- main thread only ----
    juice_agent_t* agent = nullptr;
    NetState st = NET_IDLE;
    bool hosting = false;
    std::string code, err;
    bool pubAddr = false;
    uint8_t cred[CRED_BYTES] = {};
    uint8_t hostTag = 0;          // host: the tag of our code; guest: the tag of the host code we answer
    std::string remoteSdp;        // guest: the host's description, kept for restarts
    uint16_t localPort = 0;       // guest: restarts bind this port again, so the reply code stays valid
    double now = 0;
    double phaseStart = -1;       // when the current phase began; -1: at the next poll
    double readyAt = 0, guestDeadline = 0, lastRestart = 0;
    std::minstd_rand rng;

    // reliable channel, sending side
    struct Out {
        std::vector<uint8_t> dgram; // the whole datagram, header included
        bool sent = false, acked = false, lost = false;
        int sends = 0;
        double lastSent = 0, rto = 0;
        uint64_t order = 0;         // transmission number of the last send
    };
    std::deque<Out> out;          // front: the oldest datagram not yet confirmed
    uint32_t sndBase = 0;         // sequence number of out.front()
    uint64_t txCount = 0;         // transmissions so far
    uint64_t ackedOrder = 0;      // the latest transmission the other side confirmed
    int burstLeft = MAX_BURST;
    uint64_t statSent = 0, statResent = 0;
    // receiving side
    uint32_t rcvNext = 0;         // every sequence number below this has arrived
    std::vector<std::vector<uint8_t>> slot;
    std::vector<uint8_t> slotFlags, slotFull;
    std::vector<uint8_t> partial; // the message being put together
    std::deque<std::vector<uint8_t>> ready;
    std::deque<std::vector<uint8_t>> held; // datagrams waiting for our side to count as connected
    bool ackOwed = false;
    // timing
    double srtt = 0, rttvar = 0;
    bool haveRtt = false;
    double lastPing = 0, lastHeard = 0;
    bool heard = false;

    Impl() : rng(std::random_device{}()), slot(WINDOW), slotFlags(WINDOW), slotFull(WINDOW) {}

    static void onState(juice_agent_t* a, juice_state_t s, void* p) {
        Impl* m = (Impl*)p;
        std::lock_guard<std::mutex> lk(m->mu);
        if (a == m->cbAgent) m->jstate = s;
    }
    static void onGathered(juice_agent_t* a, void* p) {
        Impl* m = (Impl*)p;
        std::lock_guard<std::mutex> lk(m->mu);
        if (a == m->cbAgent) m->gathered = true;
    }
    static void onRecv(juice_agent_t* a, const char* data, size_t size, void* p) {
        Impl* m = (Impl*)p;
        std::lock_guard<std::mutex> lk(m->mu);
        if (a != m->cbAgent || size == 0 || m->inbox.size() >= INBOX_MAX) return;
        m->inbox.emplace_back((const uint8_t*)data, (const uint8_t*)data + size);
    }

    bool startAgent(uint16_t port) {
        juice_config_t cfg;
        std::memset(&cfg, 0, sizeof cfg);
        cfg.concurrency_mode = JUICE_CONCURRENCY_MODE_POLL;
        if (!g_stunHost.empty()) {
            cfg.stun_server_host = g_stunHost.c_str();
            cfg.stun_server_port = (uint16_t)g_stunPort;
        }
        cfg.local_port_range_begin = cfg.local_port_range_end = port;
        cfg.cb_state_changed = onState;
        cfg.cb_gathering_done = onGathered;
        cfg.cb_recv = onRecv;
        cfg.user_ptr = this;
        juice_agent_t* a = juice_create(&cfg);
        if (!a) return false;
        {
            std::lock_guard<std::mutex> lk(mu);
            cbAgent = a;
            jstate = JUICE_STATE_DISCONNECTED;
            gathered = false;
            inbox.clear();
        }
        agent = a;
        std::string ufrag, pwd;
        credStrings(cred, ufrag, pwd);
        if (juice_set_local_ice_attributes(a, ufrag.c_str(), pwd.c_str()) != JUICE_ERR_SUCCESS) return false;
        // the guest takes the host's description before gathering, which makes it the controlled side
        if (!hosting && juice_set_remote_description(a, remoteSdp.c_str()) != JUICE_ERR_SUCCESS) return false;
        return juice_gather_candidates(a) == JUICE_ERR_SUCCESS;
    }

    void stopAgent() {
        juice_agent_t* a = agent;
        agent = nullptr;
        {
            std::lock_guard<std::mutex> lk(mu);
            cbAgent = nullptr;
            inbox.clear();
        }
        held.clear();
        if (a) juice_destroy(a);
    }

    void logStats(const char* why) {
        if (statSent) logLine("net: %s (%llu data datagrams sent, %llu of them resent, RTT %.1f ms)", why,
                              (unsigned long long)statSent, (unsigned long long)statResent, srtt * 1000);
    }

    void setFailed(NetState s, const char* why) {
        if (st == NET_CONNECTED) logStats(why);
        stopAgent();
        st = s;
        err = why;
    }

    void reset() {
        stopAgent();
        st = NET_IDLE;
        code.clear();
        err.clear();
        pubAddr = false;
        remoteSdp.clear();
        localPort = 0;
        phaseStart = -1;
        out.clear();
        sndBase = 0;
        txCount = ackedOrder = 0;
        statSent = statResent = 0;
        rcvNext = 0;
        std::fill(slotFull.begin(), slotFull.end(), 0);
        partial.clear();
        ready.clear();
        held.clear();
        ackOwed = false;
        srtt = rttvar = 0;
        haveRtt = heard = false;
    }

    void finishGathering() {
        char sdp[JUICE_MAX_SDP_STRING_LEN];
        if (juice_get_local_description(agent, sdp, sizeof sdp) < 0) sdp[0] = 0;
        Code c;
        c.reply = !hosting;
        std::memcpy(c.cred, cred, CRED_BYTES);
        c.hostTag = hostTag;
        std::vector<Cand> all = localCandidates(sdp);
        localPort = 0;
        for (const Cand& k : all) {
            if (k.type == 0 && !localPort) localPort = k.port; // our socket's port
            if (g_testSrflxOnly && k.type == 0) continue;
            c.cands.push_back(k);
        }
        c.cands = pickCandidates(c.cands);
        if (c.cands.empty()) {
            setFailed(NET_FAILED, E_NO_NETWORK);
            return;
        }
        pubAddr = g_stunAnswered;
        std::string list;
        for (const Cand& k : c.cands) {
            if (k.type == 1) pubAddr = true;
            list += (k.type ? " srflx " : " host ") + addrText(k) + ":" + std::to_string(k.port);
        }
        code = encodeCode(c);
        logLine("net: candidates%s", list.c_str());
        st = NET_READY;
        readyAt = lastRestart = now;
        guestDeadline = now + GUEST_WAIT + CONNECT_TIMEOUT;
    }

    // the guest's checks give up after ~40 s, often before the host has pasted the reply code; start
    // them again on the same port with the same credentials, so the reply code stays valid and the
    // guest keeps its side of the path through the NATs open
    void restartGuest() {
        logLine("net: no answer yet, restarting the connectivity checks on port %u", (unsigned)localPort);
        lastRestart = now;
        stopAgent();
        if (!startAgent(localPort)) setFailed(NET_FAILED, E_CONNECT);
    }

    void connected() {
        st = NET_CONNECTED;
        lastHeard = now;
        heard = true;
        lastPing = now - KEEPALIVE;
        char local[JUICE_MAX_ADDRESS_STRING_LEN] = "", remote[JUICE_MAX_ADDRESS_STRING_LEN] = "";
        juice_get_selected_addresses(agent, local, sizeof local, remote, sizeof remote);
        logLine("net: connected %s -> %s", local, remote);
    }

    void rawSend(const uint8_t* p, size_t n) {
        if (!agent) return;
        if (g_netLossPercent > 0 && (int)(rng() % 100) < g_netLossPercent) return; // test hook
        juice_send(agent, (const char*)p, n);
    }

    double rto() const {
        if (!haveRtt) return RTO_INIT;
        return std::min(RTO_MAX, std::max(RTO_MIN, srtt + std::max(0.01, 4 * rttvar)));
    }

    void rttSample(double r) { // RFC 6298 smoothing
        if (!haveRtt) {
            srtt = r;
            rttvar = r / 2;
            haveRtt = true;
        } else {
            rttvar = 0.75 * rttvar + 0.25 * std::fabs(srtt - r);
            srtt = 0.875 * srtt + 0.125 * r;
        }
    }

    // send what is due inside the window: new datagrams, lost ones, timed out ones
    void pump() {
        size_t n = std::min<size_t>(out.size(), WINDOW);
        for (size_t i = 0; i < n && burstLeft > 0; i++) {
            Out& o = out[i];
            if (o.acked) continue;
            if (!o.sent || o.lost) o.rto = rto();
            else if (now - o.lastSent >= o.rto) o.rto = std::min(o.rto * 2, RTO_MAX); // timeout: back off
            else continue;
            if (o.sent) statResent++;
            statSent++;
            rawSend(o.dgram.data(), o.dgram.size());
            o.sent = true;
            o.lost = false;
            o.sends++;
            o.lastSent = now;
            o.order = ++txCount;
            burstLeft--;
        }
    }

    void sendAck() {
        uint8_t b[5 + WINDOW / 8] = {P_ACK};
        put32(b + 1, rcvNext);
        size_t len = 5;
        for (uint32_t i = 0; i + 1 < WINDOW; i++) { // bit i: sequence number rcvNext + 1 + i
            if (!slotFull[(rcvNext + 1 + i) % WINDOW]) continue;
            b[5 + i / 8] |= (uint8_t)(1 << (i % 8));
            len = 5 + i / 8 + 1;
        }
        rawSend(b, len);
        ackOwed = false;
    }

    void onData(const uint8_t* p, size_t n) { // seq, flags, payload
        if (n < 5) return;
        uint32_t seq = get32(p);
        ackOwed = true; // duplicates too: our earlier ack may have been lost
        if (seq - rcvNext >= WINDOW) return; // already delivered, or beyond the window
        uint32_t k = seq % WINDOW;
        if (slotFull[k]) return;
        slot[k].assign(p + 5, p + n);
        slotFlags[k] = p[4];
        slotFull[k] = 1;
        while (slotFull[rcvNext % WINDOW]) {
            uint32_t j = rcvNext % WINDOW;
            partial.insert(partial.end(), slot[j].begin(), slot[j].end());
            if (slotFlags[j] & F_LAST) {
                ready.push_back(std::move(partial));
                partial.clear();
            }
            slotFull[j] = 0;
            rcvNext++;
        }
    }

    void onAck(const uint8_t* p, size_t n) { // cumulative ack, then a bitmask of what arrived after it
        if (n < 4) return;
        uint32_t cum = get32(p);
        int32_t ahead = (int32_t)(cum - sndBase);
        if (ahead > (int32_t)out.size()) return; // confirms what we never sent: ignore
        double sample = -1;
        auto mark = [&](size_t i) {
            Out& o = out[i];
            if (o.acked || !o.sent) return;
            o.acked = true;
            if (o.order > ackedOrder) {
                ackedOrder = o.order;
                sample = o.sends == 1 ? now - o.lastSent : -1; // only first sends time cleanly
            }
        };
        for (int32_t i = 0; i < ahead; i++) mark((size_t)i);
        for (size_t j = 4; j < n; j++) {
            for (int bit = 0; bit < 8; bit++) {
                if (!(p[j] >> bit & 1)) continue;
                uint32_t i = cum + 1 + (uint32_t)((j - 4) * 8 + bit) - sndBase;
                if (i < out.size()) mark(i);
            }
        }
        if (sample >= 0) rttSample(sample);
        while (!out.empty() && out.front().acked) {
            out.pop_front();
            sndBase++;
        }
        // a datagram sent before others that already got through is lost: resend it now rather than
        // after a timeout (the slack of a few datagrams allows for reordering on the way)
        size_t w = std::min<size_t>(out.size(), WINDOW);
        for (size_t i = 0; i < w; i++) {
            Out& o = out[i];
            if (o.sent && !o.acked && o.order + REORDER <= ackedOrder) o.lost = true;
        }
    }

    void onDatagram(const std::vector<uint8_t>& g) {
        lastHeard = now;
        heard = true;
        const uint8_t* p = g.data() + 1;
        size_t n = g.size() - 1;
        switch (g[0]) {
        case P_DATA: onData(p, n); break;
        case P_ACK: onAck(p, n); break;
        case P_PING:
            if (n >= 4) {
                uint8_t b[5] = {P_PONG};
                std::memcpy(b + 1, p, 4);
                rawSend(b, 5);
            }
            break;
        case P_PONG:
            if (n >= 4) {
                uint32_t ms = msNow() - get32(p);
                if (ms < 60000) rttSample(ms / 1000.0);
            }
            break;
        case P_BYE:
            if (st == NET_CONNECTED) logStats("the other side closed");
            stopAgent();
            st = NET_CLOSED;
            err = E_LEFT;
            break;
        default: break;
        }
    }

    uint32_t msNow() const { return (uint32_t)(int64_t)(now * 1000.0); }
};

NetLink::NetLink() : d(new Impl) {
    initJuiceLog();
}

NetLink::~NetLink() {
    close();
    delete d;
}

void NetLink::setStun(const std::string& host, int port) {
    g_stunHost = host;
    g_stunPort = port;
}

bool NetLink::host() {
    close();
    d->reset();
    d->hosting = true;
    randomCred(d->cred);
    d->hostTag = crc8(d->cred, CRED_BYTES);
    g_stunAnswered = false;
    if (!d->startAgent(0)) {
        d->setFailed(NET_FAILED, E_SOCKET);
        return false;
    }
    d->st = NET_GATHERING;
    return true;
}

bool NetLink::join(const std::string& hostCode) {
    Code c;
    if (const char* e = decodeCode(hostCode, c)) {
        d->err = e;
        return false;
    }
    if (c.reply) {
        d->err = E_IS_REPLY;
        return false;
    }
    if (d->hosting && d->st != NET_IDLE && std::memcmp(c.cred, d->cred, CRED_BYTES) == 0) {
        d->err = E_OWN;
        return false;
    }
    close();
    d->reset();
    d->hosting = false;
    d->remoteSdp = buildSdp(c);
    d->hostTag = crc8(c.cred, CRED_BYTES);
    do randomCred(d->cred);
    while (std::memcmp(d->cred, c.cred, CRED_BYTES) == 0);
    g_stunAnswered = false;
    if (!d->startAgent(0)) {
        d->setFailed(NET_FAILED, E_SOCKET);
        return false;
    }
    d->st = NET_GATHERING;
    return true;
}

bool NetLink::accept(const std::string& replyCode) {
    Impl& m = *d;
    if (!m.hosting || m.st != NET_READY) {
        m.err = E_NOT_WAITING;
        return false;
    }
    Code c;
    if (const char* e = decodeCode(replyCode, c)) {
        m.err = e;
        return false;
    }
    if (!c.reply) {
        m.err = std::memcmp(c.cred, m.cred, CRED_BYTES) == 0 ? E_OWN : E_IS_HOST;
        return false;
    }
    if (c.hostTag != m.hostTag) {
        m.err = E_OTHER_HOST;
        return false;
    }
    if (juice_set_remote_description(m.agent, buildSdp(c).c_str()) != JUICE_ERR_SUCCESS) {
        m.err = E_BAD_CODE;
        return false;
    }
    m.err.clear();
    m.st = NET_CONNECTING;
    m.phaseStart = -1;
    return true;
}

void NetLink::poll(double now) {
    Impl& m = *d;
    m.now = now;
    if (m.phaseStart < 0) m.phaseStart = now;
    std::deque<std::vector<uint8_t>> in;
    juice_state_t js;
    bool gathered;
    {
        std::lock_guard<std::mutex> lk(m.mu);
        in.swap(m.inbox);
        js = m.jstate;
        gathered = m.gathered;
    }
    bool up = js == JUICE_STATE_CONNECTED || js == JUICE_STATE_COMPLETED;
    // datagrams can come in before our side counts as connected: keep them for then
    bool keep = m.st == NET_CONNECTING || m.st == NET_CONNECTED || (m.st == NET_READY && !m.hosting);
    for (std::vector<uint8_t>& g : in)
        if (keep && !g.empty() && m.held.size() < INBOX_MAX) m.held.push_back(std::move(g));
    switch (m.st) {
    case NET_GATHERING:
        if (gathered || now - m.phaseStart >= GATHER_TIMEOUT) m.finishGathering();
        break;
    case NET_READY: // the host waits for accept(); the guest is already checking
        if (m.hosting) break;
        // The host's agent answers our checks before it has our reply code, so libjuice can say
        // "connected" while the host's game is not there yet. Its game only sends once it is
        // connected itself, so the first datagram from it is the real sign.
        if (up && !m.held.empty()) m.connected();
        else if (now >= m.guestDeadline) m.setFailed(NET_FAILED, E_CONNECT);
        else if (js == JUICE_STATE_FAILED && now - m.lastRestart >= RESTART_GAP) m.restartGuest();
        else if (g_testRestartAt > 0 && now - m.readyAt >= g_testRestartAt) {
            g_testRestartAt = 0;
            m.restartGuest();
        }
        break;
    case NET_CONNECTING:
        if (up) m.connected();
        else if (js == JUICE_STATE_FAILED || now - m.phaseStart >= CONNECT_TIMEOUT) m.setFailed(NET_FAILED, E_CONNECT);
        break;
    case NET_CONNECTED:
        if (js == JUICE_STATE_FAILED) m.setFailed(NET_CLOSED, E_LOST);
        break;
    default: break;
    }
    if (m.st != NET_CONNECTED) return;
    while (!m.held.empty()) {
        std::vector<uint8_t> g = std::move(m.held.front());
        m.held.pop_front();
        m.onDatagram(g);
        if (!m.agent) return; // a goodbye ended it
    }
    if (now - m.lastHeard > LINK_TIMEOUT) {
        m.setFailed(NET_CLOSED, E_LOST);
        return;
    }
    if (now - m.lastPing >= KEEPALIVE) { // keeps the NAT paths open and measures the round trip
        uint8_t b[5] = {P_PING};
        put32(b + 1, m.msNow());
        m.rawSend(b, 5);
        m.lastPing = now;
    }
    m.burstLeft = MAX_BURST;
    m.pump();
    if (m.ackOwed) m.sendAck();
}

NetState NetLink::state() const { return d->st; }
bool NetLink::isHost() const { return d->hosting; }
const std::string& NetLink::localCode() const { return d->code; }
bool NetLink::publicAddress() const { return d->pubAddr; }
const std::string& NetLink::error() const { return d->err; }

void NetLink::send(const std::vector<uint8_t>& msg) {
    Impl& m = *d;
    if (m.st != NET_CONNECTED) return;
    size_t off = 0;
    do {
        size_t len = std::min(MAX_PAYLOAD, msg.size() - off);
        Impl::Out o;
        o.dgram.resize(6 + len);
        o.dgram[0] = P_DATA;
        put32(&o.dgram[1], m.sndBase + (uint32_t)m.out.size());
        o.dgram[5] = off + len == msg.size() ? F_LAST : 0;
        if (len) std::memcpy(&o.dgram[6], msg.data() + off, len);
        m.out.push_back(std::move(o));
        off += len;
    } while (off < msg.size());
    m.pump(); // right away if this poll's burst allows, not a frame later
}

bool NetLink::receive(std::vector<uint8_t>& msg) {
    if (d->ready.empty()) return false;
    msg = std::move(d->ready.front());
    d->ready.pop_front();
    return true;
}

float NetLink::rtt() const { return d->haveRtt ? (float)(d->srtt * 1000.0) : 0.0f; }

double NetLink::silence(double now) const { return d->heard ? now - d->lastHeard : 0.0; }

void NetLink::close() {
    Impl& m = *d;
    if (m.st == NET_CONNECTED) {
        m.logStats("closing");
        uint8_t bye = P_BYE;
        for (int i = 0; i < BYE_COPIES; i++) m.rawSend(&bye, 1);
    }
    m.stopAgent();
    if (m.st != NET_IDLE && m.st != NET_FAILED && m.st != NET_CLOSED) {
        m.st = NET_CLOSED;
        m.err.clear();
    }
}

// ---------------------------------------------------------------- self-test (--nettest)
namespace {

std::string readText(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return "";
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

bool writeText(const std::string& path, const std::string& s) {
    std::string tmp = path + ".tmp"; // then rename: the other process never reads half a file
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(s.data(), 1, s.size(), f) == s.size();
    ok = fclose(f) == 0 && ok;
    std::remove(path.c_str());
    return ok && std::rename(tmp.c_str(), path.c_str()) == 0;
}

uint64_t mix64(uint64_t x) { // splitmix64
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

uint32_t fnv1a(const uint8_t* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

const uint32_t TEST_COUNT = 3000;

// payload size of message i from side s: log-uniform 1 B..60 KB (mostly small, like game traffic), every 600th 200 KB
size_t testSize(int side, uint32_t i) {
    if (i % 600 == 299) return 200000;
    double u = (double)(mix64((uint64_t)side << 32 | i) >> 11) / 9007199254740992.0;
    return std::max<size_t>(1, (size_t)std::exp(u * std::log(60000.0)));
}

// [index][payload][FNV-1a of index + payload], all regenerated by the receiver to compare
std::vector<uint8_t> testMessage(int side, uint32_t i) {
    size_t n = testSize(side, i);
    std::vector<uint8_t> m(4 + n + 4);
    put32(m.data(), i);
    uint64_t x = mix64(((uint64_t)side << 32 | i) ^ 0x5EEDull);
    for (size_t k = 0; k < n; k++) {
        if (k % 8 == 0) x = mix64(x);
        m[4 + k] = (uint8_t)(x >> (k % 8 * 8));
    }
    put32(m.data() + 4 + n, fnv1a(m.data(), 4 + n));
    return m;
}

// poll the links until cond() holds; false on timeout
template <class F>
bool waitFor(std::initializer_list<NetLink*> links, double seconds, double deadline, F cond) {
    double end = std::min(deadline, secondsNow() + seconds);
    for (;;) {
        double t = secondsNow();
        for (NetLink* l : links) l->poll(t);
        if (cond()) return true;
        if (t >= end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

struct TestOptions {
    double delay = 0;    // host: wait this long before accepting the reply code (the guest restarts its checks)
    bool vanish = false; // host: leave without a goodbye; the guest must time out with "Connection lost."
};

// one side of the two-process test: codes through files in dir, then ~3000 messages each way
bool testLink(bool hosting, const std::string& dir, const TestOptions& opt, std::string& why) {
    const double start = secondsNow(), deadline = start + 85;
    const std::string hostPath = dir + "/host.code", replyPath = dir + "/reply.code";
    NetLink link;
    auto settled = [&] { return link.state() != NET_GATHERING; };
    if (hosting) {
        std::remove(hostPath.c_str()); // left from an earlier run (use a fresh DIR: the guest may be quicker)
        std::remove(replyPath.c_str());
        if (!link.host()) { why = "host() failed: " + link.error(); return false; }
        if (!waitFor({&link}, 15, deadline, settled) || link.state() != NET_READY) {
            why = "no host code: " + link.error();
            return false;
        }
        logLine("host code (%d chars): %s", (int)link.localCode().size(), link.localCode().c_str());
        logLine("public address: %s", link.publicAddress() ? "yes" : "no");
        if (!writeText(hostPath, link.localCode())) { why = "cannot write " + hostPath; return false; }
        std::string reply;
        if (!waitFor({&link}, 40, deadline, [&] { reply = readText(replyPath); return !reply.empty(); })) {
            why = "no reply code from the guest";
            return false;
        }
        if (opt.delay > 0) {
            logLine("waiting %.0f s before accepting the reply code", opt.delay);
            waitFor({&link}, opt.delay, deadline, [] { return false; });
        }
        if (!link.accept(reply)) { why = "accept() refused the reply code: " + link.error(); return false; }
    } else {
        std::string code;
        if (!waitFor({&link}, 40, deadline, [&] { code = readText(hostPath); return !code.empty(); })) {
            why = "no host code from the host";
            return false;
        }
        if (!link.join(code)) { why = "join() refused the host code: " + link.error(); return false; }
        if (!waitFor({&link}, 15, deadline, settled) || link.state() != NET_READY) {
            why = "no reply code: " + link.error();
            return false;
        }
        logLine("reply code (%d chars): %s", (int)link.localCode().size(), link.localCode().c_str());
        logLine("public address: %s", link.publicAddress() ? "yes" : "no");
        if (!writeText(replyPath, link.localCode())) { why = "cannot write " + replyPath; return false; }
    }
    double t = secondsNow();
    // the guest can't tell when the host pastes its reply code, so it waits longer
    if (!waitFor({&link}, hosting ? 45 : 85, deadline, [&] { return link.state() != NET_READY && link.state() != NET_CONNECTING; }) ||
        link.state() != NET_CONNECTED) {
        why = "did not connect: " + (link.error().empty() ? std::string("timed out") : link.error());
        return false;
    }
    logLine("connected after %.2f s", secondsNow() - t);

    // exchange: both sides send TEST_COUNT messages in batches while receiving and checking the other's
    const int me = hosting ? 1 : 2, peer = hosting ? 2 : 1;
    const std::vector<uint8_t> DONE = {'D', 'O', 'N', 'E'}; // shorter than any test message
    uint32_t sent = 0, got = 0;
    bool doneSent = false, peerDone = false;
    double bytesOut = 0, bytesIn = 0, t0 = secondsNow(), tGot = 0;
    std::vector<uint8_t> m;
    for (;;) {
        double now = secondsNow();
        if (now > deadline) {
            why = "exchange timed out: sent " + std::to_string(sent) + ", received " + std::to_string(got);
            return false;
        }
        link.poll(now);
        if (link.state() != NET_CONNECTED) {
            why = "the link dropped during the exchange: " + link.error();
            return false;
        }
        for (int k = 0; k < 20 && sent < TEST_COUNT; k++, sent++) {
            std::vector<uint8_t> msg = testMessage(me, sent);
            bytesOut += (double)msg.size();
            link.send(msg);
        }
        bool any = false;
        while (link.receive(m)) {
            any = true;
            if (m == DONE) {
                if (got != TEST_COUNT) { why = "the other side finished early"; return false; }
                peerDone = true;
                continue;
            }
            if (got >= TEST_COUNT) { why = "more messages than were sent"; return false; }
            std::vector<uint8_t> want = testMessage(peer, got);
            if (m != want) {
                if (m.size() < 8) why = "a broken message (" + std::to_string(m.size()) + " bytes)";
                else if (get32(m.data()) != got)
                    why = "out of order: message " + std::to_string(get32(m.data())) + ", expected " + std::to_string(got);
                else if (get32(m.data() + m.size() - 4) != fnv1a(m.data(), m.size() - 4))
                    why = "checksum mismatch in message " + std::to_string(got);
                else why = "message " + std::to_string(got) + " differs (" + std::to_string(m.size()) + " bytes, expected " +
                           std::to_string(want.size()) + ")";
                return false;
            }
            bytesIn += (double)m.size();
            if (++got == TEST_COUNT) tGot = secondsNow();
        }
        if (!hosting && got == TEST_COUNT && !doneSent) { // everything from the host is here
            link.send(DONE);
            doneSent = true;
            break;
        }
        if (hosting && got == TEST_COUNT && peerDone) break; // and the guest has everything from us
        if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        else std::this_thread::yield();
    }
    double secs = std::max(1e-3, tGot - t0);
    logLine("sent %u messages (%.1f MB), received %u (%.1f MB) in %.2f s: %.2f MB/s in", sent, bytesOut / 1e6, got,
            bytesIn / 1e6, secs, bytesIn / 1e6 / secs);
    logLine("RTT %.2f ms", link.rtt());

    if (hosting) {
        if (opt.vanish) {
            g_netLossPercent = 100; // the goodbye gets lost
            logLine("leaving without a goodbye");
        }
        link.close();
        logLine("closed the link");
        return true;
    }
    // the guest: the host closes once it has our messages too; we must hear its goodbye
    const char* expect = opt.vanish ? E_LOST : E_LEFT;
    if (!waitFor({&link}, 25, start + 88, [&] { return link.state() != NET_CONNECTED; })) {
        why = "the host did not close the link";
        return false;
    }
    logLine("link ended: state %d, \"%s\", %.1f s after the last message from the host", (int)link.state(),
            link.error().c_str(), link.silence(secondsNow()));
    if (link.state() != NET_CLOSED || link.error() != expect) {
        why = "expected \"" + std::string(expect) + "\", got \"" + link.error() + "\"";
        return false;
    }
    return true;
}

// the packing on a made-up machine with everything this one may lack (IPv6, several adapters)
bool testPacking(std::string& why) {
    struct { const char* text; bool ok; } v6[] = {
        {"2001:db8::1", true}, {"::1", true}, {"::", true}, {"fe80::1:2", true}, {"1:2:3:4:5:6:7:8", true},
        {"2001:DB8:0:0:1::", true}, {"2001:::1", false}, {"1:2:3:4:5:6:7:8:9", false}, {":1", false},
        {"1::2::3", false}, {"1:", false}, {"12345::", false}, {"1.2.3.4", false}, {"", false}};
    for (auto& t : v6) {
        uint8_t a[16];
        if (parseV6(t.text, a) != t.ok) { why = std::string("IPv6 parser wrong on \"") + t.text + "\""; return false; }
    }
    const char* sdp = "a=ice-ufrag:abcd\r\na=ice-pwd:abcdefghijklmnopqrstuv\r\n"
                      "a=candidate:1 1 UDP 2122317823 2001:db8:1:2:a:b:c:d 50000 typ host\r\n"
                      "a=candidate:2 1 UDP 2122317567 192.168.1.20 50000 typ host\r\n"
                      "a=candidate:3 1 UDP 2122317311 2001:db8:1:2::77 50000 typ host\r\n"
                      "a=candidate:4 1 UDP 2122317055 10.8.0.6 50000 typ host\r\n"
                      "a=candidate:5 1 UDP 2122316799 25.1.2.3 50000 typ host\r\n"
                      "a=candidate:6 1 UDP 2122316543 172.20.0.1 50000 typ host\r\n"
                      "a=candidate:7 1 UDP 2122316287 172.21.0.1 50000 typ host\r\n"
                      "a=candidate:8 1 UDP 2122316031 fd00::5 50000 typ host\r\n"
                      "a=candidate:9 1 UDP 1686052607 203.0.113.7 61000 typ srflx raddr 0.0.0.0 rport 0\r\n"
                      "a=candidate:10 1 UDP 1686052351 2001:db8:1:2:a:b:c:d 50000 typ srflx raddr 0.0.0.0 rport 0\r\n"
                      "a=candidate:11 1 TCP 1015022079 192.168.1.20 9 typ host tcptype active\r\n"
                      "a=end-of-candidates\r\n";
    Code c, back;
    c.reply = true;
    c.hostTag = 0x5A;
    randomCred(c.cred);
    c.cands = pickCandidates(localCandidates(sdp));
    std::string list;
    for (const Cand& k : c.cands) list += (k.type ? " srflx " : " host ") + addrText(k) + ":" + std::to_string(k.port);
    // 4 IPv4 and 2 IPv6 hosts, 2 server reflexive, the TCP one left out
    if (c.cands.size() != 8) { why = "picked" + list; return false; }
    std::string code = encodeCode(c);
    logLine("a made-up code with 8 candidates, IPv6 too (%d chars): %s", (int)code.size(), code.c_str());
    if (const char* e = decodeCode(code, back)) { why = std::string("the made-up code: ") + e; return false; }
    std::string list2;
    for (const Cand& k : back.cands) list2 += (k.type ? " srflx " : " host ") + addrText(k) + ":" + std::to_string(k.port);
    if (!back.reply || back.hostTag != 0x5A || std::memcmp(back.cred, c.cred, CRED_BYTES) != 0 || list2 != list) {
        why = "the made-up code came back different:" + list2;
        return false;
    }
    // what we give libjuice reads back the same, and libjuice takes it
    std::string rebuilt = buildSdp(back), list3;
    for (const Cand& k : localCandidates(rebuilt.c_str()))
        list3 += (k.type ? " srflx " : " host ") + addrText(k) + ":" + std::to_string(k.port);
    if (list3 != list) { why = "the rebuilt description differs:" + list3; return false; }
    juice_config_t cfg;
    std::memset(&cfg, 0, sizeof cfg);
    juice_agent_t* a = juice_create(&cfg);
    int r = a ? juice_set_remote_description(a, rebuilt.c_str()) : -100;
    if (a) juice_destroy(a);
    if (r != JUICE_ERR_SUCCESS) { why = "libjuice refused the rebuilt description: " + std::to_string(r); return false; }
    logLine("made-up candidates:%s", list.c_str());
    return true;
}

// code handling in one process: typos, wrong kinds of code, lenient input, then a real connection
bool testCodes(std::string& why) {
    if (!testPacking(why)) return false;
    const double deadline = secondsNow() + 85;
    int checks = 0;
    NetLink h;
    if (!h.host() || !waitFor({&h}, 15, deadline, [&] { return h.state() != NET_GATHERING; }) ||
        h.state() != NET_READY) {
        why = "no host code: " + h.error();
        return false;
    }
    const std::string code = h.localCode();
    logLine("host code (%d chars): %s", (int)code.size(), code.c_str());
    const size_t body = std::strlen(CODE_PREFIX);

    // join(c) must fail with the given error
    auto joinRefuses = [&](const std::string& c, const char* error, const char* what) {
        checks++;
        NetLink g;
        if (g.join(c)) { why = std::string(what) + " was taken: " + c; return false; }
        if (g.error() != error) { why = std::string(what) + " gave \"" + g.error() + "\""; return false; }
        return true;
    };
    // h.accept(c) must fail with the given error and leave h waiting
    auto acceptRefuses = [&](NetLink& host, const std::string& c, const char* error, const char* what) {
        checks++;
        if (host.accept(c)) { why = std::string(what) + " was accepted: " + c; return false; }
        if (host.error() != error) { why = std::string(what) + " gave \"" + host.error() + "\""; return false; }
        if (host.state() != NET_READY) { why = std::string(what) + " changed the host's state"; return false; }
        return true;
    };
    // every character of the body changed to three other values
    auto mutations = [&](const std::string& c) {
        std::vector<std::string> v;
        for (size_t i = body; i < c.size(); i++) {
            for (int delta : {1, 7, 16}) {
                std::string x = c;
                x[i] = B32[(b32value(x[i]) + delta) % 32];
                v.push_back(x);
            }
        }
        return v;
    };
    for (const std::string& x : mutations(code))
        if (!joinRefuses(x, E_BAD_CODE, "a host code with one character changed")) return false;
    if (!joinRefuses(code.substr(0, code.size() - 1), E_BAD_CODE, "a host code without its last character") ||
        !joinRefuses(code + "Q", E_BAD_CODE, "a host code with an extra character") ||
        !joinRefuses("", E_BAD_CODE, "an empty code") || !joinRefuses("hello there", E_BAD_CODE, "a sentence") ||
        !joinRefuses("IA1-", E_BAD_CODE, "the prefix alone") ||
        !joinRefuses("IA2-" + code.substr(body), E_VERSION, "a code of another version"))
        return false;
    if (!acceptRefuses(h, code, E_OWN, "the host's own code")) return false;

    // what a chat app may do to a code: lower case, spaces, line breaks, dashes, a lost prefix
    std::string messy;
    for (size_t i = 0; i < code.size(); i++) {
        messy += (char)std::tolower((unsigned char)code[i]);
        if (i % 5 == 4) messy += i % 10 == 9 ? "\r\n" : " - ";
    }
    for (const std::string& x : {messy, code.substr(body), "  " + code + "\n"}) {
        checks++;
        NetLink g;
        if (!g.join(x)) { why = "a reformatted host code was refused: \"" + x + "\": " + g.error(); return false; }
        g.close();
    }

    // a real guest and its reply code
    NetLink g;
    if (!g.join(code) || !waitFor({&h, &g}, 15, deadline, [&] { return g.state() != NET_GATHERING; }) ||
        g.state() != NET_READY) {
        why = "no reply code: " + g.error();
        return false;
    }
    const std::string reply = g.localCode();
    logLine("reply code (%d chars): %s", (int)reply.size(), reply.c_str());
    if (!joinRefuses(reply, E_IS_REPLY, "a reply code given as a host code")) return false;
    for (const std::string& x : mutations(reply))
        if (!acceptRefuses(h, x, E_BAD_CODE, "a reply code with one character changed")) return false;
    {
        NetLink h2; // another host: the reply belongs to h's code, not to this one
        if (!h2.host() || !waitFor({&h, &g, &h2}, 15, deadline, [&] { return h2.state() != NET_GATHERING; })) {
            why = "no second host code";
            return false;
        }
        if (!acceptRefuses(h2, reply, E_OTHER_HOST, "a reply code for another host")) return false;
        if (!acceptRefuses(h2, code, E_IS_HOST, "another host's code")) return false;
    }

    // and the right one connects
    checks++;
    if (!h.accept(reply)) { why = "the right reply code was refused: " + h.error(); return false; }
    if (!waitFor({&h, &g}, 45, deadline, [&] { return h.state() == NET_CONNECTED && g.state() == NET_CONNECTED; })) {
        why = "the two links did not connect: " + h.error() + " / " + g.error();
        return false;
    }
    std::vector<uint8_t> a = testMessage(1, 299), b = testMessage(2, 0), m;
    h.send(a);
    g.send(b);
    bool gotA = false, gotB = false;
    waitFor({&h, &g}, 10, deadline, [&] {
        if (g.receive(m)) gotA = m == a;
        if (h.receive(m)) gotB = m == b;
        return gotA && gotB;
    });
    if (!gotA || !gotB) { why = "messages did not arrive intact"; return false; }
    h.close();
    if (!waitFor({&g}, 10, deadline, [&] { return g.state() != NET_CONNECTED; }) || g.error() != E_LEFT) {
        why = "the guest did not see the host leave: \"" + g.error() + "\"";
        return false;
    }
    logLine("%d checks passed", checks);
    return true;
}

} // namespace

// --nettest host DIR / join DIR, both at once with the same fresh DIR. Options:
//   --loss N        drop N % of outgoing datagrams (give it to both sides)
//   --delay S       host: wait S seconds before accepting the reply code
//   --restart-at S  guest: restart its checks S seconds after its code is ready (as when they fail)
//   --vanish        both: the host leaves without a goodbye, the guest must time out
//   --srflx-only    both: codes without our own addresses (connects only if the router does NAT hairpinning)
// --nettest codes DIR: typos and wrong kinds of codes must be refused with the right error
int runNetTest(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string mode = argv[2], dir = argv[3];
    int loss = 0;
    TestOptions opt;
    for (int i = 4; i < argc; i++) {
        if (std::strcmp(argv[i], "--loss") == 0 && i + 1 < argc) loss = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--delay") == 0 && i + 1 < argc) opt.delay = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--vanish") == 0) opt.vanish = true;
        else if (std::strcmp(argv[i], "--srflx-only") == 0) g_testSrflxOnly = true;
        else if (std::strcmp(argv[i], "--restart-at") == 0 && i + 1 < argc) g_testRestartAt = std::atof(argv[++i]);
    }
    std::string logPath = dir + "/nettest_" + mode + ".log";
    FILE* f = fopen(logPath.c_str(), "w");
    if (!f) return 2;
    {
        std::lock_guard<std::mutex> lk(g_logMu);
        g_logFile = f;
    }
    g_netLossPercent = std::min(100, std::max(0, loss));
    logLine("nettest %s, %d%% of outgoing datagrams dropped, STUN %s:%d%s%s", mode.c_str(), g_netLossPercent,
            g_stunHost.c_str(), g_stunPort, opt.vanish ? ", vanish" : "", g_testSrflxOnly ? ", srflx only" : "");
    std::string why;
    bool ok = false;
    if (mode == "host" || mode == "join") ok = testLink(mode == "host", dir, opt, why);
    else if (mode == "codes") ok = testCodes(why);
    else why = "unknown mode " + mode;
    {
        std::lock_guard<std::mutex> lk(g_logMu);
        if (ok) fprintf(f, "PASS\n");
        else fprintf(f, "FAIL: %s\n", why.c_str());
        g_logFile = nullptr;
    }
    fclose(f);
    return ok ? 0 : 1;
}
