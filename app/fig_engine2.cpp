#include "fig_engine2.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace kessen2::figengine2
{
    namespace
    {
        using InitFn = bool (*)(const char **, uint64_t);
        using ReplayFn = const figreplay::Engine *(*)(const figreplay::Snapshot *, const uint8_t *, uint32_t, uint32_t,
                                                      const std::atomic<bool> *, bool *);
        // fig_replay types cross the DLL boundary: both sides must be built from the same layout.
        constexpr uint64_t kAbi = (1ull << 48) | (uint64_t(sizeof(figreplay::Engine)) << 24) | sizeof(figreplay::Snapshot);
        constexpr uint64_t kJobLimitNs = 50000000ull;   // watchdog: one patched replay (not the helper wait or the check)
        constexpr uint64_t kStallLimitNs = 1000000000ull; // watchdog: no progress while a job is running
        constexpr uint64_t kMissLimit = 30;              // watchdog: this many pictures in a row not drawn (about 1 s)
        constexpr uint64_t kWarmupDraws = 8;            // first drawn in-betweens compile their programs: not held to kJobLimitNs
        constexpr uint64_t kPeriodNs = 33366700ull;     // one game frame: a later result is a missed deadline

        struct Job
        {
            uint64_t frame = 0, seq = 0, liveHash = 0, liveKicks = 0, submitNs = 0;
            uint32_t fbrst = 0;
            bool hashed = false;
            figreplay::Snapshot pre;
            fighelper::Buf bytes;
        };

        // K2_FIG_E2_TIMING=<bytes> (diagnostic, off by default): one line per job whose send is at least that big. Times
        // are ms after the submit ('-' = that step did not happen). A line waits for its deadline, the frame's middle
        // vsync: mid '-' = none ran by two jobs later, or by the exit or a fallback. Engine thread only.
        struct Timing
        {
            bool open = false;
            uint64_t frame = 0, bytes = 0, submitNs = 0, helperNs = 0, startNs = 0, endNs = 0, job = 0;
            uint64_t hSubNs = 0, hStartNs = 0, hCpuNs = 0, rCpuNs = 0, seq = 0;
            double hScan = -1, hPair = -1, hPatch = -1, hSib = -1, hSelf = -1; int hCpuA = -1, hCpuB = -1, hSibCpu = -1; uint32_t hKern = 0, rCpuA = 0, rCpuB = 0; // helper probes, replay CPUs // the helper's stage times for this pair // helper job submit and start, helper and replay thread CPU
        };
        Timing g_timing[4]; // by job number; g_now is the running job's record
        Timing *g_now = nullptr;
        uint64_t timingMin()
        {
            static const uint64_t v = []
            {
                const char *e = std::getenv("K2_FIG_E2_TIMING");
                return e ? std::strtoull(e, nullptr, 10) : 0ull;
            }();
            return v;
        }
        // Prints the records whose deadline is known or at least two jobs old; all of them when `all`.
        void printTimings(uint64_t job, bool all)
        {
            for (Timing &t : g_timing)
            {
                if (!t.open)
                    continue;
                const uint64_t mid = figpresent::middleVsyncNs(t.frame);
                if (!all && mid == 0u && job < t.job + 2u)
                    continue;
                t.open = false;
                char v[4][24];
                const uint64_t ns[4] = {t.helperNs, t.startNs, t.endNs, mid};
                for (int i = 0; i < 4; ++i)
                    if (ns[i])
                        std::snprintf(v[i], sizeof v[i], "%.2f", (double(ns[i]) - double(t.submitNs)) / 1e6);
                    else
                        std::snprintf(v[i], sizeof v[i], "-");
                char line[600];
                // hsub/hstart: helper job submitted / begun, ms after the engine2 submit; hcpu, rcpu: thread CPU ms of the
                // helper's pair and of the replay (wall minus these = not running).
                std::snprintf(line, sizeof line,
                              "[e2t] frame=%llu kb=%llu helper=%s start=%s end=%s mid=%s hsub=%.2f hstart=%.2f hcpu=%.2f rcpu=%.2f seq=%llu hscan=%.2f hpair=%.2f hpatch=%.2f hcpuA=%d hcpuB=%d sibcpu=%d sibbusy=%.2f selfbusy=%.2f kern=%u rcpuA=%u rcpuB=%u",
                              (unsigned long long)t.frame, (unsigned long long)(t.bytes / 1024u), v[0], v[1], v[2], v[3],
                              t.hSubNs ? (double(t.hSubNs) - double(t.submitNs)) / 1e6 : -1.0,
                              t.hStartNs ? (double(t.hStartNs) - double(t.submitNs)) / 1e6 : -1.0, double(t.hCpuNs) / 1e6,
                              double(t.rCpuNs) / 1e6, (unsigned long long)t.seq, t.hScan, t.hPair, t.hPatch, t.hCpuA, t.hCpuB, t.hSibCpu, t.hSib, t.hSelf, t.hKern, t.rCpuA, t.rCpuB);
                std::cerr << line << std::endl;
            }
        }

        // All state is leaked on purpose: a stuck engine thread must stay valid at exit.
        struct State
        {
            std::mutex m;
            std::condition_variable cv;
            std::unique_ptr<Job> pending, spare[2];
            bool quit = false, initDone = false, initOk = false, exited = false;
            std::atomic<bool> stopJob{false}, failed{false};
            std::atomic<uint64_t> runningSince{0};
            std::thread th;
            ReplayFn replay = nullptr;
            InitFn init = nullptr;
            fighelper::Helper *helper = nullptr;
            Hooks hooks;
            std::string reason;
            // counters
            std::atomic<uint64_t> jobs{0}, drawn{0}, noBlend{0}, helperLate{0}, helperStale{0}, superseded{0}, stopped{0},
                drawnLate{0}, maxNs{0}, maxSubmitNs{0}, contended{0}, maxWaitNs{0}, over50{0}, checksOk{0}, checksBad{0},
                checksNotDone{0}, dropped{0}, fallbacks{0};
            uint64_t missStreak = 0; // engine thread only
        };
        State *g = nullptr;

        void report(const char *when)
        {
            std::cerr << "[engine2] " << when << ": jobs " << g->jobs << ", drawn " << g->drawn << ", nothing to blend "
                      << g->noBlend << ", helper late " << g->helperLate << " stale " << g->helperStale
                      << ", replaced before start " << g->superseded << ", stopped by the next " << g->stopped
                      << ", drawn late " << g->drawnLate << ", missed deadline (late or stale helper, replaced, stopped, late) "
                      << g->helperLate + g->helperStale + g->superseded + g->stopped + g->drawnLate
                      << ", longest replay ms " << g->maxNs / 1000000.0 << ", longest hand-over us " << g->maxSubmitNs / 1000.0
                      << ", worker waited on the lock " << g->contended << " times, longest us " << g->maxWaitNs / 1000.0
                      << ", watchdog over 50 ms " << g->over50 << ", output checks ok " << g->checksOk << " bad "
                      << g->checksBad << " not finished " << g->checksNotDone << ", dropped after fallback " << g->dropped
                      << ", fallbacks "
                      << g->fallbacks << (g->failed ? " (" + g->reason + ")" : std::string()) << std::endl;
        }

        void fallback(const std::string &why, uint64_t frame)
        {
            {
                std::lock_guard<std::mutex> lock(g->m);
                if (g->failed.load())
                    return;
                g->reason = why;
                g->failed.store(true);
                g->stopJob.store(true);
                ++g->fallbacks;
            }
            std::cerr << "[engine2] fallback: vsync " << (g->hooks.vsync ? g->hooks.vsync() : 0) << " frame " << frame
                      << ": " << why << " -> the VU1 worker draws the in-betweens from here" << std::endl;
        }

        std::unique_ptr<figpresent::Mid> makeMid(const figreplay::Engine &e, uint64_t frame)
        {
            auto mid = std::make_unique<figpresent::Mid>();
            mid->frame = frame;
            mid->bytes.reserve(e.kickBytes.size() + e.directBytes.size());
            mid->packets.reserve(e.order.size());
            for (const auto &o : e.order)
            {
                const bool kick = o.first == 1;
                const auto &where = kick ? e.kicks[o.second] : e.directs[o.second];
                const uint8_t *src = (kick ? e.kickBytes.data() : e.directBytes.data()) + where.first;
                mid->packets.push_back({static_cast<uint8_t>(kick ? 1 : 2), static_cast<uint32_t>(mid->bytes.size()), where.second});
                mid->bytes.insert(mid->bytes.end(), src, src + where.second);
            }
            return mid;
        }

        // A picture that could not be drawn (not "nothing to blend"). A long run of them is a failure that no other
        // watchdog sees (every job ends in time), so it falls back like one.
        void missed(uint64_t frame)
        {
            if (++g->missStreak >= kMissLimit)
                fallback("watchdog: " + std::to_string(kMissLimit) + " pictures in a row were not drawn", frame);
        }

        void process(Job &job, std::unique_ptr<fighelper::Result> &held)
        {
            ++g->jobs;
            g_now = nullptr;
            if (timingMin() != 0u)
            {
                const uint64_t n = g->jobs;
                printTimings(n, false);
                if (job.bytes->size() >= timingMin())
                {
                    g_now = &g_timing[n % 4u];
                    *g_now = {true, job.frame, job.bytes->size(), job.submitNs, 0, 0, 0, n};
                }
            }
            // The helper's patched copy for this send. A result for a newer send is kept for its job.
            const uint64_t until = fighelper::nowNs() + 25000000ull; // the next send's helper job follows the hand-over
            for (;;)
            {
                if (auto next = g->helper->take())
                    held = std::move(next);
                if ((held && held->seq >= job.seq) || g->stopJob.load() || fighelper::nowNs() >= until)
                    break;
                std::this_thread::yield();
            }
            if (!held || held->seq < job.seq)
            {
                ++g->helperLate;
                figpresent::note(job.frame, 'h');
                missed(job.frame);
                return;
            }
            if (held->seq != job.seq || held->source != job.bytes || !held->patched || held->patched == held->source)
            {
                ++g->helperStale;
                figpresent::note(job.frame, 'h');
                missed(job.frame);
                return;
            }
            const std::unique_ptr<fighelper::Result> r = std::move(held);
            if (g_now)
            {
                g_now->helperNs = r->readyNs;
                g_now->hSubNs = r->submitNs; // the partner job's submit (N+1), the same call that submitted this e2 job
                g_now->hStartNs = r->startNs;
                g_now->hCpuNs = r->cpuNs;
                g_now->seq = r->seq;
                g_now->hScan = r->scanMs;
                g_now->hPair = r->pairMs;
                g_now->hPatch = r->patchMs;
                g_now->hSib = r->sibBusy;
                g_now->hSelf = r->selfBusy;
                g_now->hCpuA = r->cpuA;
                g_now->hCpuB = r->cpuB;
                g_now->hSibCpu = r->sibCpu;
                g_now->hKern = r->kernNs;
            }
            if (r->patch.cut || r->written == 0u)
            {
                ++g->noBlend;
                g->missStreak = 0;
                figpresent::note(job.frame, r->patch.cut ? 'c' : 'w');
                return;
            }
            bool done = false;
            const uint64_t r0 = fighelper::nowNs(), rc0 = g_now ? fighelper::threadCpuNs() : 0u;
            const uint32_t rcpuA = g_now ? uint32_t(fighelper::currentCpu()) : 0u;
            const figreplay::Engine *e = g->replay(&job.pre, r->patched->data(), static_cast<uint32_t>(r->patched->size()),
                                                   job.fbrst, &g->stopJob, &done);
            const uint64_t replayNs = fighelper::nowNs() - r0;
            if (g_now)
            {
                g_now->startNs = r0;
                g_now->rCpuNs = fighelper::threadCpuNs() - rc0;
                g_now->rCpuA = rcpuA;
                g_now->rCpuB = uint32_t(fighelper::currentCpu());
                g_now->endNs = done ? r0 + replayNs : 0u;
            }
            if (replayNs > g->maxNs)
                g->maxNs = replayNs;
            if (replayNs > kJobLimitNs && g->drawn >= kWarmupDraws)
            {
                ++g->over50;
                figpresent::note(job.frame, 'x');
                fallback("watchdog: one replay took " + std::to_string(replayNs / 1000000) + " ms", job.frame);
                return;
            }
            if (!e)
            {
                fallback("the engine refused the VU1 state", job.frame);
                return;
            }
            if (!done)
            {
                ++g->stopped;
                figpresent::note(job.frame, 'x');
                missed(job.frame);
                return;
            }
            if (g->failed.load())
                return;
            figpresent::publish(makeMid(*e, job.frame)); // first: the check below must not make the picture late
            ++g->drawn;
            g->missStreak = 0;
            if (fighelper::nowNs() - job.submitNs > kPeriodNs)
                ++g->drawnLate;
            // Output check on the sends whose live kicks were hashed: the unpatched send must reproduce them.
            if (job.hashed && g->hooks.hash)
            {
                e = g->replay(&job.pre, job.bytes->data(), static_cast<uint32_t>(job.bytes->size()), job.fbrst,
                              &g->stopJob, &done);
                if (!e)
                {
                    fallback("the engine refused the VU1 state (output check)", job.frame);
                    return;
                }
                if (!done)
                    ++g->checksNotDone;
                else
                {
                    uint64_t h = g->hooks.hashBasis;
                    for (const auto &k : e->kicks)
                    {
                        const uint32_t size = k.second;
                        h = g->hooks.hash(h, reinterpret_cast<const uint8_t *>(&size), sizeof size);
                        h = g->hooks.hash(h, e->kickBytes.data() + k.first, size);
                    }
                    if (h == job.liveHash && e->kicks.size() == job.liveKicks)
                        ++g->checksOk;
                    else
                    {
                        ++g->checksBad;
                        fallback("output check failed (kicks differ from the live engine's)", job.frame);
                    }
                }
            }
        }

        void run()
        {
            const char *error = nullptr;
            const bool ok = g->init(&error, kAbi);
            {
                std::lock_guard<std::mutex> lock(g->m);
                g->initDone = true;
                g->initOk = ok;
                if (!ok)
                    g->reason = std::string("engine init failed: ") + (error ? error : "?");
            }
            g->cv.notify_all();
            std::unique_ptr<fighelper::Result> held;
            uint64_t last = 0;
            while (ok)
            {
                std::unique_ptr<Job> job;
                {
                    std::unique_lock<std::mutex> lock(g->m);
                    g->cv.wait(lock, [] { return g->pending || g->quit; });
                    if (g->quit)
                        break;
                    job = std::move(g->pending);
                    g->stopJob.store(false);
                }
                if (g->failed.load())
                {
                    printTimings(g->jobs, true); // includes the job that caused the fallback
                    ++g->dropped;
                }
                else
                {
                    g->runningSince.store(fighelper::nowNs()); // heartbeat for the stall watchdog, report included
                    process(*job, held);
                    if (g->jobs >= last + 600)
                    {
                        last = g->jobs;
                        report("running");
                    }
                    g->runningSince.store(0);
                }
                job->bytes.reset();
                std::lock_guard<std::mutex> lock(g->m);
                for (auto &s : g->spare)
                    if (!s)
                    {
                        s = std::move(job);
                        break;
                    }
            }
            printTimings(g->jobs, true);
            held.reset();
            std::lock_guard<std::mutex> lock(g->m);
            g->exited = true;
            g->cv.notify_all();
        }
    }

    bool start(fighelper::Helper *helper, const Hooks &hooks)
    {
        g = new State;
        g->helper = helper;
        g->hooks = hooks;
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const std::filesystem::path dll = std::filesystem::path(exe).parent_path() / L"k2_engine2.dll";
        HMODULE m = LoadLibraryW(dll.c_str());
        const DWORD loadError = m ? 0 : GetLastError();
        if (m)
        {
            g->init = reinterpret_cast<InitFn>(GetProcAddress(m, "k2e2Init2"));
            g->replay = reinterpret_cast<ReplayFn>(GetProcAddress(m, "k2e2Replay"));
        }
        if (!g->init || !g->replay)
        {
            fallback(m ? std::string("k2_engine2.dll lacks an expected function")
                       : "k2_engine2.dll could not be loaded (error " + std::to_string(loadError) + ")",
                     0);
            return false;
        }
        g->th = std::thread(run);
        std::unique_lock<std::mutex> lock(g->m);
        g->cv.wait(lock, [] { return g->initDone; });
        if (!g->initOk)
        {
            const std::string why = g->reason;
            lock.unlock();
            fallback(why, 0);
            return false;
        }
        std::cerr << "[engine2] on: in-betweens drawn by the second VU1 engine on its own thread" << std::endl;
        return true;
    }

    void refuse(const std::string &why)
    {
        if (!g)
            g = new State;
        fallback(why, 0);
    }

    bool requested()
    {
        return g != nullptr;
    }

    bool active()
    {
        return g && !g->failed.load(std::memory_order_acquire);
    }

    bool submit(uint64_t frame, uint64_t seq, uint32_t fbrst, figreplay::Snapshot &pre, const fighelper::Buf &bytes,
                bool hashed, uint64_t liveHash, uint64_t liveKicks)
    {
        const uint64_t t0 = fighelper::nowNs();
        const uint64_t since = g->runningSince.load();
        if (since != 0 && t0 > since + kStallLimitNs)
        {
            fallback("watchdog: the engine thread has made no progress for over 1 s", frame);
            return false; // the worker keeps this candidate
        }
        auto lockCounted = [] // how long the VU1 worker ever waits for the engine thread's lock
        {
            std::unique_lock<std::mutex> lock(g->m, std::try_to_lock);
            if (!lock.owns_lock())
            {
                const uint64_t w0 = fighelper::nowNs();
                lock.lock();
                const uint64_t ns = fighelper::nowNs() - w0;
                ++g->contended;
                if (ns > g->maxWaitNs)
                    g->maxWaitNs = ns;
            }
            return lock;
        };
        std::unique_ptr<Job> job;
        {
            const auto lock = lockCounted();
            for (auto &s : g->spare)
                if (s)
                {
                    job = std::move(s);
                    break;
                }
        }
        if (!job)
            job = std::make_unique<Job>();
        job->frame = frame;
        job->seq = seq;
        job->fbrst = fbrst;
        std::swap(job->pre, pre);
        job->bytes = bytes;
        job->hashed = hashed;
        job->liveHash = liveHash;
        job->liveKicks = liveKicks;
        job->submitNs = t0;
        {
            const auto lock = lockCounted();
            if (g->pending)
            {
                ++g->superseded;
                figpresent::note(g->pending->frame, 'x');
                g->pending->bytes.reset();
                for (auto &s : g->spare)
                    if (!s)
                    {
                        s = std::move(g->pending);
                        break;
                    }
            }
            g->pending = std::move(job);
            g->stopJob.store(true); // a job still running is older than this one (cleared when this one starts)
        }
        g->cv.notify_all();
        const uint64_t ns = fighelper::nowNs() - t0;
        if (ns > g->maxSubmitNs)
            g->maxSubmitNs = ns;
        return true;
    }

    void stop()
    {
        if (!g)
            return;
        if (const uint64_t since = g->runningSince.load(); since != 0 && fighelper::nowNs() > since + kStallLimitNs)
            fallback("watchdog: the engine thread was stalled at exit", 0);
        if (g->th.joinable())
        {
            std::unique_lock<std::mutex> lock(g->m);
            g->quit = true;
            g->stopJob.store(true);
            g->cv.notify_all();
            const bool left = g->cv.wait_for(lock, std::chrono::seconds(2), [] { return g->exited || !g->initOk; });
            lock.unlock();
            if (left)
                g->th.join();
            else
            {
                std::cerr << "[engine2] the engine thread did not stop within 2 s: left behind" << std::endl;
                g->th.detach();
            }
        }
        report("exit");
    }
}
