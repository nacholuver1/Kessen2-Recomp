// In-game player features: display mode at start and Alt+Enter, F1 FPS counter, F12 screenshots, movies at 4:3,
// key and button bindings, rumble, memory card backup.
#pragma once

#include <cstdint>
#include <filesystem>

class PS2Runtime;

namespace kessen2
{
    struct Settings;

    // Player mode: activeSettings() apply. Call before the runtime's window opens.
    void playerConfigure(float aspect);
    bool playerActive();

    void playerWindowInit();               // the runtime's window just opened (window thread)
    void playerFrame(PS2Runtime &runtime); // once per presented frame, after the picture is drawn (window thread)
    void playerShutdown();                 // stops rumble

    // Copies the card folder to <exe>\backups\<name>-<date-time>, keeping the newest five.
    void backupMemoryCard(const std::filesystem::path &cardDir);
}
