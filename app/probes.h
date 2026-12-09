// Call probes for diagnostics (--probe).
#pragma once

#include <string>

class PS2Runtime;

namespace kessen2
{
    bool requestProbes(const std::string &commaSeparatedHexAddresses); // false = bad list
    void installProbes(PS2Runtime &runtime);                           // after loadELF and overrides
    void printProbeTotals();
    int probeSnapshot(uint64_t *calls, uint32_t *addresses); // per-probe call counts so far; returns the probe count (<= 16)
}
