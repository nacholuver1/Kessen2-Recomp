// The log's opening system block and the user-name mask the logger uses.
#pragma once

#include <string>

namespace kessen2
{
    // <drive>:\Users\<name>\ and <drive>:\home\<name>\ (either slash, any case) -> <user>.
    std::string maskUserNames(std::string text);

    // Version, OS (and Wine), CPU, RAM, GPUs, desktop mode, audio output format, drive kind and every setting.
    void logSystemInfo();
}
