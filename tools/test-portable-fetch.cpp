// Command-line driver for app/portable_fetch.cpp, used by tools/test-portable-fetch.py (no game, no raylib).
//   test-portable-fetch unzip <zip> <dir> [max total bytes]   exit 0, or 1 with the reason on stderr
//   test-portable-fetch get <url> <dest> [sha]   https only unless K2_TEST_URLS=1
//   test-portable-fetch sha <file>
#include "../app/portable_fetch.h"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char **argv)
{
    using namespace kessen2;
    if (argc >= 4 && std::string(argv[1]) == "unzip")
    {
        std::string err;
        const uint64_t cap = argc >= 5 ? std::strtoull(argv[4], nullptr, 10) : (1ull << 30);
        if (unzipTo(argv[2], argv[3], err, cap))
            return 0;
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    if (argc >= 4 && std::string(argv[1]) == "get")
    {
        FetchOptions o;
        o.allowTestUrls = std::getenv("K2_TEST_URLS") != nullptr;
        std::string err;
        if (httpDownload(argv[2], argv[3], argc >= 5 ? argv[4] : "", err, o))
        {
            std::printf("ok %s\n", fileSha256(argv[3]).c_str());
            return 0;
        }
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    if (argc >= 3 && std::string(argv[1]) == "sha")
    {
        std::printf("%s\n", fileSha256(argv[2]).c_str());
        return 0;
    }
    return 2;
}
