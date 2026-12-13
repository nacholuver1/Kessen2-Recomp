// The pre-game launcher: a themed window where the player picks the settings that apply at start.
#pragma once

#include <filesystem>

namespace kessen2
{
    struct Settings;

    // Runs its own raylib window until the player starts (true) or quits (false). Saves on every change.
    bool runLauncher(Settings &settings);

    // --ui-scale for this run only: the launcher uses it instead of the saved text size (100-200) until the player changes
    // the row; it is never written to the settings file by itself. 0: not set.
    void setLauncherUiScaleOverride(int percent);

    // The memory card folder the game will open (mc0 beside the boot ELF), for the Import Save row.
    void setLauncherCardFolder(const std::filesystem::path &mc0);
}
