// PCSX2's SPU2 (kzspu2, GPL-3.0+; see external/kzspu2/VENDORED.txt) in place of the toolkit's
// own SPU2, chosen with --spu2 pcsx2.
//
// Why: after New Game the story movie froze with a loud beep. Koei's sound driver (KOEISND.IRX,
// run by the IOP emulator) streams audio on two SPU2 voices and refills their buffers from an SPU2
// interrupt. With the toolkit's SPU2 the two voices ended up looping on one block (the beep), the
// interrupt address was never reached again, and a request the game makes to the driver waited
// for ever on the game thread (docs/research.md). PCSX2 plays the scene, so its SPU2 is tried here.
//
// How it fits (the host-SPU2 hook in our PS2Recomp fork, ps2x/iop/iop_host_spu2.h): SPU2 register
// accesses and IOP DMA channels 4/7 go to kzspu2, which is advanced with IOP time; its interrupt
// and DMA-end callbacks become IOP interrupts; its mixed samples go to the runtime's usual audio
// output. Interface after KillzoneRecomp's patch 0006 and src/kz_audio.cpp (drakolordx7).
#include "spu2_pcsx2.h"

#include "kzspu2.h"
#include "ps2x/iop/iop_host_spu2.h"

#include <iostream>
#include <sstream>

namespace kessen2
{
    namespace
    {
        bool g_active = false;

        void onLog(void *, int level, const char *msg)
        {
            if (level >= 1)
                std::cerr << "[kzspu2] " << (level == 2 ? "error: " : "warning: ") << msg << std::endl;
        }
    }

    bool parseSpu2Engine(const std::string &name, Spu2Engine &out)
    {
        if (name == "toolkit")
            out = Spu2Engine::Toolkit;
        else if (name == "pcsx2")
            out = Spu2Engine::Pcsx2;
        else
            return false;
        return true;
    }

    bool installSpu2(Spu2Engine engine)
    {
        if (engine == Spu2Engine::Toolkit)
        {
            std::cout << "[spu2] engine: toolkit" << std::endl;
            return true;
        }

        KzSpu2Config config;
        config.irq = [](void *) { ps2x::iop::iopSpu2RaiseIrq(); };
        config.dmaComplete = [](void *, int core) { ps2x::iop::iopSpu2DmaComplete(core); };
        // The output goes through this tap to the runtime's audio stream; kzspu2's own ring is
        // not read (it drops frames when full, which costs nothing).
        config.samples = [](void *, const int16_t *stereo, uint32_t frames) { ps2x::iop::iopSpu2PushSamples(stereo, frames); };
        config.log = &onLog;
        config.ringFrames = 1024;
        if (!kzspu2Init(config))
        {
            std::cerr << "[spu2] PCSX2 SPU2 could not start: keeping the toolkit's SPU2" << std::endl;
            return false;
        }

        ps2x::iop::IopHostSpu2 hooks;
        hooks.read16 = [](void *, uint32_t address, uint64_t cycle) { return kzspu2Read16(address, cycle); };
        hooks.write16 = [](void *, uint32_t address, uint16_t value, uint64_t cycle) { kzspu2Write16(address, value, cycle); };
        hooks.dmaStart = [](void *, int core, uint16_t *ram, uint32_t madr, uint32_t halfwords, bool toSpu2, uint64_t cycle)
        {
            if (toSpu2)
                kzspu2DmaWrite(core, ram, halfwords, madr, cycle);
            else
                kzspu2DmaRead(core, ram, halfwords, madr, cycle);
        };
        hooks.dmaMadr = [](void *, int core) { return kzspu2DmaMadr(core); };
        hooks.advance = [](void *, uint64_t cycle) { kzspu2Advance(cycle); };
        hooks.nextEvent = [](void *) { return kzspu2NextEventCycle(); };
        hooks.reset = [](void *, uint64_t cycle) { kzspu2Reset(cycle); };
        ps2x::iop::iopSetHostSpu2(hooks);
        g_active = true;
        std::cout << "[spu2] engine: PCSX2 SPU2 (kzspu2)" << std::endl;
        return true;
    }

    void shutdownSpu2()
    {
        if (!g_active)
            return;
        ps2x::iop::iopSetHostSpu2(ps2x::iop::IopHostSpu2{});
        kzspu2Shutdown();
        g_active = false;
    }

    std::string spu2Stats()
    {
        std::ostringstream o;
        if (!g_active)
        {
            o << "[spu2] toolkit";
            return o.str();
        }
        const KzSpu2Status s = kzspu2GetStatus();
        o << "[spu2] pcsx2 frames=" << s.framesMixed << " irqs=" << s.irqCount << " dma0=" << s.dmaCount[0]
          << " dma1=" << s.dmaCount[1] << " voices_on=" << s.keyedOnVoices[0] << "/" << s.keyedOnVoices[1]
          << " peak=" << s.peak[0] << "/" << s.peak[1];
        return o.str();
    }
}
