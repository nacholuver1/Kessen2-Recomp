// Scripted controller input for unattended runs: --input "8:cross 10:start 12.5:cross*3 ...".
// Each step is <seconds>:<button>[+<button>...][*<repeat every second N times>], times in seconds
// of game time (VBlank count / 59.94). A step holds its buttons for 0.25 s. Diagnostics only.
#include "input_script.h"

#include "ps2_runtime.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <vector>

namespace
{
    struct Step
    {
        double at = 0.0;
        uint16_t mask = 0;
    };
    std::vector<Step> g_steps;
    constexpr double kHoldSeconds = 0.25;

    uint16_t buttonMask(const std::string &name)
    {
        static const struct { const char *name; uint16_t mask; } kButtons[] = {
            {"select", 0x0001}, {"l3", 0x0002}, {"r3", 0x0004}, {"start", 0x0008},
            {"up", 0x0010}, {"right", 0x0020}, {"down", 0x0040}, {"left", 0x0080},
            {"l2", 0x0100}, {"r2", 0x0200}, {"l1", 0x0400}, {"r1", 0x0800},
            {"triangle", 0x1000}, {"circle", 0x2000}, {"cross", 0x4000}, {"square", 0x8000}};
        for (const auto &b : kButtons)
        {
            if (name == b.name)
                return b.mask;
        }
        return 0;
    }
}

namespace kessen2
{
    bool parseInputScript(const std::string &script)
    {
        std::istringstream in(script);
        std::string token;
        while (in >> token)
        {
            const size_t colon = token.find(':');
            if (colon == std::string::npos)
                return false;
            char *end = nullptr;
            const double at = std::strtod(token.c_str(), &end);
            if (end != token.c_str() + colon || at < 0.0)
                return false;
            std::string rest = token.substr(colon + 1);
            int repeat = 1;
            const size_t star = rest.find('*');
            if (star != std::string::npos)
            {
                repeat = std::atoi(rest.c_str() + star + 1);
                rest = rest.substr(0, star);
                if (repeat < 1 || repeat > 1000)
                    return false;
            }
            uint16_t mask = 0;
            size_t pos = 0;
            while (pos <= rest.size())
            {
                const size_t plus = rest.find('+', pos);
                std::string name = rest.substr(pos, plus == std::string::npos ? std::string::npos : plus - pos);
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const uint16_t m = buttonMask(name);
                if (m == 0)
                    return false;
                mask |= m;
                if (plus == std::string::npos)
                    break;
                pos = plus + 1;
            }
            for (int i = 0; i < repeat; ++i)
                g_steps.push_back({at + i, mask});
        }
        return !g_steps.empty();
    }

    bool hasInputScript()
    {
        return !g_steps.empty();
    }

    // Called from the per-frame callback with the seconds since the run started.
    void applyInputScript(PS2Runtime &runtime, double seconds)
    {
        uint16_t mask = 0;
        for (const Step &s : g_steps)
        {
            if (seconds >= s.at && seconds < s.at + kHoldSeconds)
                mask |= s.mask;
        }
        static uint16_t last = 0;
        if (mask != last)
        {
            if (mask != 0)
                std::cout << "[kessen2] input t=" << seconds << " buttons=0x" << std::hex << mask << std::dec << std::endl;
            last = mask;
            runtime.padBackend().setScriptedButtons(mask);
        }
    }
}
