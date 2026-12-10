// A player's orders as small messages. Everything a player does to the game goes through Game::exec: in single
// player straight away, in a versus game on both computers at the same simulation tick (lockstep.cpp), so the two
// copies of the game stay the same.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "game.h"

enum CmdType : uint8_t {
    CMD_NONE,
    CMD_PLACE,       // a = building type, x, y, dir
    CMD_ROTATE,      // the belt or inserter (a = type) on tile x, y turns to dir
    CMD_DEMOLISH,    // the building on tile x, y (50% refund)
    CMD_CLEARBELT,   // the belt on tile x, y; a = 1: its whole line
    CMD_CLEARALL,    // every belt
    CMD_RECIPE,      // machine on x, y makes recipe a
    CMD_BUILDDESIGN, // assembly hall on x, y builds design a (-1 none)
    CMD_LIMIT,       // machine on x, y: HQ stock limit a
    CMD_FILTER,      // platform on x, y takes item a
    CMD_TRAINADD,    // the train order: a = item, b = wagons to add (or take off, < 0)
    CMD_TRAINREPEAT, // standing order on (a = 1) or off
    CMD_TRAINGO,     // order the train now
    CMD_RECRUIT,     // squad design a
    CMD_TRUCK,       // buy a truck
    CMD_HIRE,        // a = 0: hire 5, 1: hire as many as the machines need, 2: dismiss 5
    CMD_SELL,        // item a: b of them (-1 all)
    CMD_RESEARCH,    // start research a
    CMD_RALLY,       // rally point fx, fy
    CMD_MOVE,        // units ids to fx, fy; fz = facing; a: bit 1 faced (right-drag), bit 2 plain (Ctrl: no cover), bit 4 run (double right-click)
    CMD_DIG,         // units ids dig foxholes
    CMD_COVER,       // units ids take cover
    CMD_SPLIT,       // squad ids[0] splits
    CMD_MERGE,       // squads ids merge
    CMD_DESIGN,      // design a (== count: a new one) becomes blob (writeDesign)
    CMD_DESIGNDEL,   // delete design a
    CMD_SQUAD,       // squad design a (== count: a new one) becomes blob (writeSquad)
    CMD_SQUADDEL,    // delete squad design a
    CMD_PAUSE,       // a = 1 pause, 0 go on (versus: either player)
    CMD_SURRENDER,   // the side gives up (or left the game)
    CMD_EARLYWAVE,   // single player: "we are ready - attack now"
    CMD_STANCE,      // units ids: stance a (Stance)
    CMD_FIREMODE,    // units ids: fire mode a (FireMode)
    CMD_AMMO,        // units ids: guns load a (AmmoSel)
    CMD_STOP,        // units ids halt where they are
    CMD_DIRECT,      // unit ids[0]: a = 1 the player takes direct control, 0 lets go
    CMD_DRIVE,       // unit ids[0] under direct control: fx, fy = move (see Unit::dcMx), x, y = aim point (1/100 tile),
                     // a = triggers held (bit 1 main, bit 2 MG), b = 1 sprint
    CMD_COUNT
};

struct Cmd {
    uint8_t type = CMD_NONE;
    uint8_t side = 0;
    int32_t a = 0, b = 0, x = 0, y = 0, dir = 0;
    float fx = 0, fy = 0, fz = 0;
    std::vector<int32_t> ids;
    std::vector<uint8_t> blob;
};

inline Cmd makeCmd(int type, int a = 0, int b = 0) {
    Cmd c;
    c.type = (uint8_t)type;
    c.a = a;
    c.b = b;
    return c;
}
// an order about the building on tile (x, y)
inline Cmd tileCmd(int type, int x, int y, int a = 0, int dir = 0) {
    Cmd c = makeCmd(type, a);
    c.x = x; c.y = y; c.dir = dir;
    return c;
}

// ---- bytes (little-endian, the same on every machine the game builds for)
struct ByteWriter {
    std::vector<uint8_t> b;
    void raw(const void* p, size_t n) { const uint8_t* c = (const uint8_t*)p; b.insert(b.end(), c, c + n); }
    void u8(uint8_t v) { b.push_back(v); }
    void i32(int32_t v) { raw(&v, 4); }
    void u32(uint32_t v) { raw(&v, 4); }
    void f32(float v) { raw(&v, 4); }
    void str(const std::string& s) { i32((int32_t)s.size()); raw(s.data(), s.size()); }
    void bytes(const std::vector<uint8_t>& v) { i32((int32_t)v.size()); raw(v.data(), v.size()); }
};
struct ByteReader {
    const uint8_t* p = nullptr;
    size_t n = 0, pos = 0;
    bool bad = false;
    ByteReader(const uint8_t* data, size_t size) : p(data), n(size) {}
    explicit ByteReader(const std::vector<uint8_t>& v) : p(v.data()), n(v.size()) {}
    bool raw(void* out, size_t k) {
        if (bad || pos + k > n) { bad = true; std::memset(out, 0, k); return false; }
        std::memcpy(out, p + pos, k);
        pos += k;
        return true;
    }
    uint8_t u8() { uint8_t v; raw(&v, 1); return v; }
    int32_t i32() { int32_t v; raw(&v, 4); return v; }
    uint32_t u32() { uint32_t v; raw(&v, 4); return v; }
    float f32() { float v; raw(&v, 4); return v; }
    int32_t count(int32_t max) { int32_t v = i32(); if (v < 0 || v > max) { bad = true; return 0; } return v; }
    std::string str() { int32_t k = count(1 << 20); std::string s(k, '\0'); if (k) raw(&s[0], k); return s; }
    std::vector<uint8_t> bytes() { int32_t k = count(1 << 24); std::vector<uint8_t> v(k); if (k) raw(v.data(), k); return v; }
    bool done() const { return !bad && pos == n; }
};

void writeCmd(ByteWriter& w, const Cmd& c);
bool readCmd(ByteReader& r, Cmd& c);
void writeDesign(ByteWriter& w, const Design& d);
bool readDesign(ByteReader& r, Design& d);
void writeSquad(ByteWriter& w, const SquadDesign& s);
bool readSquad(ByteReader& r, SquadDesign& s);
std::vector<uint8_t> designBytes(const Design& d);
std::vector<uint8_t> squadBytes(const SquadDesign& s);

// what the simulation is (for spotting the two copies drifting apart); fills `parts` with a hash per area if given
uint32_t stateHash(const Game& g, std::vector<std::pair<std::string, uint32_t>>* parts = nullptr);
