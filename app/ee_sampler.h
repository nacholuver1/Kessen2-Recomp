// PS2X_EE_SAMPLE=<report path>: statistical profiler of the game's host thread (see ee_sampler.cpp).
#pragma once

class PS2Runtime;

namespace kessen2
{
    // Starts the sampling thread when PS2X_EE_SAMPLE is set; otherwise does nothing.
    void startEeSampler(PS2Runtime &runtime);
    // Stops it; the report is written when the sampling time ends (or here, if it is still running).
    void stopEeSampler();
}
