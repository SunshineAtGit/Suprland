// sꓵprland — Single-File C++20 Win32 Tiling Window Manager
// Direct3D 11 + Direct2D 1.1 + DirectComposition + WebSocket IPC (127.0.0.1:6123)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <bcrypt.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

// Safe Windows 11 DWM attribute constants (works on Win10 & Win11 SDKs)
constexpr DWORD SUPR_DWMWA_WINDOW_CORNER_PREFERENCE = 33;
constexpr DWORD SUPR_DWMWA_SYSTEMBACKDROP_TYPE      = 38;
constexpr DWORD SUPR_DWMSBT_NONE       = 1;
constexpr DWORD SUPR_DWMSBT_MAINWINDOW = 2; // Mica
constexpr DWORD SUPR_DWMSBT_TRANSIENT  = 3; // Acrylic
constexpr DWORD SUPR_DWMSBT_TABBED     = 4; // Tabbed Mica

// Custom window messages
constexpr UINT WM_APP_BIND          = WM_APP + 10;
constexpr UINT WM_APP_IPC           = WM_APP + 11;
constexpr UINT WM_APP_DISPLAYCHANGE = WM_APP + 12;

constexpr int NUM_WORKSPACES = 9;
constexpr double PI_D = 3.14159265358979323846;

static std::string g_ipcToken;
static std::atomic<int> g_ipcActiveThreads{ 0 };
static HWND g_msgHwndRef = nullptr;

// Modifier bitmask for custom keybinds
enum ModBits : uint32_t {
    MOD_NONE_B  = 0,
    MOD_ALT_B   = 1 << 0,
    MOD_CTRL_B  = 1 << 1,
    MOD_SHIFT_B = 1 << 2,
    MOD_WIN_B   = 1 << 3
};

struct ColorRGB {
    float r = 1.0f, g = 1.0f, b = 1.0f;
};

struct Bezier {
    double x1 = 0.05, y1 = 0.9, x2 = 0.1, y2 = 1.05;
    double eval(double t) const {
        if (t <= 0.0) return 0.0;
        if (t >= 1.0) return 1.0;
        double u = t;
        for (int i = 0; i < 6; ++i) {
            double mu = 1.0 - u;
            double x = 3.0 * mu * mu * u * x1 + 3.0 * mu * u * u * x2 + u * u * u;
            double dx = 3.0 * mu * mu * x1 + 6.0 * mu * u * (x2 - x1) + 3.0 * u * u * (1.0 - x2);
            if (std::abs(dx) < 1e-6) break;
            u = std::clamp(u - (x - t) / dx, 0.0, 1.0);
        }
        double mu = 1.0 - u;
        return 3.0 * mu * mu * u * y1 + 3.0 * mu * u * u * y2 + u * u * u;
    }
};

struct WindowRule {
    std::string action;      // float, workspace, scratchpad, size
    int arg1 = 0;
    int arg2 = 0;
    std::string matchKind;   // proc, class, title
    std::string matchPattern;
};

struct KeyBind {
    uint32_t mods = 0;
    UINT vk = 0;
    std::string action;
    std::string args;
};

struct Config {
    std::string loadedPath;

    // Layout
    int gapsIn = 8;
    int gapsOut = 14;
    int barTop = 0;
    int barBottom = 0;

    // GPU Active Border & Eyecandy
    float borderSize = 3.0f;
    float borderRadius = 11.0f;
    ColorRGB col1{ 1.0f, 0.50f, 0.37f };   // Peach  #FF7E5F
    ColorRGB col2{ 0.85f, 0.27f, 0.94f };  // Magenta #D946EF
    ColorRGB col3{ 0.49f, 0.23f, 0.93f };  // Violet  #7C3AED
    bool useCol3 = true;
    float gradientSpeed = 1.6f;

    float glowSize = 18.0f;
    float glowIntensity = 0.55f;
    int borderGlideMs = 170;
    bool borderShimmer = true;
    bool focusPulse = true;
    bool wsHud = true;
    bool wsSweep = true;

    // Windows 11 DWM visual tweaks
    int dwmRoundCorners = 2;               // 0=default, 1=square, 2=round, 3=round-small
    std::string dwmBackdrop = "none";      // none | mica | acrylic | tabbed

    // Opacity & Move Translucency
    float activeOpacity = 1.0f;
    float inactiveOpacity = 1.0f;
    float moveOpacity = 0.72f;             // Translucent ONLY while moving
    bool moveOpacityOnAnim = true;         // Also translucent while gliding in tile swaps

    // Window & Workspace Animations
    int animMs = 230;
    Bezier animBezier{ 0.05, 0.9, 0.1, 1.05 };
    bool animateWindows = true;

    std::string wsAnim = "slidefade";      // slide | slidefade | slidevert | fade | none
    int wsAnimMs = 260;
    Bezier wsBezier{ 0.05, 0.9, 0.1, 1.05 };

    // Defaults
    std::string terminal = "wt.exe";
    std::vector<WindowRule> rules;
    std::vector<KeyBind> binds;
};

// ============================================================================
// String & Win32 Utilities
// ============================================================================

static std::string trim(std::string s) {
    auto isWs = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isWs(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isWs(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

static std::string toLowerA(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

static std::string toUpperA(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

static std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

static std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

static bool parseHexColor(std::string s, ColorRGB& out) {
    s = trim(s);
    if (!s.empty() && s[0] == '#') s.erase(s.begin());
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.erase(0, 2);
    if (s.size() != 6) return false;
    try {
        unsigned long v = std::stoul(s, nullptr, 16);
        out.r = ((v >> 16) & 0xFF) / 255.0f;
        out.g = ((v >> 8) & 0xFF) / 255.0f;
        out.b = (v & 0xFF) / 255.0f;
        return true;
    } catch (...) {
        return false;
    }
}

static fs::path getExeDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(std::wstring(buf, len)).parent_path();
}

static fs::path getDataDir() {
    wchar_t buf[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        return fs::path(buf) / L"Suprland";
    }
    return getExeDir();
}

static fs::path getTokenPath() {
    return getDataDir() / L"ipc.token";
}

static fs::path getHiddenStatePath() {
    return getDataDir() / L"hidden_windows.txt";
}

static bool constTimeEqual(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

static std::string generateHexToken(size_t numBytes = 16) {
    std::vector<uint8_t> buf(numBytes);
    if (BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(buf.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return {};
    }
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(numBytes * 2);
    for (uint8_t b : buf) {
        out.push_back(hex[(b >> 4) & 0xF]);
        out.push_back(hex[b & 0xF]);
    }
    return out;
}

static void writeIpcTokenFile(const std::string& token) {
    if (token.empty()) return;
    std::error_code ec;
    fs::path dir = getDataDir();
    fs::create_directories(dir, ec);
    std::ofstream f(getTokenPath(), std::ios::trunc);
    if (f.is_open()) {
        f << token << "\n";
    }
}

static void removeIpcTokenFile() {
    std::error_code ec;
    fs::remove(getTokenPath(), ec);
}

static double nowSeconds() {
    static LARGE_INTEGER freq = []() { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(freq.QuadPart);
}

static RECT getVisualRect(HWND hwnd) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        GetWindowRect(hwnd, &r);
    }
    return r;
}

static std::string getWindowTitleUtf8(HWND hwnd) {
    wchar_t buf[512]{};
    int len = GetWindowTextW(hwnd, buf, 512);
    return wideToUtf8(std::wstring(buf, std::max(0, len)));
}

static std::string getWindowClassUtf8(HWND hwnd) {
    wchar_t buf[256]{};
    int len = GetClassNameW(hwnd, buf, 256);
    return wideToUtf8(std::wstring(buf, std::max(0, len)));
}

static std::string getProcessNameUtf8(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return {};
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    wchar_t buf[MAX_PATH]{};
    DWORD sz = MAX_PATH;
    std::string name;
    if (QueryFullProcessImageNameW(h, 0, buf, &sz)) {
        name = wideToUtf8(fs::path(std::wstring(buf, sz)).filename().wstring());
    }
    CloseHandle(h);
    return name;
}

static void spawnDetached(const std::string& cmdUtf8) {
    std::string cmd = trim(cmdUtf8);
    if (cmd.empty()) return;
    std::thread([cmd]() {
        std::wstring wcmd = utf8ToWide(cmd);
        std::wstring file, params;
        if (!wcmd.empty() && wcmd.front() == L'"') {
            size_t i = 1;
            while (i < wcmd.size()) {
                if (wcmd[i] == L'\\' && i + 1 < wcmd.size() && wcmd[i + 1] == L'"') {
                    file.push_back(L'"');
                    i += 2;
                    continue;
                }
                if (wcmd[i] == L'"') {
                    ++i;
                    break;
                }
                file.push_back(wcmd[i++]);
            }
            while (i < wcmd.size() && std::iswspace(wcmd[i])) ++i;
            if (i < wcmd.size()) params = wcmd.substr(i);
        } else {
            size_t sp = wcmd.find(L' ');
            if (sp != std::wstring::npos) {
                file = wcmd.substr(0, sp);
                size_t pStart = sp + 1;
                while (pStart < wcmd.size() && std::iswspace(wcmd[pStart])) ++pStart;
                params = wcmd.substr(pStart);
            } else {
                file = wcmd;
            }
        }
        if (file.empty()) return;
        ShellExecuteW(nullptr, L"open", file.c_str(),
                      params.empty() ? nullptr : params.c_str(),
                      nullptr, SW_SHOWNORMAL);
    }).detach();
}

static bool isWindowCloakedByOS(HWND hwnd) {
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

// ============================================================================
// Keybind Name -> VK & Modifier Parser
// ============================================================================

static UINT parseKeyName(std::string key) {
    key = toUpperA(trim(key));
    if (key.empty()) return 0;
    if (key.size() == 1) {
        char c = key[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return static_cast<UINT>(c);
        switch (c) {
            case '[': return VK_OEM_4;
            case ']': return VK_OEM_6;
            case '`': case '~': return VK_OEM_3;
            case '-': return VK_OEM_MINUS;
            case '=': case '+': return VK_OEM_PLUS;
            case ';': return VK_OEM_1;
            case '\'': return VK_OEM_7;
            case ',': return VK_OEM_COMMA;
            case '.': return VK_OEM_PERIOD;
            case '/': return VK_OEM_2;
            case '\\': return VK_OEM_5;
            default: break;
        }
    }
    static const std::unordered_map<std::string, UINT> kMap = {
        {"ENTER", VK_RETURN}, {"RETURN", VK_RETURN}, {"SPACE", VK_SPACE},
        {"TAB", VK_TAB}, {"ESC", VK_ESCAPE}, {"ESCAPE", VK_ESCAPE},
        {"BACKSPACE", VK_BACK}, {"BS", VK_BACK},
        {"DELETE", VK_DELETE}, {"DEL", VK_DELETE},
        {"INSERT", VK_INSERT}, {"INS", VK_INSERT},
        {"HOME", VK_HOME}, {"END", VK_END},
        {"PAGEUP", VK_PRIOR}, {"PGUP", VK_PRIOR},
        {"PAGEDOWN", VK_NEXT}, {"PGDN", VK_NEXT},
        {"LEFT", VK_LEFT}, {"RIGHT", VK_RIGHT}, {"UP", VK_UP}, {"DOWN", VK_DOWN},
        {"LBRACKET", VK_OEM_4}, {"BRACKETLEFT", VK_OEM_4},
        {"RBRACKET", VK_OEM_6}, {"BRACKETRIGHT", VK_OEM_6},
        {"GRAVE", VK_OEM_3}, {"TILDE", VK_OEM_3}, {"BACKTICK", VK_OEM_3},
        {"MINUS", VK_OEM_MINUS}, {"EQUAL", VK_OEM_PLUS}, {"PLUS", VK_OEM_PLUS},
        {"SEMICOLON", VK_OEM_1}, {"APOSTROPHE", VK_OEM_7}, {"QUOTE", VK_OEM_7},
        {"COMMA", VK_OEM_COMMA}, {"PERIOD", VK_OEM_PERIOD}, {"DOT", VK_OEM_PERIOD},
        {"SLASH", VK_OEM_2}, {"BACKSLASH", VK_OEM_5},
        {"F1", VK_F1}, {"F2", VK_F2}, {"F3", VK_F3}, {"F4", VK_F4},
        {"F5", VK_F5}, {"F6", VK_F6}, {"F7", VK_F7}, {"F8", VK_F8},
        {"F9", VK_F9}, {"F10", VK_F10}, {"F11", VK_F11}, {"F12", VK_F12}
    };
    auto it = kMap.find(key);
    return (it != kMap.end()) ? it->second : 0;
}

static uint32_t parseModMask(std::string modStr) {
    modStr = toUpperA(trim(modStr));
    uint32_t mask = 0;
    std::string tok;
    auto flushTok = [&]() {
        if (tok.empty()) return;
        if (tok == "ALT" || tok == "MOD1") mask |= MOD_ALT_B;
        else if (tok == "CTRL" || tok == "CONTROL") mask |= MOD_CTRL_B;
        else if (tok == "SHIFT") mask |= MOD_SHIFT_B;
        else if (tok == "WIN" || tok == "SUPER" || tok == "META" || tok == "MOD4") mask |= MOD_WIN_B;
        tok.clear();
    };
    for (char c : modStr) {
        if (c == '+' || c == ' ' || c == '\t' || c == '|') flushTok();
        else tok.push_back(c);
    }
    flushTok();
    return mask;
}

static void addDefaultBinds(Config& cfg) {
    cfg.binds.clear();
    auto add = [&](uint32_t m, UINT vk, std::string act, std::string args = "") {
        cfg.binds.push_back(KeyBind{ m, vk, std::move(act), std::move(args) });
    };
    add(MOD_ALT_B, VK_RETURN, "exec", cfg.terminal);

    add(MOD_ALT_B, 'H', "focus", "l");
    add(MOD_ALT_B, 'J', "focus", "d");
    add(MOD_ALT_B, 'K', "focus", "u");
    add(MOD_ALT_B, 'L', "focus", "r");
    add(MOD_ALT_B, VK_LEFT,  "focus", "l");
    add(MOD_ALT_B, VK_DOWN,  "focus", "d");
    add(MOD_ALT_B, VK_UP,    "focus", "u");
    add(MOD_ALT_B, VK_RIGHT, "focus", "r");

    add(MOD_ALT_B | MOD_SHIFT_B, 'H', "swap", "l");
    add(MOD_ALT_B | MOD_SHIFT_B, 'J', "swap", "d");
    add(MOD_ALT_B | MOD_SHIFT_B, 'K', "swap", "u");
    add(MOD_ALT_B | MOD_SHIFT_B, 'L', "swap", "r");
    add(MOD_ALT_B | MOD_SHIFT_B, VK_LEFT,  "swap", "l");
    add(MOD_ALT_B | MOD_SHIFT_B, VK_DOWN,  "swap", "d");
    add(MOD_ALT_B | MOD_SHIFT_B, VK_UP,    "swap", "u");
    add(MOD_ALT_B | MOD_SHIFT_B, VK_RIGHT, "swap", "r");

    add(MOD_ALT_B, VK_OEM_4, "splitratio", "-0.1");
    add(MOD_ALT_B, VK_OEM_6, "splitratio", "0.1");

    for (int i = 1; i <= 9; ++i) {
        add(MOD_ALT_B, static_cast<UINT>('0' + i), "workspace", std::to_string(i));
        add(MOD_ALT_B | MOD_SHIFT_B, static_cast<UINT>('0' + i), "movetoworkspace", std::to_string(i));
    }

    add(MOD_ALT_B, 'F', "togglefloating");
    add(MOD_ALT_B, 'S', "movetospecial");
    add(MOD_ALT_B | MOD_SHIFT_B, 'S', "togglespecial");
    add(MOD_ALT_B, VK_OEM_3, "togglespecial");
    add(MOD_ALT_B, 'Q', "killactive");
    add(MOD_ALT_B, 'R', "reload");
    add(MOD_ALT_B | MOD_SHIFT_B, 'E', "exit");
}

static bool parseBezier(const std::string& val, Bezier& out) {
    std::vector<double> nums;
    std::stringstream ss(val);
    std::string item;
    while (std::getline(ss, item, ',')) {
        try { nums.push_back(std::stod(trim(item))); } catch (...) {}
    }
    if (nums.size() == 4) {
        out = { nums[0], nums[1], nums[2], nums[3] };
        return true;
    }
    return false;
}

static std::string expandVars(std::string s, const std::unordered_map<std::string, std::string>& vars) {
    std::vector<std::pair<std::string, std::string>> sorted(vars.begin(), vars.end());
    std::sort(sorted.begin(), sorted.end(),
              [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    for (const auto& [k, v] : sorted) {
        size_t pos = 0;
        while ((pos = s.find(k, pos)) != std::string::npos) {
            s.replace(pos, k.size(), v);
            pos += v.size();
        }
    }
    return s;
}

static std::string stripConfigComment(const std::string& line) {
    bool seenEq = false;
    bool afterEqHasNonWs = false;
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"' && (i == 0 || line[i - 1] != '\\')) {
            inQuotes = !inQuotes;
        }
        if (!inQuotes) {
            if (c == '=' && !seenEq) {
                seenEq = true;
                continue;
            }
            if (c == '#') {
                if (!seenEq) {
                    return line.substr(0, i);
                }
                bool prevWs = std::isspace(static_cast<unsigned char>(line[i - 1])) != 0;
                if (prevWs && afterEqHasNonWs) {
                    return line.substr(0, i);
                }
                // Treat `# ...` right after `=` (whitespace or EOL) as comment, preserve `#RRGGBB`
                if (prevWs && !afterEqHasNonWs &&
                    (i + 1 >= line.size() || std::isspace(static_cast<unsigned char>(line[i + 1])) != 0)) {
                    return line.substr(0, i);
                }
            }
        }
        if (seenEq && std::isspace(static_cast<unsigned char>(c)) == 0) {
            afterEqHasNonWs = true;
        }
    }
    return line;
}

static Config loadConfig() {
    Config cfg;
    fs::path p = getExeDir() / L"suprland.conf";
    if (!fs::exists(p)) {
        fs::path cwdP = fs::current_path() / L"suprland.conf";
        if (fs::exists(cwdP)) p = cwdP;
    }

    std::unordered_map<std::string, std::string> vars;
    bool customBindsFound = false;

    std::ifstream f(p);
    if (f.is_open()) {
        cfg.loadedPath = wideToUtf8(p.wstring());
        std::string line;
        while (std::getline(f, line)) {
            line = trim(stripConfigComment(line));
            if (line.empty()) continue;

            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = trim(line.substr(0, eq));
            std::string val = trim(line.substr(eq + 1));

            if (!key.empty() && key[0] == '$') {
                vars[key] = expandVars(val, vars);
                continue;
            }

            val = expandVars(val, vars);
            std::string kLow = toLowerA(key);

            try {
                if (kLow == "gaps_in") cfg.gapsIn = std::clamp(std::stoi(val), 0, 100);
                else if (kLow == "gaps_out") cfg.gapsOut = std::clamp(std::stoi(val), 0, 200);
                else if (kLow == "bar_top") cfg.barTop = std::clamp(std::stoi(val), 0, 300);
                else if (kLow == "bar_bottom") cfg.barBottom = std::clamp(std::stoi(val), 0, 300);
                else if (kLow == "border_size") cfg.borderSize = std::stof(val);
                else if (kLow == "border_radius") cfg.borderRadius = std::stof(val);
                else if (kLow == "col_active_1") parseHexColor(val, cfg.col1);
                else if (kLow == "col_active_2") parseHexColor(val, cfg.col2);
                else if (kLow == "col_active_3") {
                    if (toLowerA(val) == "none" || val.empty()) cfg.useCol3 = false;
                    else cfg.useCol3 = parseHexColor(val, cfg.col3);
                }
                else if (kLow == "gradient_speed") cfg.gradientSpeed = std::stof(val);
                else if (kLow == "glow_size") cfg.glowSize = std::clamp(std::stof(val), 0.0f, 48.0f);
                else if (kLow == "glow_intensity") cfg.glowIntensity = std::clamp(std::stof(val), 0.0f, 1.0f);
                else if (kLow == "border_glide_ms") cfg.borderGlideMs = std::clamp(std::stoi(val), 0, 1000);
                else if (kLow == "border_shimmer") cfg.borderShimmer = (std::stoi(val) != 0);
                else if (kLow == "focus_pulse") cfg.focusPulse = (std::stoi(val) != 0);
                else if (kLow == "ws_hud") cfg.wsHud = (std::stoi(val) != 0);
                else if (kLow == "ws_sweep") cfg.wsSweep = (std::stoi(val) != 0);
                else if (kLow == "dwm_round_corners") cfg.dwmRoundCorners = std::clamp(std::stoi(val), 0, 3);
                else if (kLow == "dwm_backdrop") cfg.dwmBackdrop = toLowerA(val);
                else if (kLow == "active_opacity") cfg.activeOpacity = std::clamp(std::stof(val), 0.25f, 1.0f);
                else if (kLow == "inactive_opacity") cfg.inactiveOpacity = std::clamp(std::stof(val), 0.25f, 1.0f);
                else if (kLow == "move_opacity") cfg.moveOpacity = std::clamp(std::stof(val), 0.20f, 1.0f);
                else if (kLow == "move_opacity_on_anim") cfg.moveOpacityOnAnim = (std::stoi(val) != 0);
                else if (kLow == "anim_ms") cfg.animMs = std::clamp(std::stoi(val), 0, 1500);
                else if (kLow == "bezier") parseBezier(val, cfg.animBezier);
                else if (kLow == "animate_windows") cfg.animateWindows = (std::stoi(val) != 0);
                else if (kLow == "ws_anim") cfg.wsAnim = toLowerA(val);
                else if (kLow == "ws_anim_ms") cfg.wsAnimMs = std::clamp(std::stoi(val), 0, 1500);
                else if (kLow == "ws_bezier") parseBezier(val, cfg.wsBezier);
                else if (kLow == "terminal") {
                    cfg.terminal = val;
                    vars["$terminal"] = val;
                }
                else if (kLow == "windowrule") {
                    size_t comma = val.find(',');
                    if (comma != std::string::npos) {
                        std::string left = trim(val.substr(0, comma));
                        std::string right = trim(val.substr(comma + 1));
                        size_t colon = right.find(':');
                        if (colon != std::string::npos) {
                            WindowRule wr;
                            wr.matchKind = toLowerA(trim(right.substr(0, colon)));
                            wr.matchPattern = trim(right.substr(colon + 1));
                            std::stringstream ls(left);
                            ls >> wr.action;
                            wr.action = toLowerA(wr.action);
                            if (wr.action == "workspace") ls >> wr.arg1;
                            else if (wr.action == "size") { ls >> wr.arg1 >> wr.arg2; }
                            if (!wr.action.empty() && !wr.matchPattern.empty()) {
                                cfg.rules.push_back(std::move(wr));
                            }
                        }
                    }
                }
                else if (kLow == "bind") {
                    std::vector<std::string> parts;
                    size_t start = 0;
                    for (int idx = 0; idx < 3; ++idx) {
                        size_t c = val.find(',', start);
                        if (c == std::string::npos) {
                            parts.push_back(trim(val.substr(start)));
                            start = std::string::npos;
                            break;
                        }
                        parts.push_back(trim(val.substr(start, c - start)));
                        start = c + 1;
                    }
                    if (start != std::string::npos) {
                        parts.push_back(trim(val.substr(start)));
                    }
                    if (parts.size() >= 3) {
                        uint32_t mods = parseModMask(parts[0]);
                        UINT vk = parseKeyName(parts[1]);
                        std::string act = toLowerA(parts[2]);
                        std::string args = (parts.size() >= 4) ? parts[3] : "";
                        if (vk != 0 && !act.empty()) {
                            customBindsFound = true;
                            cfg.binds.push_back(KeyBind{ mods, vk, act, args });
                        }
                    }
                }
            } catch (...) {}
        }
    }

    if (!customBindsFound) {
        addDefaultBinds(cfg);
    }
    return cfg;
}

// ============================================================================
// Safe Opacity Tracker (Restores Original Window State Cleanly)
// ============================================================================

struct OrigOpacityState {
    bool hadLayered = false;
    BYTE origAlpha = 255;
    COLORREF origKey = 0;
    DWORD origFlags = 0;
    BYTE currentAlpha = 255;
};

static std::unordered_map<HWND, OrigOpacityState> g_opacityMap;

static void applyWindowAlpha(HWND hwnd, BYTE targetAlpha) {
    if (!hwnd || !IsWindow(hwnd)) return;

    auto it = g_opacityMap.find(hwnd);
    if (it == g_opacityMap.end()) {
        if (targetAlpha == 255) return;
        OrigOpacityState st;
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        st.hadLayered = (ex & WS_EX_LAYERED) != 0;
        if (st.hadLayered) {
            if (!GetLayeredWindowAttributes(hwnd, &st.origKey, &st.origAlpha, &st.origFlags)) {
                return; // Custom UpdateLayeredWindow surface — do not modify
            }
            st.currentAlpha = st.origAlpha;
        } else {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
            st.currentAlpha = 255;
        }
        it = g_opacityMap.emplace(hwnd, st).first;
    }

    if (it->second.currentAlpha == targetAlpha) return;

    if (targetAlpha == 255 && !it->second.hadLayered) {
        SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_LAYERED) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
        }
        g_opacityMap.erase(it);
    } else if (targetAlpha == 255 && it->second.hadLayered) {
        SetLayeredWindowAttributes(hwnd, it->second.origKey, it->second.origAlpha, it->second.origFlags);
        it->second.currentAlpha = it->second.origAlpha;
    } else {
        DWORD flags = LWA_ALPHA;
        COLORREF key = 0;
        if (it->second.hadLayered && (it->second.origFlags & LWA_COLORKEY)) {
            flags |= LWA_COLORKEY;
            key = it->second.origKey;
        }
        SetLayeredWindowAttributes(hwnd, key, targetAlpha, flags);
        it->second.currentAlpha = targetAlpha;
    }
}

static void restoreAllOpacities() {
    std::vector<HWND> list;
    list.reserve(g_opacityMap.size());
    for (auto& [h, _] : g_opacityMap) list.push_back(h);
    for (HWND h : list) applyWindowAlpha(h, 255);
    g_opacityMap.clear();
}

// ============================================================================
// GPU Direct3D 11 + Direct2D 1.1 + DirectComposition Eyecandy Overlay
// ============================================================================

struct FocusPulseAnim {
    D2D1_RECT_F rect{};
    double startTime = 0.0;
    double duration = 0.32;
    bool active = false;
};

struct WsHudState {
    double lastTriggerTime = -10.0;
    float currentPillPos = 0.0f;
    float fromPillPos = 0.0f;
    float targetPillPos = 0.0f;
    double pillAnimStart = 0.0;
    int sweepDir = 0;
    double sweepStart = -10.0;
};

class GpuOverlay {
public:
    HWND hwnd = nullptr;
    int width = 1920;
    int height = 1080;
    int originX = 0;
    int originY = 0;

    ComPtr<ID3D11Device> d3dDev;
    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDev;
    ComPtr<ID2D1DeviceContext> d2dCtx;
    ComPtr<ID2D1Bitmap1> targetBmp;
    ComPtr<IDCompositionDevice> dcompDev;
    ComPtr<IDCompositionTarget> dcompTarget;
    ComPtr<IDCompositionVisual> dcompVisual;

    // Cached Direct2D resources (avoid per-frame COM allocations)
    ComPtr<ID2D1GradientStopCollection> cachedGradStops;
    ComPtr<ID2D1LinearGradientBrush> cachedGradBrush;
    ComPtr<ID2D1GradientStopCollection> cachedSweepStops;
    ComPtr<ID2D1LinearGradientBrush> cachedSweepBrush;
    ComPtr<ID2D1GradientStopCollection> cachedShimmerStops;
    ComPtr<ID2D1RadialGradientBrush> cachedShimmerBrush;
    ComPtr<ID2D1SolidColorBrush> cachedHudBgBrush;
    ComPtr<ID2D1SolidColorBrush> cachedEmptyDotBrush;
    ComPtr<ID2D1SolidColorBrush> cachedOccDotBrush;
    ColorRGB cachedC1{}, cachedC2{}, cachedC3{};
    bool cachedUseCol3 = true;
    bool brushColorsValid = false;

    float dpiScale = 1.0f;
    double lastInitAttempt = -10.0;
    uint64_t lastCfgVersion = 0;

    bool hasBorderRect = false;
    D2D1_RECT_F curRect{};
    D2D1_RECT_F startRect{};
    D2D1_RECT_F goalRect{};
    D2D1_RECT_F lastDrawnRect{};
    bool lastDrawnHadBorder = false;
    bool lastDrawnMoveHighlight = false;
    double glideStart = 0.0;
    bool gliding = false;

    FocusPulseAnim pulse;
    WsHudState hud;
    bool lastWasEmpty = true;

    static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_NCHITTEST) return HTTRANSPARENT;
        if (m == WM_ERASEBKGND) return 1;
        if (m == WM_DISPLAYCHANGE || m == WM_DPICHANGED) {
            if (g_msgHwndRef) PostMessageW(g_msgHwndRef, WM_APP_DISPLAYCHANGE, 0, 0);
        }
        return DefWindowProcW(h, m, w, l);
    }

    static bool colorEq(const ColorRGB& a, const ColorRGB& b) {
        return a.r == b.r && a.g == b.g && a.b == b.b;
    }

    void resetCachedBrushes() {
        cachedGradStops.Reset();
        cachedGradBrush.Reset();
        cachedSweepStops.Reset();
        cachedSweepBrush.Reset();
        cachedShimmerStops.Reset();
        cachedShimmerBrush.Reset();
        cachedHudBgBrush.Reset();
        cachedEmptyDotBrush.Reset();
        cachedOccDotBrush.Reset();
        brushColorsValid = false;
    }

    void releaseDeviceResources() {
        resetCachedBrushes();
        dcompVisual.Reset();
        dcompTarget.Reset();
        dcompDev.Reset();
        targetBmp.Reset();
        d2dCtx.Reset();
        d2dDev.Reset();
        d2dFactory.Reset();
        swapChain.Reset();
        dxgiDev.Reset();
        d3dDev.Reset();
        lastWasEmpty = true;
        lastDrawnHadBorder = false;
    }

    void updateMonitorMetrics() {
        HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        originX = mi.rcMonitor.left;
        originY = mi.rcMonitor.top;
        width = std::max(1, static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left));
        height = std::max(1, static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top));
        if (hwnd) {
            UINT dpi = GetDpiForWindow(hwnd);
            dpiScale = (dpi > 0) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;
        }
    }

    bool createBackBufferTarget() {
        if (!swapChain || !d2dCtx) return false;
        targetBmp.Reset();
        d2dCtx->SetTarget(nullptr);
        ComPtr<IDXGISurface> backBuf;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuf)))) return false;
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(d2dCtx->CreateBitmapFromDxgiSurface(backBuf.Get(), &bp, &targetBmp))) return false;
        d2dCtx->SetTarget(targetBmp.Get());
        d2dCtx->SetDpi(96.0f, 96.0f);
        return true;
    }

    bool createDeviceResources() {
        releaseDeviceResources();
        lastInitAttempt = nowSeconds();
        if (!hwnd) return false;

        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL fl{};
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                       nullptr, 0, D3D11_SDK_VERSION, &d3dDev, &fl, nullptr);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                                   nullptr, 0, D3D11_SDK_VERSION, &d3dDev, &fl, nullptr);
            if (FAILED(hr)) return false;
        }
        if (FAILED(d3dDev.As(&dxgiDev))) return false;

        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(dxgiDev->GetAdapter(&adapter))) return false;
        if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return false;

        DXGI_SWAP_CHAIN_DESC1 scDesc{};
        scDesc.Width = static_cast<UINT>(width);
        scDesc.Height = static_cast<UINT>(height);
        scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scDesc.SampleDesc.Count = 1;
        scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scDesc.BufferCount = 2;
        scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(factory->CreateSwapChainForComposition(dxgiDev.Get(), &scDesc, nullptr, &swapChain))) {
            return false;
        }

        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                     nullptr, reinterpret_cast<void**>(d2dFactory.GetAddressOf())))) {
            return false;
        }
        if (FAILED(d2dFactory->CreateDevice(dxgiDev.Get(), &d2dDev))) return false;
        if (FAILED(d2dDev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dCtx))) return false;
        if (!createBackBufferTarget()) return false;

        if (FAILED(DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&dcompDev)))) return false;
        if (FAILED(dcompDev->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget))) return false;
        if (FAILED(dcompDev->CreateVisual(&dcompVisual))) return false;
        if (FAILED(dcompVisual->SetContent(swapChain.Get()))) return false;
        if (FAILED(dcompTarget->SetRoot(dcompVisual.Get()))) return false;
        if (FAILED(dcompDev->Commit())) return false;

        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.07f, 0.07f, 0.10f, 1.0f), &cachedHudBgBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &cachedEmptyDotBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.94f, 1.0f, 1.0f), &cachedOccDotBrush);

        D2D1_GRADIENT_STOP sStops[2] = {
            { 0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.58f) },
            { 1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f) }
        };
        if (SUCCEEDED(d2dCtx->CreateGradientStopCollection(
                sStops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &cachedShimmerStops))) {
            d2dCtx->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 0), 120.0f, 120.0f),
                cachedShimmerStops.Get(), &cachedShimmerBrush);
        }
        return true;
    }

    bool init(HINSTANCE hInst) {
        updateMonitorMetrics();

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst;
        wc.lpszClassName = L"SuprlandGpuOverlayClass";
        RegisterClassExW(&wc);

        DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                        WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP;
        hwnd = CreateWindowExW(exStyle, wc.lpszClassName, L"SuprlandOverlay",
                               WS_POPUP, originX, originY, width, height,
                               nullptr, nullptr, hInst, nullptr);
        if (!hwnd) return false;

        UINT dpi = GetDpiForWindow(hwnd);
        dpiScale = (dpi > 0) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;

        if (!createDeviceResources()) {
            releaseDeviceResources();
            return false;
        }

        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        return true;
    }

    void resizeToPrimaryMonitor() {
        if (!hwnd) return;
        updateMonitorMetrics();
        SetWindowPos(hwnd, HWND_TOPMOST, originX, originY, width, height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (!swapChain || !d2dCtx) {
            createDeviceResources();
            return;
        }
        targetBmp.Reset();
        d2dCtx->SetTarget(nullptr);
        HRESULT hr = swapChain->ResizeBuffers(2, static_cast<UINT>(width), static_cast<UINT>(height),
                                              DXGI_FORMAT_B8G8R8A8_UNORM, 0);
        if (FAILED(hr) || !createBackBufferTarget()) {
            createDeviceResources();
        }
        lastDrawnHadBorder = false;
    }

    void ensureGradientBrushes(const Config& cfg) {
        if (brushColorsValid &&
            colorEq(cachedC1, cfg.col1) && colorEq(cachedC2, cfg.col2) &&
            colorEq(cachedC3, cfg.col3) && cachedUseCol3 == cfg.useCol3 &&
            cachedGradBrush && cachedSweepBrush) {
            return;
        }

        cachedGradStops.Reset();
        cachedGradBrush.Reset();
        cachedSweepStops.Reset();
        cachedSweepBrush.Reset();

        D2D1_GRADIENT_STOP stops[3]{};
        UINT count = cfg.useCol3 ? 3 : 2;
        stops[0] = { 0.0f, D2D1::ColorF(cfg.col1.r, cfg.col1.g, cfg.col1.b, 1.0f) };
        if (cfg.useCol3) {
            stops[1] = { 0.5f, D2D1::ColorF(cfg.col2.r, cfg.col2.g, cfg.col2.b, 1.0f) };
            stops[2] = { 1.0f, D2D1::ColorF(cfg.col3.r, cfg.col3.g, cfg.col3.b, 1.0f) };
        } else {
            stops[1] = { 1.0f, D2D1::ColorF(cfg.col2.r, cfg.col2.g, cfg.col2.b, 1.0f) };
        }
        if (SUCCEEDED(d2dCtx->CreateGradientStopCollection(
                stops, count, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &cachedGradStops))) {
            d2dCtx->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(1, 0)),
                cachedGradStops.Get(), &cachedGradBrush);
        }

        ColorRGB endCol = cfg.useCol3 ? cfg.col3 : cfg.col1;
        D2D1_GRADIENT_STOP swStops[3] = {
            { 0.0f, D2D1::ColorF(cfg.col1.r, cfg.col1.g, cfg.col1.b, 0.0f) },
            { 0.5f, D2D1::ColorF(cfg.col2.r, cfg.col2.g, cfg.col2.b, 1.0f) },
            { 1.0f, D2D1::ColorF(endCol.r, endCol.g, endCol.b, 0.0f) }
        };
        if (SUCCEEDED(d2dCtx->CreateGradientStopCollection(
                swStops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &cachedSweepStops))) {
            d2dCtx->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(1, 0)),
                cachedSweepStops.Get(), &cachedSweepBrush);
        }

        cachedC1 = cfg.col1;
        cachedC2 = cfg.col2;
        cachedC3 = cfg.col3;
        cachedUseCol3 = cfg.useCol3;
        brushColorsValid = (cachedGradBrush != nullptr && cachedSweepBrush != nullptr);
    }

    void triggerPulse(const RECT& r) {
        pulse.rect = D2D1::RectF(
            static_cast<float>(r.left - originX),
            static_cast<float>(r.top - originY),
            static_cast<float>(r.right - originX),
            static_cast<float>(r.bottom - originY));
        pulse.startTime = nowSeconds();
        pulse.active = true;
    }

    void triggerWorkspaceHud(int oldWs, int newWs) {
        double now = nowSeconds();
        hud.lastTriggerTime = now;
        hud.fromPillPos = hud.currentPillPos;
        hud.targetPillPos = static_cast<float>(newWs - 1);
        hud.pillAnimStart = now;
        hud.sweepDir = (newWs > oldWs) ? 1 : ((newWs < oldWs) ? -1 : 0);
        hud.sweepStart = now;
    }

    ID2D1LinearGradientBrush* getRotatingGradient(
        const D2D1_RECT_F& r, const Config& cfg, double timeSec, float alphaMult) {
        ensureGradientBrushes(cfg);
        if (!cachedGradBrush) return nullptr;
        float cx = (r.left + r.right) * 0.5f;
        float cy = (r.top + r.bottom) * 0.5f;
        float rad = std::hypot(r.right - r.left, r.bottom - r.top) * 0.5f;
        double ang = timeSec * cfg.gradientSpeed;
        float dx = static_cast<float>(std::cos(ang)) * rad;
        float dy = static_cast<float>(std::sin(ang)) * rad;
        cachedGradBrush->SetStartPoint(D2D1::Point2F(cx - dx, cy - dy));
        cachedGradBrush->SetEndPoint(D2D1::Point2F(cx + dx, cy + dy));
        cachedGradBrush->SetOpacity(alphaMult);
        return cachedGradBrush.Get();
    }

    static bool rectClose(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
        return std::abs(a.left - b.left) <= 0.5f && std::abs(a.top - b.top) <= 0.5f &&
               std::abs(a.right - b.right) <= 0.5f && std::abs(a.bottom - b.bottom) <= 0.5f;
    }

    bool render(const Config& cfg, uint64_t cfgVersion, std::optional<RECT> targetBorder,
                bool snapBorder, bool isMovingHighlight, int,
                const bool occupied[NUM_WORKSPACES + 1]) {
        double now = nowSeconds();
        if (!d2dCtx || !swapChain) {
            if (hwnd && (now - lastInitAttempt) >= 1.0) {
                createDeviceResources();
            }
            return false;
        }

        bool hudActive = cfg.wsHud && ((now - hud.lastTriggerTime) < 1.35);
        bool sweepActive = cfg.wsSweep && hud.sweepDir != 0 && ((now - hud.sweepStart) < 0.34);
        bool pulseActive = cfg.focusPulse && pulse.active && ((now - pulse.startTime) < pulse.duration);
        if (!pulseActive) pulse.active = false;

        bool hasAnything = targetBorder.has_value() || hudActive || sweepActive || pulseActive;
        if (!hasAnything && lastWasEmpty) {
            return false;
        }

        bool ambientAnim = targetBorder.has_value() &&
                           (std::abs(cfg.gradientSpeed) > 0.0001f || cfg.borderShimmer);

        D2D1_RECT_F dst{};
        if (targetBorder.has_value()) {
            dst = D2D1::RectF(
                static_cast<float>(targetBorder->left - originX),
                static_cast<float>(targetBorder->top - originY),
                static_cast<float>(targetBorder->right - originX),
                static_cast<float>(targetBorder->bottom - originY));

            if (!hasBorderRect || snapBorder || cfg.borderGlideMs <= 0) {
                curRect = startRect = goalRect = dst;
                hasBorderRect = true;
                gliding = false;
            } else {
                auto diff = [](float a, float b) { return std::abs(a - b) > 1.0f; };
                if (diff(dst.left, goalRect.left) || diff(dst.top, goalRect.top) ||
                    diff(dst.right, goalRect.right) || diff(dst.bottom, goalRect.bottom)) {
                    startRect = curRect;
                    goalRect = dst;
                    glideStart = now;
                    gliding = true;
                }
                if (gliding) {
                    double t = (now - glideStart) / (cfg.borderGlideMs / 1000.0);
                    if (t >= 1.0) {
                        curRect = goalRect;
                        gliding = false;
                    } else {
                        float e = static_cast<float>(cfg.animBezier.eval(t));
                        curRect.left   = startRect.left   + (goalRect.left   - startRect.left)   * e;
                        curRect.top    = startRect.top    + (goalRect.top    - startRect.top)    * e;
                        curRect.right  = startRect.right  + (goalRect.right  - startRect.right)  * e;
                        curRect.bottom = startRect.bottom + (goalRect.bottom - startRect.bottom) * e;
                    }
                }
            }

            // Skip redundant redraws when only a static border is visible and unchanged.
            if (!hudActive && !sweepActive && !pulseActive && !gliding && !ambientAnim &&
                !lastWasEmpty && lastDrawnHadBorder && lastCfgVersion == cfgVersion &&
                lastDrawnMoveHighlight == isMovingHighlight && rectClose(lastDrawnRect, curRect)) {
                return false;
            }
        } else {
            hasBorderRect = false;
            gliding = false;
        }

        ensureGradientBrushes(cfg);

        d2dCtx->BeginDraw();
        d2dCtx->Clear(D2D1::ColorF(0, 0, 0, 0));

        float s = dpiScale;

        // 1. Active window border + multi-layer glow + specular shimmer
        if (targetBorder.has_value()) {
            float rad = cfg.borderRadius * s;
            float stroke = cfg.borderSize * s;
            float glowSz = cfg.glowSize * s;
            float moveBoost = isMovingHighlight ? 1.35f : 1.0f;

            if (glowSz > 0.5f && cfg.glowIntensity > 0.01f) {
                constexpr int LAYERS = 7;
                for (int i = LAYERS; i >= 1; --i) {
                    float frac = static_cast<float>(i) / static_cast<float>(LAYERS);
                    float expand = frac * glowSz * moveBoost;
                    float falloff = (1.0f - frac) * (1.0f - frac);
                    float alpha = cfg.glowIntensity * 0.24f * falloff * moveBoost;
                    if (alpha < 0.004f) continue;

                    auto* glowBrush = getRotatingGradient(curRect, cfg, now, std::min(alpha, 0.9f));
                    if (glowBrush) {
                        D2D1_RECT_F gr = D2D1::RectF(
                            curRect.left - expand * 0.5f,
                            curRect.top - expand * 0.5f,
                            curRect.right + expand * 0.5f,
                            curRect.bottom + expand * 0.5f);
                        d2dCtx->DrawRoundedRectangle(
                            D2D1::RoundedRect(gr, rad + expand * 0.35f, rad + expand * 0.35f),
                            glowBrush, stroke + expand * 0.85f);
                    }
                }
            }

            if (stroke > 0.1f) {
                auto* borderBrush = getRotatingGradient(curRect, cfg, now, isMovingHighlight ? 0.98f : 0.95f);
                if (borderBrush) {
                    d2dCtx->DrawRoundedRectangle(
                        D2D1::RoundedRect(curRect, rad, rad), borderBrush, stroke);
                }

                if (cfg.borderShimmer && cachedShimmerBrush) {
                    float cx = (curRect.left + curRect.right) * 0.5f;
                    float cy = (curRect.top + curRect.bottom) * 0.5f;
                    float w = curRect.right - curRect.left;
                    float h = curRect.bottom - curRect.top;
                    double ang = now * (cfg.gradientSpeed * 1.45 + 0.8);
                    float sx = cx + static_cast<float>(std::cos(ang)) * (w * 0.55f);
                    float sy = cy + static_cast<float>(std::sin(ang)) * (h * 0.55f);
                    float shineR = std::max(120.0f * s, std::min(w, h) * 0.38f);
                    cachedShimmerBrush->SetCenter(D2D1::Point2F(sx, sy));
                    cachedShimmerBrush->SetRadiusX(shineR);
                    cachedShimmerBrush->SetRadiusY(shineR);
                    d2dCtx->DrawRoundedRectangle(
                        D2D1::RoundedRect(curRect, rad, rad), cachedShimmerBrush.Get(), stroke * 0.9f);
                }
            }
        }

        // 2. Focus Pulse Ripple
        if (pulseActive) {
            double t = std::clamp((now - pulse.startTime) / pulse.duration, 0.0, 1.0);
            float ease = static_cast<float>(1.0 - std::pow(1.0 - t, 3.0));
            float expand = (2.0f + ease * 24.0f) * s;
            float alpha = static_cast<float>((1.0 - t) * (1.0 - t)) * 0.65f;
            auto* pBrush = getRotatingGradient(pulse.rect, cfg, now, alpha);
            if (pBrush) {
                D2D1_RECT_F pr = D2D1::RectF(
                    pulse.rect.left - expand,
                    pulse.rect.top - expand,
                    pulse.rect.right + expand,
                    pulse.rect.bottom + expand);
                d2dCtx->DrawRoundedRectangle(
                    D2D1::RoundedRect(pr, cfg.borderRadius * s + expand * 0.4f, cfg.borderRadius * s + expand * 0.4f),
                    pBrush, std::max(1.2f * s, cfg.borderSize * s * (1.1f - ease * 0.6f)));
            }
        }

        // 3. Directional Workspace Edge Light-Sweep
        if (sweepActive && cachedSweepBrush) {
            double t = std::clamp((now - hud.sweepStart) / 0.34, 0.0, 1.0);
            float fade = static_cast<float>(std::sin(t * PI_D)) * 0.36f;
            float barW = 140.0f * s;
            float x = (hud.sweepDir > 0)
                          ? (static_cast<float>(width) * static_cast<float>(1.0 - t) - barW * 0.5f)
                          : (static_cast<float>(width) * static_cast<float>(t) - barW * 0.5f);
            cachedSweepBrush->SetStartPoint(D2D1::Point2F(x, 0));
            cachedSweepBrush->SetEndPoint(D2D1::Point2F(x + barW, 0));
            cachedSweepBrush->SetOpacity(fade);
            d2dCtx->FillRectangle(D2D1::RectF(x, 0, x + barW, static_cast<float>(height)),
                                  cachedSweepBrush.Get());
        }

        // 4. Frosted Glass Workspace Switcher Pill OSD
        if (hudActive) {
            double age = now - hud.lastTriggerTime;
            float alpha = 1.0f;
            if (age < 0.14) alpha = static_cast<float>(age / 0.14);
            else if (age > 0.95) alpha = static_cast<float>(std::max(0.0, 1.0 - (age - 0.95) / 0.40));

            double pT = std::clamp((now - hud.pillAnimStart) / 0.24, 0.0, 1.0);
            float pEase = static_cast<float>(cfg.wsBezier.eval(pT));
            hud.currentPillPos = hud.fromPillPos + (hud.targetPillPos - hud.fromPillPos) * pEase;

            float hudW = 310.0f * s;
            float hudH = 42.0f * s;
            float slideUp = (1.0f - alpha) * 10.0f * s;
            float hx = (static_cast<float>(width) - hudW) * 0.5f;
            float hy = static_cast<float>(height) - 84.0f * s - static_cast<float>(cfg.barBottom) + slideUp;
            D2D1_RECT_F hr = D2D1::RectF(hx, hy, hx + hudW, hy + hudH);

            auto* hudGlow = getRotatingGradient(hr, cfg, now, 0.22f * alpha);
            if (hudGlow) {
                D2D1_RECT_F ghr = D2D1::RectF(hr.left - 4 * s, hr.top - 4 * s, hr.right + 4 * s, hr.bottom + 4 * s);
                d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(ghr, 24.0f * s, 24.0f * s), hudGlow, 8.0f * s);
            }

            if (cachedHudBgBrush) {
                cachedHudBgBrush->SetOpacity(0.80f * alpha);
                d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(hr, 21.0f * s, 21.0f * s), cachedHudBgBrush.Get());
            }

            auto* rimBrush = getRotatingGradient(hr, cfg, now, 0.65f * alpha);
            if (rimBrush) {
                d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(hr, 21.0f * s, 21.0f * s), rimBrush, 1.5f * s);
            }

            float padX = 24.0f * s;
            float span = hudW - padX * 2.0f;
            float step = span / static_cast<float>(NUM_WORKSPACES - 1);
            float cy = hy + hudH * 0.5f;

            if (cachedEmptyDotBrush) cachedEmptyDotBrush->SetOpacity(0.22f * alpha);
            if (cachedOccDotBrush) cachedOccDotBrush->SetOpacity(0.65f * alpha);

            for (int ws = 1; ws <= NUM_WORKSPACES; ++ws) {
                float cx = hx + padX + step * static_cast<float>(ws - 1);
                float dist = std::abs(static_cast<float>(ws - 1) - hud.currentPillPos);
                if (dist < 0.35f) continue;
                float r = (occupied[ws] ? 5.0f : 3.5f) * s;
                auto* b = occupied[ws] ? cachedOccDotBrush.Get() : cachedEmptyDotBrush.Get();
                if (b) d2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), b);
            }

            float pillCx = hx + padX + step * hud.currentPillPos;
            D2D1_RECT_F pr = D2D1::RectF(pillCx - 14.0f * s, cy - 6.0f * s, pillCx + 14.0f * s, cy + 6.0f * s);
            auto* pillBrush = getRotatingGradient(pr, cfg, now, 0.96f * alpha);
            if (pillBrush) {
                d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(pr, 6.0f * s, 6.0f * s), pillBrush);
            }
        }

        HRESULT hrEnd = d2dCtx->EndDraw();
        HRESULT hrPres = (hrEnd == S_OK) ? swapChain->Present(1, 0) : hrEnd;
        if (hrEnd == D2DERR_RECREATE_TARGET ||
            hrPres == DXGI_ERROR_DEVICE_REMOVED ||
            hrPres == DXGI_ERROR_DEVICE_RESET) {
            releaseDeviceResources();
            return false;
        }

        lastWasEmpty = !hasAnything;
        lastDrawnHadBorder = targetBorder.has_value();
        lastDrawnRect = curRect;
        lastDrawnMoveHighlight = isMovingHighlight;
        lastCfgVersion = cfgVersion;

        return hudActive || sweepActive || pulseActive || gliding || ambientAnim;
    }

    void destroy() {
        releaseDeviceResources();
        if (hwnd) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
    }
};

// ============================================================================
// Dwindle BSP Layout Engine + Window / Workspace State
// ============================================================================

struct WinAnim {
    RECT start{};
    RECT end{};
    double startTime = 0.0;
    double duration = 0.23;
    bool fadeIn = false;
    bool fadeOut = false;
    bool hideOnEnd = false;
    bool isWsAnim = false;
    bool moveTranslucent = false;
};

struct ManagedWin {
    HWND hwnd = nullptr;
    int workspace = 1;
    bool floating = false;
    bool scratchpad = false;
    bool hiddenByWm = false;
    RECT floatRect{};
    bool hasAppliedRule = false;
    bool hasSizeRule = false;
    bool hasAppliedDwm = false;
    bool everPlaced = false;
};

// Global WM State
static Config g_cfg;
static uint64_t g_cfgVersion = 1;
static GpuOverlay g_overlay;
static bool g_overlayNeedsFrames = false;
static HWND g_msgHwnd = nullptr;
static HHOOK g_kbHook = nullptr;
static HWINEVENTHOOK g_evHookSys = nullptr;
static HWINEVENTHOOK g_evHookShowHide = nullptr;
static HWINEVENTHOOK g_evHookDestroy = nullptr;
static HWINEVENTHOOK g_evHookLoc = nullptr;
static bool g_swallowedVk[256]{};

static int g_activeWs = 1;
static bool g_scratchpadVisible = false;
static HWND g_focusedHwnd = nullptr;
static HWND g_lastTiledFocus[NUM_WORKSPACES + 1]{};

static std::unordered_map<HWND, ManagedWin> g_wins;
static std::vector<HWND> g_wsOrder[NUM_WORKSPACES + 1];
static std::unordered_map<HWND, WinAnim> g_anims;
static float g_wsSplitBias[NUM_WORKSPACES + 1]{};

// Drag / Move Translucency State
static HWND g_dragHwnd = nullptr;
static RECT g_dragStartRect{};
static bool g_dragIsResize = false;

// IPC Synchronization
struct WsClient {
    SOCKET sock = INVALID_SOCKET;
    std::mutex sendMtx;
    std::atomic<bool> closed{ false };
};

struct IpcCmd {
    std::string raw;
    std::shared_ptr<WsClient> client;
    bool wantReply = false;
    bool authenticated = false;
};
static std::mutex g_ipcMtx;
static std::queue<IpcCmd> g_ipcQueue;
static std::mutex g_clientsMtx;
static std::vector<std::shared_ptr<WsClient>> g_wsClients;
static std::atomic<bool> g_running{ true };
static std::atomic<bool> g_cleanedUp{ false };

// ============================================================================
// Real Cross-Process Workspace Hiding Helpers (with Crash Recovery)
// ============================================================================

static void persistHiddenWindows() {
    std::vector<std::tuple<uintptr_t, DWORD, std::string>> entries;
    for (const auto& [h, mw] : g_wins) {
        if (!mw.hiddenByWm || !IsWindow(h)) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (!pid) continue;
        entries.emplace_back(reinterpret_cast<uintptr_t>(h), pid, getWindowClassUtf8(h));
    }

    fs::path p = getHiddenStatePath();
    std::error_code ec;
    if (entries.empty()) {
        fs::remove(p, ec);
        return;
    }

    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::trunc);
    if (!f.is_open()) return;
    for (const auto& [hv, pid, cls] : entries) {
        f << std::hex << hv << ' ' << std::dec << pid << ' ' << cls << '\n';
    }
}

static int recoverOrphanedWindows() {
    fs::path p = getHiddenStatePath();
    std::ifstream f(p);
    if (!f.is_open()) return 0;

    int recovered = 0;
    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty()) continue;
        std::istringstream iss(line);
        uintptr_t hv = 0;
        DWORD savedPid = 0;
        iss >> std::hex >> hv >> std::dec >> savedPid;
        if (!hv || !savedPid) continue;
        std::string savedCls;
        std::getline(iss, savedCls);
        savedCls = trim(savedCls);

        HWND h = reinterpret_cast<HWND>(hv);
        if (!IsWindow(h)) continue;
        DWORD curPid = 0;
        GetWindowThreadProcessId(h, &curPid);
        if (curPid != savedPid) continue;
        if (!savedCls.empty() && getWindowClassUtf8(h) != savedCls) continue;
        if (!IsWindowVisible(h)) {
            ShowWindow(h, SW_SHOWNOACTIVATE);
            ++recovered;
        }
    }
    f.close();
    std::error_code ec;
    fs::remove(p, ec);
    return recovered;
}

static void hideWindowForWs(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    auto it = g_wins.find(hwnd);
    if (it != g_wins.end()) it->second.hiddenByWm = true;
    ShowWindow(hwnd, SW_HIDE);
    persistHiddenWindows();
}

static void showWindowForWs(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    bool wasHidden = false;
    auto it = g_wins.find(hwnd);
    if (it != g_wins.end()) {
        wasHidden = it->second.hiddenByWm;
        it->second.hiddenByWm = false;
    }
    if (!IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }
    if (wasHidden) persistHiddenWindows();
}

// ============================================================================
// Window Eligibility & Rules
// ============================================================================

static bool isFullscreenWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(mon, &mi)) return false;
    RECT r{};
    GetWindowRect(hwnd, &r);
    bool covers = (r.left <= mi.rcMonitor.left + 2 && r.top <= mi.rcMonitor.top + 2 &&
                   r.right >= mi.rcMonitor.right - 2 && r.bottom >= mi.rcMonitor.bottom - 2);
    if (!covers) return false;
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    bool noTitlebar = (style & WS_CAPTION) != WS_CAPTION;
    return noTitlebar || !IsZoomed(hwnd);
}

static bool shouldManageWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    if (hwnd == g_overlay.hwnd || hwnd == g_msgHwnd) return false;
    if (GetAncestor(hwnd, GA_ROOT) != hwnd) return false;
    if (!IsWindowVisible(hwnd)) return false;
    if (IsIconic(hwnd)) return false;

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (style & WS_CHILD) return false;
    if (exStyle & WS_EX_TOOLWINDOW) return false;
    if (exStyle & WS_EX_NOACTIVATE) return false;
    if (GetWindow(hwnd, GW_OWNER) != nullptr && !(exStyle & WS_EX_APPWINDOW)) return false;

    if (g_wins.find(hwnd) == g_wins.end() && isWindowCloakedByOS(hwnd)) return false;

    std::string cls = getWindowClassUtf8(hwnd);
    if (cls == "Progman" || cls == "WorkerW" || cls == "Shell_TrayWnd" ||
        cls == "Shell_SecondaryTrayWnd" || cls == "Windows.UI.Core.CoreWindow" ||
        cls == "ApplicationFrameTitleBarWindow" || cls == "NotifyIconOverflowWindow" ||
        cls == "TopLevelWindowForOverflowXamlIsland" || cls == "ForegroundStaging" ||
        cls == "SuprlandGpuOverlayClass" || cls == "SuprlandMsgClass") {
        return false;
    }

    std::string proc = toLowerA(getProcessNameUtf8(hwnd));
    if (proc == "zebar.exe" || proc == "flow.launcher.exe" ||
        proc == "searchhost.exe" || proc == "startmenuexperiencehost.exe" ||
        proc == "shellexperiencehost.exe" || proc == "lockapp.exe") {
        return false;
    }

    RECT r = getVisualRect(hwnd);
    if ((r.right - r.left) < 80 || (r.bottom - r.top) < 50) return false;

    return true;
}

static bool matchesRule(HWND hwnd, const WindowRule& rule) {
    std::string target;
    if (rule.matchKind == "proc") target = getProcessNameUtf8(hwnd);
    else if (rule.matchKind == "class") target = getWindowClassUtf8(hwnd);
    else if (rule.matchKind == "title") target = getWindowTitleUtf8(hwnd);
    else return false;

    try {
        std::regex re(rule.matchPattern, std::regex::icase);
        if (std::regex_search(target, re)) return true;
    } catch (...) {}

    return toLowerA(target).find(toLowerA(rule.matchPattern)) != std::string::npos;
}

static void applyDwmEyecandy(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    DWORD corner = static_cast<DWORD>(g_cfg.dwmRoundCorners);
    DwmSetWindowAttribute(hwnd, SUPR_DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    if (g_cfg.dwmBackdrop != "none") {
        DWORD bt = SUPR_DWMSBT_NONE;
        if (g_cfg.dwmBackdrop == "mica") bt = SUPR_DWMSBT_MAINWINDOW;
        else if (g_cfg.dwmBackdrop == "acrylic") bt = SUPR_DWMSBT_TRANSIENT;
        else if (g_cfg.dwmBackdrop == "tabbed") bt = SUPR_DWMSBT_TABBED;
        DwmSetWindowAttribute(hwnd, SUPR_DWMWA_SYSTEMBACKDROP_TYPE, &bt, sizeof(bt));
    }
}

static void syncWindowOpacity(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    auto wit = g_wins.find(hwnd);
    if (wit != g_wins.end() && wit->second.hiddenByWm) return;

    // 1. Actively dragged by mouse (ONLY while moving, NOT while resizing)
    if (hwnd == g_dragHwnd && !g_dragIsResize) {
        BYTE a = static_cast<BYTE>(std::clamp(g_cfg.moveOpacity, 0.20f, 1.0f) * 255.0f);
        applyWindowAlpha(hwnd, a);
        return;
    }

    // 2. Actively animated (workspace fade or tile-move translucency)
    auto ait = g_anims.find(hwnd);
    if (ait != g_anims.end()) {
        if (ait->second.fadeIn || ait->second.fadeOut) return;
        if (g_cfg.moveOpacityOnAnim && ait->second.moveTranslucent) {
            BYTE a = static_cast<BYTE>(std::clamp(g_cfg.moveOpacity, 0.20f, 1.0f) * 255.0f);
            applyWindowAlpha(hwnd, a);
            return;
        }
    }

    // 3. Normal stationary window opacity
    float op = (hwnd == g_focusedHwnd) ? g_cfg.activeOpacity : g_cfg.inactiveOpacity;
    BYTE a = static_cast<BYTE>(std::clamp(op, 0.25f, 1.0f) * 255.0f);
    applyWindowAlpha(hwnd, a);
}

static void syncAllOpacities() {
    for (auto& [h, mw] : g_wins) {
        if (!mw.hiddenByWm && (mw.workspace == g_activeWs || (mw.scratchpad && g_scratchpadVisible))) {
            syncWindowOpacity(h);
        }
    }
}

// ============================================================================
// Window Placement (Zero-Reflow SWP_NOSIZE + DWM Frame Compensation)
// ============================================================================

static void setWindowVisualRect(HWND hwnd, const RECT& target, bool forceSize = false) {
    if (!hwnd || !IsWindow(hwnd)) return;
    bool wasZoomed = IsZoomed(hwnd) != FALSE;
    if (wasZoomed) ShowWindow(hwnd, SW_RESTORE);

    RECT win{}, ext{};
    GetWindowRect(hwnd, &win);
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext)))) {
        ext = win;
    }

    int padL = ext.left - win.left;
    int padT = ext.top - win.top;
    int padR = win.right - ext.right;
    int padB = win.bottom - ext.bottom;
    if (wasZoomed) {
        // Guard against stale maximized overhang immediately after SW_RESTORE.
        padL = std::clamp(padL, 0, 24);
        padT = std::clamp(padT, 0, 24);
        padR = std::clamp(padR, 0, 24);
        padB = std::clamp(padB, 0, 24);
    }

    int x = target.left - padL;
    int y = target.top - padT;
    int w = std::max(100, static_cast<int>((target.right - target.left) + padL + padR));
    int h = std::max(60,  static_cast<int>((target.bottom - target.top) + padT + padB));

    int curW = win.right - win.left;
    int curH = win.bottom - win.top;

    UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS;
    if (!forceSize && !wasZoomed && std::abs(curW - w) <= 1 && std::abs(curH - h) <= 1) {
        flags |= SWP_NOSIZE;
    }
    SetWindowPos(hwnd, nullptr, x, y, w, h, flags);
}

static RECT getWorkArea() {
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    RECT r = mi.rcWork;
    r.left   += g_cfg.gapsOut;
    r.right  -= g_cfg.gapsOut;
    r.top    += g_cfg.gapsOut + g_cfg.barTop;
    r.bottom -= g_cfg.gapsOut + g_cfg.barBottom;
    if (r.right < r.left + 100) r.right = r.left + 100;
    if (r.bottom < r.top + 60)  r.bottom = r.top + 60;
    return r;
}

static void unhideAllWindows() {
    restoreAllOpacities();
    RECT wa = getWorkArea();
    for (auto& [h, mw] : g_wins) {
        if (!IsWindow(h)) continue;
        mw.hiddenByWm = false;
        if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOWNOACTIVATE);
        if (IsIconic(h)) continue;
        RECT r = getVisualRect(h);
        bool offscreen = (r.right < wa.left + 40 || r.left > wa.right - 40 ||
                          r.bottom < wa.top + 40 || r.top > wa.bottom - 40);
        if (offscreen) {
            setWindowVisualRect(h, mw.floating ? mw.floatRect : wa, true);
        }
    }
    persistHiddenWindows();
}

static void buildDwindleRects(const std::vector<HWND>& list, const RECT& area,
                              float bias, std::unordered_map<HWND, RECT>& outRects) {
    if (list.empty()) return;
    if (list.size() == 1) {
        outRects[list[0]] = area;
        return;
    }

    RECT cur = area;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i == list.size() - 1) {
            outRects[list[i]] = cur;
            break;
        }
        int w = cur.right - cur.left;
        int h = cur.bottom - cur.top;
        bool splitVert = (w >= h);
        float ratio = std::clamp(0.5f + ((i == 0) ? bias : 0.0f), 0.18f, 0.82f);

        RECT tile = cur;
        if (splitVert) {
            int splitX = cur.left + static_cast<int>((w - g_cfg.gapsIn) * ratio);
            tile.right = splitX;
            cur.left = splitX + g_cfg.gapsIn;
        } else {
            int splitY = cur.top + static_cast<int>((h - g_cfg.gapsIn) * ratio);
            tile.bottom = splitY;
            cur.top = splitY + g_cfg.gapsIn;
        }
        outRects[list[i]] = tile;
    }
}

static void scheduleWindowAnim(HWND hwnd, const RECT& from, const RECT& to,
                               double durationSec, bool isWs, bool fadeIn, bool fadeOut,
                               bool hideOnEnd, bool moveTranslucent) {
    bool posChanged = (std::abs(from.left - to.left) > 2 || std::abs(from.top - to.top) > 2);
    bool sizeChanged = (std::abs((from.right - from.left) - (to.right - to.left)) > 2 ||
                        std::abs((from.bottom - from.top) - (to.bottom - to.top)) > 2);

    if (!posChanged && !sizeChanged && !fadeIn && !fadeOut) {
        if (hideOnEnd) {
            hideWindowForWs(hwnd);
            applyWindowAlpha(hwnd, 255);
        }
        return;
    }

    if (sizeChanged) {
        RECT sizedFrom = from;
        sizedFrom.right = sizedFrom.left + (to.right - to.left);
        sizedFrom.bottom = sizedFrom.top + (to.bottom - to.top);
        setWindowVisualRect(hwnd, sizedFrom, true);
    }

    WinAnim a;
    a.start = from;
    a.start.right = a.start.left + (to.right - to.left);
    a.start.bottom = a.start.top + (to.bottom - to.top);
    a.end = to;
    a.startTime = nowSeconds();
    a.duration = std::max(0.05, durationSec);
    a.fadeIn = fadeIn;
    a.fadeOut = fadeOut;
    a.hideOnEnd = hideOnEnd;
    a.isWsAnim = isWs;
    a.moveTranslucent = moveTranslucent && posChanged;
    g_anims[hwnd] = a;

    if (a.moveTranslucent && g_cfg.moveOpacityOnAnim && !fadeIn && !fadeOut) {
        syncWindowOpacity(hwnd);
    }
}

static void retileWorkspace(int ws, bool allowAnim = true, bool markSwapMove = false) {
    if (ws < 1 || ws > NUM_WORKSPACES) return;

    auto& order = g_wsOrder[ws];
    order.erase(std::remove_if(order.begin(), order.end(), [&](HWND h) {
        auto it = g_wins.find(h);
        return !IsWindow(h) || it == g_wins.end() || it->second.workspace != ws ||
               it->second.floating || it->second.scratchpad;
    }), order.end());

    if (ws != g_activeWs) return;

    RECT area = getWorkArea();
    std::unordered_map<HWND, RECT> targets;
    buildDwindleRects(order, area, g_wsSplitBias[ws], targets);

    for (HWND h : order) {
        auto& mw = g_wins[h];
        RECT dst = targets[h];
        showWindowForWs(h);

        if (!mw.everPlaced || !allowAnim || !g_cfg.animateWindows || g_cfg.animMs <= 0) {
            g_anims.erase(h);
            setWindowVisualRect(h, dst, true);
            mw.everPlaced = true;
        } else {
            RECT cur = getVisualRect(h);
            scheduleWindowAnim(h, cur, dst, g_cfg.animMs / 1000.0,
                               false, false, false, false, markSwapMove);
        }
    }
}

// ============================================================================
// WebSocket RFC 6455 Server + Broadcast
// ============================================================================

static std::string base64Encode(const uint8_t* data, size_t len) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (static_cast<uint32_t>(data[i]) << 16);
        if (i + 1 < len) v |= (static_cast<uint32_t>(data[i + 1]) << 8);
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back((i + 1 < len) ? tbl[(v >> 6) & 63] : '=');
        out.push_back((i + 2 < len) ? tbl[v & 63] : '=');
    }
    return out;
}

static std::string sha1Base64(const std::string& input) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    uint8_t digest[20]{};
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                           static_cast<ULONG>(input.size()), 0);
            BCryptFinishHash(hHash, digest, 20, 0);
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return base64Encode(digest, 20);
}

static bool sendAllRaw(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = send(s, data + sent, static_cast<int>(len - sent), 0);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

static bool wsSendFrame(const std::shared_ptr<WsClient>& client, uint8_t opcode, const std::string& msg) {
    if (!client) return false;
    std::lock_guard<std::mutex> lk(client->sendMtx);
    if (client->closed || client->sock == INVALID_SOCKET) return false;

    std::vector<uint8_t> frame;
    frame.reserve(msg.size() + 10);
    frame.push_back(static_cast<uint8_t>(0x80 | (opcode & 0x0F)));
    size_t len = msg.size();
    if (len < 126) {
        frame.push_back(static_cast<uint8_t>(len));
    } else if (len <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        frame.push_back(127);
        for (int i = 7; i >= 0; --i) frame.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xFF));
    }
    frame.insert(frame.end(), msg.begin(), msg.end());
    return sendAllRaw(client->sock, reinterpret_cast<const char*>(frame.data()), frame.size());
}

static bool wsSendText(const std::shared_ptr<WsClient>& client, const std::string& msg) {
    return wsSendFrame(client, 0x1, msg);
}

static std::string getHttpHeaderValue(const std::string& headers, const std::string& nameLower) {
    size_t pos = 0;
    while (pos < headers.size()) {
        size_t lineEnd = headers.find("\r\n", pos);
        if (lineEnd == std::string::npos) lineEnd = headers.size();
        std::string line = headers.substr(pos, lineEnd - pos);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string k = toLowerA(trim(line.substr(0, colon)));
            if (k == nameLower) {
                return trim(line.substr(colon + 1));
            }
        }
        if (lineEnd == headers.size()) break;
        pos = lineEnd + 2;
    }
    return {};
}

static std::string extractQueryParam(const std::string& req, const std::string& key) {
    size_t lineEnd = req.find("\r\n");
    std::string firstLine = (lineEnd == std::string::npos) ? req : req.substr(0, lineEnd);
    size_t sp1 = firstLine.find(' ');
    if (sp1 == std::string::npos) return {};
    size_t sp2 = firstLine.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) return {};
    std::string target = firstLine.substr(sp1 + 1, sp2 - sp1 - 1);
    size_t q = target.find('?');
    if (q == std::string::npos) return {};
    std::string query = target.substr(q + 1);
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        std::string pair = (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
        size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key) {
            return pair.substr(eq + 1);
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return {};
}

static bool isValidPortStr(const std::string& p) {
    if (p.empty() || p.size() > 5) return false;
    unsigned long val = 0;
    for (char c : p) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + static_cast<unsigned long>(c - '0');
    }
    return val >= 1 && val <= 65535;
}

static bool isTrustedDesktopOrigin(const std::string& origin) {
    std::string o = toLowerA(trim(origin));
    if (o == "tauri://localhost" || o == "http://tauri.localhost" || o == "https://tauri.localhost") {
        return true;
    }
    // Zebar v3 serves widgets from http://127.0.0.1:<port> (or http://localhost:<port>).
    // These origins are only granted unauthenticated status/hello/workspace access;
    // exec and all privileged actions still strictly require ipc.token.
    for (const std::string& prefix : { std::string("http://127.0.0.1:"), std::string("http://localhost:") }) {
        if (o.rfind(prefix, 0) == 0 && isValidPortStr(o.substr(prefix.size()))) {
            return true;
        }
    }
    return o == "http://127.0.0.1" || o == "http://localhost";
}

static void closeWsClient(const std::shared_ptr<WsClient>& client) {
    if (!client) return;
    std::lock_guard<std::mutex> lk(client->sendMtx);
    client->closed = true;
    if (client->sock != INVALID_SOCKET) {
        closesocket(client->sock);
        client->sock = INVALID_SOCKET;
    }
}

static std::string buildStateJson() {
    std::vector<int> occ;
    int scratchCount = 0;
    for (auto& [h, mw] : g_wins) {
        if (IsWindow(h) && mw.scratchpad) ++scratchCount;
    }
    for (int ws = 1; ws <= NUM_WORKSPACES; ++ws) {
        bool hasAny = false;
        for (auto& [h, mw] : g_wins) {
            if (IsWindow(h) && !mw.scratchpad && mw.workspace == ws) { hasAny = true; break; }
        }
        if (hasAny) occ.push_back(ws);
    }
    std::string title = (g_focusedHwnd && IsWindow(g_focusedHwnd)) ? getWindowTitleUtf8(g_focusedHwnd) : "";
    if (title.empty()) title = "Desktop";

    std::ostringstream ss;
    ss << "{\"type\":\"suprland_state\""
       << ",\"active\":" << g_activeWs
       << ",\"scratchpadCount\":" << scratchCount
       << ",\"scratchpadVisible\":" << (g_scratchpadVisible ? "true" : "false")
       << ",\"populated\":[";
    for (size_t i = 0; i < occ.size(); ++i) {
        if (i > 0) ss << ",";
        ss << occ[i];
    }
    ss << "],\"title\":\"" << jsonEscape(title) << "\"}";
    return ss.str();
}

static void broadcastState() {
    std::string json = buildStateJson();
    std::vector<std::shared_ptr<WsClient>> snapshot;
    {
        std::lock_guard<std::mutex> lk(g_clientsMtx);
        snapshot = g_wsClients;
    }
    for (const auto& c : snapshot) wsSendText(c, json);
}

static void handleWsClient(SOCKET rawSock) {
    struct ThreadGuard {
        ThreadGuard() { g_ipcActiveThreads.fetch_add(1); }
        ~ThreadGuard() { g_ipcActiveThreads.fetch_sub(1); }
    } guard;

    auto client = std::make_shared<WsClient>();
    client->sock = rawSock;

    DWORD hsTimeout = 5000;
    setsockopt(rawSock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&hsTimeout), sizeof(hsTimeout));
    setsockopt(rawSock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&hsTimeout), sizeof(hsTimeout));

    // Read full HTTP upgrade request with size cap
    constexpr size_t MAX_HTTP_HDR = 16384;
    std::string req;
    req.reserve(1024);
    char buf[1024];
    while (req.find("\r\n\r\n") == std::string::npos) {
        if (req.size() >= MAX_HTTP_HDR) { closeWsClient(client); return; }
        int n = recv(rawSock, buf, sizeof(buf), 0);
        if (n <= 0) { closeWsClient(client); return; }
        req.append(buf, static_cast<size_t>(n));
    }

    size_t hdrEnd = req.find("\r\n\r\n");
    std::string headersOnly = req.substr(0, hdrEnd + 2);

    std::string wsKey = getHttpHeaderValue(headersOnly, "sec-websocket-key");
    if (wsKey.empty()) {
        const char* bad = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n";
        sendAllRaw(rawSock, bad, strlen(bad));
        closeWsClient(client);
        return;
    }

    std::string presentedToken = getHttpHeaderValue(headersOnly, "x-suprland-token");
    if (presentedToken.empty()) presentedToken = extractQueryParam(headersOnly, "token");
    bool authenticated = (!g_ipcToken.empty() && constTimeEqual(presentedToken, g_ipcToken));

    // Defend against Cross-Site WebSocket Hijacking (CSWSH) and unauthorized local exec:
    // - Arbitrary browser Origins are always rejected with 403.
    // - Trusted desktop webview Origins (Zebar) may connect unauthenticated for state/workspace switching only.
    // - Non-browser clients without a trusted Origin must present the session ipc.token.
    std::string origin = getHttpHeaderValue(headersOnly, "origin");
    if (!origin.empty() && !isTrustedDesktopOrigin(origin)) {
        const char* forbid = "HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n";
        sendAllRaw(rawSock, forbid, strlen(forbid));
        closeWsClient(client);
        return;
    }
    if (origin.empty() && !authenticated) {
        const char* forbid = "HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n";
        sendAllRaw(rawSock, forbid, strlen(forbid));
        closeWsClient(client);
        return;
    }

    std::string acceptKey = sha1Base64(wsKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
    std::string resp =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";
    if (!sendAllRaw(rawSock, resp.data(), resp.size())) {
        closeWsClient(client);
        return;
    }

    // Clear receive timeout after upgrade (use select in loop so shutdown exits cleanly)
    DWORD noTimeout = 0;
    setsockopt(rawSock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&noTimeout), sizeof(noTimeout));

    {
        std::lock_guard<std::mutex> lk(g_clientsMtx);
        g_wsClients.push_back(client);
    }

    auto recvExact = [&](void* dst, size_t cnt) -> bool {
        size_t got = 0;
        while (got < cnt && g_running) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(rawSock, &rfds);
            timeval tv{ 0, 200000 };
            int sel = select(0, &rfds, nullptr, nullptr, &tv);
            if (sel == 0) continue;
            if (sel < 0) return false;
            int r = recv(rawSock, reinterpret_cast<char*>(dst) + got, static_cast<int>(cnt - got), 0);
            if (r <= 0) return false;
            got += static_cast<size_t>(r);
        }
        return got == cnt;
    };

    constexpr uint64_t MAX_WS_PAYLOAD = 65536;
    std::string assembled;
    bool inFrag = false;

    while (g_running) {
        uint8_t hdr[2]{};
        if (!recvExact(hdr, 2)) break;
        bool fin = (hdr[0] & 0x80) != 0;
        uint8_t opcode = hdr[0] & 0x0F;
        bool masked = (hdr[1] & 0x80) != 0;
        // RFC 6455 §5.1: client-to-server frames MUST be masked.
        if (!masked) break;

        uint64_t len = hdr[1] & 0x7F;
        if (len == 126) {
            uint8_t ext[2]{};
            if (!recvExact(ext, 2)) break;
            len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (len == 127) {
            uint8_t ext[8]{};
            if (!recvExact(ext, 8)) break;
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | ext[i];
        }
        uint8_t maskKey[4]{};
        if (!recvExact(maskKey, 4)) break;
        if (len > MAX_WS_PAYLOAD) break;

        std::string payload(static_cast<size_t>(len), '\0');
        if (len > 0 && !recvExact(payload.data(), static_cast<size_t>(len))) break;
        for (size_t i = 0; i < len; ++i) payload[i] ^= static_cast<char>(maskKey[i % 4]);

        if (opcode == 0x8) {
            wsSendFrame(client, 0x8, {});
            break;
        }
        if (opcode == 0x9) {
            wsSendFrame(client, 0xA, payload);
            continue;
        }
        if (opcode == 0xA) {
            continue;
        }
        if (opcode == 0x1 || opcode == 0x0) {
            if (opcode == 0x1) {
                assembled = std::move(payload);
                inFrag = !fin;
            } else if (inFrag) {
                if (assembled.size() + payload.size() > MAX_WS_PAYLOAD) break;
                assembled += payload;
                if (fin) inFrag = false;
            } else {
                continue;
            }

            if (fin && !assembled.empty()) {
                {
                    std::lock_guard<std::mutex> lk(g_ipcMtx);
                    g_ipcQueue.push(IpcCmd{ std::move(assembled), client, true, authenticated });
                }
                assembled.clear();
                if (g_msgHwnd) PostMessageW(g_msgHwnd, WM_APP_IPC, 0, 0);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(g_clientsMtx);
        g_wsClients.erase(std::remove(g_wsClients.begin(), g_wsClients.end(), client), g_wsClients.end());
    }
    closeWsClient(client);
}

static void startIpcServer() {
    std::thread([]() {
        g_ipcActiveThreads.fetch_add(1);
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            g_ipcActiveThreads.fetch_sub(1);
            return;
        }

        SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (srv != INVALID_SOCKET) {
            int opt = 1;
            setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(6123);
            inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

            if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && listen(srv, 16) == 0) {
                while (g_running) {
                    fd_set rfds;
                    FD_ZERO(&rfds);
                    FD_SET(srv, &rfds);
                    timeval tv{ 0, 200000 };
                    if (select(0, &rfds, nullptr, nullptr, &tv) > 0) {
                        SOCKET c = accept(srv, nullptr, nullptr);
                        if (c != INVALID_SOCKET) {
                            std::thread(handleWsClient, c).detach();
                        }
                    }
                }
            }
            closesocket(srv);
        }

        // Wait briefly for detached client threads to finish before WSACleanup().
        g_ipcActiveThreads.fetch_sub(1);
        for (int i = 0; i < 40 && g_ipcActiveThreads.load() > 0; ++i) {
            Sleep(50);
        }
        WSACleanup();
    }).detach();
}

// ============================================================================
// Core Window Manager Actions
// ============================================================================

static void focusWindow(HWND hwnd, bool pulse = true) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);

    DWORD curTid = GetCurrentThreadId();
    HWND fg = GetForegroundWindow();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    if (fgTid && fgTid != curTid) AttachThreadInput(curTid, fgTid, TRUE);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    if (fgTid && fgTid != curTid) AttachThreadInput(curTid, fgTid, FALSE);

    g_focusedHwnd = hwnd;
    auto it = g_wins.find(hwnd);
    if (it != g_wins.end() && !it->second.scratchpad) {
        g_lastTiledFocus[it->second.workspace] = hwnd;
    }
    if (pulse && g_cfg.focusPulse) {
        g_overlay.triggerPulse(getVisualRect(hwnd));
    }
    syncAllOpacities();
    broadcastState();
}

static void registerWindow(HWND hwnd, bool initialScan = false) {
    if (!shouldManageWindow(hwnd)) return;
    if (g_wins.find(hwnd) != g_wins.end()) return;

    ManagedWin mw;
    mw.hwnd = hwnd;
    mw.workspace = g_activeWs;
    mw.floatRect = getVisualRect(hwnd);

    for (const auto& rule : g_cfg.rules) {
        if (!matchesRule(hwnd, rule)) continue;
        mw.hasAppliedRule = true;
        if (rule.action == "float") {
            mw.floating = true;
        } else if (rule.action == "scratchpad") {
            mw.scratchpad = true;
            mw.floating = true;
        } else if (rule.action == "workspace" && rule.arg1 >= 1 && rule.arg1 <= NUM_WORKSPACES) {
            mw.workspace = rule.arg1;
        } else if (rule.action == "size" && rule.arg1 > 100 && rule.arg2 > 100) {
            RECT wa = getWorkArea();
            int cx = (wa.left + wa.right) / 2;
            int cy = (wa.top + wa.bottom) / 2;
            mw.floatRect = { cx - rule.arg1 / 2, cy - rule.arg2 / 2,
                             cx + rule.arg1 / 2, cy + rule.arg2 / 2 };
            mw.hasSizeRule = true;
            if (mw.floating) setWindowVisualRect(hwnd, mw.floatRect, true);
        }
    }

    applyDwmEyecandy(hwnd);
    mw.hasAppliedDwm = true;
    g_wins[hwnd] = mw;

    if (mw.scratchpad) {
        if (!g_scratchpadVisible) hideWindowForWs(hwnd);
        else setWindowVisualRect(hwnd, mw.floatRect, true);
        broadcastState();
        return;
    }

    if (!mw.floating) {
        g_wsOrder[mw.workspace].push_back(hwnd);
    }

    if (mw.workspace != g_activeWs) {
        hideWindowForWs(hwnd);
    } else if (!mw.floating) {
        retileWorkspace(g_activeWs, !initialScan, false);
    }
    syncWindowOpacity(hwnd);
    broadcastState();
}

static void unregisterWindow(HWND hwnd) {
    auto it = g_wins.find(hwnd);
    if (it == g_wins.end()) return;
    int ws = it->second.workspace;
    bool wasHidden = it->second.hiddenByWm;
    g_wins.erase(it);
    g_anims.erase(hwnd);
    applyWindowAlpha(hwnd, 255);
    g_opacityMap.erase(hwnd);
    if (g_dragHwnd == hwnd) {
        g_dragHwnd = nullptr;
        g_dragIsResize = false;
        if (g_evHookLoc) { UnhookWinEvent(g_evHookLoc); g_evHookLoc = nullptr; }
    }
    if (wasHidden) persistHiddenWindows();

    auto& ord = g_wsOrder[ws];
    ord.erase(std::remove(ord.begin(), ord.end(), hwnd), ord.end());
    if (g_lastTiledFocus[ws] == hwnd) g_lastTiledFocus[ws] = nullptr;
    if (g_focusedHwnd == hwnd) {
        g_focusedHwnd = !ord.empty() ? ord.back() : nullptr;
        if (g_focusedHwnd && ws == g_activeWs) focusWindow(g_focusedHwnd, false);
    }

    if (ws == g_activeWs) retileWorkspace(ws, true, false);
    broadcastState();
}

static void switchWorkspace(int targetWs, HWND followWin = nullptr) {
    if (targetWs < 1 || targetWs > NUM_WORKSPACES) return;
    if (targetWs == g_activeWs && !followWin) return;

    int oldWs = g_activeWs;
    int dir = (targetWs > oldWs) ? 1 : -1;
    RECT wa = getWorkArea();
    int monW = g_overlay.width;
    int monH = g_overlay.height;

    bool useAnim  = (g_cfg.wsAnim != "none" && g_cfg.wsAnimMs > 0 && oldWs != targetWs);
    bool doFade   = (g_cfg.wsAnim == "fade" || g_cfg.wsAnim == "slidefade");
    bool doSlideX = (g_cfg.wsAnim == "slide" || g_cfg.wsAnim == "slidefade");
    bool doSlideY = (g_cfg.wsAnim == "slidevert");
    double dur = g_cfg.wsAnimMs / 1000.0;

    // Pure slide pushes fully past monitor edge; slidefade slides 35% while fading to 0, then SW_HIDE
    int slideDistX = doFade ? static_cast<int>(monW * 0.35f) : (monW + 40);
    int slideDistY = doFade ? static_cast<int>(monH * 0.30f) : (monH + 40);

    // 1. Hide/animate out all windows from old workspace (except followWin)
    if (oldWs != targetWs) {
        for (auto& [h, mw] : g_wins) {
            if (!IsWindow(h) || mw.scratchpad || mw.workspace != oldWs || h == followWin) continue;
            if (!useAnim || mw.hiddenByWm) {
                g_anims.erase(h);
                hideWindowForWs(h);
                applyWindowAlpha(h, 255);
            } else {
                RECT cur = getVisualRect(h);
                RECT dst = cur;
                if (doSlideX) OffsetRect(&dst, -dir * slideDistX, 0);
                if (doSlideY) OffsetRect(&dst, 0, -dir * slideDistY);
                scheduleWindowAnim(h, cur, dst, dur, true, false, doFade, true, false);
            }
        }
    }

    g_activeWs = targetWs;
    if (oldWs != targetWs) g_overlay.triggerWorkspaceHud(oldWs, targetWs);

    // 2. Compute target tiled rects for targetWs
    auto& newOrd = g_wsOrder[targetWs];
    newOrd.erase(std::remove_if(newOrd.begin(), newOrd.end(), [&](HWND h) {
        auto it = g_wins.find(h);
        return !IsWindow(h) || it == g_wins.end() || it->second.workspace != targetWs ||
               it->second.floating || it->second.scratchpad;
    }), newOrd.end());

    std::unordered_map<HWND, RECT> dstRects;
    buildDwindleRects(newOrd, wa, g_wsSplitBias[targetWs], dstRects);

    // 3. Unhide & slide/fade in target workspace windows
    for (auto& [h, mw] : g_wins) {
        if (!IsWindow(h) || mw.scratchpad || mw.workspace != targetWs) continue;
        g_anims.erase(h); // Cancel any pending hide animation if switching back fast!

        auto dit = dstRects.find(h);
        RECT dst = mw.floating ? mw.floatRect : (dit != dstRects.end() ? dit->second : getVisualRect(h));
        mw.everPlaced = true;

        if (!useAnim) {
            showWindowForWs(h);
            setWindowVisualRect(h, dst, true);
            syncWindowOpacity(h);
        } else if (h == followWin) {
            showWindowForWs(h);
            RECT start = getVisualRect(h);
            scheduleWindowAnim(h, start, dst, dur, true, false, false, false, true);
        } else {
            RECT start = dst;
            if (doSlideX) OffsetRect(&start, dir * slideDistX, 0);
            if (doSlideY) OffsetRect(&start, 0, dir * slideDistY);

            if (doFade) {
                applyWindowAlpha(h, 5); // Near-invisible before showing to avoid flash
                showWindowForWs(h);
                setWindowVisualRect(h, start, true);
            } else {
                setWindowVisualRect(h, start, true);
                showWindowForWs(h);
                setWindowVisualRect(h, start, true);
            }
            scheduleWindowAnim(h, start, dst, dur, true, doFade, false, false, false);
        }
    }

    // 4. Focus the right window in the new workspace
    HWND toFocus = followWin;
    if (!toFocus || !IsWindow(toFocus)) {
        if (g_lastTiledFocus[targetWs] && IsWindow(g_lastTiledFocus[targetWs]) &&
            g_wins.count(g_lastTiledFocus[targetWs]) &&
            g_wins[g_lastTiledFocus[targetWs]].workspace == targetWs) {
            toFocus = g_lastTiledFocus[targetWs];
        } else if (!newOrd.empty()) {
            toFocus = newOrd.front();
        } else {
            for (auto& [h, mw] : g_wins) {
                if (IsWindow(h) && !mw.scratchpad && mw.workspace == targetWs) { toFocus = h; break; }
            }
        }
    }

    if (toFocus) {
        focusWindow(toFocus, true);
    } else {
        g_focusedHwnd = nullptr;
        broadcastState();
    }
}

static void moveActiveToWorkspace(int targetWs) {
    if (targetWs < 1 || targetWs > NUM_WORKSPACES) return;
    HWND h = g_focusedHwnd;
    if (!h || !IsWindow(h)) h = GetForegroundWindow();
    if (!h) return;
    if (g_wins.find(h) == g_wins.end()) registerWindow(h);
    auto it = g_wins.find(h);
    if (it == g_wins.end()) return;

    int oldWs = it->second.workspace;
    if (oldWs == targetWs && !it->second.scratchpad) return;

    auto& oldOrd = g_wsOrder[oldWs];
    oldOrd.erase(std::remove(oldOrd.begin(), oldOrd.end(), h), oldOrd.end());

    it->second.scratchpad = false;
    it->second.workspace = targetWs;
    if (!it->second.floating) {
        g_wsOrder[targetWs].push_back(h);
    }

    switchWorkspace(targetWs, h);
}

static HWND findNeighbor(HWND from, const std::string& dir) {
    if (!from) return nullptr;
    RECT fr = getVisualRect(from);
    double fcx = (fr.left + fr.right) * 0.5;
    double fcy = (fr.top + fr.bottom) * 0.5;

    HWND best = nullptr;
    double bestScore = 1e18;
    for (HWND h : g_wsOrder[g_activeWs]) {
        if (h == from || !IsWindow(h)) continue;
        RECT r = getVisualRect(h);
        double cx = (r.left + r.right) * 0.5;
        double cy = (r.top + r.bottom) * 0.5;
        double dx = cx - fcx;
        double dy = cy - fcy;

        bool ok = false;
        double primary = 0, perp = 0;
        if (dir == "l")      { ok = dx < -10; primary = -dx; perp = std::abs(dy); }
        else if (dir == "r") { ok = dx >  10; primary =  dx; perp = std::abs(dy); }
        else if (dir == "u") { ok = dy < -10; primary = -dy; perp = std::abs(dx); }
        else if (dir == "d") { ok = dy >  10; primary =  dy; perp = std::abs(dx); }

        if (ok) {
            double score = primary + perp * 2.2;
            if (score < bestScore) { bestScore = score; best = h; }
        }
    }
    return best;
}

static void focusDirection(const std::string& dir) {
    HWND cur = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    HWND nb = findNeighbor(cur, dir);
    if (nb) focusWindow(nb, true);
}

static void swapDirection(const std::string& dir) {
    HWND cur = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    HWND nb = findNeighbor(cur, dir);
    if (!cur || !nb) return;

    auto& ord = g_wsOrder[g_activeWs];
    auto it1 = std::find(ord.begin(), ord.end(), cur);
    auto it2 = std::find(ord.begin(), ord.end(), nb);
    if (it1 != ord.end() && it2 != ord.end()) {
        std::iter_swap(it1, it2);
        retileWorkspace(g_activeWs, true, true);
        if (g_cfg.focusPulse) g_overlay.triggerPulse(getVisualRect(cur));
    }
}

static void toggleFloating() {
    HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    if (!h) return;
    if (g_wins.find(h) == g_wins.end()) registerWindow(h);
    auto it = g_wins.find(h);
    if (it == g_wins.end() || it->second.scratchpad) return;

    it->second.floating = !it->second.floating;
    auto& ord = g_wsOrder[it->second.workspace];
    if (it->second.floating) {
        ord.erase(std::remove(ord.begin(), ord.end(), h), ord.end());
        RECT wa = getWorkArea();
        if (!it->second.hasSizeRule) {
            int w = std::min(1000, static_cast<int>((wa.right - wa.left) * 0.65));
            int height = std::min(680, static_cast<int>((wa.bottom - wa.top) * 0.68));
            int cx = (wa.left + wa.right) / 2;
            int cy = (wa.top + wa.bottom) / 2;
            it->second.floatRect = { cx - w / 2, cy - height / 2, cx + w / 2, cy + height / 2 };
        }
        setWindowVisualRect(h, it->second.floatRect, true);
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    } else {
        ord.push_back(h);
    }
    retileWorkspace(g_activeWs, true, true);
    focusWindow(h, true);
}

static void toggleMoveScratchpad() {
    HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    if (!h) return;
    if (g_wins.find(h) == g_wins.end()) registerWindow(h);
    auto it = g_wins.find(h);
    if (it == g_wins.end()) return;

    g_anims.erase(h);
    if (!it->second.scratchpad) {
        auto& ord = g_wsOrder[it->second.workspace];
        ord.erase(std::remove(ord.begin(), ord.end(), h), ord.end());
        it->second.scratchpad = true;
        it->second.floating = true;
        if (!it->second.hasSizeRule) {
            RECT wa = getWorkArea();
            int w = static_cast<int>((wa.right - wa.left) * 0.72);
            int height = static_cast<int>((wa.bottom - wa.top) * 0.72);
            int cx = (wa.left + wa.right) / 2;
            int cy = (wa.top + wa.bottom) / 2;
            it->second.floatRect = { cx - w / 2, cy - height / 2, cx + w / 2, cy + height / 2 };
        }
        hideWindowForWs(h);
        applyWindowAlpha(h, 255);
        g_scratchpadVisible = false;
        retileWorkspace(g_activeWs, true, false);
    } else {
        it->second.scratchpad = false;
        it->second.floating = false;
        it->second.workspace = g_activeWs;
        showWindowForWs(h);
        syncWindowOpacity(h);
        g_wsOrder[g_activeWs].push_back(h);
        retileWorkspace(g_activeWs, true, true);
        focusWindow(h, true);
    }
    broadcastState();
}

static void toggleShowScratchpad() {
    g_scratchpadVisible = !g_scratchpadVisible;
    HWND lastSp = nullptr;
    for (auto& [h, mw] : g_wins) {
        if (!IsWindow(h) || !mw.scratchpad) continue;
        g_anims.erase(h);
        if (g_scratchpadVisible) {
            showWindowForWs(h);
            setWindowVisualRect(h, mw.floatRect, true);
            SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            syncWindowOpacity(h);
            lastSp = h;
        } else {
            mw.floatRect = getVisualRect(h);
            hideWindowForWs(h);
            applyWindowAlpha(h, 255);
        }
    }
    if (g_scratchpadVisible && lastSp) focusWindow(lastSp, true);
    else broadcastState();
}

static void reloadConfigLive() {
    g_cfg = loadConfig();
    ++g_cfgVersion;
    for (auto& [h, mw] : g_wins) {
        if (IsWindow(h)) applyDwmEyecandy(h);
    }
    retileWorkspace(g_activeWs, true, false);
    syncAllOpacities();
    if (g_focusedHwnd && IsWindow(g_focusedHwnd)) {
        g_overlay.triggerPulse(getVisualRect(g_focusedHwnd));
    }
}

static void cleanExit() {
    g_running = false;
    g_anims.clear();
    unhideAllWindows();
    removeIpcTokenFile();
    g_cleanedUp = true;
    PostQuitMessage(0);
}

static std::string executeAction(std::string action, std::string args) {
    action = toLowerA(trim(action));
    args = trim(args);

    if (action == "dispatch") {
        size_t sp = args.find(' ');
        if (sp == std::string::npos) { action = toLowerA(args); args.clear(); }
        else { action = toLowerA(trim(args.substr(0, sp))); args = trim(args.substr(sp + 1)); }
    }

    if (action == "status" || action == "hello") {
        return buildStateJson();
    } else if (action == "exec") {
        spawnDetached(args.empty() ? g_cfg.terminal : args);
    } else if (action == "workspace") {
        try { switchWorkspace(std::stoi(args)); } catch (...) {}
    } else if (action == "movetoworkspace") {
        try { moveActiveToWorkspace(std::stoi(args)); } catch (...) {}
    } else if (action == "focus") {
        focusDirection(toLowerA(args));
    } else if (action == "swap") {
        swapDirection(toLowerA(args));
    } else if (action == "splitratio") {
        try {
            float d = std::stof(args);
            g_wsSplitBias[g_activeWs] = std::clamp(g_wsSplitBias[g_activeWs] + d, -0.32f, 0.32f);
            retileWorkspace(g_activeWs, true, false);
        } catch (...) {}
    } else if (action == "togglefloating") {
        toggleFloating();
    } else if (action == "movetospecial") {
        toggleMoveScratchpad();
    } else if (action == "togglespecial") {
        toggleShowScratchpad();
    } else if (action == "killactive") {
        HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
        if (h && h != g_overlay.hwnd && h != g_msgHwnd) PostMessageW(h, WM_CLOSE, 0, 0);
    } else if (action == "reload") {
        reloadConfigLive();
    } else if (action == "exit") {
        cleanExit();
    }
    return "{\"ok\":true}";
}

// ============================================================================
// Low-Level Keyboard Hook & WinEvent Hook
// ============================================================================

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if ((kb->flags & LLKHF_INJECTED) == 0 && kb->vkCode < 256) {
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                uint32_t mods = 0;
                if (GetAsyncKeyState(VK_MENU)    & 0x8000) mods |= MOD_ALT_B;
                if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CTRL_B;
                if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) mods |= MOD_SHIFT_B;
                if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) {
                    mods |= MOD_WIN_B;
                }

                for (size_t i = 0; i < g_cfg.binds.size(); ++i) {
                    if (g_cfg.binds[i].vk == kb->vkCode && g_cfg.binds[i].mods == mods) {
                        g_swallowedVk[kb->vkCode] = true;
                        if (g_msgHwnd) PostMessageW(g_msgHwnd, WM_APP_BIND, static_cast<WPARAM>(i), 0);
                        return 1;
                    }
                }
            } else if ((wParam == WM_KEYUP || wParam == WM_SYSKEYUP) && g_swallowedVk[kb->vkCode]) {
                g_swallowedVk[kb->vkCode] = false;
                return 1;
            }
        }
    }
    return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd,
                                  LONG idObject, LONG idChild, DWORD, DWORD) {
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
    if (hwnd == g_overlay.hwnd || hwnd == g_msgHwnd) return;

    switch (event) {
        case EVENT_SYSTEM_MOVESIZESTART: {
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root && root != g_overlay.hwnd && root != g_msgHwnd && g_wins.count(root)) {
                g_dragHwnd = root;
                g_dragStartRect = getVisualRect(root);
                g_dragIsResize = false;
                if (!g_evHookLoc) {
                    g_evHookLoc = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE,
                                                  nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
                }
                syncWindowOpacity(root);
            }
            break;
        }
        case EVENT_OBJECT_LOCATIONCHANGE: {
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root && root == g_dragHwnd) {
                RECT cur = getVisualRect(root);
                int sw = g_dragStartRect.right - g_dragStartRect.left;
                int sh = g_dragStartRect.bottom - g_dragStartRect.top;
                int cw = cur.right - cur.left;
                int ch = cur.bottom - cur.top;
                bool isResize = (std::abs(cw - sw) > 3 || std::abs(ch - sh) > 3);
                if (isResize != g_dragIsResize) {
                    g_dragIsResize = isResize;
                    syncWindowOpacity(root);
                }
            }
            break;
        }
        case EVENT_SYSTEM_MOVESIZEEND: {
            HWND root = GetAncestor(hwnd, GA_ROOT);
            HWND prev = g_dragHwnd;
            g_dragHwnd = nullptr;
            g_dragIsResize = false;
            if (g_evHookLoc) {
                UnhookWinEvent(g_evHookLoc);
                g_evHookLoc = nullptr;
            }
            if (prev) syncWindowOpacity(prev);
            if (root && root != prev) syncWindowOpacity(root);

            if (root) {
                auto it = g_wins.find(root);
                if (it != g_wins.end() && !it->second.hiddenByWm) {
                    if (it->second.floating || it->second.scratchpad) {
                        it->second.floatRect = getVisualRect(root);
                    } else if (it->second.workspace == g_activeWs) {
                        POINT pt{};
                        GetCursorPos(&pt);
                        auto& ord = g_wsOrder[g_activeWs];
                        HWND targetSwap = nullptr;
                        for (HWND other : ord) {
                            if (other == root) continue;
                            RECT r = getVisualRect(other);
                            if (PtInRect(&r, pt)) { targetSwap = other; break; }
                        }
                        if (targetSwap) {
                            auto i1 = std::find(ord.begin(), ord.end(), root);
                            auto i2 = std::find(ord.begin(), ord.end(), targetSwap);
                            if (i1 != ord.end() && i2 != ord.end()) std::iter_swap(i1, i2);
                        }
                        retileWorkspace(g_activeWs, true, true);
                    }
                }
            }
            break;
        }
        case EVENT_SYSTEM_FOREGROUND: {
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root && g_wins.count(root) && !g_wins[root].hiddenByWm) {
                bool changed = (g_focusedHwnd != root);
                g_focusedHwnd = root;
                if (!g_wins[root].scratchpad) g_lastTiledFocus[g_wins[root].workspace] = root;
                if (changed && g_cfg.focusPulse) g_overlay.triggerPulse(getVisualRect(root));
                syncAllOpacities();
                broadcastState();
            } else {
                g_focusedHwnd = root;
                syncAllOpacities();
                broadcastState();
            }
            break;
        }
        case EVENT_OBJECT_SHOW:
        case EVENT_SYSTEM_MINIMIZEEND: {
            auto it = g_wins.find(hwnd);
            if (it != g_wins.end()) {
                if (it->second.hiddenByWm) {
                    // Window was shown externally (e.g., tray icon / deep link): keep WM state in sync.
                    it->second.hiddenByWm = false;
                    if (!it->second.scratchpad && it->second.workspace != g_activeWs) {
                        auto& oldOrd = g_wsOrder[it->second.workspace];
                        oldOrd.erase(std::remove(oldOrd.begin(), oldOrd.end(), hwnd), oldOrd.end());
                        it->second.workspace = g_activeWs;
                        if (!it->second.floating) {
                            g_wsOrder[g_activeWs].push_back(hwnd);
                            retileWorkspace(g_activeWs, true, false);
                        }
                    }
                    syncWindowOpacity(hwnd);
                    persistHiddenWindows();
                    broadcastState();
                }
            } else if (shouldManageWindow(hwnd)) {
                registerWindow(hwnd, false);
            }
            break;
        }
        case EVENT_OBJECT_HIDE:
        case EVENT_SYSTEM_MINIMIZESTART: {
            auto it = g_wins.find(hwnd);
            if (it != g_wins.end() && !it->second.hiddenByWm) {
                unregisterWindow(hwnd);
            }
            break;
        }
        case EVENT_OBJECT_DESTROY:
            if (g_wins.count(hwnd)) {
                unregisterWindow(hwnd);
            }
            break;
        default:
            break;
    }
}

static LRESULT CALLBACK MsgWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) {
        cleanExit();
        return 0;
    }
    if (m == WM_DISPLAYCHANGE || m == WM_DPICHANGED || m == WM_APP_DISPLAYCHANGE) {
        g_overlay.resizeToPrimaryMonitor();
        retileWorkspace(g_activeWs, false, false);
        return 0;
    }
    if (m == WM_APP_BIND) {
        size_t idx = static_cast<size_t>(w);
        if (idx < g_cfg.binds.size()) {
            if (g_cfg.binds[idx].mods & MOD_ALT_B) {
                // Paired mask-key press/release suppresses menu bar focus on Alt release.
                INPUT inp[2]{};
                inp[0].type = INPUT_KEYBOARD;
                inp[0].ki.wVk = 0xE8;
                inp[1].type = INPUT_KEYBOARD;
                inp[1].ki.wVk = 0xE8;
                inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(2, inp, sizeof(INPUT));
            }
            executeAction(g_cfg.binds[idx].action, g_cfg.binds[idx].args);
        }
        return 0;
    }
    if (m == WM_APP_IPC) {
        std::queue<IpcCmd> local;
        {
            std::lock_guard<std::mutex> lk(g_ipcMtx);
            std::swap(local, g_ipcQueue);
        }
        while (!local.empty()) {
            IpcCmd cmd = std::move(local.front());
            local.pop();
            std::string raw = trim(cmd.raw);
            std::string act, args;
            size_t sp = raw.find(' ');
            if (sp == std::string::npos) act = raw;
            else { act = raw.substr(0, sp); args = trim(raw.substr(sp + 1)); }

            if (toLowerA(act) == "suprland") {
                size_t sp2 = args.find(' ');
                if (sp2 == std::string::npos) { act = args; args.clear(); }
                else { act = args.substr(0, sp2); args = trim(args.substr(sp2 + 1)); }
                if (toLowerA(act) == "focus") act = "workspace";
            } else if (toLowerA(act) == "suprctl") {
                size_t sp2 = args.find(' ');
                if (sp2 == std::string::npos) { act = args; args.clear(); }
                else { act = args.substr(0, sp2); args = trim(args.substr(sp2 + 1)); }
            }

            std::string normAct = toLowerA(trim(act));
            bool isAllowedUnauth = (normAct == "status" || normAct == "hello" || normAct == "workspace");
            std::string reply;
            if (!cmd.authenticated && !isAllowedUnauth) {
                reply = "{\"ok\":false,\"error\":\"unauthorized\"}";
            } else {
                reply = executeAction(act, args);
            }
            if (cmd.wantReply && cmd.client) {
                wsSendText(cmd.client, reply);
            }
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ============================================================================
// Animation Stepper & Main Render Tick
// ============================================================================

static void stepAnimations() {
    if (g_anims.empty()) return;
    double now = nowSeconds();
    std::vector<HWND> finished;

    for (auto& [h, a] : g_anims) {
        if (!IsWindow(h)) { finished.push_back(h); continue; }
        double t = (now - a.startTime) / a.duration;
        if (t >= 1.0) {
            if (a.hideOnEnd) {
                // Hide FIRST (SW_HIDE), then restore alpha while hidden -> zero flash!
                hideWindowForWs(h);
                applyWindowAlpha(h, 255);
            } else {
                setWindowVisualRect(h, a.end, false);
            }
            finished.push_back(h);
        } else {
            double e = a.isWsAnim ? g_cfg.wsBezier.eval(t) : g_cfg.animBezier.eval(t);
            RECT cur{};
            cur.left   = a.start.left   + static_cast<LONG>((a.end.left   - a.start.left)   * e);
            cur.top    = a.start.top    + static_cast<LONG>((a.end.top    - a.start.top)    * e);
            cur.right  = cur.left + (a.end.right  - a.end.left);
            cur.bottom = cur.top  + (a.end.bottom - a.end.top);
            setWindowVisualRect(h, cur, false);

            if (a.fadeIn) {
                BYTE alpha = static_cast<BYTE>(std::clamp(t, 0.05, 1.0) * 255.0);
                applyWindowAlpha(h, alpha);
            } else if (a.fadeOut) {
                BYTE alpha = static_cast<BYTE>(std::clamp(1.0 - t, 0.01, 1.0) * 255.0);
                applyWindowAlpha(h, alpha);
            }
        }
    }

    for (HWND h : finished) {
        g_anims.erase(h);
        auto it = g_wins.find(h);
        if (IsWindow(h) && (it == g_wins.end() || !it->second.hiddenByWm)) {
            syncWindowOpacity(h);
        }
    }
}

static void tickOverlayAndWatchdog() {
    if (g_dragHwnd && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0 &&
        (GetAsyncKeyState(VK_RBUTTON) & 0x8000) == 0) {
        HWND prev = g_dragHwnd;
        g_dragHwnd = nullptr;
        g_dragIsResize = false;
        if (g_evHookLoc) {
            UnhookWinEvent(g_evHookLoc);
            g_evHookLoc = nullptr;
        }
        syncWindowOpacity(prev);
    }

    stepAnimations();

    bool occupied[NUM_WORKSPACES + 1]{};
    for (auto& [h, mw] : g_wins) {
        if (IsWindow(h) && !mw.scratchpad && mw.workspace >= 1 && mw.workspace <= NUM_WORKSPACES) {
            occupied[mw.workspace] = true;
        }
    }

    std::optional<RECT> borderRect;
    bool snapBorder = false;
    bool moveHighlight = false;

    HWND active = g_dragHwnd ? g_dragHwnd : g_focusedHwnd;
    if (active && IsWindow(active) && IsWindowVisible(active) && !IsIconic(active) &&
        !isFullscreenWindow(active)) {
        auto it = g_wins.find(active);
        bool onCurrent = (it != g_wins.end() &&
                          !it->second.hiddenByWm &&
                          (it->second.workspace == g_activeWs ||
                           (it->second.scratchpad && g_scratchpadVisible)));
        if (onCurrent) {
            borderRect = getVisualRect(active);
            snapBorder = (active == g_dragHwnd) || (g_anims.find(active) != g_anims.end());
            moveHighlight = (active == g_dragHwnd && !g_dragIsResize) ||
                            (g_anims.count(active) && g_anims[active].moveTranslucent);
        }
    }

    g_overlayNeedsFrames = g_overlay.render(g_cfg, g_cfgVersion, borderRect, snapBorder,
                                            moveHighlight, g_activeWs, occupied);
}

// ============================================================================
// Console Safe-Exit Handler, Crash Recovery, Autostart Helpers & Entry Point
// ============================================================================

static LONG WINAPI CrashCleanupFilter(EXCEPTION_POINTERS*) {
    if (!g_cleanedUp) {
        unhideAllWindows();
        g_cleanedUp = true;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT ||
        ctrlType == CTRL_CLOSE_EVENT || ctrlType == CTRL_SHUTDOWN_EVENT) {
        g_running = false;
        if (g_msgHwnd) PostMessageW(g_msgHwnd, WM_CLOSE, 0, 0);
        for (int i = 0; i < 200 && !g_cleanedUp; ++i) Sleep(10);
        return TRUE;
    }
    return FALSE;
}

static bool setAutostart(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    LSTATUS st = ERROR_SUCCESS;
    if (enable) {
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(path) + L"\" --silent";
        st = RegSetValueExW(hKey, L"Suprland", 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        st = RegDeleteValueW(hKey, L"Suprland");
    }
    RegCloseKey(hKey);
    return st == ERROR_SUCCESS;
}

static BOOL CALLBACK enumInitProc(HWND hwnd, LPARAM) {
    if (shouldManageWindow(hwnd)) registerWindow(hwnd, true);
    return TRUE;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    SetUnhandledExceptionFilter(CrashCleanupFilter);

    bool silent = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--silent") silent = true;
        else if (a == "--install-autostart") return setAutostart(true) ? 0 : 1;
        else if (a == "--remove-autostart")  return setAutostart(false) ? 0 : 1;
        else if (a == "--recover") {
            int n = recoverOrphanedWindows();
            std::cout << "Recovered " << n << " hidden window(s).\n";
            return 0;
        }
    }

    if (silent) {
        if (HWND con = GetConsoleWindow()) ShowWindow(con, SW_HIDE);
    }

    HANDLE hInstMutex = CreateMutexW(nullptr, TRUE, L"Local\\SuprlandSingleInstance");
    bool alreadyRunning = (hInstMutex && GetLastError() == ERROR_ALREADY_EXISTS);
    if (!alreadyRunning) {
        int staleRecovered = recoverOrphanedWindows();
        if (!silent && staleRecovered > 0) {
            std::cout << "Recovered " << staleRecovered << " window(s) from a previous unclean exit.\n";
        }
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    g_cfg = loadConfig();

    WNDCLASSEXW mwc{ sizeof(mwc) };
    mwc.lpfnWndProc = MsgWndProc;
    mwc.hInstance = hInst;
    mwc.lpszClassName = L"SuprlandMsgClass";
    RegisterClassExW(&mwc);
    g_msgHwnd = CreateWindowExW(0, mwc.lpszClassName, L"SuprlandMsg", 0,
                                0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, nullptr);
    g_msgHwndRef = g_msgHwnd;

    if (!g_overlay.init(hInst) && !silent) {
        std::cerr << "[WARN] GPU overlay failed to initialize; tiling will continue without borders.\n";
    }

    EnumWindows(enumInitProc, 0);
    retileWorkspace(g_activeWs, false, false);
    if (HWND fg = GetForegroundWindow(); fg && g_wins.count(fg)) {
        g_focusedHwnd = fg;
    }

    g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInst, 0);
    g_evHookSys = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND,
                                  nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_evHookShowHide = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE,
                                       nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_evHookDestroy = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_DESTROY,
                                      nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);

    g_ipcToken = generateHexToken(16);
    if (!g_ipcToken.empty()) {
        writeIpcTokenFile(g_ipcToken);
    } else if (!silent) {
        std::cerr << "[WARN] Failed to generate IPC auth token; suprctl commands will be rejected.\n";
    }
    startIpcServer();
    if (!silent) {
        std::cout << "sꓵprland running (IPC ws://127.0.0.1:6123)\n"
                  << "Config: " << (g_cfg.loadedPath.empty() ? "(built-in defaults)" : g_cfg.loadedPath)
                  << " | Keybinds: " << g_cfg.binds.size() << "\n";
    }

    MSG msg{};
    while (g_running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_running = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;

        tickOverlayAndWatchdog();

        bool busy = !g_anims.empty() || g_dragHwnd != nullptr || g_overlayNeedsFrames;
        if (!busy) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
        }
    }

    g_running = false;
    if (g_kbHook) UnhookWindowsHookEx(g_kbHook);
    if (g_evHookSys) UnhookWinEvent(g_evHookSys);
    if (g_evHookShowHide) UnhookWinEvent(g_evHookShowHide);
    if (g_evHookDestroy) UnhookWinEvent(g_evHookDestroy);
    if (g_evHookLoc) UnhookWinEvent(g_evHookLoc);
    if (!g_cleanedUp) {
        unhideAllWindows();
        g_cleanedUp = true;
    }
    removeIpcTokenFile();
    g_overlay.destroy();
    for (int i = 0; i < 40 && g_ipcActiveThreads.load() > 0; ++i) {
        Sleep(25);
    }
    if (hInstMutex) CloseHandle(hInstMutex);
    return 0;
}