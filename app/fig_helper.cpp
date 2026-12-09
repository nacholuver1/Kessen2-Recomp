// R2-3 staged helper (see fig_helper.h). Runs the stage-4 functions of fig_interp.cpp on its own thread.
#include "fig_helper.h"

#include <chrono>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <vector>
#include <cstdlib>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace kessen2::fighelper
{
    namespace
    {
        double msBetween(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
        {
            return std::chrono::duration<double, std::milli>(b - a).count();
        }
    }

    BufPool::~BufPool()
    {
        Node *n = returned_.exchange(nullptr);
        while (n)
        {
            Node *next = n->next;
            delete n;
            n = next;
        }
        for (Node *l : local_)
            delete l;
    }

    void BufPool::giveBack(Node *n)
    {
        Node *head = returned_.load(std::memory_order_relaxed);
        do
            n->next = head;
        while (!returned_.compare_exchange_weak(head, n, std::memory_order_release, std::memory_order_relaxed));
    }

    Buf BufPool::acquire()
    {
        if (local_.empty())
        {
            Node *n = returned_.exchange(nullptr, std::memory_order_acquire);
            while (n)
            {
                Node *next = n->next;
                local_.push_back(n);
                n = next;
            }
        }
        Node *node;
        if (local_.empty())
        {
            node = new Node;
            created_.fetch_add(1, std::memory_order_relaxed);
        }
        else
        {
            node = local_.back();
            local_.pop_back();
        }
        return Buf(&node->data, [this, node](Bytes *) { giveBack(node); });
    }

    Helper::Helper() = default;

    Helper::~Helper()
    {
        stop();
        delete in_.exchange(nullptr);
        delete out_.exchange(nullptr);
        for (Job *j = jobsReturned_.exchange(nullptr); j;)
        {
            Job *n = j->nextFree;
            delete j;
            j = n;
        }
        for (Job *j : jobsLocal_)
            delete j;
    }

    void Helper::releaseJob(Job *j)
    {
        j->bytes.reset(); // drop the buffer reference before the job waits in the pool
        Job *head = jobsReturned_.load(std::memory_order_relaxed);
        do
            j->nextFree = head;
        while (!jobsReturned_.compare_exchange_weak(head, j, std::memory_order_release, std::memory_order_relaxed));
    }

    Job *Helper::acquireJob()
    {
        if (jobsLocal_.empty())
            for (Job *j = jobsReturned_.exchange(nullptr, std::memory_order_acquire); j;)
            {
                Job *n = j->nextFree;
                jobsLocal_.push_back(j);
                j = n;
            }
        if (jobsLocal_.empty())
            return new Job;
        Job *j = jobsLocal_.back();
        jobsLocal_.pop_back();
        return j;
    }

    uint64_t nowNs()
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    int currentCpu()
    {
#ifdef _WIN32
        return static_cast<int>(GetCurrentProcessorNumber());
#else
        return -1;
#endif
    }

    bool sampleCpuLoad(CpuLoad &out)
    {
#ifdef _WIN32
        struct Perf { LARGE_INTEGER idle, kernel, user, dpc, interrupt; ULONG count; };
        using Fn = LONG(NTAPI *)(ULONG, PVOID, ULONG, PULONG);
        static const Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation")));
        if (!fn)
            return false;
        Perf p[64];
        ULONG ret = 0;
        const uint32_t n = std::min<uint32_t>(64u, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
        if (fn(8, p, static_cast<ULONG>(sizeof(Perf) * n), &ret) != 0 || ret < sizeof(Perf) * n)
            return false;
        out.n = n;
        for (uint32_t i = 0; i < n; ++i)
        {
            out.idle[i] = static_cast<uint64_t>(p[i].idle.QuadPart);
            out.total[i] = static_cast<uint64_t>(p[i].kernel.QuadPart) + static_cast<uint64_t>(p[i].user.QuadPart); // kernel includes idle
        }
        return true;
#else
        (void)out;
        return false;
#endif
    }

    int siblingOf(int cpu)
    {
#ifdef _WIN32
        static const std::vector<int> sib = []
        {
            std::vector<int> v(64, -1);
            DWORD len = 0;
            GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
            std::vector<uint8_t> buf(len);
            if (len && GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len))
                for (DWORD off = 0; off < len;)
                {
                    const auto *e = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(buf.data() + off);
                    if (e->Relationship == RelationProcessorCore && e->Processor.GroupCount >= 1 && e->Processor.GroupMask[0].Group == 0)
                    {
                        const KAFFINITY m = e->Processor.GroupMask[0].Mask;
                        for (int a = 0; a < 64; ++a)
                            for (int b = 0; b < 64; ++b)
                                if (a != b && (m >> a & 1u) && (m >> b & 1u))
                                    v[static_cast<size_t>(a)] = b;
                    }
                    off += e->Size;
                }
            return v;
        }();
        return cpu >= 0 && cpu < 64 ? sib[static_cast<size_t>(cpu)] : -1;
#else
        (void)cpu;
        return -1;
#endif
    }

    double cpuBusy(const CpuLoad &a, const CpuLoad &b, int cpu)
    {
        if (cpu < 0 || static_cast<uint32_t>(cpu) >= a.n || a.n != b.n)
            return -1;
        const double t = static_cast<double>(b.total[cpu] - a.total[cpu]);
        return t > 0 ? 1.0 - static_cast<double>(b.idle[cpu] - a.idle[cpu]) / t : -1;
    }

    uint32_t l1KernelNs()
    {
        volatile uint64_t sink = 0;
        const uint64_t t0 = nowNs();
        uint64_t x = 88172645463325252ull;
        for (int i = 0; i < 150000; ++i) // dependent integer chain, a few registers: nothing leaves L1
        {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
        }
        sink = x;
        (void)sink;
        return static_cast<uint32_t>(nowNs() - t0);
    }

    double threadCycleRate()
    {
#ifdef _WIN32
        static const double cyclesPerNs = []
        {
            double best = 0; // the highest of three 7 ms spins: a preemption only lowers a rate
            for (int i = 0; i < 3; ++i)
            {
                ULONG64 c0 = 0, c1 = 0;
                QueryThreadCycleTime(GetCurrentThread(), &c0);
                const uint64_t t0 = nowNs();
                while (nowNs() - t0 < 7000000ull)
                {
                }
                QueryThreadCycleTime(GetCurrentThread(), &c1);
                best = std::max(best, double(c1 - c0) / double(nowNs() - t0));
            }
            return best;
        }();
        return cyclesPerNs;
#else
        return 1.0;
#endif
    }

    uint64_t threadCpuNs()
    {
#ifdef _WIN32
        const double cyclesPerNs = threadCycleRate();
        if (!(cyclesPerNs > 0.0))
            return 0;
        ULONG64 c = 0;
        QueryThreadCycleTime(GetCurrentThread(), &c);
        return static_cast<uint64_t>(double(c) / cyclesPerNs);
#else
        return 0;
#endif
    }

    void Helper::start()
    {
        if (th_.joinable())
            return;
        stop_.store(false);
        th_ = std::thread([this] { run(); });
    }

    void Helper::stop()
    {
        if (!th_.joinable())
            return;
        stop_.store(true, std::memory_order_release);
        wake_.fetch_add(1, std::memory_order_release);
        wake_.notify_one();
        th_.join();
        prevScan_ = figinterp::SendScan{};
        prevBytes_.reset();
        prevCopy_.reset();
        prevCopy0_.reset();
        havePrev_ = false;
    }

    Counters Helper::counters() const
    {
        Counters c = n_;
        c.displaced = displaced_.load();
        return c;
    }

    void Helper::submit(Job *job)
    {
        busy_.fetch_add(1, std::memory_order_relaxed);
        Job *old = in_.exchange(job, std::memory_order_acq_rel);
        if (old)
        {
            displaced_.fetch_add(1, std::memory_order_relaxed);
            busy_.fetch_sub(1, std::memory_order_relaxed);
            releaseJob(old); // recycled: no allocation or free on the worker
        }
        wake_.fetch_add(1, std::memory_order_release);
        wake_.notify_one();
    }

    std::unique_ptr<Result> Helper::take()
    {
        return std::unique_ptr<Result>(out_.exchange(nullptr, std::memory_order_acq_rel));
    }

    void Helper::drainForTest()
    {
        while (busy_.load(std::memory_order_acquire) != 0)
            std::this_thread::yield();
    }

    void Helper::run()
    {
        if (timingOn_)
        {
            threadCpuNs(); // calibrate before the first job
            std::fprintf(stderr, "[e2t] cycles_per_ns=%.4f\n", threadCycleRate());
        }
        for (;;)
        {
            const uint32_t w = wake_.load(std::memory_order_acquire);
            Job *j = in_.exchange(nullptr, std::memory_order_acq_rel);
            if (!j)
            {
                if (stop_.load(std::memory_order_acquire))
                    return;
                wake_.wait(w);
                continue;
            }
            process(j);
            releaseJob(j);
            busy_.fetch_sub(1, std::memory_order_release);
        }
    }

    void Helper::process(Job *job)
    {
        using clk = std::chrono::steady_clock;
        ++n_.jobs;
        const uint64_t startNs = timingOn_ ? nowNs() : 0u, cpu0 = timingOn_ ? threadCpuNs() : 0u;
        CpuLoad load0, load1;
        int cpuA = -1;
        uint32_t kernNs = 0;
        if (timingOn_)
        {
            cpuA = currentCpu();
            kernNs = l1KernelNs();
            sampleCpuLoad(load0);
        }
        const auto t0 = clk::now();
        figinterp::SendScan scan = std::move(spareScan_);
        figinterp::scanSendInto(scan, job->bytes->data(), job->bytes->size(), job->code.data());
        for (auto &p : scan.parts)
            figinterp::computeWorld(p);
        const auto t1 = clk::now();
        const double scanMs = msBetween(t0, t1);
        if (scan.truncated || scan.unknownCodes)
            ++n_.scanTruncated;
        n_.scanMsSum += scanMs;
        n_.scanMsMax = std::max(n_.scanMsMax, scanMs);

        bool pair = havePrev_ && prevSeq_ + 1 == job->seq;
#ifdef FIGHELPER_MUTANT_PAIR_ACROSS_GAP
        pair = havePrev_;
#endif
        if (havePrev_ && !pair)
            ++n_.gaps;
        if (pair)
        {
            ++n_.pairs;
            auto r = std::make_unique<Result>();
            r->seq = prevSeq_;
            r->source = prevBytes_;
            r->submitNs = job->submitNs;
            r->scanMs = scanMs;
            const auto p0 = clk::now();
            // A = the partner N+1 (this job), B = N (the previous send, which gets replayed).
            std::vector<int> pairs = figinterp::pairPartsFlat(scan.parts, prevScan_.parts, 100.0f, 2.0f, r->pairs);
            const auto p1 = clk::now();
            if (!prevCopy_)
            {
                ++n_.precopyMissed;
                prevCopy_ = patch_.acquire();
                *prevCopy_ = *prevBytes_;
            }
#ifdef FIGHELPER_MUTANT_PATCH_ORIGINAL
            Bytes &target = *prevBytes_; // writes into the shared original: must be caught
            r->written = figinterp::patchSend(target, prevScan_, scan, pairs, 0.5f, r->patch);
            r->patched = prevBytes_;
#else
            r->written = figinterp::patchSend(*prevCopy_, prevScan_, scan, pairs, 0.5f, r->patch);
            r->patched = std::move(prevCopy_);
#endif
            if (controlT0_)
            {
                if (!prevCopy0_)
                {
                    prevCopy0_ = patch_.acquire();
                    *prevCopy0_ = *prevBytes_;
                }
                figinterp::PatchStats ps0;
                figinterp::patchSend(*prevCopy0_, prevScan_, scan, pairs, 1.0f, ps0);
                r->patched0 = std::move(prevCopy0_);
            }
            const auto p2 = clk::now();
            r->pairMs = msBetween(p0, p1);
            r->patchMs = msBetween(p1, p2);
            if (r->patch.cut)
                ++n_.cuts;
            r->readyNs = nowNs();
            if (timingOn_)
            {
                r->startNs = startNs;
                r->cpuA = cpuA;
                r->cpuB = currentCpu();
                r->kernNs = kernNs;
                if (sampleCpuLoad(load1))
                {
                    r->sibCpu = siblingOf(cpuA);
                    r->sibBusy = static_cast<float>(cpuBusy(load0, load1, r->sibCpu));
                    r->selfBusy = static_cast<float>(cpuBusy(load0, load1, cpuA));
                }
                r->cpuNs = threadCpuNs() - cpu0;
            }
            n_.pairMsSum += r->pairMs;
            n_.pairMsMax = std::max(n_.pairMsMax, r->pairMs);
            n_.patchMsSum += r->patchMs;
            n_.patchMsMax = std::max(n_.patchMsMax, r->patchMs);
            const double chain = r->readyNs > job->submitNs ? double(r->readyNs - job->submitNs) / 1e6 : 0.0;
            n_.chainMsSum += chain;
            n_.chainMsMax = std::max(n_.chainMsMax, chain);
            ++n_.published;
            if (logOn_)
                log_.push_back({r->seq, r->submitNs, r->readyNs, float(r->scanMs), float(r->pairMs), float(r->patchMs),
                                static_cast<uint8_t>(r->patch.cut ? 1 : 0)});
            Result *old = out_.exchange(r.release(), std::memory_order_acq_rel);
            if (old)
            {
                ++n_.resultsDropped;
                delete old;
            }
        }
        // Idle-time work: this send becomes the previous one, and its private patch copy is made now.
        spareScan_ = std::move(prevScan_); // its storage is the next scan's
        prevScan_ = std::move(scan);
        prevBytes_ = job->bytes;
        prevSeq_ = job->seq;
        havePrev_ = true;
        prevCopy_.reset();
        prevCopy_ = patch_.acquire();
        *prevCopy_ = *prevBytes_;
        prevCopy0_.reset();
        if (controlT0_)
        {
            prevCopy0_ = patch_.acquire();
            *prevCopy0_ = *prevBytes_;
        }
    }
}
