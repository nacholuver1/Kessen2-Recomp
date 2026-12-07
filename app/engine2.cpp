// See engine2.h. Settings follow app/vu1_microvu.cpp (prepareVu1/installVu1) and the shadow replay engine.
#include "engine2.h"

#include "kzvu.h"

#include <string>

namespace
{
    kessen2::figreplay::Engine g_eng;
    std::string g_error;
}

bool k2e2Init2(const char **error, uint64_t abi)
{
    if (abi != ((1ull << 48) | (uint64_t(sizeof(kessen2::figreplay::Engine)) << 24) | sizeof(kessen2::figreplay::Snapshot)))
    {
        if (error)
            *error = "k2_engine2.dll was built from another version of the replay types";
        return false;
    }
    KzvuConfig config;
    config.useJit = true;
    config.clampMode = 1;
    config.iBitHack = false;
    config.flagHack = true;
    config.xgkickHack = false;
    config.xgkick = &kessen2::figreplay::onKick;
    config.xgkickUser = &g_eng;
    config.vu0UseJit = true;
    config.vu0ClampMode = -1;
    if (!kzvuInit(config, &g_error))
    {
        if (error)
            *error = g_error.c_str();
        return false;
    }
    g_eng.mem = kzvuDataMem();
    g_eng.code = kzvuCodeMem();
    g_eng.kickTimer = false;
    g_eng.unitCycles = 2048u;
    return true;
}

const kessen2::figreplay::Engine *k2e2Replay(const kessen2::figreplay::Snapshot *pre, const uint8_t *send, uint32_t size,
                                             uint32_t fbrst, const std::atomic<bool> *stop, bool *done)
{
    if (!g_eng.putSnap(*pre))
        return nullptr;
    g_eng.clearOutput();
    g_eng.fbrst = fbrst;
    g_eng.stopRequest = stop;
    g_eng.stopped = false;
    const bool ran = g_eng.processSend(send, size);
    if (done)
        *done = ran;
    g_eng.stopRequest = nullptr; // the caller's flag is not kept
    return &g_eng;
}
