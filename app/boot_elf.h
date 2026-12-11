// The boot ELF (SLUS_202.75) is read from the player's own disc image on first start, so the release needs only the
// .iso. Written once to <program folder>/game/disc/, where the memory card folder also lives.
#pragma once

#include <filesystem>
#include <string>

namespace kessen2
{
    // True when `dest` exists afterwards. `warning` is set when the ELF's SHA-256 is not the known US release's.
    bool extractBootElf(const std::filesystem::path &iso, const std::filesystem::path &dest, std::string &error,
                        std::string &warning);
}
