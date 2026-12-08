// src/net.h - a direct link between two games: UDP hole punching (ICE, libjuice), no server of our own.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

enum NetState { NET_IDLE, NET_GATHERING, NET_READY, NET_CONNECTING, NET_CONNECTED, NET_FAILED, NET_CLOSED };
// NET_READY: localCode() is ready to give to the other player (host: waiting for the reply code;
//            guest: also already trying to connect, the state moves on to NET_CONNECTED when it works)

class NetLink {
public:
    NetLink();
    ~NetLink();                                   // closes
    static void setStun(const std::string& host, int port); // default stun.l.google.com:19302, before host()/join()
    bool host();                                  // start as host
    bool join(const std::string& hostCode);       // start as guest from the host's code (false + error() if the code is bad)
    bool accept(const std::string& replyCode);    // host: the guest's reply code (false + error() if bad)
    void poll(double now);                        // call every frame (now = seconds, monotonic): resends, keepalives, timeouts
    NetState state() const;
    bool isHost() const;
    const std::string& localCode() const;         // empty until NET_READY
    bool publicAddress() const;                   // the STUN server answered (false: only LAN / VPN play can work)
    const std::string& error() const;             // why it failed or closed: a short English sentence
    void send(const std::vector<uint8_t>& msg);   // reliable, ordered, any size (fragmented); ignored unless connected
    bool receive(std::vector<uint8_t>& msg);      // next complete message in order; false if none
    float rtt() const;                            // smoothed round trip in ms (0 before the first measurement)
    double silence(double now) const;             // seconds since anything arrived from the other game
    void close();                                 // tells the other game (best effort) and stops

private:
    struct Impl;
    Impl* d;                                      // libjuice and the transport stay out of this header
    NetLink(const NetLink&) = delete;
    NetLink& operator=(const NetLink&) = delete;
};

// test hook: drop this share (0-100) of outgoing datagrams at random, to exercise retransmission
extern int g_netLossPercent;

// iron_arsenal --nettest host|join|codes DIR [--loss N]: a windowless self-test, results in DIR/nettest_*.log
// (start host and join at once with the same fresh DIR; more options in runNetTest in net.cpp)
int runNetTest(int argc, char** argv);
