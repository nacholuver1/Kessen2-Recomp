// Importing a save from a PS2 memory card image or a PSU export (GitHub issue 3).
//
// The port stores its memory card as plain folders, mc0\<SAVE>\<files>, so a PCSX2 card (a raw .ps2 image) or a real
// card's dump cannot be dropped in. `kessen2 --import-card <file> [--overwrite]` reads the image or the PSU, finds the
// game's save directory (BASLUS-20275*, the US release) and writes it into mc0 as a folder.
//
// Accepted: a raw card image, 8 MB with or without the 16 spare (ECC) bytes after each 512-byte page, and a flat PSU
// (uLaunchELF, mymc). Spare bytes are skipped, not checked or corrected: the file system's own structure is checked
// instead (bounds, cycles, allocation bits), and a damaged save is something the game reports itself.
// .max, .cbs and .xps exports are not read: convert them to PSU first.
//
// Safe by construction: the input is opened read-only and treated as untrusted (caps on sizes and counts, host names
// checked), everything is built in a staging folder next to mc0 first, an existing save is never replaced without
// `overwrite`, and an overwrite takes a verified backup and keeps the old save until the new one is in place.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace kessen2
{
    struct SaveFile
    {
        std::string name;
        std::string data;
        int64_t mtime = 0;      // seconds since 1970 as the card recorded it (0: unknown)
    };
    struct SaveDir
    {
        std::string name;
        int64_t mtime = 0;
        std::vector<SaveFile> files;
    };

    // The two parsers: the whole input in memory, every save directory found (not only the game's). False + `error`.
    bool parseCardImage(const std::string &bytes, std::vector<SaveDir> &dirs, std::string &error);
    bool parsePsu(const std::string &bytes, std::vector<SaveDir> &dirs, std::string &error);

    // Which of `dirs` are this game's saves (name starts with BASLUS-20275 and holds a file named like the directory).
    std::vector<size_t> selectGameSaves(const std::vector<SaveDir> &dirs);

    // A name that is safe as a host file name on Windows (also under Wine): no separators, drive letters, streams,
    // reserved device names, control or non-ASCII characters, trailing dot or space.
    bool safeHostName(const std::string &name);

    // The start of the error importCard gives when the save is already on the memory card (the launcher asks, then retries).
    inline constexpr char kImportExists[] = "the memory card already holds ";

    struct ImportOptions
    {
        bool overwrite = false;                  // replace a save that is already in mc0 (after a verified backup)
        std::filesystem::path backupRoot;        // where the overwrite backup goes (the exe's backups folder)
    };

    // The whole operation. `mcRoot` is the card folder (mc0). On success `message` says what was written; on failure
    // `error` says why and mc0 is as it was.
    bool importCard(const std::filesystem::path &source, const std::filesystem::path &mcRoot, const ImportOptions &opt,
                    std::string &message, std::string &error);
}
