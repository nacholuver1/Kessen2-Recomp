// Second VU1 engine (docs/second-engine-plan.md): fig_replay on its own copy of kzvu, built as k2_engine2.dll so none
// of its state is shared with the live engine. All calls except load/unload come from one thread. Same toolchain and
// CRT as the exe, so the fig_replay types cross the boundary. Not used by the game yet.
#pragma once

#include "fig_replay.h"

#ifdef K2_ENGINE2_BUILD
#define K2_ENGINE2_API extern "C" __declspec(dllexport)
#else
#define K2_ENGINE2_API extern "C" __declspec(dllimport)
#endif

// Initialises this copy's kzvu on the calling thread, configured as the game's. False: *error says why.
K2_ENGINE2_API bool k2e2Init(const char **error);
// Loads `pre`, runs one send with its kicks diverted. *done false = stopped. Null = the state blob was refused.
// The output stays valid until the next call.
K2_ENGINE2_API const kessen2::figreplay::Engine *k2e2Replay(const kessen2::figreplay::Snapshot *pre, const uint8_t *send,
                                                          uint32_t size, uint32_t fbrst,
                                                          const std::atomic<bool> *stop, bool *done);
