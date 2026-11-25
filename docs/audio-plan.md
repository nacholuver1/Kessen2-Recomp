# Sound: troubleshooting ladder and build plan

Written by Codex on 2026-11-24 from the toolkit source and our measurements (no game data). It is a plan, not
verified work: check each claim against the code before relying on it. Status: not started. The game is
silent because the toolkit has no SPU2 emulation (see docs/research.md, "First play session").


**Diagnosis:** the game’s sound path is reaching meaningful stages: the Koei driver initializes, a bank is read into IOP RAM and passed to `sceHSyn_Load`, and the EE sound state machine runs. But `libsd` RPCs currently reach `IopHost::audioCommand` in [libsd.cpp](ps2xIOP/src/modules/libsd.cpp), while the shown `PS2AudioBackend` only plays guessed one-shot samples after VAG transfers. Neither path implements SPU2 voices or mixes PCM. In the supplied code, SPU2 registers are generic stored values and DMA 4/7 do not transfer sample data. So a quiet host device is expected even if the game is issuing sound commands.

## 1. Find how far sound gets

Add counters and a short, rate-limited log in `IopMemory::writeHardware32` and the SPU2 read path. Log address, value, core, count, and guest cycle. Summarize at boot, then on changes:

1. **Register traffic:** group writes into voice registers, key control, core control, transfer/DMA, IRQ, and reverb. Record KON/KOFF; per-voice pitch, volume, ADSR, SSA, LSAX/NAX; core ATTR enable/mute; master volume; IRQ enable and IRQA. Also count reads of STATX/transfer status and ENDX, including returned values.
2. **DMA:** on channel 4/7 start, log MADR, BCR, CHCR direction/sync mode, computed byte count and completion. Record whether data actually moved between IOP RAM and SPU2 RAM, transfer address, and status transitions.
3. **ADMA:** log control and status changes, buffer addresses/lengths, and whether the guest polls a status bit that never changes.
4. **Interpret the evidence:**  
   - **No SPU2 writes after init:** trace `audioCommand` and EE probes; the game's commands may be RPC-only or the HLE path may swallow them.  
   - **Voice setup, no KON:** find the missing key-on or bank/voice scheduling call.  
   - **KON, empty/unchanged sample RAM:** upload DMA is missing or wrong; decode will produce silence.  
   - **KON plus data, but disabled/muted core or zero master/voice volume:** fix control/volume semantics.  
   - **Writes stop while guest polls ENDX, STATX, or transfer-done:** implement the polled bits and their transitions; a no-op register read can deadlock the driver silently.  
   - **DMA starts but no valid payload or completion:** fix direction, address, transfer count, busy/status, and completion interrupt before tuning audio.

A healthy boot commonly configures transfer mode/address and uploads samples, sets core and voice parameters, then keys voices on; music may instead begin via ADMA. Treat this as a diagnostic shape, not a guaranteed sequence: the exact order and which status bits `libsd` polls must be confirmed from traces. RPC return 0 alone does not prove that hardware-side writes occurred.

## 2. Minimal audible SPU2, in implementation order

Approximate effort assumes a focused C++ implementation with tests, not cycle-perfect hardware emulation.

| Step | Work | Rough size |
|---|---|---:|
| 1 | 2 MB sample RAM; transfer address/data ports and DMA upload/download for both cores | 1–2 days |
| 2 | 24 voices/core: VAG ADPCM decode, predictor history, loop flags, SSA/LSAX/NAX and ENDX | 2–4 days |
| 3 | Pitch step, nearest-neighbor interpolation first; voice and master volumes | 1–2 days |
| 4 | ADSR envelope, KON/KOFF behavior and key-state transitions | 2–3 days |
| 5 | Two cores, voice summing, core 0 → core 1 input, clamping | 1–2 days |
| 6 | IRQ address matching, status/busy bits and interrupt delivery; implement the exact read/write behavior seen in traces | 2–4 days |
| 7 | ADMA ring/stream path for PSS movie audio and streamed music | 3–5 days |
| 8 | Reverb/effects | Optional; defer |

You can stub reverb, fine interpolation, and uncommon modulation/noise features initially. For recognizable menu sounds and music, prioritize correct uploads, VAG decode, key-on, pitch, ADSR, and nonzero volumes. Do not assume movie audio is ordinary voice DMA: the supplied facts point to an ADMA path.

## 3. Timing and host audio

Advance emulated SPU2 at **48 kHz**, consuming 768 IOP cycles per sample at 36.864 MHz. Run this from emulated time advancement, including scheduler jumps; do not tie SPU2 progress to how often the host callback happens. Generate PCM into a thread-safe single-producer/single-consumer ring buffer, with roughly 100–200 ms of target audio. The host callback should only drain the ring and output silence on underrun; it must not run guest code or mutate SPU2 registers.

A jump of up to one VBlank can generate a burst of samples. Size the ring for that burst plus callback jitter, and process samples in bounded chunks. If guest time runs slow, underruns are unavoidable: output silence and recover smoothly. If it runs fast, avoid unbounded buffering; drop or time-stretch excess audio gently rather than block the emulation thread. Track occupancy and underruns/overruns. A small occupancy-based resampling correction can reduce persistent clock drift; fades on recovery help suppress clicks.

## 4. Reuse choice

Start from **Play!’s `Iop_SpuBase` / `Iop_Spu2`** for this focused IOP emulator: its BSD-2-Clause-style license is compatible, and it is likely easier to isolate. PCSX2’s SPU2 is GPL-3.0+ and therefore license-compatible with this GPL-3.0 project too, but is a larger, more emulator-integrated subsystem. Verify exact file headers and dependencies before copying. Take voice decoding, register semantics, transfer/IRQ behavior, and focused tests. Leave out frontend audio, platform glue, unrelated timing systems, and effects until necessary.

## 5. Easy-to-miss dependencies and silence causes

Trace exact addresses and bit masks rather than relying on names alone. Commonly misimplemented areas include voice register stride/layout; KON/KOFF and ENDX semantics; SSA, LSAX and NAX address units; transfer address/data ports and DMA direction; STATX, transfer busy/done and ENDX readback; core ATTR enable/mute; master/voice volume; IRQ enable, IRQA matching and interrupt acknowledgment; ADMA status and buffer handoff. Silent partial implementations often store writes without side effects, return constant zero for status, set DMA start clear without copying bytes, decode from the wrong RAM/address unit, or misread signed volume/pitch fields. Confirm each against emulator source and observed guest accesses.

## 6. Tests without a reference emulator

Build synthetic tests first: upload a known VAG block into sample RAM, configure one voice with known pitch/ADSR/volume, key on, and assert nonzero PCM, expected duration, loop behavior and ENDX. Test DMA in both directions, status/busy transitions, IRQ address matching, both cores, and ring underrun/overrun handling.

Then listen in-game in this order: menu cursor/confirmation (short effects), title music (voices or streaming), then movie audio (ADMA). Log register/DMA counters alongside each capture so silence has a traceable cause. Regression checks should cover boot/menu operation, repeatable PCM hashes for deterministic synthetic cases, and no audio-thread underruns during normal playback.

## 7. Specific blockers in the supplied source

- `IopMemory::writeHardware32` in [iop_memory.cpp](ps2xIOP/src/emulator/core/iop_memory.cpp) stores generic SPU2 writes in `m_hardware`; there is no voice engine or SPU2 RAM.
- Its channel 4/7 CHCR handling clears start and sets `0x1F900344` status, then schedules an interrupt. It never reads MADR/BCR payload, copies RAM, advances transfer address, models direction, or implements real busy/status semantics.
- `schedulePendingDma` and `servicePendingDmaInterrupts` in `iop_emulator.cpp` deliver the scheduled IOP interrupt, but only after that simplified fake completion. They do not implement SPU2 IRQ-address interrupts.
- `readHardware32` defaults unknown registers to zero. Until SPU2 status registers are modeled, guest polling can stall or take a silent fallback path.
- `LibSdService::handleRpc` forwards opaque buffers to `audioCommand` and returns handled; the service itself does not emulate `libsd` register effects. The shown host backend’s guessed RPC parsing and one-shot VAG playback cannot substitute for register-driven SPU2 and will miss ADMA streams.