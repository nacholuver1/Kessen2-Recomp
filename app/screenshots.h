// Periodic screenshots for unattended test runs.
#pragma once

#include <string>

namespace kessen2
{
    void configureScreenshots(const std::string &dir, double everySeconds);
    void screenshotTick();
}
