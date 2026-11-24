# Symptoms

Look up a symptom here first, then in `D:\Tools\ai-home\recomp-references\kb\symptoms.md`.
- Add a row for every bug that is solved.
- Mark fixed rows **[fixed]**, with the commit.
- Rows marked *(lead)* are known pitfalls from other PS2Recomp projects; we haven't hit them yet.

| Symptom (player words) | Usual cause, file, function | First cheap check |
|---|---|---|
| Black screen at boot, one core busy | A status poll: an unnamed libcdvd function such as `sceCdDiskReady` retrying a SIF RPC bind, or a spin on INTC/GS_CSR. *(lead)* | Sample the hot guest PC and check whether it is library code that wasn't routed to HLE. |
| Crash or "missing target" jump into 0x5A4800+ or 0x7F1800/0x860000 | Code overlay from LINKDATA.BNS that was never recompiled *(lead)* | Log overlay loads. Is the target address inside an overlay segment? |
| Wrong behaviour after a scene or battle change, though nothing crashes | The dispatch table still holds the previous overlay's functions at a shared address (0x7F1800/0x860000) *(lead, see docs/research.md "Overlays")* | Log which overlay index or hash is active compared with the one the game just read. |
| Game loop runs very slowly, no errors | The VSync callback gets the wrong `a0` (libgraph passes the INTC cause, 2), or guest vblank is tied to EE cycle counts *(lead)* | Count VSync handler calls per second. |
| Hangs after a few disc reads, no sound | KOEISND.IRX RPC failing: an IOP sysmem allocation, or `sceCdReadIOPm` writing to EE RAM *(lead)* | Trace the IOP RPC return values. |
| Movie freezes or doubles vertically | libmpeg HLE: stream type values, Nodata callback, `sceMpegCreate` reset, toIPU DMA, `sceGsSetDefDBuffDc` layout *(lead)* | Compare with PCSX2 at the same frame. |
| Wrong unit positions or AI decisions, glitches on magic attacks | COP2 (VU0 macro) MAC-flag timing (PCSX2 patches this) *(lead)* | Check the flag-read site that PCSX2's game database patches. |
