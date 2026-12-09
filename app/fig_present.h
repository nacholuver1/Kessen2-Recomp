// EXPERIMENTAL live in-between pictures (K2_FIG_PRESENT=1, off by default; docs/interpolation-progress.md "Live
// prototype"). App-side header (not a runtime ABI header). With the switch off nothing here is called except on().
//
// The VU1 worker publishes the patched (t = 0.5) replay's packets for frame N once frame N+1's data exists. The game
// thread (GS vsync hook) leaves real frames alone: one vsync after frame N is flipped on screen it draws the in-between
// into N's buffer (N's set-up and clear first) and presents that. No display delay: N+1 is already sent by then.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace kessen2::figpresent
{
    bool on();
    uint64_t shownCount(); // in-betweens presented so far (any thread; for the FPS counter)

    struct Mid
    {
        uint64_t frame = 0; // flip count at which frame N's send was queued
        struct Packet
        {
            uint8_t path;
            uint32_t offset, size;
        };
        std::vector<uint8_t> bytes;
        std::vector<Packet> packets;
    };

    // VU1 worker or second engine, diagnostics: why the frame stamped `frame` got no in-between: c camera cut, w nothing to blend,
    // h helper late, x replay stopped by live work.
    void note(uint64_t frame, char why);

    // Diagnostics, any thread: steady-clock ns of frame's middle vsync (its in-between's deadline), 0 if it has not run
    // or is more than 64 frames old.
    uint64_t middleVsyncNs(uint64_t frame);

    // VU1 worker or second engine: newest wins.
    void publish(std::unique_ptr<Mid> mid);

    // Hooks supplied by the GS side (game thread).
    struct Host
    {
        void (*transfer)(int path, const uint8_t *data, uint32_t bytes);
        bool (*present)(int field); // with the current registers; false = the GS thread was busy: dropped
        bool (*workerIdle)();                                // no live VU1 work queued or running
        bool (*realPending)();                               // packets not yet presented (the real present was dropped)
        bool (*realShown)(); // the previous vsync presented the real frame (asked instead, when the packets are a tail)
    };

    // Game thread: a VIF1 send was queued for the VU1 worker; stamp = flips seen then (the frame it draws).
    void sendQueued(uint64_t stamp);

    // Every GIF packet the live game sends (game thread or VU1 worker), and every vsync (game thread). onVsync returns true when it took care of
    // this vsync (the caller must not present by itself).
    void onPacket(int path, const uint8_t *data, uint32_t bytes);
    bool onVsync(const Host &host, const uint8_t *privRegs, int field);
}
