#pragma once

#include <cstdint>

// Widescreen 2D (setting wide_2d, off by default). The 16:9 change widens only the 3D view; the game's flat 2D
// (HUD, menus, portraits) is sent over GIF PATH2 as REGLIST draws in 640x448 screen coordinates and gets
// stretched with the picture. rewrite() narrows those draws by (4/3) / shown aspect: the battle HUD toward the
// screen corners, everything else toward the centre. The unit markers over troops keep their place. Screen-wide draws (clears, fades, movie frames, screen
// effects, also those drawn from a copy of the screen) are left alone. docs/plan.md item 6.
namespace kessen2::wide2d
{
    void setEnabled(bool on);
    // The aspect the picture is shown at now (4/3 while a movie is pillarboxed: nothing is narrowed then).
    void setShownAspect(float aspect);

    // Once per guest VBlank: how long ago the battle HUD was last drawn decides whether anything goes to a corner.
    void vsync();

    // The packet to hand to the renderer: `data` itself, or a narrowed copy that stays valid until the next
    // call on the same thread. Whole GIF packets, sizeBytes a multiple of 16.
    const uint8_t *rewrite(int path, const uint8_t *data, uint32_t sizeBytes);
}
