// Controller input recording and replay, so a play-through can be repeated without playing it.
//
// --record FILE writes every change of the real controller (port 0) as the game read it:
//     <vsync> <pressed buttons, hex> <sticks, hex>
// stamped with the VBlank count (game time). Sticks are packed lx | ly << 8 | rx << 16 | ry << 24;
// while recording, stick values within kDeadZone of the centre are read as the centre (on port 1,
// the only one with a controller), so the file stays small and matches what the game saw. --input script
// presses are merged in after this hook and are not recorded.
// --replay FILE feeds those values to the game by VBlank count instead of the real controller. Port 1
// only: the runtime keeps port 2 idle (before 2026-12-10 it copied port 1, so older recordings were
// made with both ports pressed; a replay now presses port 1 alone).
// After the last line the real controller takes over again, so a replay can bring the game to a
// point and the player carries on from there. Lines starting with # are comments.
//
// Replays are only as repeatable as the game's timing: loads that take a different number of
// VBlanks shift everything after them.
//
// Delivery check: while a replay drives port 0, every pad read the game makes is compared with what
// the replay supplied. Ten mismatched reads in a row print a "[kessen2] REPLAY INPUT NOT REACHING THE
// GAME" warning (2026-11-29: a broken build fed the game zeroed pad data and nine replays went off
// course before anyone noticed). The pad code calls g_ps2xPadDelivered after each read.
#include "input_record.h"

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <vector>

namespace
{
    constexpr int kDeadZone = 0x18;

    struct Event
    {
        uint64_t vsync = 0;
        uint16_t pressed = 0;
        uint32_t sticks = PSPadBackend::kSticksCentred;
    };

    PS2Runtime *g_runtime = nullptr;
    std::FILE *g_record = nullptr; // only touched under g_recordMutex
    std::mutex g_recordMutex;
    std::atomic<bool> g_recording{false};
    bool g_haveLast = false;
    Event g_last;

    std::vector<Event> g_replay;
    std::atomic<size_t> g_replayPos{0};
    std::atomic<bool> g_replayEndAnnounced{false};

    // What the replay last supplied on port 0, for the delivery check (game thread only).
    bool g_suppliedValid = false;
    uint16_t g_suppliedPressed = 0;
    uint32_t g_suppliedSticks = 0;
    int g_mismatchRun = 0;
    uint64_t g_mismatchWarnings = 0;
    uint64_t g_checkedReads = 0;

    uint32_t deadZone(uint32_t sticks)
    {
        uint32_t out = 0;
        for (int i = 0; i < 4; ++i)
        {
            int v = static_cast<int>((sticks >> (8 * i)) & 0xFFu);
            if (v > 0x80 - kDeadZone && v < 0x80 + kDeadZone)
                v = 0x80;
            out |= uint32_t(v) << (8 * i);
        }
        return out;
    }

    kessen2::InputMapper g_mapper = nullptr;

    void hook(void *, int port, uint16_t &pressed, uint32_t &sticks)
    {
        if (g_mapper) // the player's bindings first: what is recorded is what the game gets
            g_mapper(port, pressed, sticks);
        const uint64_t vsync = g_runtime ? g_runtime->eeScheduler().currentVSyncTick() : 0;
        if (!g_replay.empty())
        {
            // The last event at or before this VBlank; events only move forward.
            size_t pos = g_replayPos.load(std::memory_order_relaxed);
            while (pos + 1 < g_replay.size() && g_replay[pos + 1].vsync <= vsync)
                ++pos;
            g_replayPos.store(pos, std::memory_order_relaxed);
            const bool started = vsync >= g_replay.front().vsync;
            const bool ended = pos + 1 >= g_replay.size() && vsync > g_replay.back().vsync;
            if (ended)
            {
                if (!g_replayEndAnnounced.exchange(true))
                    std::cout << "[kessen2] replay finished at vsync " << vsync
                              << ": the controller is the player's again" << std::endl;
            }
            else
            {
                pressed = started ? g_replay[pos].pressed : 0;
                sticks = started ? g_replay[pos].sticks : PSPadBackend::kSticksCentred;
                if (port == 0)
                {
                    g_suppliedValid = true;
                    g_suppliedPressed = pressed;
                    g_suppliedSticks = sticks;
                }
                return; // replayed input is not recorded again
            }
            if (port == 0)
                g_suppliedValid = false; // the replay has ended: the player's input is not checked
        }
        if (!g_recording.load(std::memory_order_acquire))
            return;
        sticks = deadZone(sticks);
        if (port != 0)
            return;
        std::lock_guard<std::mutex> lock(g_recordMutex);
        if (!g_record) // closed at exit while the game thread was still reading the pad
            return;
        if (g_haveLast && g_last.pressed == pressed && g_last.sticks == sticks)
            return;
        g_haveLast = true;
        g_last = {vsync, pressed, sticks};
        std::fprintf(g_record, "%llu %04x %08x\n", static_cast<unsigned long long>(vsync), pressed, sticks);
        std::fflush(g_record); // a crash must not lose the recording
    }

    // After each pad read: does the game hold what the replay supplied? Buttons always (active-low
    // bytes 2-3), sticks only in analog mode (byte 1 = 0x7N; bytes 4-7 = rx, ry, lx, ly).
    void checkDelivered(int port, const uint8_t *data, bool usedBackend)
    {
        if (port != 0 || g_replay.empty() || g_replayEndAnnounced.load(std::memory_order_relaxed))
            return;
        const bool expected = usedBackend && g_suppliedValid;
        bool ok = expected;
        if (ok)
        {
            const uint16_t buttons = static_cast<uint16_t>(data[2] | (data[3] << 8));
            ok = buttons == static_cast<uint16_t>(~g_suppliedPressed);
            if (ok && (data[1] >> 4) == 0x7)
            {
                const uint32_t got = uint32_t(data[6]) | uint32_t(data[7]) << 8 | uint32_t(data[4]) << 16 |
                                     uint32_t(data[5]) << 24;
                ok = got == g_suppliedSticks;
            }
        }
        ++g_checkedReads;
        g_suppliedValid = false; // the next read must come through the hook again
        if (ok)
        {
            g_mismatchRun = 0;
            return;
        }
        if (++g_mismatchRun != 10)
            return;
        ++g_mismatchWarnings;
        if (g_mismatchWarnings <= 5 || g_mismatchWarnings % 100 == 0)
        {
            const uint64_t vsync = g_runtime ? g_runtime->eeScheduler().currentVSyncTick() : 0;
            std::fprintf(stderr,
                         "[kessen2] REPLAY INPUT NOT REACHING THE GAME (warning %llu, vsync %llu): %s; game got "
                         "buttons=%02x%02x sticks lx=%02x ly=%02x rx=%02x ry=%02x mode=%02x, replay supplied "
                         "pressed=%04x sticks=%08x. Diagnostics from this run are not valid.\n",
                         static_cast<unsigned long long>(g_mismatchWarnings), static_cast<unsigned long long>(vsync),
                         !usedBackend ? "the pad backend was not used" : (!expected ? "the replay hook did not run" : "values differ"),
                         data[3], data[2], data[6], data[7], data[4], data[5], data[1], g_suppliedPressed,
                         g_suppliedSticks);
        }
    }
}

// Pad code callback (fork, Pad.cpp); declared here, not in a runtime header.
extern void (*g_ps2xPadDelivered)(int port, const uint8_t *data, bool usedBackend);

namespace kessen2
{
    bool openInputRecording(const std::string &path)
    {
        std::lock_guard<std::mutex> lock(g_recordMutex);
        g_record = std::fopen(path.c_str(), "w");
        if (!g_record)
            return false;
        std::fprintf(g_record, "# kessen2 input recording v1: <vsync> <pressed hex> <sticks hex>\n");
        g_recording.store(true, std::memory_order_release);
        return true;
    }

    bool loadInputReplay(const std::string &path)
    {
        std::ifstream in(path);
        if (!in)
            return false;
        std::string line;
        int lineNo = 0;
        while (std::getline(in, line))
        {
            ++lineNo;
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream ls(line);
            Event e;
            unsigned long long vsync = 0;
            unsigned long long pressed = 0, sticks = 0;
            std::string extra;
            if (!(ls >> vsync >> std::hex >> pressed >> sticks) || (ls >> extra) || pressed > 0xFFFFu ||
                sticks > 0xFFFFFFFFull ||
                (!g_replay.empty() && vsync < g_replay.back().vsync))
            {
                std::cerr << "[kessen2] --replay: bad line " << lineNo << ": " << line << std::endl;
                g_replay.clear();
                return false;
            }
            e.vsync = vsync;
            e.pressed = static_cast<uint16_t>(pressed);
            e.sticks = static_cast<uint32_t>(sticks);
            g_replay.push_back(e);
        }
        if (g_replay.empty())
            return false;
        std::cout << "[kessen2] replay: " << g_replay.size() << " events up to vsync " << g_replay.back().vsync << std::endl;
        return true;
    }

    void installInputRecorder(PS2Runtime &runtime)
    {
        if (!g_record && g_replay.empty() && !g_mapper)
            return;
        g_runtime = &runtime;
        runtime.padBackend().setInputHook(hook, nullptr);
        if (!g_replay.empty())
            g_ps2xPadDelivered = checkDelivered;
    }

    void setInputMapper(InputMapper mapper) { g_mapper = mapper; }

    void closeInputRecording()
    {
        g_recording.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(g_recordMutex);
        if (g_record)
        {
            std::fclose(g_record);
            g_record = nullptr;
        }
    }
}
