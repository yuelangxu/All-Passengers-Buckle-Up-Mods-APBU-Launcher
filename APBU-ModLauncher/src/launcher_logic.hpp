#pragma once
// Pure C++17 launcher logic (no GUI dependency) for APBU Mod Launcher.
// Atomically switches ALL PASSENGERS BUCKLE UP Demo between:
//   - Vanilla (No Mods) disables the loader.
//   - Vanilla + Tab enables only APBUTabLite.
//   - Classic and Full enable APBUTabLite alongside their respective gameplay mods.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace apbu_launcher {

namespace fs = std::filesystem;

enum class LaunchMode {
    Vanilla,
    Lite,
    Classic,
    FullChaos,
    Unknown,
    Conflict,
};

inline const char* ModeToCliName(LaunchMode m) {
    switch (m) {
        case LaunchMode::Vanilla:   return "VANILLA";
        case LaunchMode::Lite:      return "LITE";
        case LaunchMode::Classic:   return "CLASSIC";
        case LaunchMode::FullChaos: return "FULL";
        case LaunchMode::Conflict:  return "CONFLICT";
        default:                    return "UNKNOWN";
    }
}

inline const wchar_t* ModeToDisplayName(LaunchMode m) {
    switch (m) {
        case LaunchMode::Vanilla:   return L"Vanilla (No Mods)";
        case LaunchMode::Lite:      return L"Vanilla + Tab (Player List and Friends)";
        case LaunchMode::Classic:   return L"Classic Edition (Single Plane + Special Seats)";
        case LaunchMode::FullChaos: return L"Full Chaos Edition (Twin Planes)";
        case LaunchMode::Conflict:  return L"Conflict Detected (Both dwmapi.dll & .disabled exist)";
        default:                    return L"Mixed / Custom State";
    }
}

inline bool ParseCliMode(const std::wstring& s, LaunchMode& outMode) {
    std::wstring low;
    low.reserve(s.size());
    for (wchar_t ch : s) low.push_back(static_cast<wchar_t>(std::towlower(ch)));
    if (low == L"vanilla" || low == L"none") {
        outMode = LaunchMode::Vanilla;
        return true;
    }
    if (low == L"lite" || low == L"tab") {
        outMode = LaunchMode::Lite;
        return true;
    }
    if (low == L"classic" || low == L"seats") {
        outMode = LaunchMode::Classic;
        return true;
    }
    if (low == L"full" || low == L"fullchaos" || low == L"chaos" || low == L"latest") {
        outMode = LaunchMode::FullChaos;
        return true;
    }
    return false;
}

struct GamePaths {
    fs::path gameRoot;
    fs::path win64Dir;
    fs::path dwmapiActive;
    fs::path dwmapiDisabled;
    fs::path modsDir;
    fs::path modsTxt;
    fs::path liteModDir;
    fs::path classicModDir;
    fs::path fullModDir;
    fs::path gameExe;
    std::wstring steamAppId = L"5734740";

    static GamePaths FromRoot(const fs::path& root) {
        GamePaths p;
        p.gameRoot       = root;
        p.win64Dir       = root / L"TrashJet" / L"Binaries" / L"Win64";
        p.dwmapiActive   = p.win64Dir / L"dwmapi.dll";
        p.dwmapiDisabled = p.win64Dir / L"dwmapi.dll.disabled";
        p.modsDir        = p.win64Dir / L"ue4ss" / L"Mods";
        p.modsTxt        = p.modsDir / L"mods.txt";
        p.liteModDir     = p.modsDir / L"APBUTabLite";
        p.classicModDir  = p.modsDir / L"AirbusClassicMod";
        p.fullModDir     = p.modsDir / L"AirbusChaosMod";
        p.gameExe        = root / L"TrashJet.exe";
        return p;
    }
};

struct LauncherState {
    bool gameDirValid = false;
    bool supportedBuild = false;
    bool dwmapiActiveExists = false;
    bool dwmapiDisabledExists = false;
    bool modsTxtExists = false;
    bool liteInstalled = false;
    bool classicInstalled = false;
    bool fullInstalled = false;
    bool liteHasEnabledTxt = false;
    bool classicHasEnabledTxt = false;
    bool fullHasEnabledTxt = false;
    bool liteEnabled = false;
    bool classicEnabled = false;
    bool fullEnabled = false;
    bool gameRunning = false;
    LaunchMode currentMode = LaunchMode::Unknown;
    std::wstring detail;
};

inline std::string TrimAscii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

inline std::string ToLowerAscii(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

inline bool FileExists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec) && !ec;
}

inline bool IsRegularFile(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec) && !ec;
}

// Check the actual game installation. Another installation has its own loader and configuration.
inline bool IsGameProcessRunning(const GamePaths& paths) {
    const wchar_t* exeName=L"TrashJet-Win64-Shipping.exe";
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) {
                HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                wchar_t image[32768];
                DWORD len=static_cast<DWORD>(std::size(image));
                bool known=h && QueryFullProcessImageNameW(h,0,image,&len);
                if(h) CloseHandle(h);
                std::error_code error;
                if(!known || fs::equivalent(image,paths.win64Dir / exeName,error) || error) {
                    found=true;
                    break;
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

inline bool ParseModEntry(const std::string& line, std::string& outKey, int& outVal) {
    std::string trimmed = TrimAscii(line);
    if (trimmed.compare(0, 3, "\xef\xbb\xbf") == 0) trimmed = TrimAscii(trimmed.substr(3));
    if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') return false;
    auto colon = trimmed.find(':');
    if (colon == std::string::npos) return false;
    std::string k = TrimAscii(trimmed.substr(0, colon));
    const auto comment = trimmed.find_first_of(";#", colon + 1);
    std::string v = TrimAscii(trimmed.substr(colon + 1, comment - (colon + 1)));
    if (k.empty() || (v != "0" && v != "1")) return false;
    outKey = k;
    outVal = (v == "1") ? 1 : 0;
    return true;
}

inline bool ReadTextFile(const fs::path& path, std::string& outContent) {
    std::error_code ec;
    if (!IsRegularFile(path)) return false;
    const auto size = fs::file_size(path, ec);
    if (ec || size > 64 * 1024 * 1024) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string data(static_cast<size_t>(size), '\0');
    if (size && !in.read(data.data(), static_cast<std::streamsize>(size))) return false;
    if (in.peek() != std::char_traits<char>::eof() || in.bad()) return false;
    outContent.swap(data);
    return true;
}

inline bool MatchesCurrentBuild(const fs::path& exe) {
    std::error_code ec;
    if (fs::file_size(exe,ec)!=170912768 || ec) return false;
    std::ifstream file(exe,std::ios::binary);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!file.read(reinterpret_cast<char*>(&dos),sizeof(dos)) ||
        dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<0) return false;
    file.seekg(dos.e_lfanew);
    return file.read(reinterpret_cast<char*>(&nt),sizeof(nt)) &&
        nt.Signature==IMAGE_NT_SIGNATURE && nt.FileHeader.TimeDateStamp==0xd8dca62a &&
        nt.OptionalHeader.SizeOfImage==0xa6e2000;
}

inline LauncherState DetectState(const GamePaths& p, bool skipProcessCheck = false) {
    LauncherState st;
    st.gameDirValid = !p.gameRoot.empty() && FileExists(p.win64Dir) && FileExists(p.gameExe);
    st.supportedBuild = MatchesCurrentBuild(p.win64Dir / L"TrashJet-Win64-Shipping.exe");
    st.dwmapiActiveExists = FileExists(p.dwmapiActive);
    st.dwmapiDisabledExists = FileExists(p.dwmapiDisabled);
    st.modsTxtExists = FileExists(p.modsTxt);
    st.liteInstalled = IsRegularFile(p.win64Dir / L"ue4ss/UE4SS.dll") &&
                       IsRegularFile(p.liteModDir / L"Scripts/cabin.lua") &&
                       IsRegularFile(p.liteModDir / L"Scripts/seating.lua") &&
                       IsRegularFile(p.liteModDir / L"Scripts" / L"main.lua") &&
                       IsRegularFile(p.liteModDir / L"APBU_TabLite.dll");
    st.classicInstalled = st.liteInstalled && IsRegularFile(p.classicModDir / L"Scripts" / L"main.lua") &&
                          IsRegularFile(p.classicModDir / L"Scripts" / L"crew_recovery.lua") &&
                          IsRegularFile(p.classicModDir / L"APBU_ClassicCore.dll");
    st.fullInstalled = st.liteInstalled && IsRegularFile(p.fullModDir / L"Scripts" / L"main.lua") &&
                       IsRegularFile(p.fullModDir / L"Scripts" / L"crew_recovery.lua") &&
                       IsRegularFile(p.fullModDir / L"APBU_AirbusCore.dll");
    st.liteHasEnabledTxt = FileExists(p.liteModDir / L"enabled.txt");
    st.classicHasEnabledTxt = FileExists(p.classicModDir / L"enabled.txt");
    st.fullHasEnabledTxt = FileExists(p.fullModDir / L"enabled.txt");
    st.gameRunning = skipProcessCheck ? false : IsGameProcessRunning(p);

    bool modsTxtLite = false;
    bool modsTxtClassic = false;
    bool modsTxtFull = false;
    if (st.modsTxtExists) {
        std::string content;
        if (ReadTextFile(p.modsTxt, content)) {
            std::istringstream iss(content);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::string k;
                int val = 0;
                if (ParseModEntry(line, k, val)) {
                    std::string kl = ToLowerAscii(k);
                    if (kl == "apbutablite") modsTxtLite = (val == 1);
                    else if (kl == "airbusclassicmod") modsTxtClassic = (val == 1);
                    else if (kl == "airbuschaosmod") modsTxtFull = (val == 1);
                }
            }
        }
    }
    // UE4SS v4.0.0 force-loads any mod folder containing enabled.txt even when mods.txt sets : 0!
    st.liteEnabled = modsTxtLite || st.liteHasEnabledTxt;
    st.classicEnabled = modsTxtClassic || st.classicHasEnabledTxt;
    st.fullEnabled = modsTxtFull || st.fullHasEnabledTxt;

    if (!st.gameDirValid) {
        st.currentMode = LaunchMode::Unknown;
        st.detail = L"Game Win64 directory not found.";
        return st;
    }

    if (st.dwmapiActiveExists && st.dwmapiDisabledExists) {
        st.currentMode = LaunchMode::Conflict;
        st.detail = L"Both dwmapi.dll and dwmapi.dll.disabled exist. Resolve manually before switching.";
        return st;
    }

    if (!st.dwmapiActiveExists && st.dwmapiDisabledExists) {
        st.currentMode = LaunchMode::Vanilla;
        st.detail = L"UE4SS loader disabled (dwmapi.dll.disabled). Game runs 100% vanilla.";
        return st;
    }

    if (st.dwmapiActiveExists && !st.dwmapiDisabledExists) {
        if (st.classicEnabled && st.fullEnabled) {
            st.currentMode = LaunchMode::Unknown;
            st.detail = L"Classic and Full Chaos are both enabled. Select one edition to fix this.";
            return st;
        }
        // Recognize pre-shared configurations so applying the current edition upgrades it.
        if (st.classicEnabled || st.fullEnabled) {
            st.currentMode = st.classicEnabled ? LaunchMode::Classic : LaunchMode::FullChaos;
            if (!st.liteInstalled) {
                st.detail = L"The shared Tab player list is missing. Install APBUTabLite to use this edition.";
            } else if (!st.liteEnabled) {
                st.detail = L"Apply this edition again to enable the Tab player list and Steam friends.";
            } else {
                st.detail = L"Automatic crew recovery for hosts. Tab and Steam friends for hosts and guests.";
            }
            return st;
        }
        if (st.liteEnabled) {
            st.currentMode = LaunchMode::Lite;
            st.detail = L"Original gameplay with the Tab player list and Steam friend controls.";
            return st;
        }
        st.currentMode = LaunchMode::Vanilla;
        st.detail = L"UE4SS is active. Apply Vanilla to disable the loader.";
        return st;
    }

    // Neither dwmapi.dll nor dwmapi.dll.disabled exists -> effectively pure vanilla
    st.currentMode = LaunchMode::Vanilla;
    st.detail = L"No dwmapi.dll injector present (pure vanilla).";
    return st;
}

// Keep each previous setting next to its disabled line. This makes reapplying
// Lite idempotent and avoids replacing unrelated edits with a stale file backup.
inline std::string BuildModSelection(std::string raw, LaunchMode target) {
    constexpr char saved[] = "; APBUTabLite saved | ";
    const bool tabOnly = target == LaunchMode::Lite;
    const std::string nl = raw.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    if (raw.compare(0, 3, "\xef\xbb\xbf") == 0) {
        out = raw.substr(0, 3);
        raw.erase(0, 3);
    }
    std::istringstream iss(raw);
    std::vector<std::string> lines;
    for (std::string line; std::getline(iss, line); ) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }

    struct Entry { const char* key; bool enabled; bool found = false; };
    Entry managed[] = {{"AirbusClassicMod", target == LaunchMode::Classic},
                       {"AirbusChaosMod", target == LaunchMode::FullChaos},
                       {"APBUTabLite", target != LaunchMode::Vanilla}};
    auto emit = [&](Entry& e) {
        if (!e.found) out += std::string(e.key) + (e.enabled ? " : 1" : " : 0") + nl;
        e.found = true;
    };

    for (size_t i = 0; i < lines.size(); ++i) {
        std::string line = lines[i];
        std::string k;
        int val = 0;
        if (line.compare(0, sizeof(saved) - 1, saved) == 0) {
            const auto original = line.substr(sizeof(saved) - 1);
            if (ParseModEntry(original, k, val) && val == 1) {
                if (i + 1 == lines.size() || lines[i + 1] != k + " : 0") continue;
                line = original;
                ++i;
            }
        }
        if (ParseModEntry(line, k, val)) {
            const auto lower = ToLowerAscii(k);
            auto entry = std::find_if(std::begin(managed), std::end(managed),
                [&](const Entry& e) { return lower == ToLowerAscii(e.key); });
            if (entry != std::end(managed)) {
                emit(*entry);
                continue;
            }
            if (tabOnly && val == 1) {
                out += saved + line + nl;
                line = k + " : 0";
            }
        }
        out += line + nl;
    }
    for (auto& e : managed) emit(e);
    return out;
}

inline bool UpdateModsTxtAtomic(const fs::path& modsTxtPath, const std::string& outText, std::wstring& outError) {
    fs::path tmpPath = modsTxtPath;
    tmpPath += L".apbu-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            outError = L"Failed to create temporary file: " + tmpPath.wstring();
            return false;
        }
        out.write(outText.data(), static_cast<std::streamsize>(outText.size()));
        out.flush();
        if (!out.good()) {
            out.close(); DeleteFileW(tmpPath.c_str());
            outError = L"Failed to write the temporary settings file.";
            return false;
        }
    }

    if (!MoveFileExW(tmpPath.c_str(), modsTxtPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD err = GetLastError();
        std::error_code ec;
        fs::remove(tmpPath, ec);
        outError = L"Failed to replace settings atomically (Win32 error " + std::to_wstring(err) + L").";
        return false;
    }
    return true;
}

inline bool ApplyMode(const GamePaths& p, LaunchMode target, std::wstring& outError, bool skipProcessCheck = false) {
    outError.clear();
    if (target != LaunchMode::Vanilla && target != LaunchMode::Lite && target != LaunchMode::Classic && target != LaunchMode::FullChaos) {
        outError = L"Invalid target launch mode.";
        return false;
    }

    LauncherState before = DetectState(p, skipProcessCheck);
    if (!before.gameDirValid) {
        outError = L"Game directory is invalid: " + p.win64Dir.wstring();
        return false;
    }
    if (before.gameRunning) {
        outError = L"TrashJet-Win64-Shipping.exe is currently running. Close the game before switching editions.";
        return false;
    }
    if (before.currentMode == LaunchMode::Conflict) {
        outError = L"Conflict: both dwmapi.dll and dwmapi.dll.disabled exist. Remove the unwanted copy first.";
        return false;
    }
    if (target != LaunchMode::Vanilla && !before.liteInstalled) {
        outError = L"This edition requires APBUTabLite. Check main.lua and APBU_TabLite.dll.";
        return false;
    }
    if (target == LaunchMode::Classic && !before.classicInstalled) {
        outError = L"Classic Edition (AirbusClassicMod) is not installed.";
        return false;
    }
    if (target == LaunchMode::FullChaos && !before.fullInstalled) {
        outError = L"Full Chaos Edition (AirbusChaosMod) is not installed.";
        return false;
    }
    if (target!=LaunchMode::Vanilla && !before.supportedBuild) {
        outError = L"This mod requires Steam build 27809580. Select Vanilla until the mods are updated.";
        return false;
    }
    if(target==LaunchMode::Vanilla && !before.dwmapiActiveExists && !before.modsTxtExists) return true;
    if (!before.modsTxtExists) {
        outError = L"Missing mods.txt: " + p.modsTxt.wstring();
        return false;
    }

    const bool wantDwmapi = (target != LaunchMode::Vanilla);
    const bool wantTab = (target != LaunchMode::Vanilla);
    const bool wantClassic = (target == LaunchMode::Classic);
    const bool wantFull = (target == LaunchMode::FullChaos);

    std::string priorMods;
    if (!ReadTextFile(p.modsTxt, priorMods)) {
        outError = L"Could not read the mod selection in " + p.modsTxt.wstring();
        return false;
    }
    const auto updatedMods = BuildModSelection(priorMods, target);
    if (wantDwmapi) {
        if (!before.dwmapiActiveExists && before.dwmapiDisabledExists) {
            if (!MoveFileExW(p.dwmapiDisabled.c_str(), p.dwmapiActive.c_str(), MOVEFILE_WRITE_THROUGH)) {
                outError = L"Failed to enable dwmapi.dll (Win32 error " + std::to_wstring(GetLastError()) + L").";
                return false;
            }
        } else if (!before.dwmapiActiveExists && !before.dwmapiDisabledExists) {
            outError = L"UE4SS injector dwmapi.dll is missing from Win64 directory.";
            return false;
        }
    } else {
        if (before.dwmapiActiveExists && !before.dwmapiDisabledExists) {
            if (!MoveFileExW(p.dwmapiActive.c_str(), p.dwmapiDisabled.c_str(), MOVEFILE_WRITE_THROUGH)) {
                outError = L"Failed to disable dwmapi.dll (Win32 error " + std::to_wstring(GetLastError()) + L").";
                return false;
            }
        }
    }

    auto revertLoader = [&]() {
        if (wantDwmapi != before.dwmapiActiveExists &&
           !MoveFileExW((wantDwmapi ? p.dwmapiActive : p.dwmapiDisabled).c_str(),
                        (wantDwmapi ? p.dwmapiDisabled : p.dwmapiActive).c_str(), MOVEFILE_WRITE_THROUGH))
            outError += L" Could not restore the previous loader state.";
    };
    if (updatedMods != priorMods && !UpdateModsTxtAtomic(p.modsTxt, updatedMods, outError)) {
        revertLoader();
        return false;
    }
    std::vector<std::pair<fs::path,std::string>> markers;
    auto rollback = [&]() {
        for(auto& prev:markers) {
            std::wstring why;
            if(!UpdateModsTxtAtomic(prev.first,prev.second,why))outError+=L" Could not restore a mod override. "+why;
        }
        std::wstring rollbackError;
        if (updatedMods != priorMods && !UpdateModsTxtAtomic(p.modsTxt, priorMods, rollbackError))
            outError += L" Could not restore the previous mod selection. " + rollbackError;
        revertLoader();
    };

    // UE4SS treats enabled.txt as an unconditional override, even with a : 0 entry.
    for (const auto& dir : {p.liteModDir, p.classicModDir, p.fullModDir}) {
        const auto marker = dir / L"enabled.txt";
        if (!FileExists(marker)) continue;
        std::error_code ec;
        std::string stored;
        if (!fs::is_regular_file(marker,ec)||!ReadTextFile(marker,stored)){
            outError=L"Could not read a mod override."; rollback(); return false;
        }
        fs::remove(marker, ec);
        if(!ec)markers.emplace_back(marker,std::move(stored));
        if (ec || FileExists(marker)) {
            outError = L"Could not clear the mod override in " + dir.wstring();
            rollback();
            return false;
        }
    }

    LauncherState after = DetectState(p, skipProcessCheck);
    if (after.currentMode != target ||
        after.liteEnabled != wantTab ||
        after.classicEnabled != wantClassic ||
        after.fullEnabled != wantFull ||
        after.liteHasEnabledTxt ||
        after.classicHasEnabledTxt ||
        after.fullHasEnabledTxt ||
        (wantDwmapi && !after.dwmapiActiveExists) ||
        (!wantDwmapi && after.dwmapiActiveExists)) {
        outError = L"Post-apply verification failed. Please refresh the selection.";
        rollback();
        return false;
    }
    return true;
}

inline std::wstring LoadGameRootFromIni(const fs::path& iniPath, const std::wstring& fallback) {
    std::string raw;
    if (!ReadTextFile(iniPath, raw)) return fallback;
    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = TrimAscii(line);
        if (t.empty() || t[0] == ';' || t[0] == '[' || t[0] == '#') continue;
        auto eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string k = ToLowerAscii(TrimAscii(t.substr(0, eq)));
        std::string v = TrimAscii(t.substr(eq + 1));
        if (k == "gameroot" && !v.empty()) {
            int n = MultiByteToWideChar(CP_UTF8, 0, v.c_str(), static_cast<int>(v.size()), nullptr, 0);
            if (n > 0) {
                std::wstring w(n, L'\0');
                MultiByteToWideChar(CP_UTF8, 0, v.c_str(), static_cast<int>(v.size()), w.data(), n);
                return w;
            }
        }
    }
    return fallback;
}

inline void SaveGameRootToIni(const fs::path& iniPath, const fs::path& gameRoot) {
    std::wstring ws = gameRoot.wstring();
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return;
    std::string utf8(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), utf8.data(), n, nullptr, nullptr);
    std::ofstream out(iniPath, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << "[Paths]\r\nGameRoot=" << utf8 << "\r\n";
}

} // namespace apbu_launcher
