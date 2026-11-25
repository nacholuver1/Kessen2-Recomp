// Call probes for diagnostics (--probe).
#pragma once

#include <string>

class PS2Runtime;

namespace kessen2
{
    bool requestProbes(const std::string &commaSeparatedHexAddresses); // false = bad list
    void installProbes(PS2Runtime &runtime);                           // after loadELF and overrides
    void printProbeTotals();
}
