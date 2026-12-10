// Values and reasons: docs/plan.md "Mouse support".
#include "mouse_pad.h"

#include <algorithm>
#include <cmath>

namespace kessen2
{
    namespace
    {
        constexpr float kFullSpeed = 6000.0f;     // px/s for full deflection at sensitivity 1
        constexpr float kSmallest = 0.3f;         // smallest deflection: past the game's dead zone
        constexpr float kWindow = 1.0f / 30.0f;   // movement is spread over one game frame
        constexpr float kBacklog = 0.2f;          // seconds of full deflection a flick may keep
        constexpr double kPress = 0.07;           // least time a click or notch is held: two reads at 30/s
        constexpr int kMaxNotches = 4;

        uint8_t stickByte(float v)
        {
            return uint8_t(std::clamp(128 + int(std::lround(v * 127.0f)), 0, 255));
        }
    }

    MouseState MousePad::step(const MouseFrame &f, const Settings &s)
    {
        MouseState out;
        bool otherStick = false;
        auto press = [&](int source)
        {
            const int action = s.mouseButtons[source];
            if (action == kMouseOtherStick && source < kMouseWheelUp) // only a held button; a notch cannot be held
                otherStick = true;
            else if (action >= 0 && action < kPadButtonInputs)
                out.inputs |= 1u << action;
        };

        for (int i = 0; i < kMouseWheelUp; ++i)
        {
            m_hold[i] = std::max(0.0, m_hold[i] - f.dt);
            if (f.down[i] && !m_wasDown[i])
                m_hold[i] = kPress;
            m_wasDown[i] = f.down[i];
            // "Other stick" ends with the button: movement after the release must not drive the other stick.
            if (f.down[i] || (m_hold[i] > 0.0 && s.mouseButtons[i] != kMouseOtherStick))
                press(i);
        }

        if (f.wheel > 0)
            m_notches[0] = std::min(m_notches[0] + f.wheel, kMaxNotches);
        else if (f.wheel < 0)
            m_notches[1] = std::min(m_notches[1] - f.wheel, kMaxNotches);
        for (int w = 0; w < 2; ++w) // a press, then a release as long, so the game sees each notch
        {
            if (m_pulse[w] > 0.0)
            {
                m_pulse[w] -= f.dt;
                if (m_pulse[w] > 0.0)
                    press(kMouseWheelUp + w);
                else
                    m_gap[w] = kPress;
            }
            else if (m_gap[w] > 0.0)
                m_gap[w] -= f.dt;
            else if (m_notches[w] > 0)
            {
                --m_notches[w];
                m_pulse[w] = kPress;
                press(kMouseWheelUp + w);
            }
        }

        out.rightStick = s.mouseRightStick != otherStick;
        if (out.rightStick != m_right) // movement meant for one stick never reaches the other
            m_x = m_y = 0.0f;
        m_right = out.rightStick;

        const float full = kFullSpeed / float(std::clamp(s.mouseSensitivity, 1, 10));
        m_x += f.dx;
        m_y += f.dy;
        float length = std::hypot(m_x, m_y);
        if (const float most = full * kBacklog; length > most)
        {
            m_x *= most / length;
            m_y *= most / length;
            length = most;
        }
        if (length < 0.75f)
        {
            m_x = m_y = 0.0f;
            return out;
        }
        const float part = std::min(1.0f, length / (full * kWindow));
        const float deflection = kSmallest + (1.0f - kSmallest) * part;
        out.stickActive = true;
        out.x = stickByte(m_x / length * deflection);
        out.y = stickByte(m_y / length * deflection);
        const float used = part * full * float(f.dt);
        const float left = used < length ? 1.0f - used / length : 0.0f;
        m_x *= left;
        m_y *= left;
        return out;
    }
}
