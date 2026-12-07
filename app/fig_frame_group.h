// Stage 5, R2-1 / R2-2 (docs/interpolation-progress.md "R2 proper"): frame grouping for the shadow's delayed candidate.
// Pure logic, no game state, so work/stage5/r2/test_frame_group.cpp can test it. Not a runtime header.
//  FlipTracker: a flip = the display (FBP of the enabled circuits) at a vsync differs from the one at the previous vsync
//               (the rule of app/flip_counter.cpp). Its count is the frame index a send is stamped with at push time.
//  FrameGrouper: fed every VIF1 send (frame index, captured or not) in worker order. When a send of a NEW frame arrives it
//               decides about the group that just closed: Publish (exactly one captured send, and the new frame is the next
//               one, so frame N+1's send exists) or a hold with its reason.
#pragma once
#include <cstdint>

namespace kessen2::figgroup
{
    enum class Decision
    {
        None,        // same frame as the previous send, or the first send
        Publish,     // the closed group had exactly one captured send and this send starts frame+1
        HeldMulti,   // the closed group had more than one send
        HeldGap,     // the next frame with a send is not frame+1 (a frame without sends in between)
        HeldRefused, // a send of the closed group was not captured (refused snapshot)
    };

    class FlipTracker
    {
    public:
        // Returns true when this vsync is a flip. Same rule as FlipCounter (kOff / kSplit are values of their own).
        bool onVsync(uint64_t pmode, uint64_t fb1, uint64_t fb2)
        {
            const int64_t d = displayOf(pmode, fb1, fb2);
            const bool flip = m_havePrev && d != m_prev;
            m_prev = d;
            m_havePrev = true;
            if (flip)
                ++m_flips;
            return flip;
        }
        uint64_t flips() const { return m_flips; }

    private:
        static int64_t displayOf(uint64_t pmode, uint64_t fb1, uint64_t fb2)
        {
            const bool en1 = (pmode & 1u) != 0u, en2 = (pmode & 2u) != 0u;
            const int64_t f1 = static_cast<int64_t>(fb1 & 0x1FFu), f2 = static_cast<int64_t>(fb2 & 0x1FFu);
            if (en1 && en2)
                return f1 == f2 ? f1 : -2;
            if (en1)
                return f1;
            if (en2)
                return f2;
            return -1;
        }
        int64_t m_prev = 0;
        bool m_havePrev = false;
        uint64_t m_flips = 0;
    };

    class FrameGrouper
    {
    public:
        // frame = the frame index the send was stamped with; captured = the shadow captured its state.
        Decision onSend(uint64_t frame, bool captured)
        {
            if (!m_have)
            {
                begin(frame, captured);
                return Decision::None;
            }
            if (frame == m_frame)
            {
                ++m_count;
                m_allCaptured = m_allCaptured && captured;
                return Decision::None;
            }
            Decision d;
            if (m_count > 1u)
                d = Decision::HeldMulti;
            else if (!m_allCaptured)
                d = Decision::HeldRefused;
            else if (frame != m_frame + 1u)
                d = Decision::HeldGap;
            else
                d = Decision::Publish;
            begin(frame, captured);
            return d;
        }
        uint64_t frame() const { return m_frame; }

    private:
        void begin(uint64_t frame, bool captured)
        {
            m_have = true;
            m_frame = frame;
            m_count = 1;
            m_allCaptured = captured;
        }
        bool m_have = false, m_allCaptured = false;
        uint64_t m_frame = 0, m_count = 0;
    };
}
