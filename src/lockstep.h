// Lockstep: two computers run the same simulation tick by tick. A player's orders go out tagged with the tick
// they run at (a few ticks ahead, the input delay); a tick runs once both players' orders for it are in, so both
// copies execute the same orders at the same moment and stay identical. Every second both send a hash of the
// game, which shows at once if they ever drift apart.
// This part knows nothing of the network: it reads and writes messages (versus.cpp sends them, the self-test
// passes them between two games in one process).
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "cmd.h"

constexpr float LS_TICK = 1.0f / 30;   // simulation step of a versus game
constexpr uint32_t LS_PROTOCOL = 1;    // messages and simulation rules: both games must have the same
constexpr int LS_HASH_EVERY = 30;      // ticks between state hashes

enum MsgType : uint8_t {
    MSG_HELLO = 1, // u32 protocol, str version, str platform
    MSG_START,     // host -> guest: u32 seed, u8 faction of side 0, u8 input delay
    MSG_TICK,      // i32 tick, i32 n, n orders: the sender's orders for that tick (sent for every tick, empty or not)
    MSG_HASH,      // i32 tick, u32 state hash after that tick
    MSG_BYE,       // left for the main menu
};

// input delay in ticks for a round trip of rtt ms: the orders must arrive before their tick comes round,
// with room for the internet's ups and downs (and a lost packet sent again)
inline int lockstepDelay(float rttMs) {
    float ms = rttMs * 0.5f + 100.0f;
    int d = (int)std::ceil(ms / (1000.0f * LS_TICK));
    return std::clamp(d, 4, 15);
}

struct Lockstep {
    int me = 0;           // the side whose orders local() takes
    int delay = 4;        // ticks between an order and the tick it runs at
    int done = 0;         // ticks executed
    int got = 0;          // the other side's orders are in up to this tick
    std::map<int, std::vector<Cmd>> mine, theirs;
    std::vector<Cmd> queue;          // this player's orders waiting for the next tick to be committed
    std::map<int, uint32_t> myHash, theirHash;
    std::map<int, std::vector<std::pair<std::string, uint32_t>>> myParts; // per area, until compared
    std::vector<std::pair<std::string, uint32_t>> desyncParts; // this game's areas at the tick that differed
    int desyncTick = -1;             // the first tick whose hashes differed
    int hashesMatched = 0;
    bool bad = false;                // a message that made no sense
    std::vector<std::vector<uint8_t>> out; // messages to send, in order

    void start(int side, int inputDelay) {
        *this = Lockstep();
        me = side;
        delay = inputDelay;
        for (int t = 1; t <= delay; t++) commit(t, {}); // nobody can order anything for the first ticks
    }
    void local(Cmd c) {
        c.side = (uint8_t)me;
        queue.push_back(std::move(c));
    }
    int nextOrderTick() const { return done + 1 + delay; } // when an order given now runs
    bool canStep() const { return got > done && desyncTick < 0 && !bad; }
    bool behind() const { return got - done > delay + 1; } // the other game is ahead: catch up
    // run one tick: this player's orders for tick done+1+delay go out, then tick done+1 runs
    void step(Game& g) {
        int t = done + 1;
        std::vector<Cmd> q;
        q.swap(queue);
        commit(t + delay, std::move(q));
        std::vector<Cmd>& m = mine[t];
        std::vector<Cmd>& th = theirs[t];
        auto run = [&](std::vector<Cmd>& v, int side) {
            for (Cmd& c : v) {
                c.side = (uint8_t)side; // (never what the wire says)
                g.exec(c);
            }
        };
        if (me == 0) { run(m, 0); run(th, 1); }
        else { run(th, 0); run(m, 1); }
        mine.erase(t);
        theirs.erase(t);
        g.update(LS_TICK);
        done = t;
        if (t % LS_HASH_EVERY == 0) {
            uint32_t h = stateHash(g, &myParts[t]);
            myHash[t] = h;
            ByteWriter w;
            w.u8(MSG_HASH);
            w.i32(t);
            w.u32(h);
            out.push_back(std::move(w.b));
            compare();
        }
    }
    // a message from the other game: false if it is not a tick or hash message
    bool receive(const std::vector<uint8_t>& msg) {
        if (msg.empty()) return false;
        ByteReader r(msg);
        uint8_t type = r.u8();
        if (type == MSG_TICK) {
            int t = r.i32();
            int n = r.count(4096);
            std::vector<Cmd> v(n);
            for (int i = 0; i < n && !r.bad; i++) readCmd(r, v[i]);
            if (!r.done() || t != got + 1) { bad = true; return true; }
            theirs[t] = std::move(v);
            got = t;
            return true;
        }
        if (type == MSG_HASH) {
            int t = r.i32();
            uint32_t h = r.u32();
            if (!r.done()) { bad = true; return true; }
            theirHash[t] = h;
            compare();
            return true;
        }
        return false;
    }

private:
    void commit(int t, std::vector<Cmd> v) {
        ByteWriter w;
        w.u8(MSG_TICK);
        w.i32(t);
        w.i32((int32_t)v.size());
        for (const Cmd& c : v) writeCmd(w, c);
        out.push_back(std::move(w.b));
        mine[t] = std::move(v);
    }
    void compare() {
        for (auto it = theirHash.begin(); it != theirHash.end();) {
            auto m = myHash.find(it->first);
            if (m == myHash.end()) { ++it; continue; }
            if (m->second == it->second) hashesMatched++;
            if (m->second != it->second && desyncTick < 0) {
                desyncTick = it->first;
                desyncParts = myParts[it->first];
            }
            myParts.erase(it->first);
            myHash.erase(m);
            it = theirHash.erase(it);
        }
    }
};
