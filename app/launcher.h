// The pre-game launcher: a themed window where the player picks the settings that apply at start.
#pragma once

namespace kessen2
{
    struct Settings;

    // Runs its own raylib window until the player starts (true) or quits (false). Saves on every change.
    bool runLauncher(Settings &settings);
}
