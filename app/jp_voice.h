#pragma once

#include <filesystem>

// Japanese voice option (setting `voice = japanese`): story movies, speeches and short clips come from the player's own Japanese
// disc (SLPM-65015). English text and everything else stay the US disc's.
namespace kessen2
{
    // Reads both discs and installs the disc patch. False (with a log line): English voices stay.
    bool jpVoiceInstall(const std::filesystem::path &usIso, const std::filesystem::path &jpIso);

    // --check-japanese-voice: reads every clip the way the sound driver does and compares it with the Japanese
    // disc. 0 when all match.
    int jpVoiceCheck(const std::filesystem::path &usIso, const std::filesystem::path &jpIso);
}
