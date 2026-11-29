// PS2X_PERF_LOG=1: one line every 5 s saying where the EE thread's time went.
#pragma once

class PS2Runtime;

namespace kessen2
{
    // Starts the reporting thread when PS2X_PERF_LOG is set; otherwise does nothing.
    void startPerfSplit(PS2Runtime &runtime);
    void stopPerfSplit();
}
