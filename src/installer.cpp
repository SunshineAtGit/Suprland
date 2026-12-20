#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <objbase.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

constexpr int RES_SUPRLAND_EXE  = 101;
constexpr int RES_SUPRCTL_EXE   = 102;
constexpr int RES_SUPRLAND_CONF = 103;
constexpr wchar_t APP_VERSION[] = L"0.1.3";

static std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

static std::wstring toLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

static std::wstring stripTrailingSlash(std::wstring s) {
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

static fs::path getSelfPath() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(std::wstring(buf, len));
}

static fs::path getInstallDir() {
    wchar_t buf[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        return fs::path(buf) / L"Suprland";
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        return fs::path(buf) / L"Suprland";
    }
    return fs::path(L"C:\\Suprland");
}

static fs::path getStartMenuDir() {
    wchar_t buf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf))) {
        return fs::path(buf) / L"Suprland";
    }
    return {};
}

static bool extractResource(int resId, const fs::path& outPath) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hData = LoadResource(nullptr, hRes);
    if (!hData) return false;
    DWORD sz = SizeofResource(nullptr, hRes);
    const void* ptr = LockResource(hData);
    if (!ptr || sz == 0) return false;

    std::ofstream f(outPath, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return false;
    f.write(static_cast<const char*>(ptr), static_cast<std::streamsize>(sz));
    return f.good();
}

static void runHiddenWait(std::wstring cmdLine, const std::wstring& workDir = L"") {
    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr,
                       workDir.empty() ? nullptr : workDir.c_str(), &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 4000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

static bool updateUserPath(const std::wstring& dir, bool add) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Environment", 0, KEY_READ | KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = REG_EXPAND_SZ;
    DWORD bytes = 0;
    std::wstring current;
    if (RegQueryValueExW(hKey, L"Path", nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && bytes > 0) {
        current.resize(bytes / sizeof(wchar_t));
        if (RegQueryValueExW(hKey, L"Path", nullptr, &type,
                             reinterpret_cast<BYTE*>(current.data()), &bytes) == ERROR_SUCCESS) {
            while (!current.empty() && current.back() == L'\0') current.pop_back();
        } else {
            current.clear();
        }
    }

    std::wstring targetNorm = toLowerW(stripTrailingSlash(dir));
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (start <= current.size()) {
        size_t semi = current.find(L';', start);
        std::wstring seg = (semi == std::wstring::npos)
                               ? current.substr(start)
                               : current.substr(start, semi - start);
        if (!seg.empty()) {
            if (toLowerW(stripTrailingSlash(seg)) != targetNorm) {
                parts.push_back(seg);
            }
        }
        if (semi == std::wstring::npos) break;
        start = semi + 1;
    }

    if (add) parts.push_back(dir);

    std::wstring updated;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) updated += L';';
        updated += parts[i];
    }

    LSTATUS st = RegSetValueExW(hKey, L"Path", 0, REG_EXPAND_SZ,
                                reinterpret_cast<const BYTE*>(updated.c_str()),
                                static_cast<DWORD>((updated.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);

    if (st == ERROR_SUCCESS) {
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                            reinterpret_cast<LPARAM>(L"Environment"),
                            SMTO_ABORTIFHUNG, 2000, nullptr);
        return true;
    }
    return false;
}

static bool createShortcut(const fs::path& lnkPath, const fs::path& targetPath,
                           const std::wstring& args, const fs::path& workDir) {
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&psl)))) {
        return false;
    }
    psl->SetPath(targetPath.c_str());
    if (!args.empty()) psl->SetArguments(args.c_str());
    psl->SetWorkingDirectory(workDir.c_str());

    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf)))) {
        ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

static void registerUninstaller(const fs::path& installDir, const fs::path& uninstallerExe) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Suprland",
                        0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }

    auto setStr = [&](const wchar_t* name, const std::wstring& val) {
        RegSetValueExW(hKey, name, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    };
    auto setDword = [&](const wchar_t* name, DWORD val) {
        RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
    };

    setStr(L"DisplayName", L"Suprland");
    setStr(L"DisplayVersion", APP_VERSION);
    setStr(L"Publisher", L"SunshineAtGit");
    setStr(L"InstallLocation", installDir.wstring());
    setStr(L"DisplayIcon", (installDir / L"suprland.exe").wstring());
    setStr(L"UninstallString", L"\"" + uninstallerExe.wstring() + L"\" --uninstall");
    setStr(L"QuietUninstallString", L"\"" + uninstallerExe.wstring() + L"\" --uninstall --silent");
    setDword(L"NoModify", 1);
    setDword(L"NoRepair", 1);
    RegCloseKey(hKey);
}

static bool askYesNo(const std::string& prompt, bool defaultYes = true) {
    std::cout << prompt << (defaultYes ? " [Y/n]: " : " [y/N]: ");
    std::string line;
    std::getline(std::cin, line);
    if (line.empty()) return defaultYes;
    char c = static_cast<char>(std::tolower(static_cast<unsigned char>(line[0])));
    return c == 'y';
}

static int doUninstall(bool silent) {
    fs::path installDir = getInstallDir();
    std::cout << "=== sꓵprland Uninstaller ===\n\n";
    if (!silent && !askYesNo("Remove sꓵprland, PATH entry, and shortcuts?", true)) {
        std::cout << "Cancelled.\n";
        return 0;
    }

    fs::path suprctl = installDir / L"suprctl.exe";
    if (fs::exists(suprctl)) {
        std::cout << "[1/5] Stopping running sꓵprland...\n";
        runHiddenWait(L"\"" + suprctl.wstring() + L"\" exit", installDir.wstring());
        Sleep(400);
    }

    std::cout << "[2/5] Removing autostart entry...\n";
    HKEY hRun = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &hRun) == ERROR_SUCCESS) {
        RegDeleteValueW(hRun, L"Suprland");
        RegCloseKey(hRun);
    }

    std::cout << "[3/5] Cleaning User PATH...\n";
    updateUserPath(installDir.wstring(), false);

    std::cout << "[4/5] Removing Start Menu shortcuts & uninstall entry...\n";
    std::error_code ec;
    fs::path smDir = getStartMenuDir();
    if (!smDir.empty()) fs::remove_all(smDir, ec);
    RegDeleteTreeW(HKEY_CURRENT_USER,
                   L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Suprland");

    std::cout << "[5/5] Deleting installed files...\n";
    // Use ping instead of `timeout` because `timeout` fails immediately under detached/redirected stdin.
    std::wstring delCmd =
        L"cmd.exe /d /c \"ping 127.0.0.1 -n 3 >nul & rmdir /s /q \"" + installDir.wstring() + L"\"\"";
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, delCmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    } else {
        std::cerr << "[WARN] Could not schedule folder removal. Please delete manually: "
                  << wideToUtf8(installDir.wstring()) << "\n";
    }

    std::cout << "\nsꓵprland has been uninstalled.\n";
    if (!silent) {
        std::cout << "Press Enter to close...";
        std::string dummy;
        std::getline(std::cin, dummy);
    }
    return 0;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);

    bool silent = false;
    bool uninstall = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--silent") silent = true;
        else if (a == "--uninstall") uninstall = true;
    }

    if (uninstall) return doUninstall(silent);

    fs::path installDir = getInstallDir();
    std::cout << "======================================\n"
              << "       sꓵprland Installer (Win64)\n"
              << "======================================\n"
              << "Install folder: " << wideToUtf8(installDir.wstring()) << "\n\n";

    if (!silent && !askYesNo("Proceed with installation?", true)) {
        std::cout << "Cancelled.\n";
        return 0;
    }

    fs::path existingCtl = installDir / L"suprctl.exe";
    if (fs::exists(existingCtl)) {
        std::cout << "[0/5] Stopping existing sꓵprland instance...\n";
        runHiddenWait(L"\"" + existingCtl.wstring() + L"\" exit", installDir.wstring());
        Sleep(450);
    }

    std::error_code ec;
    fs::create_directories(installDir, ec);
    if (ec) {
        std::cerr << "[ERROR] Could not create directory: " << wideToUtf8(installDir.wstring()) << "\n";
        return 1;
    }

    std::cout << "[1/5] Extracting suprland.exe, suprctl.exe, and suprland.conf...\n";
    fs::path wmExe   = installDir / L"suprland.exe";
    fs::path ctlExe  = installDir / L"suprctl.exe";
    fs::path confDst = installDir / L"suprland.conf";

    if (!extractResource(RES_SUPRLAND_EXE, wmExe)) {
        std::cerr << "[ERROR] Failed to write suprland.exe (close running instance first).\n";
        return 1;
    }
    if (!extractResource(RES_SUPRCTL_EXE, ctlExe)) {
        std::cerr << "[ERROR] Failed to write suprctl.exe.\n";
        return 1;
    }
    if (!fs::exists(confDst)) {
        if (!extractResource(RES_SUPRLAND_CONF, confDst)) {
            std::cerr << "[ERROR] Failed to write suprland.conf.\n";
            return 1;
        }
    } else {
        if (extractResource(RES_SUPRLAND_CONF, installDir / L"suprland.conf.default")) {
            std::cout << "      (Kept your existing suprland.conf; wrote suprland.conf.default)\n";
        } else {
            std::cerr << "[WARN] Could not write suprland.conf.default (kept existing suprland.conf).\n";
        }
    }

    std::cout << "[2/5] Installing uninstaller...\n";
    fs::path uninstExe = installDir / L"uninstall.exe";
    fs::path selfPath = getSelfPath();
    if (toLowerW(selfPath.wstring()) != toLowerW(uninstExe.wstring())) {
        ec.clear();
        fs::copy_file(selfPath, uninstExe, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            std::cerr << "[ERROR] Failed to install uninstaller: " << wideToUtf8(uninstExe.wstring()) << "\n";
            return 1;
        }
    }
    registerUninstaller(installDir, uninstExe);

    std::cout << "[3/5] Adding sꓵprland to User PATH...\n";
    if (!updateUserPath(installDir.wstring(), true)) {
        std::cerr << "[WARN] Failed to update User PATH.\n";
    }

    std::cout << "[4/5] Creating Start Menu shortcuts...\n";
    fs::path smDir = getStartMenuDir();
    if (!smDir.empty()) {
        ec.clear();
        fs::create_directories(smDir, ec);
        if (ec) {
            std::cerr << "[WARN] Could not create Start Menu folder.\n";
        } else {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            bool ok1 = createShortcut(smDir / L"sꓵprland.lnk", wmExe, L"--silent", installDir);
            bool ok2 = createShortcut(smDir / L"sꓵprland (Console).lnk", wmExe, L"", installDir);
            bool ok3 = createShortcut(smDir / L"Edit suprland.conf.lnk", confDst, L"", installDir);
            if (SUCCEEDED(hr)) CoUninitialize();
            if (!ok1 || !ok2 || !ok3) {
                std::cerr << "[WARN] One or more Start Menu shortcuts could not be created.\n";
            }
        }
    }

    std::cout << "[5/5] Finalizing...\n";
    bool enableAutostart = silent ? true : askYesNo("\nStart sꓵprland silently when Windows boots?", true);
    if (enableAutostart) {
        runHiddenWait(L"\"" + wmExe.wstring() + L"\" --install-autostart", installDir.wstring());
        std::cout << "      Autostart enabled.\n";
    }

    bool launchNow = silent ? false : askYesNo("Launch sꓵprland now?", true);
    if (launchNow) {
        ShellExecuteW(nullptr, L"open", wmExe.c_str(), L"--silent", installDir.c_str(), SW_SHOWNORMAL);
    }

    std::cout << "\nDone! Open a new terminal to use `suprctl status` from anywhere.\n";
    if (!silent) {
        std::cout << "Press Enter to close...";
        std::string dummy;
        std::getline(std::cin, dummy);
    }
    return 0;
}