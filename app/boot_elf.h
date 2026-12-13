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

    // A quick check that `iso` is the US Kessen II disc image (SLUS-20275): readable, ISO 9660, with SLUS_202.75 whose SHA-256
    // is the known one. Reads only the directory and the boot program (a few MB). On false `why` says what is wrong, in
    // words for the player.
    bool checkUsDisc(const std::filesystem::path &iso, std::string &why);
}
