// Interpolated 60 fps pictures, stage 4 preparation: figure part matrices in a flattened VIF1 send.
// Plan and evidence: docs/interpolation-progress.md, "Stage 4 plan".
// App-side header (not a runtime ABI header): plain C++, no runtime types, so the offline tool can link it too.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kessen2::figinterp
{
    // One figure part as the entry-0 programs receive it, then its vertex blocks:
    // one matrix upload (rigid, slot 31 or 71), three (two bones: 31/35/39 or 71/75/79 = bone world, constant bind
    // offset, bone world) or eight (four bones, faces and hands: 35..63 or 75..103 = bind, bone world, four times).
    struct Part
    {
        uint32_t matOffset[8] = {};   // byte offset of each matrix payload in the send (V4-32, 4 quadwords)
        float mat[8][16] = {};        // as uploaded: rows are quadwords, row-vector convention (p' = p x M)
        uint8_t matCount = 0;
        bool fourBone = false;        // first upload at slot 35 or 75 (bones are the odd entries, only when all 8 came)
        bool patchable = true;        // every matrix UNPACK had no mask and STMOD 0: its payload is plain floats
        uint64_t label = 0;           // mesh label: matrix count, vertex count per block, first model vertices
        uint32_t vertexCount = 0;
        float model[6][3] = {};       // first <= 6 model-space vertices
        uint8_t modelCount = 0;
        uint64_t program = 0;         // hash of the 0x800 code bytes at entry 0 when the run started
        float centroid[3] = {};       // world centroid of model[] (set by computeWorld, which picks the matrix)
        float world[6][3] = {};
    };

    struct CameraBlock
    {
        uint32_t offset = 0;          // byte offset of the payload (VU1 address 0, at least 12 quadwords)
        uint32_t quadwords = 0;
        float q[21][4] = {};          // V (0-3), VP (4-7), viewport (8-11), lighting/fog (12-20)
        bool patchable = true;
    };

    // A placed object that is not a figure (ships, their buildings, the sea): its world matrix, uploaded to VU1 row 21,
    // then its vertex blocks.
    struct Object
    {
        uint32_t matOffset = 0;
        float mat[16] = {};           // row-vector convention, translation in row 3
        bool patchable = true;
        uint64_t label = 0;           // vertex block counts and the first vertex
    };

    struct SendScan
    {
        std::vector<Part> parts;
        std::vector<Object> objects;
        std::vector<CameraBlock> cameras;
        // Every V4-32 upload of 8 to 21 quadwords to VU1 address 0 (camera candidates of any layout). T5 found
        // the figure program's camera is an 8-quadword VP-first block (VP, then viewport), which `cameras` (V first, at
        // least 12 quadwords) does not include; a 20-quadword VP-first block also follows the figures.
        std::vector<CameraBlock> zeroBlocks;
        uint32_t entry0Runs = 0;
        uint32_t unknownCodes = 0;    // VIF codes the walker does not know (the scan is not trusted then)
        bool truncated = false;       // a payload ran past the end of the send
    };

    // Walks one flattened VIF1 send. `code` (16 KB) is VU1 micro memory at the start of the send; MPG uploads in the
    // send update a private copy, so program hashes follow the stream as VU1 sees it.
    SendScan scanSend(const uint8_t *bytes, size_t size, const uint8_t *code);
    // Same scan into an existing SendScan, keeping its vectors' capacity (the helper cycles two of them).
    void scanSendInto(SendScan &out, const uint8_t *bytes, size_t size, const uint8_t *code);

    void computeWorld(Part &part);

    // Pairing of B's parts to A's (A = partner frame, B = the frame whose buffer is replayed). result[i] = index in A
    // or -1. Rule as offline (s3_pairing2.py): same label, mean distance of the first vertices <= reach, the second
    // nearest same-label part at least `ratio` times farther; a partner claimed twice is dropped for both.
    struct PairStats
    {
        uint32_t parts = 0, matched = 0, noVertices = 0, noCandidate = 0, ambiguous = 0, claimedTwice = 0;
        uint32_t mirrorMismatch = 0;
    };
    std::vector<int> pairParts(const std::vector<Part> &a, const std::vector<Part> &b, float reach, float ratio,
                               PairStats &stats);

    // pairParts with a flat grid: identical result and statistics (work/stage5/r2/test_pair_flat.cpp), faster lookups.
    std::vector<int> pairPartsFlat(const std::vector<Part> &a, const std::vector<Part> &b, float reach, float ratio,
                                   PairStats &stats);

    // Polar-decomposition blend (translation lerp, rotation slerp, stretch lerp; 4th column lerped). false when the
    // determinant signs differ (the caller keeps B's matrix).
    bool blendMatrix(const float a[16], const float b[16], float t, float out[16]);

    // Camera block blend: view matrix by blendMatrix, projection terms of VP from P = V^-1 VP (zoom lerped),
    // viewport and lighting/fog from B. false when the views are too far apart (a cut).
    bool blendCamera(const CameraBlock &a, const CameraBlock &b, float t, float maxTurnDeg, float maxMove,
                     CameraBlock &out);

    // Writes blended matrices for B's paired parts, and the blended camera into every camera block of B (V-first blocks
    // equal to B's first, and VP-first blocks equal to its VP and viewport), into a copy of B's send bytes. No V-first
    // camera in A or B, or views too far apart, is a cut: nothing is written. Parts with the same matrix bytes in B share one result; a conflict (same bytes, partners
    // with different matrices) keeps B's bytes for all of them. Returns the number of matrices written.
    struct PatchStats
    {
        uint32_t matricesWritten = 0, keptUnpaired = 0, keptNotPatchable = 0, keptConflict = 0, keptBlendFailed = 0;
        uint32_t camerasWritten = 0;
        uint32_t objectsWritten = 0, objectsKept = 0; // object matrices blended / left at B (no clear partner)
        uint32_t vpFirstWritten = 0; // VP-first address-0 blocks (zeroBlocks) given the blended VP
        bool cut = false;
        uint32_t mixedParts = 0;       // parts with some bones blended and some left at B
        uint32_t wouldHoldFigures = 0; // count only: figures with a part not fully blended
        bool wouldHoldPicture = false; // count only: such a figure has a four-bone part
    };
    size_t patchSend(std::vector<uint8_t> &bytes, const SendScan &b, const SendScan &a, const std::vector<int> &pairs,
                     float t, PatchStats &stats);

    // Runtime switch K2_FIG_INTERP (read once): 0/unset = off (default), "scan" = scan and pair the live VIF1 sends
    // on the VU1 worker and print a [figinterp] line every 5 s; the picture is not changed. 2 = "replay-shadow" (stage 5
    // R2, app/vu1_microvu.cpp): VU1 replays on the worker, restored afterwards; nothing is sent to kzgs.
    int mode();
    // VU1 worker only, before processVIF1Data of each send (thread mode).
    void onWorkerSend(const uint8_t *bytes, size_t size, const uint8_t *code);
    std::string stats();
}
