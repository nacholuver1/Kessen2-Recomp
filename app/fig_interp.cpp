// Interpolated 60 fps pictures, stage 4 preparation (docs/interpolation-progress.md, "Stage 4 plan").
// Finds the figure parts in a flattened VIF1 send, pairs them with the partner frame's parts, blends their matrices
// and writes the result into a copy of the send. Ported from the offline scripts (work/interp/battle/figs/:
// s3_extract.py walker, s3_pairing2.py rule, s5_proto.py blend). Nothing here touches runtime state; the only live
// use is K2_FIG_INTERP=scan (off by default), which measures pairing on the VU1 worker without changing the picture.
#include "fig_interp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace kessen2::figinterp
{
    namespace
    {
        constexpr uint64_t kFnvBasis = 1469598103934665603ull;
        constexpr uint64_t kFnvPrime = 1099511628211ull;

        uint64_t fnv(uint64_t h, const void *data, size_t n)
        {
            const uint8_t *p = static_cast<const uint8_t *>(data);
            for (size_t i = 0; i < n; ++i)
                h = (h ^ p[i]) * kFnvPrime;
            return h;
        }
        template <class T> uint64_t fnvv(uint64_t h, const T &v) { return fnv(h, &v, sizeof(v)); }

        uint32_t rd32(const uint8_t *p)
        {
            uint32_t v;
            std::memcpy(&v, p, 4);
            return v;
        }

        // Payload size of a VIF code, as s1_council.py codes(): -1 for a code this walker does not know.
        long payloadSize(uint32_t op, uint32_t imm, uint32_t num, uint32_t cl, uint32_t wl)
        {
            switch (op)
            {
            case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
            case 0x10: case 0x11: case 0x13: case 0x14: case 0x15: case 0x17:
                return 0;
            case 0x20: return 4;
            case 0x30: case 0x31: return 16;
            case 0x4A: return static_cast<long>(num ? num : 256u) * 8;
            case 0x50: case 0x51: return static_cast<long>(imm ? imm : 65536u) * 16;
            default: break;
            }
            if ((op & 0x60u) != 0x60u)
                return -1;
            const uint32_t vn = (op >> 2) & 3u, vl = op & 3u;
            static const uint32_t kBits[4] = {32, 16, 8, 16};
            const uint32_t bits = (vl == 3u && vn == 3u) ? 16u : (vn + 1u) * kBits[vl];
            const uint32_t w = num ? num : 256u;
            const uint32_t count = cl >= wl ? w : (w / wl) * cl + std::min(w % wl, cl);
            return static_cast<long>((count * ((bits + 7u) / 8u) + 3u) & ~3u);
        }

        // 3x3 helpers on double, row-major.
        using M3 = double[3][3];
        double det3(const M3 a)
        {
            return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                   a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        }
        bool invT3(const M3 a, M3 out) // inverse transpose
        {
            const double d = det3(a);
            if (std::fabs(d) < 1e-30)
                return false;
            out[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) / d;
            out[0][1] = -(a[1][0] * a[2][2] - a[1][2] * a[2][0]) / d;
            out[0][2] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) / d;
            out[1][0] = -(a[0][1] * a[2][2] - a[0][2] * a[2][1]) / d;
            out[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / d;
            out[1][2] = -(a[0][0] * a[2][1] - a[0][1] * a[2][0]) / d;
            out[2][0] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / d;
            out[2][1] = -(a[0][0] * a[1][2] - a[0][2] * a[1][0]) / d;
            out[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / d;
            return true;
        }
        void mul3(const M3 a, const M3 b, M3 out)
        {
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    out[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
        }
        // a = sgn * R * S, R a rotation, S symmetric (Newton iteration, as s5_proto.py polar()).
        bool polar(const M3 a, int &sgn, M3 r, M3 s)
        {
            sgn = det3(a) < 0 ? -1 : 1;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    r[i][j] = sgn * a[i][j];
            for (int it = 0; it < 20; ++it)
            {
                M3 t;
                if (!invT3(r, t))
                    return false;
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        r[i][j] = 0.5 * (r[i][j] + t[i][j]);
            }
            M3 rt, sa;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                {
                    rt[i][j] = r[j][i];
                    sa[i][j] = sgn * a[i][j];
                }
            mul3(rt, sa, s);
            return true;
        }
        struct Quat { double x, y, z, w; };
        Quat toQuat(const M3 m)
        {
            Quat q;
            const double t = m[0][0] + m[1][1] + m[2][2];
            if (t > 0)
            {
                const double s = std::sqrt(t + 1.0) * 2.0;
                q = {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, s / 4.0};
            }
            else if (m[0][0] > m[1][1] && m[0][0] > m[2][2])
            {
                const double s = std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
                q = {s / 4.0, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
            }
            else if (m[1][1] > m[2][2])
            {
                const double s = std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
                q = {(m[0][1] + m[1][0]) / s, s / 4.0, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
            }
            else
            {
                const double s = std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
                q = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, s / 4.0, (m[1][0] - m[0][1]) / s};
            }
            return q;
        }
        void fromQuat(const Quat &q, M3 m)
        {
            const double x = q.x, y = q.y, z = q.z, w = q.w;
            m[0][0] = 1 - 2 * (y * y + z * z); m[0][1] = 2 * (x * y - z * w);     m[0][2] = 2 * (x * z + y * w);
            m[1][0] = 2 * (x * y + z * w);     m[1][1] = 1 - 2 * (x * x + z * z); m[1][2] = 2 * (y * z - x * w);
            m[2][0] = 2 * (x * z - y * w);     m[2][1] = 2 * (y * z + x * w);     m[2][2] = 1 - 2 * (x * x + y * y);
        }
        Quat slerp(Quat a, Quat b, double t, double *angleDeg = nullptr)
        {
            double d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
            if (d < 0)
            {
                b = {-b.x, -b.y, -b.z, -b.w};
                d = -d;
            }
            if (angleDeg)
                *angleDeg = 2.0 * std::acos(std::min(1.0, d)) * 180.0 / 3.14159265358979323846;
            Quat q;
            if (d > 0.9995)
                q = {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z), a.w + t * (b.w - a.w)};
            else
            {
                const double th = std::acos(d), s = std::sin(th);
                const double wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
                q = {wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z, wa * a.w + wb * b.w};
            }
            const double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            return {q.x / n, q.y / n, q.z / n, q.w / n};
        }
        void top3(const float m[16], M3 out)
        {
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    out[i][j] = m[4 * i + j];
        }
        void mul4(const float a[16], const float b[16], float out[16])
        {
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                {
                    double s = 0;
                    for (int k = 0; k < 4; ++k)
                        s += double(a[4 * i + k]) * b[4 * k + j];
                    out[4 * i + j] = static_cast<float>(s);
                }
        }
        bool inv4(const float m[16], float out[16])
        {
            double a[4][8];
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 8; ++j)
                    a[i][j] = j < 4 ? m[4 * i + j] : (j - 4 == i ? 1.0 : 0.0);
            for (int c = 0; c < 4; ++c)
            {
                int p = c;
                for (int r = c + 1; r < 4; ++r)
                    if (std::fabs(a[r][c]) > std::fabs(a[p][c]))
                        p = r;
                if (std::fabs(a[p][c]) < 1e-30)
                    return false;
                for (int j = 0; j < 8; ++j)
                    std::swap(a[c][j], a[p][j]);
                const double d = a[c][c];
                for (int j = 0; j < 8; ++j)
                    a[c][j] /= d;
                for (int r = 0; r < 4; ++r)
                    if (r != c)
                    {
                        const double f = a[r][c];
                        for (int j = 0; j < 8; ++j)
                            a[r][j] -= f * a[c][j];
                    }
            }
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    out[4 * i + j] = static_cast<float>(a[i][j + 4]);
            return true;
        }
    }

    namespace
    {
        // Which uploads of a part are moving bone matrices (the others are constant binds and are never written).
        // A four-bone part that did not get all eight uploads is not understood: nothing of it is written.
        bool isBone(const Part &p, int m)
        {
            if (p.matCount == 8)
                return (m & 1) != 0;
            if (p.fourBone && p.matCount > 1)
                return false;
            return p.matCount != 3 || m != 1;
        }

        // The counters below cost 0.4-0.8 ms of every in-between's deadline, so they have their own switch.
        bool boneCountsOn()
        {
            static const bool on = [] { const char *e = std::getenv("K2_FIG_BONES"); return e && *e && *e != '0'; }();
            return on;
        }

        // One line per 300 patchSend calls (one per in-between unless a control or dump arm is on).
        void logBones(const PatchStats &st)
        {
            static std::atomic<uint64_t> pictures{0}, mixed{0}, figures{0}, holds{0};
            mixed += st.mixedParts;
            figures += st.wouldHoldFigures;
            holds += st.wouldHoldPicture ? 1u : 0u;
            if (++pictures % 300u == 0u)
                std::fprintf(stderr, "[figbones] patches=%llu mixed_parts=%llu would_hold_figures=%llu would_hold_pictures=%llu\n",
                            static_cast<unsigned long long>(pictures.load()), static_cast<unsigned long long>(mixed.load()),
                            static_cast<unsigned long long>(figures.load()), static_cast<unsigned long long>(holds.load()));
        }
    }

    SendScan scanSend(const uint8_t *b, size_t size, const uint8_t *codeIn)
    {
        SendScan out;
        scanSendInto(out, b, size, codeIn);
        return out;
    }

    // Reuses `out`'s storage: a fresh 7-8 MB parts vector per send cost ~1 ms of page faults on the helper thread.
    void scanSendInto(SendScan &out, const uint8_t *b, size_t size, const uint8_t *codeIn)
    {
        out.parts.clear();
        out.cameras.clear();
        out.zeroBlocks.clear();
        out.objects.clear();
        int object = -1;        // index in out.objects of the object whose vertex blocks follow
        out.entry0Runs = 0;
        out.unknownCodes = 0;
        out.truncated = false;
        std::vector<uint8_t> code(codeIn, codeIn + 0x4000);
        uint32_t cl = 1, wl = 1, mode = 0;
        uint64_t prog = 0, progHash = 0;
        bool progStale = true;  // `code` changed (or was never hashed) since progHash was taken
        int part = -1;          // index in out.parts of the part being filled
        uint32_t lastDest = 0, nuv = 0;
        std::vector<uint64_t> countHash; // per part: running hash of the vertex block counts
        if (out.parts.capacity() < size / 1024u)
            out.parts.reserve(size / 1024u); // Part is large: avoid regrowth copies in big sends
        size_t p = 0;
        while (p + 4 <= size)
        {
            const uint32_t c = rd32(b + p);
            p += 4;
            const uint32_t op = (c >> 24) & 0x7Fu, imm = c & 0xFFFFu, num = (c >> 16) & 0xFFu;
            const long sz = payloadSize(op, imm, num, cl, wl);
            if (sz < 0)
            {
                ++out.unknownCodes;
                break;
            }
            if (p + static_cast<size_t>(sz) > size)
            {
                out.truncated = true;
                break;
            }
            const uint8_t *pay = b + p;
            if (op == 0x01)
            {
                cl = (imm & 0xFFu) ? (imm & 0xFFu) : 1u;
                wl = (imm >> 8) ? (imm >> 8) : 1u;
            }
            else if (op == 0x05)
                mode = imm & 3u;
            else if (op == 0x4A)
            {
                const uint32_t at = imm * 8u, n = static_cast<uint32_t>(sz);
                for (uint32_t i = 0; i < n; ++i)
                    code[(at + i) & 0x3FFFu] = pay[i];
                if (at < 0x800u || at + n > 0x4000u)
                    progStale = true; // (conservative) the bytes the program hash covers may have changed
            }
            else if (op == 0x14 || op == 0x15)
            {
                const uint32_t e = imm * 8u;
                if (e == 0u && progStale) // the hash of 0x800 bytes costs ~2 us: 1,500 runs a send were ~all of the scan
                {
                    progHash = fnv(kFnvBasis, code.data(), 0x800) | 1u;
                    progStale = false;
                }
                prog = e == 0u ? progHash : 0u;
                if (prog)
                    ++out.entry0Runs;
                part = -1;
            }
            else if ((op & 0x60u) == 0x60u)
            {
                const uint32_t dest = imm & 0x3FFu, n = num ? num : 256u;
                const bool tops = (imm & 0x8000u) != 0u, masked = (op & 0x10u) != 0u;
                const uint32_t kind = op & 0x6Fu;
                // Any other write over rows 21-24 replaces the matrix: later vertex blocks no longer belong to it.
                // (VU1 data memory wraps at 1024 rows; CL > WL skips rows. TOPS-relative blocks are not followed: draws
                // before such an overwrite used the uploaded matrix, so blending that upload stays right for them.)
                for (uint32_t i = 0; !tops && object >= 0 && i < n; ++i)
                {
                    const uint32_t row = (dest + (cl > wl ? i / wl * cl + i % wl : i)) & 1023u;
                    if (row >= 21u && row <= 24u)
                        object = -1;
                }
                // plain: payload quadwords land in consecutive VU rows as plain floats (no mask, MODE 0, CL == WL: with
                // CL != WL the write cycle skips or fills rows, so payload row k is not destination row k).
                const bool plain = !masked && mode == 0u && cl == wl;
                // VP-first camera candidates: 8 (VP, viewport) to 21 quadwords; patchSend checks the layout.
                if (!tops && dest == 0u && kind == 0x6Cu && n >= 8u && n <= 21u)
                {
                    CameraBlock zb;
                    zb.offset = static_cast<uint32_t>(p);
                    zb.quadwords = std::min<uint32_t>(n, 21u);
                    zb.patchable = plain && sz >= static_cast<long>(zb.quadwords) * 16;
                    const uint32_t avail = std::min<uint32_t>(zb.quadwords, static_cast<uint32_t>(sz / 16));
                    std::memcpy(zb.q, pay, avail * 16u);
                    out.zeroBlocks.push_back(zb);
                }
                if (!tops && dest == 21u && kind == 0x6Cu && n == 4u && sz >= 64)
                {
                    // An object's world matrix (row 21: no figure upload goes there), whatever program ran last.
                    Object ob;
                    ob.matOffset = static_cast<uint32_t>(p);
                    std::memcpy(ob.mat, pay, 64);
                    ob.patchable = plain && sz == 64;
                    ob.label = kFnvBasis;
                    out.objects.push_back(ob);
                    object = static_cast<int>(out.objects.size()) - 1;
                    part = -1;
                }
                else if (!tops && dest == 0u && kind == 0x6Cu && n >= 12u)
                {
                    CameraBlock cam;
                    cam.offset = static_cast<uint32_t>(p);
                    cam.quadwords = std::min<uint32_t>(n, 21u);
                    cam.patchable = plain && sz >= static_cast<long>(cam.quadwords) * 16;
                    const uint32_t avail = std::min<uint32_t>(cam.quadwords, static_cast<uint32_t>(sz / 16));
                    std::memcpy(cam.q, pay, avail * 16u);
                    out.cameras.push_back(cam);
                }
                else if (prog && kind == 0x6Cu && n == 4u && !tops)
                {
                    bool cont = false;
                    if (part >= 0 && out.parts[part].vertexCount == 0 && dest == lastDest + 4u)
                    {
                        const Part &cur = out.parts[part];
                        cont = cur.fourBone ? cur.matCount < 8
                                            : cur.matCount < 3 && (dest == 35u || dest == 39u || dest == 75u || dest == 79u);
                    }
                    object = -1;
                    if (!cont)
                    {
                        out.parts.emplace_back();
                        countHash.push_back(kFnvBasis);
                        part = static_cast<int>(out.parts.size()) - 1;
                        out.parts[part].program = prog;
                        out.parts[part].fourBone = dest == 35u || dest == 75u;
                    }
                    Part &pt = out.parts[part];
                    const uint8_t k = pt.matCount++;
                    pt.matOffset[k] = static_cast<uint32_t>(p);
                    std::memcpy(pt.mat[k], pay, std::min<long>(sz, 64));
                    if (!(plain && sz == 64))
                        pt.patchable = false;
                    lastDest = dest;
                    nuv = 0;
                }
                else if (object >= 0 && tops && kind == 0x68u && sz >= 12)
                {
                    // Block sizes name the mesh; the first vertex of the first block separates equal sizes (the sea's
                    // later vertices move with the waves).
                    Object &ob = out.objects[object];
                    const bool first = ob.label == kFnvBasis;
                    ob.label = fnvv(ob.label, n);
                    if (first)
                        ob.label = fnv(ob.label, pay, 12);
                }
                else if (prog && kind == 0x64u)
                    nuv = n;
                else if (prog && part >= 0 && (kind == 0x68u || (kind == 0x6Cu && tops && nuv && n == nuv)))
                {
                    Part &pt = out.parts[part];
                    const uint32_t k = nuv ? std::min(nuv, n) : n;
                    const uint32_t stride = kind == 0x68u ? 12u : 16u;
                    if (stride == 16u)
                        nuv = 0;
                    countHash[part] = fnvv(countHash[part], k);
                    pt.vertexCount += k;
                    for (uint32_t i = 0; i < k && pt.modelCount < 6 && (i + 1u) * stride <= static_cast<uint32_t>(sz); ++i)
                    {
                        std::memcpy(pt.model[pt.modelCount], pay + i * stride, 12);
                        ++pt.modelCount;
                    }
                }
            }
            p += static_cast<size_t>(sz);
        }
        // Label as s6_contentlabel.py: (matrix count, vertex counts per block, first model vertices); checked one to
        // one with the REF source labels over 50 battle frames (147,940 parts).
        for (size_t i = 0; i < out.parts.size(); ++i)
        {
            Part &pt = out.parts[i];
            uint64_t h = fnvv(kFnvBasis, pt.matCount);
            h = fnvv(h, countHash[i]);
            h = fnv(h, pt.model, sizeof(float) * 3u * pt.modelCount);
            pt.label = h;
        }
    }

    void computeWorld(Part &pt)
    {
        // Two-bone parts: bone 1 is world space (s4_skin*.py). Four-bone parts: the last bone, as measured on the
        // captures (every chunk found its partner with it).
        const float *m = pt.mat[pt.matCount == 8 ? 7 : 0];
        double c[3] = {};
        for (int v = 0; v < pt.modelCount; ++v)
        {
            const float *q = pt.model[v];
            for (int k = 0; k < 3; ++k)
            {
                pt.world[v][k] = q[0] * m[k] + q[1] * m[4 + k] + q[2] * m[8 + k] + m[12 + k];
                c[k] += pt.world[v][k];
            }
        }
        for (int k = 0; k < 3; ++k)
            pt.centroid[k] = pt.modelCount ? static_cast<float>(c[k] / pt.modelCount) : 0.0f;
    }

    std::vector<int> pairParts(const std::vector<Part> &a, const std::vector<Part> &b, float reach, float ratio,
                               PairStats &st)
    {
        auto cellOf = [reach](float v) { return static_cast<int32_t>(std::floor(v / reach)); };
        auto key = [](uint64_t label, uint64_t prog, int32_t x, int32_t y, int32_t z)
        {
            uint64_t h = fnvv(fnvv(kFnvBasis, label), prog);
            h = fnvv(fnvv(fnvv(h, x), y), z);
            return h;
        };
        std::unordered_map<uint64_t, std::vector<int>> grid, bySig;
        grid.reserve(a.size() * 2);
        for (int j = 0; j < static_cast<int>(a.size()); ++j)
        {
            const Part &q = a[j];
            if (!q.modelCount)
                continue;
            grid[key(q.label, q.program, cellOf(q.centroid[0]), cellOf(q.centroid[1]), cellOf(q.centroid[2]))].push_back(j);
            bySig[fnvv(fnvv(kFnvBasis, q.label), q.program)].push_back(j);
        }
        auto mdist = [](const Part &x, const Part &y)
        {
            double s = 0;
            for (int v = 0; v < x.modelCount; ++v)
                s += std::sqrt(double(x.world[v][0] - y.world[v][0]) * (x.world[v][0] - y.world[v][0]) +
                               double(x.world[v][1] - y.world[v][1]) * (x.world[v][1] - y.world[v][1]) +
                               double(x.world[v][2] - y.world[v][2]) * (x.world[v][2] - y.world[v][2]));
            return s / x.modelCount;
        };
        std::vector<int> res(b.size(), -1);
        std::vector<int> claims(a.size(), 0);
        for (int i = 0; i < static_cast<int>(b.size()); ++i)
        {
            const Part &p = b[i];
            ++st.parts;
            if (!p.modelCount)
            {
                ++st.noVertices;
                continue;
            }
            double d1 = std::numeric_limits<double>::infinity(), d2 = d1;
            int j1 = -1;
            const int32_t cx = cellOf(p.centroid[0]), cy = cellOf(p.centroid[1]), cz = cellOf(p.centroid[2]);
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dz = -1; dz <= 1; ++dz)
                    {
                        auto it = grid.find(key(p.label, p.program, cx + dx, cy + dy, cz + dz));
                        if (it == grid.end())
                            continue;
                        for (int j : it->second)
                        {
                            if (a[j].modelCount != p.modelCount)
                                continue;
                            const double d = mdist(p, a[j]);
                            if (d < d1)
                            {
                                d2 = d1;
                                d1 = d;
                                j1 = j;
                            }
                            else if (d < d2)
                                d2 = d;
                        }
                    }
            if (j1 < 0 || d1 > reach)
            {
                ++st.noCandidate;
                continue;
            }
            if (!std::isfinite(d2)) // other copies beyond the grid reach: measure them by centroid (as offline)
            {
                for (int j : bySig[fnvv(fnvv(kFnvBasis, p.label), p.program)])
                    if (j != j1)
                    {
                        const double dx = a[j].centroid[0] - p.centroid[0], dy = a[j].centroid[1] - p.centroid[1],
                                     dz = a[j].centroid[2] - p.centroid[2];
                        d2 = std::min(d2, std::sqrt(dx * dx + dy * dy + dz * dz));
                    }
            }
            if (d2 < ratio * d1)
            {
                ++st.ambiguous;
                continue;
            }
            bool mirror = false;
            for (int m = 0; m < p.matCount && m < a[j1].matCount; ++m)
            {
                M3 x, y;
                top3(p.mat[m], x);
                top3(a[j1].mat[m], y);
                if ((det3(x) < 0) != (det3(y) < 0))
                    mirror = true;
            }
            if (mirror)
            {
                ++st.mirrorMismatch;
                continue;
            }
            res[i] = j1;
            ++claims[j1];
        }
        for (int i = 0; i < static_cast<int>(b.size()); ++i)
            if (res[i] >= 0 && claims[res[i]] > 1)
            {
                res[i] = -1;
                ++st.claimedTwice;
            }
        for (int r : res)
            if (r >= 0)
                ++st.matched;
        return res;
    }

    // Same result as pairParts, field for field, with the 3x3x3 neighbour lookups on a flat open-addressing table
    // (one slot per distinct 64-bit cell key, the part indices of a cell stored contiguously in ascending order) and
    // the part's label/program hash computed once. Candidate order, tie behaviour and the 64-bit key are those of pairParts.
    std::vector<int> pairPartsFlat(const std::vector<Part> &a, const std::vector<Part> &b, float reach, float ratio,
                                   PairStats &st)
    {
        auto cellOf = [reach](float v) { return static_cast<int32_t>(std::floor(v / reach)); };
        auto sigOf = [](const Part &q) { return fnvv(fnvv(kFnvBasis, q.label), q.program); };
        // One multiply-mix per coordinate (the byte-wise FNV over 12 bytes was ~2/3 of this function: 27 lookups per part). The key
        // only addresses the table: candidates are visited in cell order and index order, so the choice of hash cannot change a result.
        auto cellKey = [](uint64_t sig, int32_t x, int32_t y, int32_t z)
        {
            uint64_t h = sig ^ (static_cast<uint64_t>(static_cast<uint32_t>(x)) * 0x9E3779B97F4A7C15ull);
            h = (h ^ (h >> 32)) * 0xBF58476D1CE4E5B9ull ^ (static_cast<uint64_t>(static_cast<uint32_t>(y)) * 0x94D049BB133111EBull);
            h = (h ^ (h >> 29)) * 0xD6E8FEB86659FD93ull ^ (static_cast<uint64_t>(static_cast<uint32_t>(z)) * 0x9E3779B97F4A7C15ull);
            h = (h ^ (h >> 32)) * 0xBF58476D1CE4E5B9ull;
            return h ^ (h >> 29);
        };
        struct Slot
        {
            uint64_t key = 0;
            uint32_t start = 0, count = 0;
            bool used = false;
        };
        size_t cap = 16;
        while (cap < a.size() * 2u + 2u)
            cap <<= 1;
        std::vector<Slot> table(cap);
        const size_t mask = cap - 1;
        auto slotOf = [&](uint64_t key) -> Slot &
        {
            size_t h = static_cast<size_t>(key ^ (key >> 29)) & mask;
            while (table[h].used && table[h].key != key)
                h = (h + 1) & mask;
            return table[h];
        };
        std::vector<uint64_t> keyOf(a.size(), 0);
        std::vector<char> inGrid(a.size(), 0);
        // 95% of the 27 neighbour lookups find no cell: a 64 Kbit filter (8 KB, stays in L1) answers those without touching the table.
        std::vector<uint64_t> occupied(1024, 0);
        auto filterBit = [](uint64_t key) { return static_cast<uint32_t>(key >> 48); };
        for (int j = 0; j < static_cast<int>(a.size()); ++j)
        {
            const Part &q = a[j];
            if (!q.modelCount)
                continue;
            keyOf[j] = cellKey(sigOf(q), cellOf(q.centroid[0]), cellOf(q.centroid[1]), cellOf(q.centroid[2]));
            inGrid[j] = 1;
            Slot &sl = slotOf(keyOf[j]);
            sl.used = true;
            sl.key = keyOf[j];
            ++sl.count;
            occupied[filterBit(keyOf[j]) >> 6] |= 1ull << (filterBit(keyOf[j]) & 63u);
        }
        uint32_t next = 0;
        for (Slot &sl : table)
            if (sl.used)
            {
                sl.start = next;
                next += sl.count;
                sl.count = 0; // refilled below as the write cursor
            }
        std::vector<int> idx(next);
        for (int j = 0; j < static_cast<int>(a.size()); ++j)
            if (inGrid[j])
            {
                Slot &sl = slotOf(keyOf[j]);
                idx[sl.start + sl.count++] = j;
            }
        std::unordered_map<uint64_t, std::vector<int>> bySig; // only the rare "other copies beyond the grid" fallback needs it
        bool bySigBuilt = false;
        auto mdist = [](const Part &x, const Part &y)
        {
            double s = 0;
            for (int v = 0; v < x.modelCount; ++v)
                s += std::sqrt(double(x.world[v][0] - y.world[v][0]) * (x.world[v][0] - y.world[v][0]) +
                               double(x.world[v][1] - y.world[v][1]) * (x.world[v][1] - y.world[v][1]) +
                               double(x.world[v][2] - y.world[v][2]) * (x.world[v][2] - y.world[v][2]));
            return s / x.modelCount;
        };
        std::vector<int> res(b.size(), -1);
        std::vector<int> claims(a.size(), 0);
        for (int i = 0; i < static_cast<int>(b.size()); ++i)
        {
            const Part &p = b[i];
            ++st.parts;
            if (!p.modelCount)
            {
                ++st.noVertices;
                continue;
            }
            double d1 = std::numeric_limits<double>::infinity(), d2 = d1;
            int j1 = -1;
            const uint64_t sig = sigOf(p);
            const int32_t cx = cellOf(p.centroid[0]), cy = cellOf(p.centroid[1]), cz = cellOf(p.centroid[2]);
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dz = -1; dz <= 1; ++dz)
                    {
                        const uint64_t key = cellKey(sig, cx + dx, cy + dy, cz + dz);
                        if (!(occupied[filterBit(key) >> 6] >> (filterBit(key) & 63u) & 1u))
                            continue;
                        size_t h = static_cast<size_t>(key ^ (key >> 29)) & mask;
                        while (table[h].used && table[h].key != key)
                            h = (h + 1) & mask;
                        if (!table[h].used)
                            continue;
                        const Slot &sl = table[h];
                        for (uint32_t k = 0; k < sl.count; ++k)
                        {
                            const int j = idx[sl.start + k];
                            if (a[j].modelCount != p.modelCount)
                                continue;
                            const double d = mdist(p, a[j]);
                            if (d < d1)
                            {
                                d2 = d1;
                                d1 = d;
                                j1 = j;
                            }
                            else if (d < d2)
                                d2 = d;
                        }
                    }
            if (j1 < 0 || d1 > reach)
            {
                ++st.noCandidate;
                continue;
            }
            if (!std::isfinite(d2))
            {
                if (!bySigBuilt)
                {
                    for (int j = 0; j < static_cast<int>(a.size()); ++j)
                        if (a[j].modelCount)
                            bySig[sigOf(a[j])].push_back(j);
                    bySigBuilt = true;
                }
                for (int j : bySig[sig])
                    if (j != j1)
                    {
                        const double dx = a[j].centroid[0] - p.centroid[0], dy = a[j].centroid[1] - p.centroid[1],
                                     dz = a[j].centroid[2] - p.centroid[2];
                        d2 = std::min(d2, std::sqrt(dx * dx + dy * dy + dz * dz));
                    }
            }
            if (d2 < ratio * d1)
            {
                ++st.ambiguous;
                continue;
            }
            bool mirror = false;
            for (int m = 0; m < p.matCount && m < a[j1].matCount; ++m)
            {
                M3 x, y;
                top3(p.mat[m], x);
                top3(a[j1].mat[m], y);
                if ((det3(x) < 0) != (det3(y) < 0))
                    mirror = true;
            }
            if (mirror)
            {
                ++st.mirrorMismatch;
                continue;
            }
            res[i] = j1;
            ++claims[j1];
        }
        for (int i = 0; i < static_cast<int>(b.size()); ++i)
            if (res[i] >= 0 && claims[res[i]] > 1)
            {
                res[i] = -1;
                ++st.claimedTwice;
            }
        for (int r : res)
            if (r >= 0)
                ++st.matched;
        return res;
    }

    bool blendMatrix(const float a[16], const float b[16], float t, float out[16])
    {
        M3 ma, mb, ra, sa, rb, sb;
        int sga, sgb;
        top3(a, ma);
        top3(b, mb);
        if (!polar(ma, sga, ra, sa) || !polar(mb, sgb, rb, sb) || sga != sgb)
            return false;
        M3 r, s, m;
        fromQuat(slerp(toQuat(ra), toQuat(rb), t), r);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                s[i][j] = sa[i][j] + t * (sb[i][j] - sa[i][j]);
        mul3(r, s, m);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                out[4 * i + j] = static_cast<float>(sga * m[i][j]);
        for (int i = 0; i < 4; ++i) // 4th column and the translation row: lerp
            out[4 * i + 3] = a[4 * i + 3] + t * (b[4 * i + 3] - a[4 * i + 3]);
        for (int k = 0; k < 3; ++k)
            out[12 + k] = a[12 + k] + t * (b[12 + k] - a[12 + k]);
        return true;
    }

    bool blendCamera(const CameraBlock &a, const CameraBlock &b, float t, float maxTurnDeg, float maxMove,
                     CameraBlock &out)
    {
        out = b;
        float va[16], vb[16], vpa[16], vpb[16];
        std::memcpy(va, a.q[0], 64);
        std::memcpy(vb, b.q[0], 64);
        std::memcpy(vpa, a.q[4], 64);
        std::memcpy(vpb, b.q[4], 64);
        M3 ra, rb;
        top3(va, ra);
        top3(vb, rb);
        // The view must be rigid (Option C: orthonormal to 1e-7); anything else is not this game's camera block.
        for (const auto *r : {&ra, &rb})
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                {
                    const double d = (*r)[i][0] * (*r)[j][0] + (*r)[i][1] * (*r)[j][1] + (*r)[i][2] * (*r)[j][2];
                    if (std::fabs(d - (i == j ? 1.0 : 0.0)) > 1e-3)
                        return false;
                }
        // Camera position C: C x R + T = 0 (row form) -> C = -T x R^T.
        double ca[3], cb[3];
        for (int k = 0; k < 3; ++k)
        {
            ca[k] = -(va[12] * ra[k][0] + va[13] * ra[k][1] + va[14] * ra[k][2]);
            cb[k] = -(vb[12] * rb[k][0] + vb[13] * rb[k][1] + vb[14] * rb[k][2]);
        }
        double turn = 0;
        M3 r;
        fromQuat(slerp(toQuat(ra), toQuat(rb), t, &turn), r);
        const double move = std::sqrt((cb[0] - ca[0]) * (cb[0] - ca[0]) + (cb[1] - ca[1]) * (cb[1] - ca[1]) +
                                      (cb[2] - ca[2]) * (cb[2] - ca[2]));
        if (!(turn <= maxTurnDeg) || !(move <= maxMove))
            return false; // a cut, or not a rigid view
        double c[3];
        for (int k = 0; k < 3; ++k)
            c[k] = ca[k] + t * (cb[k] - ca[k]);
        float v[16] = {};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                v[4 * i + j] = static_cast<float>(r[i][j]);
        for (int j = 0; j < 3; ++j)
            v[12 + j] = static_cast<float>(-(c[0] * r[0][j] + c[1] * r[1][j] + c[2] * r[2][j]));
        v[15] = vb[15];
        v[3] = vb[3]; v[7] = vb[7]; v[11] = vb[11];
        // P = V^-1 VP per frame (diagonal up to 1e-7, Option C), lerped (the zoom moves), then VP = V P.
        float ia[16], ib[16], pa[16], pb[16], p[16], vp[16];
        if (!inv4(va, ia) || !inv4(vb, ib))
            return false;
        mul4(ia, vpa, pa);
        mul4(ib, vpb, pb);
        for (int i = 0; i < 16; ++i)
            p[i] = pa[i] + t * (pb[i] - pa[i]);
        mul4(v, p, vp);
        std::memcpy(out.q[0], v, 64);
        std::memcpy(out.q[4], vp, 64);
        return true; // viewport (8-11) and lighting/fog (12-20) stay B's: open item in the plan
    }

    namespace
    {
        // Objects are placed in the world, so one that bobs or drifts moves a few units a frame while equal meshes lie
        // thousands apart. A's partner: same mesh, nearly the same turn, within reach, and no other place nearly as close.
        size_t patchObjects(std::vector<uint8_t> &bytes, const SendScan &b, const SendScan &a, float t, PatchStats &st)
        {
            constexpr float kReach = 300.0f, kTurn = 0.2f, kRatio = 2.0f;
            std::unordered_map<uint64_t, std::vector<int>> byLabel;
            // Only uploads the VU receives as written, with a vertex block that names the mesh.
            const auto usable = [](const Object &o)
            {
                return o.patchable && o.label != kFnvBasis &&
                       std::all_of(o.mat, o.mat + 16, [](float v) { return std::isfinite(v); });
            };
            for (size_t i = 0; i < a.objects.size(); ++i)
                if (usable(a.objects[i]))
                    byLabel[a.objects[i].label].push_back(static_cast<int>(i));
            std::vector<const Object *> partner(b.objects.size(), nullptr);
            for (size_t j = 0; j < b.objects.size(); ++j)
            {
                const Object &ob = b.objects[j];
                const auto it = usable(ob) ? byLabel.find(ob.label) : byLabel.end();
                if (it == byLabel.end())
                    continue;
                const Object *best = nullptr;
                float d1 = kReach * kReach, d2 = -1.0f; // squared; d2: the nearest candidate at another matrix
                for (const int i : it->second)
                {
                    const Object &o = a.objects[i];
                    float turn = 0.0f;
                    for (int k = 0; k < 12; ++k)
                        turn = std::max(turn, std::fabs(o.mat[k] - ob.mat[k]));
                    if (!(turn <= kTurn))
                        continue;
                    float d = 0.0f;
                    for (int k = 12; k < 15; ++k)
                        d += (o.mat[k] - ob.mat[k]) * (o.mat[k] - ob.mat[k]);
                    if (best && std::memcmp(best->mat, o.mat, 64) == 0)
                        continue; // the same object drawn twice
                    if (d <= d1)
                    {
                        if (best)
                            d2 = d1;
                        d1 = d;
                        best = &o;
                    }
                    else if (d2 < 0.0f || d < d2)
                        d2 = d;
                }
                if (best && (d2 < 0.0f || d2 > kRatio * kRatio * d1))
                    partner[j] = best;
            }
            // One A placement belongs to one B placement: if two different ones claim it, both stay at B. Draws of the
            // same placement share one blend.
            struct Claim { uint64_t label; const float *from, *to; float m[16]; bool contested, failed; };
            std::vector<Claim> claims;
            std::vector<int> claimOf(b.objects.size(), -1);
            for (size_t j = 0; j < b.objects.size(); ++j)
            {
                if (!partner[j])
                    continue;
                const float *from = partner[j]->mat, *to = b.objects[j].mat;
                size_t c = 0;
                while (c < claims.size() && (claims[c].label != b.objects[j].label || std::memcmp(claims[c].from, from, 64) != 0))
                    ++c;
                if (c == claims.size())
                {
                    Claim claim{b.objects[j].label, from, to, {}, false, false};
                    claim.failed = !blendMatrix(from, to, t, claim.m) ||
                                   !std::all_of(claim.m, claim.m + 16, [](float v) { return std::isfinite(v); });
                    claims.push_back(claim);
                }
                else if (std::memcmp(claims[c].to, to, 64) != 0)
                    claims[c].contested = true;
                claimOf[j] = static_cast<int>(c);
            }
            size_t written = 0;
            for (size_t j = 0; j < b.objects.size(); ++j)
            {
                const Object &ob = b.objects[j];
                const Claim *c = claimOf[j] >= 0 ? &claims[claimOf[j]] : nullptr;
                if (c && !c->contested && std::memcmp(c->from, ob.mat, 64) == 0)
                    continue; // has not moved
                if (!c || c->contested || c->failed || !ob.patchable || ob.matOffset > bytes.size() ||
                    bytes.size() - ob.matOffset < 64)
                {
                    ++st.objectsKept;
                    continue;
                }
                std::memcpy(bytes.data() + ob.matOffset, c->m, 64);
                ++written;
            }
            st.objectsWritten += static_cast<uint32_t>(written);
            return written;
        }
    }

    size_t patchSend(std::vector<uint8_t> &bytes, const SendScan &b, const SendScan &a, const std::vector<int> &pairs,
                     float t, PatchStats &st)
    {
        // Camera first: a cut means no in-between at all.
        // No V-first camera in either send: the camera cannot be blended, and blended figures under B's camera are
        // worse than holding B (T5), so that is a cut as well.
        CameraBlock cam;
        const bool haveCam = !a.cameras.empty() && !b.cameras.empty();
        if (!haveCam || !blendCamera(a.cameras[0], b.cameras[0], t, 20.0f, 400.0f, cam))
        {
            st.cut = true;
            return 0;
        }
        // Every write is checked against the buffer (a scan of another send, or a resized buffer, writes nothing there).
        auto fits = [&bytes](uint32_t off, size_t len) { return off <= bytes.size() && bytes.size() - off >= len; };
        // Keyed by B's full 64 matrix bytes (a bone shared by several parts, rigid and skinned, gets one result).
        // A flat table, not std::unordered_map: this runs between the next send and the in-between's deadline.
        using Key = std::array<uint8_t, 64>;
        auto keyOf = [](const float m[16])
        {
            Key k;
            std::memcpy(k.data(), m, 64);
            return k;
        };
        struct Entry { float m[16]; Key key, from; bool conflict, failed; };
        size_t bones = 0;
        for (const Part &pt : b.parts)
            bones += static_cast<size_t>(pt.matCount);
        size_t cap = 16;
        while (cap < bones * 2u)
            cap <<= 1;
        std::vector<uint32_t> slots(cap, 0u); // entry index + 1; 0 = empty
        std::vector<Entry> entries;
        entries.reserve(bones);
        // The slot holding k, or the empty one where it goes. The table is never more than half full.
        auto slotOf = [&](const Key &k) -> uint32_t &
        {
            uint64_t h = kFnvBasis;
            for (int w = 0; w < 8; ++w)
            {
                uint64_t v;
                std::memcpy(&v, k.data() + w * 8, 8);
                h = (h ^ v) * 0x9E3779B97F4A7C15ull;
                h ^= h >> 29;
            }
            size_t i = static_cast<size_t>(h) & (cap - 1u);
            while (slots[i] != 0u && entries[slots[i] - 1u].key != k)
                i = (i + 1u) & (cap - 1u);
            return slots[i];
        };
        for (size_t i = 0; i < b.parts.size() && i < pairs.size(); ++i)
        {
            if (pairs[i] < 0 || static_cast<size_t>(pairs[i]) >= a.parts.size())
                continue;
            const Part &pb = b.parts[i], &pa = a.parts[pairs[i]];
            for (int m = 0; m < pb.matCount && m < pa.matCount; ++m)
            {
                if (!isBone(pb, m))
                    continue; // a constant bind
                const Key k = keyOf(pb.mat[m]), from = keyOf(pa.mat[m]);
                uint32_t &slot = slotOf(k);
                if (slot != 0u)
                {
                    Entry &seen = entries[slot - 1u];
                    if (seen.from != from)
                        seen.conflict = true;
                    continue;
                }
                Entry e{};
                e.key = k;
                e.from = from;
                e.failed = !blendMatrix(pa.mat[m], pb.mat[m], t, e.m);
                entries.push_back(e);
                slot = static_cast<uint32_t>(entries.size());
            }
        }
        size_t written = 0;
        for (const Part &pb : b.parts)
            for (int m = 0; m < pb.matCount; ++m)
            {
                if (!isBone(pb, m))
                    continue;
                const uint32_t slot = slotOf(keyOf(pb.mat[m]));
                const Entry *e = slot != 0u ? &entries[slot - 1u] : nullptr;
                if (!e)
                    ++st.keptUnpaired;
                else if (e->conflict)
                    ++st.keptConflict;
                else if (e->failed)
                    ++st.keptBlendFailed;
                else if (!pb.patchable || !fits(pb.matOffset[m], 64))
                    ++st.keptNotPatchable;
                else
                {
                    std::memcpy(bytes.data() + pb.matOffset[m], e->m, 64);
                    ++written;
                }
            }
        st.matricesWritten += static_cast<uint32_t>(written);
        // Count only (no change to the picture): how often would "hold every figure that is not fully blended" act?
        // Figures = parts joined by shared bone bytes.
        if (boneCountsOn())
        {
            std::vector<int> root(b.parts.size());
            for (size_t i = 0; i < root.size(); ++i)
                root[i] = static_cast<int>(i);
            auto find = [&root](int i)
            {
                while (root[i] != i)
                    i = root[i] = root[root[i]];
                return i;
            };
            std::vector<int> owner(entries.size(), -1); // by entry; bones without one are joined below
            std::map<Key, int> loose;
            std::vector<uint8_t> partial(b.parts.size(), 0);
            for (size_t i = 0; i < b.parts.size(); ++i)
            {
                const Part &pb = b.parts[i];
                int bones = 0, done = 0;
                for (int m = 0; m < pb.matCount; ++m)
                {
                    if (!isBone(pb, m))
                        continue;
                    ++bones;
                    const Key k = keyOf(pb.mat[m]);
                    const uint32_t slot = slotOf(k);
                    const Entry *e = slot != 0u ? &entries[slot - 1u] : nullptr;
                    if (e && !e->conflict && !e->failed && pb.patchable && fits(pb.matOffset[m], 64))
                        ++done;
                    int &first = e ? owner[slot - 1u] : loose.emplace(k, -1).first->second;
                    if (first < 0)
                        first = static_cast<int>(i);
                    else
                        root[find(static_cast<int>(i))] = find(first);
                }
                if (done != 0 && done != bones)
                    ++st.mixedParts;
                partial[i] = pb.vertexCount != 0u && (bones == 0 || done != bones);
            }
            std::vector<uint8_t> held(b.parts.size(), 0), detailed(b.parts.size(), 0);
            for (size_t i = 0; i < b.parts.size(); ++i)
            {
                const int r = find(static_cast<int>(i));
                held[r] |= partial[i];
                detailed[r] |= b.parts[i].fourBone;
            }
            for (size_t i = 0; i < b.parts.size(); ++i)
                if (held[i])
                {
                    ++st.wouldHoldFigures;
                    if (detailed[i])
                        st.wouldHoldPicture = true;
                }
            logBones(st);
        }
        const size_t objects = patchObjects(bytes, b, a, t, st);
        for (const CameraBlock &c : b.cameras)
            if (c.patchable && fits(c.offset, 128) && std::memcmp(c.q[0], b.cameras[0].q[0], 128) == 0)
            {
                std::memcpy(bytes.data() + c.offset, cam.q[0], 128);
                ++st.camerasWritten;
            }
        // VP-first blocks at address 0 (the figure program's camera: VP, then viewport): a block whose rows 0-3 equal
        // B's VP and rows 4-7 B's viewport gets the blended VP. Rows after them stay B's (the viewport does not move).
        for (const CameraBlock &z : b.zeroBlocks)
            if (z.patchable && z.quadwords >= 8u && fits(z.offset, 64) && std::memcmp(z.q[0], b.cameras[0].q[4], 64) == 0 &&
                std::memcmp(z.q[4], b.cameras[0].q[8], 64) == 0)
            {
                std::memcpy(bytes.data() + z.offset, cam.q[4], 64);
                ++st.vpFirstWritten;
            }
        return written + objects; // 0 tells the replay there is nothing to blend
    }

    // ---- K2_FIG_INTERP=scan: live measurement on the VU1 worker ------------------------------------------------------
    int mode()
    {
        static const int m = []
        {
            const char *v = std::getenv("K2_FIG_INTERP");
            if (!v || !*v || std::strcmp(v, "0") == 0)
                return 0;
            if (std::strcmp(v, "scan") == 0)
                return 1;
            if (std::strcmp(v, "replay-shadow") == 0) // stage 5 R2: VU1 replays on the worker, nothing sent to kzgs
                return 2;
            std::cerr << "[figinterp] unknown K2_FIG_INTERP=" << v << " (known: scan, replay-shadow): off" << std::endl;
            return 0;
        }();
        return m;
    }

    namespace
    {
        struct Frame
        {
            std::vector<Part> parts;
            uint32_t sends = 0, cameras = 0;
        };
        Frame g_prev, g_cur;
        bool g_haveCur = false, g_havePrev = false;
        PairStats g_pairSum;
        uint64_t g_frames = 0, g_sends = 0, g_unknown = 0, g_truncated = 0;
        double g_scanMs = 0, g_pairMs = 0, g_scanMax = 0, g_pairMax = 0;
        // T3 per-frame cost on the worker: the scans of one frame's sends plus the pairing done when it closes.
        double g_frameScanMs = 0, g_frameMax = 0, g_frameMaxSincePrint = 0;
        uint64_t g_framesTimed = 0;
        double g_frameSum = 0;
        std::map<uint64_t, uint64_t> g_programs;
        std::chrono::steady_clock::time_point g_lastPrint{};
        std::mutex g_statsMutex;
        std::string g_statsLine = "[figinterp] off";

        double msSince(std::chrono::steady_clock::time_point t0)
        {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }

        void closeFrame()
        {
            // Timed as a whole: the pairing and the hand-over of the frame (freeing the older frame's parts), all of it
            // worker time the runtime would spend (T3; Fable review 8).
            const auto t0 = std::chrono::steady_clock::now();
            const bool paired = g_havePrev;
            if (paired)
                pairParts(g_prev.parts, g_cur.parts, 100.0f, 2.0f, g_pairSum);
            ++g_frames;
            g_prev = std::move(g_cur);
            g_havePrev = true;
            g_cur = Frame{};
            const double ms = msSince(t0);
            if (paired)
            {
                g_pairMs += ms;
                g_pairMax = std::max(g_pairMax, ms);
                const double frameMs = g_frameScanMs + ms; // timed only once a pairing ran (frames 2 on)
                g_frameSum += frameMs;
                ++g_framesTimed;
                g_frameMax = std::max(g_frameMax, frameMs);
                g_frameMaxSincePrint = std::max(g_frameMaxSincePrint, frameMs);
            }
            g_frameScanMs = 0;
        }

        void maybePrint()
        {
            const auto now = std::chrono::steady_clock::now();
            if (g_lastPrint.time_since_epoch().count() == 0)
                g_lastPrint = now;
            if (now - g_lastPrint < std::chrono::seconds(5))
                return;
            g_lastPrint = now;
            const PairStats &s = g_pairSum;
            const double withV = s.parts > s.noVertices ? double(s.parts - s.noVertices) : 1.0;
            char line[768];
            std::snprintf(line, sizeof(line),
                          "[figinterp] frames=%llu sends=%llu parts=%u matched=%.1f%% (of parts with vertices) "
                          "no_vertices=%u no_candidate=%u ambiguous=%u claimed_twice=%u mirror=%u unknown_codes=%llu "
                          "truncated=%llu programs=%zu scan_ms_avg=%.2f max=%.2f pair_ms_avg=%.2f max=%.2f "
                          "| matched_n=%u with_vertices=%u frames_timed=%llu frame_ms_sum=%.3f frame_ms_max=%.3f "
                          "frame_ms_max_5s=%.3f",
                          static_cast<unsigned long long>(g_frames), static_cast<unsigned long long>(g_sends), s.parts,
                          100.0 * s.matched / withV, s.noVertices, s.noCandidate, s.ambiguous, s.claimedTwice,
                          s.mirrorMismatch, static_cast<unsigned long long>(g_unknown),
                          static_cast<unsigned long long>(g_truncated), g_programs.size(),
                          g_frames ? g_scanMs / g_frames : 0.0, g_scanMax, g_frames > 1 ? g_pairMs / (g_frames - 1) : 0.0,
                          g_pairMax, s.matched, s.parts - s.noVertices,
                          static_cast<unsigned long long>(g_framesTimed), g_frameSum, g_frameMax, g_frameMaxSincePrint);
            g_frameMaxSincePrint = 0;
            std::cerr << line << std::endl;
            std::lock_guard<std::mutex> lock(g_statsMutex);
            g_statsLine = line;
        }
    }

    void onWorkerSend(const uint8_t *bytes, size_t size, const uint8_t *code)
    {
        if (mode() != 1 || bytes == nullptr || code == nullptr)
            return;
        // Frame boundary as the offline extractor (s3_extract.py): a send of at least 100 KB starts a draw list.
        // Stage 4 proper takes the boundary from the GS side (plan: "Frame boundary"), not from this rule.
        if (size >= 100000u && g_haveCur)
            closeFrame();
        g_haveCur = true;
        const auto t0 = std::chrono::steady_clock::now();
        SendScan s = scanSend(bytes, size, code);
        for (Part &p : s.parts)
        {
            computeWorld(p);
            ++g_programs[p.program];
        }
        ++g_sends;
        g_unknown += s.unknownCodes;
        g_truncated += s.truncated ? 1u : 0u;
        g_cur.sends += 1;
        g_cur.cameras += static_cast<uint32_t>(s.cameras.size());
        g_cur.parts.insert(g_cur.parts.end(), std::make_move_iterator(s.parts.begin()),
                           std::make_move_iterator(s.parts.end()));
        s = SendScan{}; // free the scan's buffers inside the timed region
        const double ms = msSince(t0); // scan, world matrices and the append to the frame (Fable review 8)
        g_scanMs += ms;
        g_frameScanMs += ms;
        g_scanMax = std::max(g_scanMax, ms);
        maybePrint();
    }

    std::string stats()
    {
        std::lock_guard<std::mutex> lock(g_statsMutex);
        return g_statsLine;
    }
}
