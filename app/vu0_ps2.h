// Game's own sceVu0 blend, apply and rotation functions in place of the host-float handlers (vu0_ps2.cpp).
#pragma once

class PS2Runtime;

namespace kessen2
{
    void installVu0Ps2(PS2Runtime &runtime);
}
