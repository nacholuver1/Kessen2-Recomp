// Scripted controller input for unattended runs: --input "8:cross 10:start 12.5:cross*3 30:lup/2 ...".
// Each step is <seconds>:<input>[+<input>...][/<hold seconds>][*<repeat every second N times>],
// times in seconds of game time (VBlank count / 59.94). A step holds its inputs for 0.25 s unless
// /<hold> says otherwise. Inputs are pad buttons (cross, start, up, ...) and full stick
// deflections: lup, ldown, lleft, lright (left stick) and rup, rdown, rleft, rright (right stick).
// Diagnostics only.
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
        double hold = 0.25;
        uint16_t mask = 0;
        uint32_t sticks = PSPadBackend::kSticksCentred; // lx | ly << 8 | rx << 16 | ry << 24
    };
    std::vector<Step> g_steps;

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

    // A stick name sets one axis byte: returns false if the name is not a stick.
    bool applyStick(const std::string &name, uint32_t &sticks)
    {
        static const struct { const char *name; int axis; uint8_t value; } kSticks[] = {
            {"lleft", 0, 0x00}, {"lright", 0, 0xFF}, {"lup", 1, 0x00}, {"ldown", 1, 0xFF},
            {"rleft", 2, 0x00}, {"rright", 2, 0xFF}, {"rup", 3, 0x00}, {"rdown", 3, 0xFF}};
        for (const auto &s : kSticks)
        {
            if (name == s.name)
            {
                sticks = (sticks & ~(0xFFu << (8 * s.axis))) | (uint32_t(s.value) << (8 * s.axis));
                return true;
            }
        }
        return false;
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
            double hold = 0.25;
            const size_t slash = rest.find('/');
            if (slash != std::string::npos)
            {
                hold = std::strtod(rest.c_str() + slash + 1, &end);
                if (end == rest.c_str() + slash + 1 || hold <= 0.0 || hold > 600.0)
                    return false;
                rest = rest.substr(0, slash);
            }
            Step step;
            step.at = at;
            step.hold = hold;
            size_t pos = 0;
            while (pos <= rest.size())
            {
                const size_t plus = rest.find('+', pos);
                std::string name = rest.substr(pos, plus == std::string::npos ? std::string::npos : plus - pos);
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (!applyStick(name, step.sticks))
                {
                    const uint16_t m = buttonMask(name);
                    if (m == 0)
                        return false;
                    step.mask |= m;
                }
                if (plus == std::string::npos)
                    break;
                pos = plus + 1;
            }
            for (int i = 0; i < repeat; ++i)
            {
                Step s = step;
                s.at = at + i;
                g_steps.push_back(s);
            }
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
        uint32_t sticks = PSPadBackend::kSticksCentred;
        for (const Step &s : g_steps)
        {
            if (seconds >= s.at && seconds < s.at + s.hold)
            {
                mask |= s.mask;
                for (int axis = 0; axis < 4; ++axis)
                {
                    const uint32_t v = (s.sticks >> (8 * axis)) & 0xFFu;
                    if (v != 0x80u)
                        sticks = (sticks & ~(0xFFu << (8 * axis))) | (v << (8 * axis));
                }
            }
        }
        static uint16_t lastMask = 0;
        static uint32_t lastSticks = PSPadBackend::kSticksCentred;
        if (mask != lastMask || sticks != lastSticks)
        {
            if (mask != 0 || sticks != PSPadBackend::kSticksCentred)
                std::cout << "[kessen2] input t=" << seconds << " buttons=0x" << std::hex << mask
                          << " sticks=0x" << sticks << std::dec << std::endl;
            lastMask = mask;
            lastSticks = sticks;
            runtime.padBackend().setScriptedButtons(mask);
            runtime.padBackend().setScriptedSticks(sticks);
        }
    }
}
