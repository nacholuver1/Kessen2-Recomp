// Finding the player's disc image without a command line: a remembered path, the folder of the exe and its game
// subfolder (never the working directory first: Steam, Proton and double-click start the exe from anywhere), and a
// file picker when nothing is found. Every candidate is checked against the US release before it is used or remembered.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace kessen2
{
    // Looks for a valid US disc image. `remembered` is the `iso =` setting (may be empty). `how` says where it was found
    // ("remembered", "beside the program", "game folder", "working folder"); `notes` collects one line per rejected
    // candidate for the log. Returns false when none is valid.
    bool findDisc(const std::string &remembered, std::filesystem::path &found, std::string &how,
                  std::vector<std::string> &notes);

    // The picker: explains, opens the Windows file dialog (Wine and Proton provide it), validates the choice and asks
    // again after a wrong one (3 tries). False when the player cancels or runs out of tries; `message` says why.
    bool askForDisc(std::filesystem::path &chosen, std::string &message);

    // The launcher's "Import Save": a file dialog for a PS2 memory card image or a PSU save. False when cancelled.
    bool pickSaveFile(std::filesystem::path &chosen);
    // A Yes/No message box ("Kessen II PC"); false (No) when message boxes are off (K2_NO_MESSAGE_BOX).
    bool askYesNo(const std::string &text);

    // A message box ("Kessen II PC"); does nothing when K2_NO_MESSAGE_BOX is set (unattended runs).
    void showMessage(const std::string &text, bool error);
}
