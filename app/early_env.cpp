// Runs before every other static initializer (init_seg(compiler)): the timing code in the runtime and the IOP
// library reads PS2X_PERF_LOG once, at program load, so the Diagnostics setting in kessen2.ini has to be applied to the
// environment before they start (2026-12-01: applying it in main() came too late and the log had no timing lines).
#pragma init_seg(compiler)

#include <windows.h>

#include <cstdlib>
#include <fstream>
#include <string>

namespace
{
    struct EarlyEnv
    {
        EarlyEnv()
        {
            if (std::getenv("PS2X_PERF_LOG"))
                return;
            wchar_t path[MAX_PATH * 2];
            const DWORD n = GetModuleFileNameW(nullptr, path, DWORD(sizeof(path) / sizeof(path[0])));
            if (n == 0 || n >= sizeof(path) / sizeof(path[0]))
                return;
            std::wstring ini(path, n);
            const size_t slash = ini.find_last_of(L"\/");
            if (slash == std::wstring::npos)
                return;
            ini.resize(slash + 1);
            ini += L"kessen2.ini";
            std::ifstream in(ini);
            std::string line;
            while (std::getline(in, line))
            {
                size_t i = 0;
                while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
                    ++i;
                if (line.compare(i, 11, "diagnostics") != 0)
                    continue;
                const size_t eq = line.find('=', i);
                if (eq == std::string::npos)
                    continue;
                size_t v = eq + 1;
                while (v < line.size() && (line[v] == ' ' || line[v] == '\t'))
                    ++v;
                if (line.compare(v, 2, "on") == 0 || line.compare(v, 4, "true") == 0 || line.compare(v, 1, "1") == 0)
                    _putenv_s("PS2X_PERF_LOG", "1");
                return;
            }
        }
    } g_earlyEnv;
}
