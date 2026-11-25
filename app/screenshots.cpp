// Periodic screenshots of the game window, for unattended test runs (--shots-dir, --shot-every).
// Kept apart from main.cpp so that raylib's names do not meet other headers.
#include "screenshots.h"

#include "raylib.h"
#include "rlgl.h"

#include <cstdio>
#include <string>

namespace
{
    std::string g_dir;
    double g_everySeconds = 0.0;
    double g_nextShot = 0.0;
    int g_count = 0;
}

namespace kessen2
{
    void configureScreenshots(const std::string &dir, double everySeconds)
    {
        g_dir = dir;
        g_everySeconds = everySeconds;
    }

    // Called once per presented frame, between BeginDrawing and EndDrawing, after the game
    // picture has been drawn.
    void screenshotTick()
    {
        if (g_dir.empty() || g_everySeconds <= 0.0)
        {
            return;
        }
        const double now = GetTime();
        if (now < g_nextShot)
        {
            return;
        }
        g_nextShot = now + g_everySeconds;
        char name[64];
        std::snprintf(name, sizeof(name), "/shot-%04d-%06.1fs.png", g_count++, now);
        // raylib batches draw calls until EndDrawing; flush them so the picture just drawn is in the
        // framebuffer we read (without this every capture was black).
        rlDrawRenderBatchActive();
        Image image = LoadImageFromScreen();
        ExportImage(image, (g_dir + name).c_str());
        UnloadImage(image);
    }
}
