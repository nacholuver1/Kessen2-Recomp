// The SPU2 (sound processor): the toolkit's own (default) or PCSX2's (the kzspu2 library).
#pragma once

#include <string>

namespace kessen2
{
    enum class Spu2Engine
    {
        Toolkit, // PS2Recomp's IopSpu2 (default)
        Pcsx2,   // PCSX2's SPU2 through kzspu2
    };

    bool parseSpu2Engine(const std::string &name, Spu2Engine &out); // "toolkit", "pcsx2"

    // Before the PS2Runtime is created (the IOP emulator must find the hook when it starts).
    // Returns false (with a message on stderr) when kzspu2 cannot start; the toolkit's SPU2 stays.
    bool installSpu2(Spu2Engine engine);

    void shutdownSpu2();

    // One line for the exit statistics.
    std::string spu2Stats();
}
