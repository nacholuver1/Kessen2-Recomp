// Download and unzip without System32's curl.exe and tar.exe, which Wine and Proton do not ship (GitHub issue #1: the
// HD-textures, battle-HUD and update steps all failed there with "no internet"). WinHTTP is a Windows component that
// Wine implements; the zip reader is ours (stored and deflate, the two methods zip tools write).
//
// Safety, unchanged from the curl versions:
//   - https only (also after redirects), the system's certificate check stays on, never relaxed;
//   - a SHA-256 pin (when given) is checked on the finished file; a mismatch deletes it;
//   - archive paths are checked before anything is written (no "..", no drive or root, no links, size caps).
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace kessen2
{
    struct FetchOptions
    {
        std::string accept;                 // an Accept header ("application/vnd.github+json"), or empty
        std::string userAgent = "Kessen2PC";
        unsigned totalTimeoutMs = 0;        // 0: no overall limit (the per-step timeouts still apply)
        bool allowTestUrls = false;         // K2_UPDATE_URL tests only: http:// and file:// URLs, and no SHA-256 pin needed
        uint64_t maxBytes = 0;              // refuse a body larger than this (0: no limit)
        const std::atomic<bool> *stop = nullptr;  // polled between reads
        // Called with bytes received and the total (0 when unknown).
        std::function<void(uint64_t, uint64_t)> progress;
    };

    // GET a small document into memory (at most `maxBytes`). On false `error` names the stage and the cause.
    bool httpGet(const std::string &url, std::string &body, std::string &error, const FetchOptions &opt = {},
                 size_t maxBytes = 4u << 20);

    // GET into `dest` (written as dest + ".part", renamed when whole and equal to the 64-character `sha256` pin, which is
    // required unless opt.allowTestUrls).
    bool httpDownload(const std::string &url, const std::filesystem::path &dest, const std::string &sha256,
                      std::string &error, const FetchOptions &opt = {});

    // Extracts `zip` into `destDir` (created). Refuses unsafe names, encrypted entries and zip bombs
    // (`maxTotalBytes` over all entries). On false `error` says why; files already written stay (the caller unpacks into a
    // scratch folder and renames it into place).
    // `destDir` must not exist or be empty (a folder of ours, never a link); `stop` and `timeoutMs` (0: none) are polled
    // between entries. Allocation failures come back as errors, never as exceptions.
    bool unzipTo(const std::filesystem::path &zip, const std::filesystem::path &destDir, std::string &error,
                 uint64_t maxTotalBytes = 1ull << 30, const std::atomic<bool> *stop = nullptr, unsigned timeoutMs = 0);

    // Lower-case hex SHA-256 of a file; empty when it cannot be read.
    std::string fileSha256(const std::filesystem::path &file);
}
