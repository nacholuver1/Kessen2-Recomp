// Controller input recording and replay (--record FILE, --replay FILE).
#pragma once

#include <cstdint>
#include <string>

class PS2Runtime;

namespace kessen2
{
    bool openInputRecording(const std::string &path); // before the run: false if the file can't be written
    bool loadInputReplay(const std::string &path);    // before the run: false if missing or malformed
    // Key and button bindings: runs on every pad read before recording/replay (and also without them).
    using InputMapper = void (*)(int port, uint16_t &pressedMask, uint32_t &sticks);
    void setInputMapper(InputMapper mapper);          // before installInputRecorder
    void installInputRecorder(PS2Runtime &runtime);   // after initialize(): hooks the pad backend
    void closeInputRecording();
}
