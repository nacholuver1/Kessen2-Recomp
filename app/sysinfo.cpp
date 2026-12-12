// The log's opening block (SOP §4 "Player logs"): what the game runs on and with which settings, so a posted log alone
// answers "what PC?". Models, sizes and formats only, never device names a player may have chosen (the audio output
// is its mix format and form factor). Helpers adapted from Crimson Skies PC (sdk/runtime/app/system_info.cpp and
// core/log.cpp: our own MIT code, same author team).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "sysinfo.h"

#include "settings.h"
#include "updater.h"

#include <windows.h>
#include <intrin.h>
#include <objbase.h>
#include <winioctl.h>
// defines (not only declares) PKEY_AudioEndpoint_FormFactor
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")

namespace kessen2
{

namespace
{
std::string Utf8(const std::filesystem::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
}

namespace
{
static std::string RegString(HKEY key, const char* name) {
    char text[256] = {};
    DWORD size = sizeof(text) - 1;
    if (RegQueryValueExA(key, name, nullptr, nullptr, reinterpret_cast<LPBYTE>(text), &size) != ERROR_SUCCESS) return {};
    return text;
}

std::string OsVersion() {
    HKEY key = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ | KEY_WOW64_64KEY,
                      &key) != ERROR_SUCCESS)
        return "unknown";
    std::string name = RegString(key, "ProductName"), display = RegString(key, "DisplayVersion"),
                build = RegString(key, "CurrentBuildNumber");
    DWORD ubr = 0, size = sizeof(ubr);
    RegQueryValueExA(key, "UBR", nullptr, nullptr, reinterpret_cast<LPBYTE>(&ubr), &size);
    RegCloseKey(key);
    // Windows 11 still names itself Windows 10 here, its build number tells
    if (auto ten = name.find("Windows 10"); ten != std::string::npos && std::atoi(build.c_str()) >= 22000)
        name.replace(ten, 10, "Windows 11");
    if (!display.empty()) name += " " + display;
    if (!build.empty()) name += " (build " + build + "." + std::to_string(ubr) + ")";
    using WineVersion = const char*(__cdecl*)();
    if (auto wine = reinterpret_cast<WineVersion>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))))
        name += std::string(" on Wine ") + wine();
    // Steam Deck: Steam sets SteamDeck=1 for the game's process (also under Proton); the Proton tool's folder name
    // (STEAM_COMPAT_TOOL_PATHS, e.g. ".../Proton - Experimental") says which build, with the path before it dropped
    if (const char* deck = std::getenv("SteamDeck"); deck && *deck && *deck != '0') name += ", Steam Deck";
    if (const char* tools = std::getenv("STEAM_COMPAT_TOOL_PATHS"); tools && *tools) {
        std::string t = tools;
        if (auto semi = t.find(';'); semi != std::string::npos) t.erase(semi);  // first entry only
        while (!t.empty() && (t.back() == '/' || t.back() == '\\')) t.pop_back();
        t.erase(0, t.find_last_of("/\\") == std::string::npos ? 0 : t.find_last_of("/\\") + 1);
        if (!t.empty() && t.size() < 64) name += ", " + t;
    }
    return name;
}

std::string CpuName() {
    int r[4] = {};
    __cpuid(r, int(0x80000000));
    if (uint32_t(r[0]) < 0x80000004) return "unknown";
    char brand[49] = {};
    for (int i = 0; i < 3; i++) {
        __cpuid(r, int(0x80000002 + i));
        std::memcpy(brand + i * 16, r, 16);
    }
    std::string s = brand;
    s.erase(0, s.find_first_not_of(' '));
    s.erase(s.find_last_not_of(' ') + 1);
    return s;
}


// " @ 144 Hz" for the main monitor's current mode, empty when Windows does not say
std::string Refresh() {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) || dm.dmDisplayFrequency <= 1) return {};
    return " @ " + std::to_string(dm.dmDisplayFrequency) + " Hz";
}

// the default output's shared-mode mix format and form factor; never its name, which players often set to their own
std::string AudioOutput() {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string out;
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
        IAudioClient* client = nullptr;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))) {
            WAVEFORMATEX* fmt = nullptr;
            if (SUCCEEDED(client->GetMixFormat(&fmt)) && fmt) {
                out = std::to_string(fmt->nChannels) + " ch, " + std::to_string(fmt->nSamplesPerSec) + " Hz";
                CoTaskMemFree(fmt);
            }
            client->Release();
        }
        IPropertyStore* props = nullptr;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(props->GetValue(PKEY_AudioEndpoint_FormFactor, &v)) && v.vt == VT_UI4) {
                static const char* const kForms[] = {"remote network device", "speakers", "line level", "headphones",
                                                     "microphone", "headset", "handset", "digital pass-through",
                                                     "S/PDIF", "HDMI/DisplayPort"};
                out += (out.empty() ? "" : ", ") + std::string(v.ulVal < std::size(kForms) ? kForms[v.ulVal] : "other");
            }
            PropVariantClear(&v);
            props->Release();
        }
        if (out.empty()) out = "format unknown";
    } else {
        out = "no default output device";
    }
    if (dev) dev->Release();
    if (en) en->Release();
    if (SUCCEEDED(init)) CoUninitialize();
    return out;
}

// SSD or hard disk for the drive holding path; network, removable, spanned volumes and Wine say what they can
std::string DriveKind(const std::filesystem::path& path) {
    std::error_code ec;
    std::wstring abs = std::filesystem::absolute(path, ec).wstring();
    // the volume the path is on, also behind a folder mount point: C:\mount\x -> its own volume, not C:
    wchar_t mount[MAX_PATH] = {}, volume[64] = {};
    if (!GetVolumePathNameW(abs.c_str(), mount, MAX_PATH)) return "drive unknown";
    UINT type = GetDriveTypeW(mount);
    if (type == DRIVE_REMOTE) return "network drive";
    if (type == DRIVE_REMOVABLE) return "removable drive";
    if (!GetVolumeNameForVolumeMountPointW(mount, volume, 64)) return "drive unknown";
    std::wstring device = volume;  // \\?\Volume{guid}\ opened as \\.\Volume{guid}
    if (device.size() < 5 || device.back() != L'\\') return "drive unknown";
    device.pop_back();
    device[2] = L'.';
    HANDLE h = CreateFileW(device.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "drive unknown";
    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceSeekPenaltyProperty;
    q.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR d{};
    DWORD got = 0;
    std::string kind = "drive unknown";
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &d, sizeof(d), &got, nullptr) &&
        got >= sizeof(d))
        kind = d.IncursSeekPenalty ? "hard disk" : "SSD";
    CloseHandle(h);
    return kind;
}

}  // namespace

std::string maskUserNames(std::string text) {
    auto slash = [](char c) { return c == '\\' || c == '/'; };
    for (size_t at = 0; (at = text.find(':', at)) != std::string::npos; at++) {
        size_t dir = at + 1, len = 0;
        if (dir < text.size() && slash(text[dir])) {
            if (_strnicmp(text.c_str() + dir + 1, "Users", 5) == 0) len = 5;
            else if (_strnicmp(text.c_str() + dir + 1, "home", 4) == 0) len = 4;
        }
        if (!len || dir + len + 2 > text.size() || !slash(text[dir + len + 1])) continue;
        // the name runs to the next separator (names may hold quotes: O'Neil); a quote closing the line stays
        size_t name = dir + len + 2, end = text.find_first_of("\\/", name);
        if (end == std::string::npos) {
            end = text.size();
            while (end > name && (text[end - 1] == '\'' || text[end - 1] == '"')) end--;
        }
        if (end > name) text.replace(name, end - name, "<user>");
    }
    // Linux paths seen under Wine/Proton with no drive letter, or on an SD card: /home/<name>/..., /run/media/<name>/...
    // (Z:\home\<name> above is the drive-letter form). Only a root-level /home or /run/media counts, not "my/home/x".
    for (const char* root : {"/home/", "/run/media/", "\\home\\", "\\run\\media\\"}) {
        const size_t rootLen = std::strlen(root);
        for (size_t at = 0; (at = text.find(root, at)) != std::string::npos; at += rootLen) {
            const bool atStart = at == 0 || !(std::isalnum((unsigned char)text[at - 1]) || text[at - 1] == '_' ||
                                              text[at - 1] == '-' || text[at - 1] == '.');
            const bool afterDrive = at >= 1 && text[at - 1] == ':';  // "Z:/home/x": handled above or kept
            if (!atStart && !afterDrive) continue;
            const size_t name = at + rootLen;
            size_t end = text.find_first_of("\\/", name);
            if (end == std::string::npos) {
                end = text.size();
                while (end > name && (text[end - 1] == '\'' || text[end - 1] == '"')) end--;
            }
            if (end > name && text.compare(name, end - name, "<user>") != 0) text.replace(name, end - name, "<user>");
        }
    }
    return text;
}



void logSystemInfo()
{
    std::time_t now = std::time(nullptr);
    char date[32] = {};
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    std::cout << "[kessen2] ---- system ----" << std::endl;
    std::cout << "[kessen2] Kessen II PC v" << versionString() << ", " << date << std::endl;
    std::cout << "[kessen2] Path: " << Utf8(exeDir()) << " (" << DriveKind(exeDir()) << ")" << std::endl;
    std::cout << "[kessen2] OS: " << OsVersion() << std::endl;
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    std::cout << "[kessen2] CPU: " << CpuName() << " (" << si.dwNumberOfProcessors << " threads)" << std::endl;
    MEMORYSTATUSEX mem{sizeof(mem)};
    GlobalMemoryStatusEx(&mem);
    char ram[64];
    std::snprintf(ram, sizeof ram, "%.1f GB (%.1f GB free)", mem.ullTotalPhys / 1073741824.0, mem.ullAvailPhys / 1073741824.0);
    std::cout << "[kessen2] RAM: " << ram << std::endl;
    std::vector<std::string> seen; // one line per adapter, each monitor reports its own
    for (DWORD i = 0;; i++)
    {
        DISPLAY_DEVICEA dd{sizeof(dd)};
        if (!EnumDisplayDevicesA(nullptr, i, &dd, 0))
            break;
        if (std::find(seen.begin(), seen.end(), dd.DeviceString) != seen.end())
            continue;
        seen.emplace_back(dd.DeviceString);
        std::cout << "[kessen2] GPU " << seen.size() << ": " << dd.DeviceString
                  << ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) ? " (primary)" : "") << std::endl;
    }
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm))
        std::cout << "[kessen2] Desktop: " << dm.dmPelsWidth << "x" << dm.dmPelsHeight << Refresh() << std::endl;
    std::cout << "[kessen2] Audio output: " << AudioOutput() << std::endl;
    // which shader compiler the GS renderer will get: the exe folder's own copy (bundled, Microsoft's) is found first
    // by name; under Wine a missing copy means Wine's own d3dcompiler_47, which failed on Crimson Skies' shaders
    {
        HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
        wchar_t path[MAX_PATH] = {};
        if (m && GetModuleFileNameW(m, path, MAX_PATH)) {
            std::error_code ec;
            const bool beside = std::filesystem::equivalent(std::filesystem::path(path).parent_path(), exeDir(), ec);
            std::cout << "[kessen2] Shader compiler: " << maskUserNames(Utf8(std::filesystem::path(path))) << " ("
                      << (beside ? "bundled, next to the exe" : "system copy") << ")" << std::endl;
        } else {
            std::cout << "[kessen2] Shader compiler: d3dcompiler_47.dll not found" << std::endl;
        }
        if (m) FreeLibrary(m);
    }
    // every setting, as written in kessen2.ini (comments dropped)
    std::ifstream ini(settingsPath());
    std::string line;
    std::cout << "[kessen2] Settings:";
    while (std::getline(ini, line))
    {
        const size_t hash = line.find('#');
        if (hash != std::string::npos)
            line.erase(hash);
        while (!line.empty() && (line.back() == ' ' || line.back() == '' || line.back() == '	'))
            line.pop_back();
        if (!line.empty())
            std::cout << " | " << line;
    }
    std::cout << std::endl << "[kessen2] ---- end system ----" << std::endl;
}

}  // namespace kessen2
