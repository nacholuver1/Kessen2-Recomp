// Interpolated 60 fps pictures, stage 5 (R0): replay engine. See fig_replay.h.
// Kessen II PC, GPL-3.0 (links kzvu = PCSX2 microVU). The VIF1 interpreter follows the fork's processVIF1Data
// (ps2_vif1_interpreter.cpp), including its non-hardware choices, because the test is byte identity with what that
// code produced (T4). Taken from work/stage4/t5/core_from_t4.inc with the log diagnostics moved to hooks.
#include "fig_replay.h"

#include "kzvu.h"

#include <smmintrin.h> // SSE4.1
#include <intrin.h>
#include <algorithm>
#include <cstring>

namespace kessen2::figreplay
{
    namespace
    {
        uint32_t rd32(const uint8_t *p)
        {
            uint32_t v;
            std::memcpy(&v, p, 4);
            return v;
        }
        // VI registers in the snapshot: 1-15, status 16, MAC 17, clip 18, R 20, I 21, Q 22, P 23, TPC 26.
        constexpr int kSnapVi[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20, 21, 22, 23, 26};
    }

    void onKick(void *user, const uint8_t *packet, uint32_t bytes, uint32_t startQw)
    {
        static_cast<Engine *>(user)->kick(packet, bytes, startQw);
    }

    void Engine::clearOutput()
    {
        kickBytes.clear();
        directBytes.clear();
        kicks.clear();
        directs.clear();
        kickStartQw.clear();
        kickRun.clear();
        order.clear();
        kickPart.clear();
        sendStart.clear();
    }

    std::vector<uint32_t> packetsPerSend(const Engine &e)
    {
        std::vector<uint32_t> n;
        for (size_t s = 0; s < e.sendStart.size(); ++s)
        {
            const size_t end = s + 1 < e.sendStart.size() ? e.sendStart[s + 1] : e.order.size();
            n.push_back(uint32_t(end - e.sendStart[s]));
        }
        return n;
    }

    bool splice(const Engine &e, const std::vector<Foreign> &foreign, std::vector<OutPacket> &out)
    {
        out.clear();
        const std::vector<uint32_t> counts = packetsPerSend(e);
        size_t fi = 0;
        uint32_t lastSend = 0, lastIndex = 0;
        for (const Foreign &f : foreign) // positions valid and in order
        {
            if (f.bytes.size() > UINT32_MAX ||
                f.send >= counts.size() || f.index > counts[f.send] || f.send < lastSend ||
                (f.send == lastSend && f.index < lastIndex) || f.bytes.empty())
                return false;
            lastSend = f.send;
            lastIndex = f.index;
        }
        auto emitForeign = [&](uint32_t s, uint32_t i)
        {
            while (fi < foreign.size() && foreign[fi].send == s && foreign[fi].index == i)
            {
                const Foreign &f = foreign[fi++];
                out.push_back(OutPacket{3, f.path, f.bytes.data(), uint32_t(f.bytes.size())});
            }
        };
        for (uint32_t s = 0; s < counts.size(); ++s)
        {
            for (uint32_t i = 0; i < counts[s]; ++i)
            {
                emitForeign(s, i);
                const auto &o = e.order[e.sendStart[s] + i];
                const auto &loc = o.first == 1 ? e.kicks[o.second] : e.directs[o.second];
                const uint8_t *base = o.first == 1 ? e.kickBytes.data() : e.directBytes.data();
                out.push_back(OutPacket{o.first, 0, base + loc.first, loc.second});
            }
            emitForeign(s, counts[s]);
        }
        return fi == foreign.size();
    }

    bool Engine::stopNow()
    {
        if (stopRequest != nullptr && stopRequest->load(std::memory_order_acquire))
            return true;
        return stopAtUnit != 0 && unitsRun >= stopAtUnit;
    }

    void Engine::kick(const uint8_t *packet, uint32_t bytes, uint32_t startQw)
    {
        const uint64_t t0 = kickTimer ? __rdtsc() : 0;
        kicks.emplace_back(kickBytes.size(), bytes);
        order.emplace_back(uint8_t(1), uint32_t(kicks.size() - 1));
        kickPart.push_back(curPart);
        kickBytes.insert(kickBytes.end(), packet, packet + bytes);
        kickStartQw.push_back(startQw);
        kickRun.push_back(runs);
        // A packet delivered from outside VU1 memory came through kzvu's partial-packet buffer (KzvuShims.cpp
        // s_gif_buf): legitimate only for a packet that wraps the end of VU1 memory.
        const uintptr_t pk = reinterpret_cast<uintptr_t>(packet), vm = reinterpret_cast<uintptr_t>(mem);
        if (pk < vm || pk >= vm + 0x4000u)
        {
            ++copyPathKicks;
            if (startQw * 16u + bytes <= 0x4000u)
                ++copyPathNonWrap;
        }
        if (kickTimer)
            divertTicks += __rdtsc() - t0;
    }

    void Engine::takeSnap(Snapshot &s) const
    {
        std::memcpy(s.mem.data(), mem, 0x4000);
        std::memcpy(s.code.data(), code, 0x4000);
        for (int i = 0; i < 32; ++i)
            kzvuGetVF(i, s.vf[i]);
        for (int i : kSnapVi)
            s.vi[i] = kzvuGetVI(i);
        kzvuGetACC(s.acc);
        kzvuSaveVu1(s.vu1);
        s.vif = vif;
    }

    bool Engine::putSnap(const Snapshot &s)
    {
        kzvuAbortProgram();
        std::memcpy(mem, s.mem.data(), 0x4000);
        if (std::memcmp(code, s.code.data(), 0x4000) != 0)
        {
            std::memcpy(code, s.code.data(), 0x4000);
            codeDirty = true;
        }
        // Re-validate the JIT for changed micro memory (or an MPG of the run being abandoned) now, before the register
        // blob goes back: kzvuMicroWritten zeroes microVU1's resume state, which kzvuLoadVu1 restores (Fable
        // integration review 3). The next run then needs no re-validation.
        if (codeDirty)
        {
            kzvuMicroWritten(0u, kKzvuCodeSize);
            codeDirty = false;
            ++codeRevalidations;
        }
        const bool ok = kzvuLoadVu1(s.vu1);
        vif = s.vif;
        stopped = false;
        return ok;
    }

    // One program: kzvuExecute, then kzvuContinue per unit while it runs. The next MSCAL is issued only after this
    // returns with the program ended (or stopped, or over budget), so kzvuExecute's "finish the running program first"
    // path is not taken by the replay (design step 5). A stop leaves kzvu running: putSnap aborts it
    // (kzvuAbortProgram) and restores.
    void Engine::runProgram(uint32_t pc, uint32_t top, uint32_t itop)
    {
        if (beforeRun != nullptr)
            beforeRun(hookUser, pc, top, itop);
        if (codeDirty)
        {
            kzvuMicroWritten(0u, kKzvuCodeSize); // as runProgramCore after a generation change
            codeDirty = false;
        }
        kzvuSetFBRST(fbrst);
        kzvuSetTop(top, itop);
        const uint32_t unit = std::max(1u, std::min(unitCycles, programCycleBudget));
        const uint64_t t0 = __rdtsc();
        uint64_t cycles = unit;
        kzvuExecute(pc, unit);
        ++unitsRun;
        if (stopNow()) // a stop during the first unit, also when the program already ended (Codex R0 code review 2)
            stopped = true;
        while (!stopped && kzvuRunning())
        {
            if (cycles >= programCycleBudget)
            {
                // Out of budget (live gives up the same way, vu1_microvu.cpp). For an in-between a cut-off program is
                // not trusted: end the replay; the caller restores and holds (Codex R0 code review).
                ++budgetStops;
                stopped = true;
                break;
            }
            if (stopNow())
            {
                stopped = true;
                break;
            }
            const uint32_t next = uint32_t(std::min<uint64_t>(unit, programCycleBudget - cycles));
            kzvuContinue(next);
            ++unitsRun;
            cycles += next;
        }
        execTicks += __rdtsc() - t0;
        ++runs;
        if (afterRun != nullptr && !stopped)
            afterRun(hookUser);
    }

    uint32_t pendingImageQwc(const uint8_t *data, uint32_t size)
    {
        uint32_t off = 0;
        while (off + 16u <= size)
        {
            uint64_t lo;
            std::memcpy(&lo, data + off, 8);
            off += 16u;
            const uint32_t nloop = uint32_t(lo & 0x7FFFu), flg = uint32_t(lo >> 58) & 3u;
            uint32_t nreg = uint32_t(lo >> 60) & 0xFu;
            if (nreg == 0u)
                nreg = 16u;
            uint64_t payload;
            if (flg == 0u)
                payload = uint64_t(nloop) * nreg * 16u;
            else if (flg == 1u)
                payload = (uint64_t(nloop) * nreg * 8u + 15u) & ~15ull;
            else
            {
                payload = uint64_t(nloop) * 16u;
                if (payload > size - off)
                    return uint32_t((payload - (size - off)) / 16u);
            }
            if (payload > size - off)
                return 0u;
            off += uint32_t(payload);
        }
        return 0u;
    }

    void Engine::divertDirect(const uint8_t *p, uint32_t bytes)
    {
        directs.emplace_back(directBytes.size(), bytes);
        order.emplace_back(uint8_t(2), uint32_t(directs.size() - 1));
        directBytes.insert(directBytes.end(), p, p + bytes);
    }

    void Engine::unpack(uint32_t cmd, const uint8_t *src, uint32_t avail, uint32_t &consumed, bool &trunc)
    {
        const uint32_t opcode = (cmd >> 24) & 0x7Fu, imm = cmd & 0xFFFFu, num = (cmd >> 16) & 0xFFu;
        const uint32_t vn = (opcode >> 2) & 3u, vl = opcode & 3u;
        const bool maskEnable = (opcode & 0x10u) != 0u, zeroExtend = (imm & 0x4000u) != 0u;
        const uint32_t comps = vn + 1u;
        const uint32_t bits = vl == 0 ? 32u : vl == 1 ? 16u : vl == 2 ? 8u : (vn == 3 ? 4u : 16u);
        const uint32_t bitsPerVec = (vl == 3 && vn == 3) ? 16u : comps * bits;
        const uint32_t bytesPerVec = (bitsPerVec + 7u) / 8u;
        const uint32_t writes = num == 0 ? 256u : num;
        uint32_t cl = vif.cycle & 0xFFu, wl = (vif.cycle >> 8) & 0xFFu;
        if (cl == 0)
            cl = 1;
        if (wl == 0)
            wl = 1;
        uint32_t srcCount = writes;
        if (cl < wl)
        {
            uint32_t rem = writes % wl;
            if (rem > cl)
                rem = cl;
            srcCount = (writes / wl) * cl + rem;
        }
        const uint32_t total = (srcCount * bytesPerVec + 3u) & ~3u;
        uint32_t vuAddr = imm & 0x3FFu;
        if (imm & 0x8000u)
            vuAddr = (vuAddr + (vif.tops & 0x3FFu)) & 0x3FFu;
        consumed = total;
        trunc = total > avail;
        ++unpacks;
        if (trunc || total == 0 || skipToFirstRun)
        {
            if (trunc)
                ++truncated;
            return;
        }

        const uint32_t mode = vif.mode & 3u;
        if (!maskEnable && mode == 0 && cl == wl && vl != 3)
        {
            // fast path, same result as the general loop
            if (vl == 0 && comps == 4)
            {
                const uint32_t first = std::min(writes, 0x400u - vuAddr);
                std::memcpy(mem + vuAddr * 16u, src, first * 16u);
                if (first < writes)
                    std::memcpy(mem, src + first * 16u, (writes - first) * 16u);
                return;
            }
            // The common formats of a battle send (V3-32, V2-32, V4-8: 80% of vectors) as direct stores; the loop below
            // is several times slower on them. Same lanes written, the others kept.
            auto each = [&](auto &&store)
            {
                for (uint32_t i = 0; i < writes; ++i, src += bytesPerVec)
                    store(mem + ((vuAddr + i) & 0x3FFu) * 16u, src);
            };
            if (vl == 0 && comps == 3)
                return each([](uint8_t *d, const uint8_t *p) { std::memcpy(d, p, 12); });
            if (vl == 0 && comps == 2)
                return each([](uint8_t *d, const uint8_t *p) { std::memcpy(d, p, 8); });
            if (vl == 2 && comps == 4)
            {
                auto load = [](const uint8_t *p) { int x; std::memcpy(&x, p, 4); return _mm_cvtsi32_si128(x); };
                if (zeroExtend)
                    return each([&](uint8_t *d, const uint8_t *p)
                                { _mm_storeu_si128(reinterpret_cast<__m128i *>(d), _mm_cvtepu8_epi32(load(p))); });
                return each([&](uint8_t *d, const uint8_t *p)
                            { _mm_storeu_si128(reinterpret_cast<__m128i *>(d), _mm_cvtepi8_epi32(load(p))); });
            }
            for (uint32_t i = 0; i < writes; ++i, src += bytesPerVec)
            {
                uint8_t *dst = mem + ((vuAddr + i) & 0x3FFu) * 16u;
                uint32_t lanes[4];
                std::memcpy(lanes, dst, 16);
                uint32_t v[4] = {};
                for (uint32_t c = 0; c < comps; ++c)
                {
                    if (vl == 0)
                        std::memcpy(&v[c], src + c * 4u, 4);
                    else if (vl == 1)
                    {
                        uint16_t r;
                        std::memcpy(&r, src + c * 2u, 2);
                        v[c] = zeroExtend ? uint32_t(r) : uint32_t(int32_t(int16_t(r)));
                    }
                    else
                        v[c] = zeroExtend ? uint32_t(src[c]) : uint32_t(int32_t(int8_t(src[c])));
                }
                if (comps == 1)
                    lanes[0] = lanes[1] = lanes[2] = lanes[3] = v[0];
                else
                    for (uint32_t c = 0; c < comps; ++c)
                        lanes[c] = v[c];
                std::memcpy(dst, lanes, 16);
            }
            return;
        }
        uint32_t srcIndex = 0;
        for (uint32_t w = 0; w < writes; ++w)
        {
            const uint32_t cyclePos = w % wl;
            const bool srcAvail = cl >= wl || cyclePos < cl;
            const uint32_t dest = (cl >= wl ? (vuAddr + (w / wl) * cl + cyclePos) : (vuAddr + w)) & 0x3FFu;
            uint8_t *dst = mem + dest * 16u;
            uint32_t lanes[4];
            std::memcpy(lanes, dst, 16);
            uint32_t dec[4] = {lanes[0], lanes[1], lanes[2], lanes[3]};
            const uint8_t *sv = nullptr;
            bool decoded = false;
            if (srcAvail && srcIndex < srcCount)
            {
                sv = src + srcIndex * bytesPerVec;
                ++srcIndex;
                decoded = true;
            }
            bool handled = true;
            if (!decoded)
                handled = false;
            else if (vl == 0 || vl == 1 || vl == 2)
            {
                auto get = [&](uint32_t c) -> uint32_t
                {
                    if (vl == 0) { uint32_t x; std::memcpy(&x, sv + c * 4u, 4); return x; }
                    if (vl == 1) { uint16_t r; std::memcpy(&r, sv + c * 2u, 2); return zeroExtend ? uint32_t(r) : uint32_t(int32_t(int16_t(r))); }
                    return zeroExtend ? uint32_t(sv[c]) : uint32_t(int32_t(int8_t(sv[c])));
                };
                if (comps == 1)
                    dec[0] = dec[1] = dec[2] = dec[3] = get(0);
                else
                    for (uint32_t c = 0; c < comps; ++c)
                        dec[c] = get(c);
            }
            else if (vl == 3 && vn == 3)
            {
                uint16_t pk;
                std::memcpy(&pk, sv, 2);
                dec[0] = pk & 0x1Fu;
                dec[1] = (pk >> 5) & 0x1Fu;
                dec[2] = (pk >> 10) & 0x1Fu;
                dec[3] = (pk >> 15) & 1u;
            }
            else
                handled = false;
            if (!handled && decoded && !maskEnable && (mode == 0 || mode == 3))
            {
                std::memcpy(dst, sv, std::min(bytesPerVec, 16u)); // the fork's raw copy for invalid formats
                continue;
            }
            const bool canAdd = !(vl == 3 && vn == 3);
            const uint32_t sel = cyclePos > 3 ? 3u : cyclePos;
            for (uint32_t fld = 0; fld < 4; ++fld)
            {
                uint32_t spec = maskEnable ? (vif.mask >> ((sel * 4u + fld) * 2u)) & 3u : 0u;
                if (!decoded && spec == 0)
                    spec = 1;
                uint32_t val = lanes[fld];
                if (spec == 0)
                {
                    if (handled)
                    {
                        val = dec[fld];
                        if (canAdd && (mode == 1 || mode == 2))
                        {
                            val += vif.row[fld];
                            if (mode == 2)
                                vif.row[fld] = val;
                        }
                    }
                }
                else if (spec == 1)
                    val = vif.row[fld];
                else if (spec == 2)
                    val = vif.col[sel];
                else
                    continue;
                lanes[fld] = val;
            }
            std::memcpy(dst, lanes, 16);
        }
    }

    bool Engine::processSend(const uint8_t *data, uint32_t size)
    {
        sendStart.push_back(order.size());
        uint32_t pos = 0;
        while (pos + 4 <= size)
        {
            if (stopped || stopNow())
            {
                stopped = true;
                return false;
            }
            if (vif.pendingImageQwc != 0)
            {
                const uint32_t availQw = (size - pos) / 16u;
                if (availQw == 0)
                    break;
                const uint32_t chunk = std::min(vif.pendingImageQwc, availQw);
                if (!skipToFirstRun)
                {
                    const uint64_t tag = uint64_t(chunk & 0x7FFFu) | (vif.pendingImageQwc == chunk ? (1ull << 15) : 0ull) | (2ull << 58);
                    uint8_t head[16] = {};
                    std::memcpy(head, &tag, 8);
                    directs.emplace_back(directBytes.size(), 16u + chunk * 16u);
                    order.emplace_back(uint8_t(2), uint32_t(directs.size() - 1));
                    directBytes.insert(directBytes.end(), head, head + 16);
                    directBytes.insert(directBytes.end(), data + pos, data + pos + chunk * 16u);
                }
                pos += chunk * 16u;
                vif.pendingImageQwc -= chunk;
                continue;
            }
            const uint32_t cmd = rd32(data + pos);
            pos += 4;
            const uint32_t op = (cmd >> 24) & 0x7Fu, imm = cmd & 0xFFFFu, num = (cmd >> 16) & 0xFFu;
            switch (op)
            {
            case 0x00: continue;                                   // NOP
            case 0x01: vif.cycle = imm; continue;                // STCYCL
            case 0x02:                                             // OFFSET: clears DBF, TOPS = BASE
                vif.ofst = imm & 0x3FFu;
                vif.tops = vif.base & 0x3FFu;
                vif.dbf = false;
                continue;
            case 0x03: vif.base = imm & 0x3FFu; continue;        // BASE
            case 0x04: vif.itops = imm & 0x3FFu; continue;       // ITOP
            case 0x05: vif.mode = imm & 3u; continue;            // STMOD
            case 0x06: case 0x07: continue;                        // MSKPATH3 (GS side), MARK
            case 0x10: case 0x11: case 0x13: continue;             // FLUSHE/FLUSH/FLUSHA: VU1 runs inline, nothing to wait for
            case 0x14: case 0x15: case 0x17:                       // MSCAL / MSCALF / MSCNT
            {
                const uint32_t top = vif.tops & 0x3FFu, itop = vif.itops & 0x3FFu;
                vif.tops = vif.dbf ? (vif.base & 0x3FFu) : ((vif.base + vif.ofst) & 0x3FFu);
                vif.dbf = !vif.dbf;
                skipToFirstRun = false;
                mscnt += op == 0x17 ? 1u : 0u;
                mscalf += op == 0x15 ? 1u : 0u;
                if (mapRun != nullptr)
                    curPart = mapRun(op, imm, pos - 4u); // T5: which figure part this run draws
                runProgram(op == 0x17 ? 0xFFFFFFFFu : imm * 8u, top, itop);
                if (stopped)
                    return false;
                continue;
            }
            case 0x20:                                             // STMASK
                if (pos + 4 > size) return !stopped;
                vif.mask = rd32(data + pos);
                pos += 4;
                continue;
            case 0x30: case 0x31:                                  // STROW / STCOL
                if (pos + 16 > size) return !stopped;
                std::memcpy(op == 0x30 ? vif.row : vif.col, data + pos, 16);
                pos += 16;
                continue;
            case 0x4A:                                             // MPG
            {
                const uint32_t dest = (imm * 8u) & 0x3FFFu, bytes = (num == 0 ? 256u : num) * 8u;
                if (size - pos < bytes)
                    return !stopped;
                if (!skipToFirstRun)
                {
                    const uint32_t first = std::min(bytes, 0x4000u - dest);
                    std::memcpy(code + dest, data + pos, first);
                    if (first < bytes)
                        std::memcpy(code, data + pos + first, bytes - first);
                    codeDirty = true;
                    ++mpgCount;
                }
                pos += bytes;
                continue;
            }
            case 0x50: case 0x51:                                  // DIRECT / DIRECTHL: to the direct queue, never VU1
            {
                uint32_t qw = imm == 0 ? 65536u : imm;
                const uint32_t availQw = (size - pos) / 16u;
                const bool trunc = qw > availQw;
                if (trunc)
                    qw = availQw;
                if (qw > 0 && !skipToFirstRun)
                {
                    divertDirect(data + pos, qw * 16u);
                    const uint32_t pend = pendingImageQwc(data + pos, qw * 16u);
                    if (pend != 0)
                        vif.pendingImageQwc = pend;
                }
                pos += qw * 16u;
                if (trunc)
                    return !stopped;
                continue;
            }
            default:
                break;
            }
            if ((op & 0x60) == 0x60)
            {
                uint32_t used = 0;
                bool trunc = false;
                unpack(cmd, data + pos, size - pos, used, trunc);
                pos += used;
                if (pos > size)
                    return !stopped;
                continue;
            }
            ++unknownCodes; // the fork ignores unknown codes too
        }
        return !stopped;
    }
}
