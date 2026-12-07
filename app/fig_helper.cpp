// R2-3 staged helper (see fig_helper.h). Runs the stage-4 functions of fig_interp.cpp on its own thread.
#include "fig_helper.h"

#include <chrono>
#include <cstring>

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
        const auto t0 = clk::now();
        figinterp::SendScan scan = figinterp::scanSend(job->bytes->data(), job->bytes->size(), job->code.data());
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
