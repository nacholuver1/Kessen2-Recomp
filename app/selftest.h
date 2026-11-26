// --selftest: check recompiled game library functions on the host before the game starts.
#pragma once

class PS2Runtime;

namespace kessen2
{
    int runSelfTest(PS2Runtime &runtime); // 0 when every check passes
}
