// Controller input recording and replay (--record FILE, --replay FILE).
#pragma once

#include <string>

class PS2Runtime;

namespace kessen2
{
    bool openInputRecording(const std::string &path); // before the run: false if the file can't be written
    bool loadInputReplay(const std::string &path);    // before the run: false if missing or malformed
    void installInputRecorder(PS2Runtime &runtime);   // after initialize(): hooks the pad backend
    void closeInputRecording();
}
