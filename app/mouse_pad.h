// Mouse as a controller: movement drives a PS2 stick, buttons and wheel press PS2 buttons. Pure logic (no
// window or input calls), so --selftest can check it; app/player.cpp feeds it and hands the result to the game.
#pragma once

#include "settings.h"

#include <cstdint>

namespace kessen2
{
    struct MouseFrame // what one host frame saw
    {
        float dx = 0.0f, dy = 0.0f;               // movement in pixels
        double dt = 0.0;                          // seconds since the frame before
        bool down[kMouseWheelUp] = {};            // left, right, middle, back, forward
        int wheel = 0;                            // notches, positive = away from the player
    };

    struct MouseState
    {
        uint32_t inputs = 0;          // bit n = PadInput n is pressed
        bool stickActive = false;     // the mouse is moving a stick
        bool rightStick = true;       // which one
        uint8_t x = 0x80, y = 0x80;   // that stick's position
    };

    class MousePad
    {
    public:
        MouseState step(const MouseFrame &frame, const Settings &settings);
        void reset() { *this = MousePad(); }

    private:
        float m_x = 0.0f, m_y = 0.0f;             // movement not yet turned into stick time
        bool m_right = true;
        bool m_wasDown[kMouseWheelUp] = {};
        double m_hold[kMouseWheelUp] = {};        // least time a click stays pressed
        int m_notches[2] = {};                    // wheel presses still to give (up, down)
        double m_pulse[2] = {}, m_gap[2] = {};
    };
}
