// Scripted controller input for unattended runs (--input).
#pragma once

#include <string>

class PS2Runtime;

namespace kessen2
{
    bool parseInputScript(const std::string &script); // "8:cross 10:start 12:cross*5"
    bool hasInputScript();
    void applyInputScript(PS2Runtime &runtime, double secondsSinceStart);
}
