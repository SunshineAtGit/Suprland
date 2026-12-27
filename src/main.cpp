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
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite.h>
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
constexpr DWORD SUPR_DWMWA_BORDER_COLOR             = 34;
constexpr DWORD SUPR_DWMWA_SYSTEMBACKDROP_TYPE      = 38;
constexpr COLORREF SUPR_DWMWA_COLOR_DEFAULT         = 0xFFFFFFFF;
constexpr DWORD SUPR_DWMSBT_NONE       = 1;
constexpr DWORD SUPR_DWMSBT_MAINWINDOW = 2; // Mica
constexpr DWORD SUPR_DWMSBT_TRANSIENT  = 3; // Acrylic
constexpr DWORD SUPR_DWMSBT_TABBED     = 4; // Tabbed Mica

// Custom window messages
constexpr UINT WM_APP_BIND          = WM_APP + 10;
constexpr UINT WM_APP_IPC           = WM_APP + 11;
constexpr UINT WM_APP_DISPLAYCHANGE = WM_APP + 12;
constexpr UINT WM_APP_TRAY          = WM_APP + 13;

// Tray menu command IDs
constexpr UINT ID_TRAY_PAUSE        = 2001;
constexpr UINT ID_TRAY_OPEN_CONF    = 2002;
constexpr UINT ID_TRAY_RELOAD       = 2003;
constexpr UINT ID_TRAY_RECOVER      = 2004;
constexpr UINT ID_TRAY_EXIT         = 2005;
constexpr UINT ID_TRAY_THEME_BASE   = 2100; // 2100..2106

constexpr int NUM_WORKSPACES = 9;
constexpr double PI_D = 3.14159265358979323846;

static std::string g_ipcToken;
static std::atomic<int> g_ipcActiveThreads{ 0 };
static HWND g_msgHwndRef = nullptr;
static HINSTANCE g_hInstRef = nullptr;
static UINT g_msgTaskbarCreated = 0;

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

    // Hyprland Eyecandy Pack (HLSL SDF conic border, trails, bursts, dim, HUDs)
    std::string borderStyle = "conic";     // conic | linear
    bool newyearGala = false;              // New Year 2027 brushed gold sheen + HUD badge
    bool glowBreathe = true;
    float innerRim = 0.22f;                // 1px glass inner highlight on active window
    bool borderTrail = true;               // Motion comet trail on glide/swap
    bool inactiveBorders = true;           // Subtle thin borders on unfocused windows
    float borderInactiveSize = 1.25f;
    ColorRGB colInactive{ 0.36f, 0.39f, 0.47f }; // #5B6478
    float dimInactive = 0.08f;             // Spotlight dim outside active window
    float dimScratchpad = 0.38f;           // Backdrop dim behind scratchpad overlay
    bool windowBurst = true;               // Open/close neon wireframe bursts
    bool dropPreview = true;               // Glowing tile drop-zone preview while dragging
    bool splitHud = true;                  // Glowing divider seam + ratio pill on Alt+[ / ]
    bool dwmBorderSync = true;             // Win11 DWMWA_BORDER_COLOR tinting
    ColorRGB colFloat1{ 0.22f, 0.74f, 0.97f };      // #38BDF8
    ColorRGB colFloat2{ 0.51f, 0.55f, 0.97f };      // #818CF8
    ColorRGB colScratch1{ 0.20f, 0.83f, 0.60f };    // #34D399
    ColorRGB colScratch2{ 0.02f, 0.71f, 0.83f };    // #06B6D4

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
    add(MOD_ALT_B, 'M', "togglemonocle");
    add(MOD_ALT_B, 'P', "togglepause");
    add(MOD_ALT_B, VK_OEM_COMMA,  "focusmonitor", "prev");
    add(MOD_ALT_B, VK_OEM_PERIOD, "focusmonitor", "next");
    add(MOD_ALT_B | MOD_SHIFT_B, VK_OEM_COMMA,  "movetomonitor", "prev");
    add(MOD_ALT_B | MOD_SHIFT_B, VK_OEM_PERIOD, "movetomonitor", "next");
    add(MOD_ALT_B, 'S', "movetospecial");
    add(MOD_ALT_B | MOD_SHIFT_B, 'S', "togglespecial");
    add(MOD_ALT_B, VK_OEM_3, "togglespecial");
    add(MOD_ALT_B, 'Q', "killactive");
    add(MOD_ALT_B, 'R', "reload");
    add(MOD_ALT_B, 'X', "countdown");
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

static void applyThemePreset(Config& cfg, std::string name) {
    name = toLowerA(trim(name));
    auto setHex = [](const char* h, ColorRGB& dst) { parseHexColor(h, dst); };
    if (name == "peach-neon" || name == "peach" || name == "default") {
        cfg.newyearGala = false;
        setHex("FF7E5F", cfg.col1); setHex("D946EF", cfg.col2); setHex("7C3AED", cfg.col3);
        cfg.useCol3 = true;
        setHex("38BDF8", cfg.colFloat1); setHex("818CF8", cfg.colFloat2);
        setHex("34D399", cfg.colScratch1); setHex("06B6D4", cfg.colScratch2);
        setHex("5B6478", cfg.colInactive);
    } else if (name == "catppuccin" || name == "mocha") {
        cfg.newyearGala = false;
        setHex("F5C2E7", cfg.col1); setHex("CBA6F7", cfg.col2); setHex("89B4FA", cfg.col3);
        cfg.useCol3 = true;
        setHex("94E2D5", cfg.colFloat1); setHex("89DCEB", cfg.colFloat2);
        setHex("A6E3A1", cfg.colScratch1); setHex("F9E2AF", cfg.colScratch2);
        setHex("585B70", cfg.colInactive);
    } else if (name == "tokyo" || name == "tokyonight") {
        cfg.newyearGala = false;
        setHex("7AA2F7", cfg.col1); setHex("BB9AF7", cfg.col2); setHex("2AC3DE", cfg.col3);
        cfg.useCol3 = true;
        setHex("7DCFFF", cfg.colFloat1); setHex("73DACA", cfg.colFloat2);
        setHex("9ECE6A", cfg.colScratch1); setHex("2AC3DE", cfg.colScratch2);
        setHex("414868", cfg.colInactive);
    } else if (name == "cyberpunk" || name == "neon") {
        cfg.newyearGala = false;
        setHex("00F5D4", cfg.col1); setHex("F15BB5", cfg.col2); setHex("FEE440", cfg.col3);
        cfg.useCol3 = true;
        setHex("00BBF9", cfg.colFloat1); setHex("9B5DE5", cfg.colFloat2);
        setHex("00F5D4", cfg.colScratch1); setHex("FEE440", cfg.colScratch2);
        setHex("4B4E6D", cfg.colInactive);
    } else if (name == "nord") {
        cfg.newyearGala = false;
        setHex("88C0D0", cfg.col1); setHex("81A1C1", cfg.col2); setHex("B48EAD", cfg.col3);
        cfg.useCol3 = true;
        setHex("8FBCBB", cfg.colFloat1); setHex("5E81AC", cfg.colFloat2);
        setHex("A3BE8C", cfg.colScratch1); setHex("88C0D0", cfg.colScratch2);
        setHex("4C566A", cfg.colInactive);
    } else if (name == "mono" || name == "monochrome") {
        cfg.newyearGala = false;
        setHex("FFFFFF", cfg.col1); setHex("94A3B8", cfg.col2); setHex("CBD5E1", cfg.col3);
        cfg.useCol3 = true;
        setHex("E2E8F0", cfg.colFloat1); setHex("64748B", cfg.colFloat2);
        setHex("F8FAFC", cfg.colScratch1); setHex("94A3B8", cfg.colScratch2);
        setHex("475569", cfg.colInactive);
    } else if (name == "newyear" || name == "new-year" || name == "gala" || name == "2027") {
        // Pale Champagne -> Brushed Gold -> Deep Amber + metallic gold sheen & 2027 HUD badge
        cfg.newyearGala = true;
        setHex("FFF2B2", cfg.col1); setHex("E5B454", cfg.col2); setHex("C9932B", cfg.col3);
        cfg.useCol3 = true;
        setHex("F8F4EC", cfg.colFloat1); setHex("C8BFA8", cfg.colFloat2);
        setHex("F2C96B", cfg.colScratch1); setHex("B8860B", cfg.colScratch2);
        setHex("4A3F2B", cfg.colInactive);
    }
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
                else if (kLow == "border_size") cfg.borderSize = std::clamp(std::stof(val), 0.0f, 24.0f);
                else if (kLow == "border_radius") cfg.borderRadius = std::clamp(std::stof(val), 0.0f, 48.0f);
                else if (kLow == "theme") applyThemePreset(cfg, val);
                else if (kLow == "border_style") {
                    std::string bs = toLowerA(val);
                    cfg.borderStyle = (bs == "linear") ? "linear" : "conic";
                }
                else if (kLow == "newyear_gala") cfg.newyearGala = (std::stoi(val) != 0);
                else if (kLow == "col_active_1") parseHexColor(val, cfg.col1);
                else if (kLow == "col_active_2") parseHexColor(val, cfg.col2);
                else if (kLow == "col_active_3") {
                    if (toLowerA(val) == "none" || val.empty()) cfg.useCol3 = false;
                    else cfg.useCol3 = parseHexColor(val, cfg.col3);
                }
                else if (kLow == "col_inactive") parseHexColor(val, cfg.colInactive);
                else if (kLow == "col_float_1") parseHexColor(val, cfg.colFloat1);
                else if (kLow == "col_float_2") parseHexColor(val, cfg.colFloat2);
                else if (kLow == "col_scratchpad_1") parseHexColor(val, cfg.colScratch1);
                else if (kLow == "col_scratchpad_2") parseHexColor(val, cfg.colScratch2);
                else if (kLow == "gradient_speed") cfg.gradientSpeed = std::stof(val);
                else if (kLow == "glow_size") cfg.glowSize = std::clamp(std::stof(val), 0.0f, 48.0f);
                else if (kLow == "glow_intensity") cfg.glowIntensity = std::clamp(std::stof(val), 0.0f, 1.0f);
                else if (kLow == "glow_breathe") cfg.glowBreathe = (std::stoi(val) != 0);
                else if (kLow == "inner_rim") cfg.innerRim = std::clamp(std::stof(val), 0.0f, 1.0f);
                else if (kLow == "border_glide_ms") cfg.borderGlideMs = std::clamp(std::stoi(val), 0, 1000);
                else if (kLow == "border_shimmer") cfg.borderShimmer = (std::stoi(val) != 0);
                else if (kLow == "border_trail") cfg.borderTrail = (std::stoi(val) != 0);
                else if (kLow == "inactive_borders") cfg.inactiveBorders = (std::stoi(val) != 0);
                else if (kLow == "border_inactive_size") cfg.borderInactiveSize = std::clamp(std::stof(val), 0.0f, 8.0f);
                else if (kLow == "dim_inactive") cfg.dimInactive = std::clamp(std::stof(val), 0.0f, 0.60f);
                else if (kLow == "dim_scratchpad") cfg.dimScratchpad = std::clamp(std::stof(val), 0.0f, 0.75f);
                else if (kLow == "window_burst") cfg.windowBurst = (std::stoi(val) != 0);
                else if (kLow == "drop_preview") cfg.dropPreview = (std::stoi(val) != 0);
                else if (kLow == "split_hud") cfg.splitHud = (std::stoi(val) != 0);
                else if (kLow == "dwm_border_sync") cfg.dwmBorderSync = (std::stoi(val) != 0);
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
// GPU Direct3D 11 + HLSL SDF + Direct2D 1.1 + DirectWrite + DirectComposition
// ============================================================================

enum class BorderAccentKind {
    Tiled,
    Floating,
    Scratchpad
};

struct FocusPulseAnim {
    D2D1_RECT_F rect{};
    double startTime = 0.0;
    double duration = 0.32;
    bool active = false;
};

struct TrailSample {
    D2D1_RECT_F rect{};
    double time = 0.0;
};

struct WindowBurstAnim {
    D2D1_RECT_F rect{};
    double startTime = 0.0;
    double duration = 0.22;
    bool opening = true;
};

struct SplitHudState {
    double startTime = -10.0;
    double duration = 0.95;
    D2D1_RECT_F area{};
    bool vertical = true;
    float splitPos = 0.0f;
    float ratio = 0.5f;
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

struct OverlayFrameInput {
    std::optional<RECT> targetBorder;
    BorderAccentKind accentKind = BorderAccentKind::Tiled;
    bool snapBorder = false;
    bool isMovingHighlight = false;
    int activeWs = 1;
    const bool* occupied = nullptr;
    std::wstring activeTitle;
    const std::vector<RECT>* inactiveRects = nullptr;
    std::optional<RECT> dropPreview;
    bool scratchpadVisible = false;
    bool showCountdown = false;
};

constexpr int MAX_SHADER_INACTIVE = 8;

struct alignas(16) BorderShaderCB {
    float uQuad[4];    // left, top, right, bottom (px)
    float uRect[4];    // active left, top, right, bottom (px)
    float uScreen[4];  // width, height, timeSec, radius
    float uParams[4];  // stroke, glowSize, glowIntensity, speed
    float uFlags[4];   // useCol3, isConic, shimmerOn, breatheAmt
    float uCol1[4];    // r, g, b, borderAlpha
    float uCol2[4];    // r, g, b, moveBoost
    float uCol3[4];    // r, g, b, innerRimAlpha
    float uDim[4];     // dimAlpha, inactiveStroke, hasActive, inactiveCount
    float uInactCol[4];// inactive r, g, b, alpha
    float uExtra[4];   // newyearGala (0|1), reserved...
    float uInactive[MAX_SHADER_INACTIVE][4]; // left, top, right, bottom (px)
};

static const char* kBorderShaderHLSL = R"(
cbuffer BorderCB : register(b0) {
    float4 uQuad;
    float4 uRect;
    float4 uScreen;
    float4 uParams;
    float4 uFlags;
    float4 uCol1;
    float4 uCol2;
    float4 uCol3;
    float4 uDim;
    float4 uInactCol;
    float4 uExtra;
    float4 uInactive[8];
};

struct VSOut {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    float2 uv = float2((id & 1u) ? 1.0 : 0.0, (id & 2u) ? 1.0 : 0.0);
    float2 px = lerp(uQuad.xy, uQuad.zw, uv);
    VSOut o;
    o.px = px;
    o.pos = float4(px.x / uScreen.x * 2.0 - 1.0, 1.0 - px.y / uScreen.y * 2.0, 0.0, 1.0);
    return o;
}

float sdRoundBox(float2 px, float4 rect, float maxRad) {
    float2 center = 0.5 * (rect.xy + rect.zw);
    float2 halfSize = max(0.5 * (rect.zw - rect.xy), float2(1.0, 1.0));
    float rad = min(maxRad, min(halfSize.x, halfSize.y));
    float2 q = abs(px - center) - halfSize + rad;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - rad;
}

float4 PSMain(VSOut i) : SV_TARGET {
    float3 outPremul = float3(0.0, 0.0, 0.0);
    float outA = 0.0;

    float sd = 1e6;
    if (uDim.z > 0.5) {
        sd = sdRoundBox(i.px, uRect, uScreen.w);
    }

    // 1. Spotlight / scratchpad dim cutout veil (single-pass, zero D2D geometry allocations)
    if (uDim.x > 0.001) {
        float dimMask = uDim.x;
        if (uDim.z > 0.5) {
            dimMask *= smoothstep(-0.5, 0.5, sd);
        }
        outA = dimMask;
    }

    // 2. Subtle inactive window borders (up to 8 tiled/floating windows in the same pass)
    int inactCnt = (int)(uDim.w + 0.5);
    if (inactCnt > 0 && uDim.y > 0.1) {
        float inHalf = uDim.y * 0.5;
        float inMask = 0.0;
        [loop]
        for (int k = 0; k < inactCnt; ++k) {
            float isd = sdRoundBox(i.px, uInactive[k], uScreen.w);
            inMask = max(inMask, saturate(0.5 - (abs(isd) - inHalf)));
        }
        float ia = inMask * uInactCol.a;
        if (ia > 0.001) {
            outPremul = uInactCol.rgb * ia + outPremul * (1.0 - ia);
            outA = ia + outA * (1.0 - ia);
        }
    }

    if (uDim.z <= 0.5) {
        return float4(saturate(outPremul), saturate(outA));
    }

    float2 center = 0.5 * (uRect.xy + uRect.zw);
    float2 halfSize = max(0.5 * (uRect.zw - uRect.xy), float2(1.0, 1.0));
    float2 p = i.px - center;

    // 3. Seamless conic perimeter chase or rotating linear gradient
    float3 gradCol;
    if (uFlags.y > 0.5) {
        float2 np = p / halfSize;
        float ang = atan2(np.y, np.x);
        float phase = frac((ang / 6.2831853) + uScreen.z * uParams.w * 0.22);
        if (uFlags.x > 0.5) {
            float s3 = phase * 3.0;
            if (s3 < 1.0)      gradCol = lerp(uCol1.rgb, uCol2.rgb, smoothstep(0.0, 1.0, s3));
            else if (s3 < 2.0) gradCol = lerp(uCol2.rgb, uCol3.rgb, smoothstep(0.0, 1.0, s3 - 1.0));
            else               gradCol = lerp(uCol3.rgb, uCol1.rgb, smoothstep(0.0, 1.0, s3 - 2.0));
        } else {
            float s2 = 0.5 - 0.5 * cos(phase * 6.2831853);
            gradCol = lerp(uCol1.rgb, uCol2.rgb, s2);
        }
    } else {
        float aLin = uScreen.z * uParams.w;
        float2 dir = float2(cos(aLin), sin(aLin));
        float radLen = max(length(halfSize), 1.0);
        float tLin = saturate(0.5 + 0.5 * dot(p, dir) / radLen);
        if (uFlags.x > 0.5) {
            gradCol = (tLin < 0.5) ? lerp(uCol1.rgb, uCol2.rgb, tLin * 2.0)
                                   : lerp(uCol2.rgb, uCol3.rgb, (tLin - 0.5) * 2.0);
        } else {
            gradCol = lerp(uCol1.rgb, uCol2.rgb, tLin);
        }
    }

    if (uExtra.x > 0.5) {
        // Subtle brushed metallic champagne-gold sheen sweeping diagonally across the border
        float foil = 0.90 + 0.18 * sin((i.px.x + i.px.y) * 0.018 - uScreen.z * 2.2);
        float glintWave = pow(saturate(0.5 + 0.5 * sin((i.px.x - i.px.y) * 0.009 + uScreen.z * 1.6)), 8.0);
        gradCol = saturate(gradCol * foil + float3(1.0, 0.96, 0.80) * (glintWave * 0.24));
    }

    float halfStroke = max(uParams.x * 0.5, 0.0);
    float borderMask = 0.0;
    if (uParams.x > 0.1) {
        borderMask = saturate(0.5 - (abs(sd) - halfStroke));
    }

    // 4. Smooth outer neon bloom (Gaussian core + exponential tail)
    float moveBoost = uCol2.a;
    float glowSize = uParams.y * moveBoost;
    float glowMask = 0.0;
    if (glowSize > 0.5 && uParams.z > 0.005) {
        float outDist = max(sd - halfStroke, 0.0);
        float sigma = max(glowSize * 0.42, 1.0);
        float expGlow = exp(-outDist / sigma);
        float gaussGlow = exp(-(outDist * outDist) / (2.0 * sigma * sigma));
        float falloff = 0.62 * gaussGlow + 0.38 * expGlow;
        float cutoff = smoothstep(glowSize * 2.6, glowSize * 0.75, outDist);
        float breathe = 1.0 + uFlags.w * 0.18 * sin(uScreen.z * 2.1);
        float outsideOnly = smoothstep(-1.0, 0.5, sd);
        glowMask = saturate(falloff * cutoff * uParams.z * 0.72 * moveBoost * breathe) * outsideOnly;
    }

    // 5. Traveling specular shimmer glint restricted to the border stroke
    float shimmerAmt = 0.0;
    if (uFlags.z > 0.5 && borderMask > 0.001) {
        float shAngle = uScreen.z * (uParams.w * 1.35 + 0.75);
        float2 shPos = float2(cos(shAngle), sin(shAngle)) * halfSize * 1.02;
        float shDist = length(p - shPos);
        float shRadius = max(min(halfSize.x, halfSize.y) * 0.55, 80.0);
        float glint = saturate(1.0 - shDist / shRadius);
        shimmerAmt = glint * glint * glint * 0.68 * borderMask;
    }

    // 6. Crisp 1px glass inner rim highlight inside the window edge
    float rimMask = 0.0;
    if (uCol3.a > 0.001) {
        float rimD = abs(sd + halfStroke + 0.85);
        rimMask = saturate(0.75 - rimD) * uCol3.a;
    }

    // Premultiplied-alpha composite over dim veil + inactive borders
    if (glowMask > 0.001) {
        outPremul = gradCol * glowMask + outPremul * (1.0 - glowMask);
        outA = glowMask + outA * (1.0 - glowMask);
    }
    if (rimMask > 0.001) {
        float3 rCol = lerp(float3(1.0, 1.0, 1.0), gradCol, 0.25);
        outPremul = rCol * rimMask + outPremul * (1.0 - rimMask);
        outA = rimMask + outA * (1.0 - rimMask);
    }
    float bA = borderMask * uCol1.a;
    if (bA > 0.001) {
        float3 bCol = saturate(gradCol + float3(1.0, 1.0, 1.0) * (shimmerAmt / max(bA, 0.001)));
        outPremul = bCol * bA + outPremul * (1.0 - bA);
        outA = bA + outA * (1.0 - bA);
    }

    return float4(saturate(outPremul), saturate(outA));
}
)";

class GpuOverlay {
public:
    HWND hwnd = nullptr;
    int width = 1920;
    int height = 1080;
    int originX = 0;
    int originY = 0;

    ComPtr<ID3D11Device> d3dDev;
    ComPtr<ID3D11DeviceContext> d3dCtx;
    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID3D11RenderTargetView> backBufRtv;
    ComPtr<ID3D11VertexShader> borderVS;
    ComPtr<ID3D11PixelShader> borderPS;
    ComPtr<ID3D11Buffer> borderCB;
    ComPtr<ID3D11BlendState> premulBlend;
    ComPtr<ID3D11RasterizerState> noCullRS;

    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDev;
    ComPtr<ID2D1DeviceContext> d2dCtx;
    ComPtr<ID2D1Bitmap1> targetBmp;
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<IDWriteTextFormat> dwPillFont;
    ComPtr<IDWriteTextFormat> dwSmallFont;
    ComPtr<IDWriteTextFormat> dwTitleFont;
    ComPtr<IDWriteTextFormat> dwCountdownFont;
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
    ComPtr<ID2D1SolidColorBrush> cachedInactiveBrush;
    ComPtr<ID2D1SolidColorBrush> cachedDimBrush;
    ComPtr<ID2D1SolidColorBrush> cachedWhiteBrush;
    ComPtr<ID2D1SolidColorBrush> cachedDarkTextBrush;
    ComPtr<ID2D1SolidColorBrush> cachedSheenBrush;
    ComPtr<ID2D1SolidColorBrush> cachedDropFillBrush;
    ComPtr<ID2D1SolidColorBrush> cachedGoldBrush;
    ComPtr<ID2D1SolidColorBrush> cachedChampBrush;
    ComPtr<ID2D1GradientStopCollection> cachedGlassBodyStops;
    ComPtr<ID2D1LinearGradientBrush> cachedGlassBodyBrush;
    ComPtr<ID2D1GradientStopCollection> cachedGlassRimStops;
    ComPtr<ID2D1LinearGradientBrush> cachedGlassRimBrush;
    ComPtr<ID2D1GradientStopCollection> cachedGlassTextStops;
    ComPtr<ID2D1LinearGradientBrush> cachedGlassTextBrush;
    struct CachedWsBackdrop {
        ComPtr<ID2D1Bitmap> bmp;
        ComPtr<ID2D1BitmapBrush> brush;
        int capX = 0, capY = 0;
    };
    CachedWsBackdrop wsBackdrops[NUM_WORKSPACES + 1];
    ComPtr<ID2D1Bitmap> cachedBackdropBmp;
    ComPtr<ID2D1BitmapBrush> cachedBackdropBrush;
    ComPtr<ID2D1Bitmap> prevBackdropBmp;
    ComPtr<ID2D1BitmapBrush> prevBackdropBrush;
    int prevBackdropCapX = 0, prevBackdropCapY = 0;
    double backdropXfadeStart = -10.0;
    double glassTransStart = -10.0;
    int glassTransDir = 0;
    bool glassNewPending = false;
    static constexpr double BACKDROP_XFADE_DUR = 0.22;
    int backdropCapX = 0, backdropCapY = 0;
    bool needBackdropCapture = false;
    bool backdropValid = false;
    double pendingBackdropRefreshAt = -1.0;
    bool backdropCaptureAfterPresent = false;
    int lastBackdropX = 0, lastBackdropY = 0, lastBackdropW = 0, lastBackdropH = 0;
    int lastBackdropWs = -1;
    bool lastBackdropScratch = false;
    ColorRGB cachedC1{}, cachedC2{}, cachedC3{}, cachedInactiveCol{};
    bool cachedUseCol3 = true;
    bool brushColorsValid = false;

    float dpiScale = 1.0f;
    float dwFontDpiScale = -1.0f;
    double lastInitAttempt = -10.0;
    uint64_t lastCfgVersion = 0;

    bool hasBorderRect = false;
    D2D1_RECT_F curRect{};
    D2D1_RECT_F startRect{};
    D2D1_RECT_F goalRect{};
    D2D1_RECT_F lastDrawnRect{};
    BorderAccentKind lastDrawnAccent = BorderAccentKind::Tiled;
    size_t lastDrawnInactiveCount = 0;
    bool lastDrawnHadBorder = false;
    bool lastDrawnMoveHighlight = false;
    bool lastDrawnScratchpad = false;
    double glideStart = 0.0;
    bool gliding = false;
    double lastTrailPush = -10.0;

    FocusPulseAnim pulse;
    WsHudState hud;
    SplitHudState splitHud;
    double countdownStart = -10.0;
    static constexpr double COUNTDOWN_DURATION = 5.0;
    bool lastDrawnCountdownActive = false;
    int64_t lastCountdownSec = -1;
    std::vector<TrailSample> trail;
    std::vector<WindowBurstAnim> bursts;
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
        cachedInactiveBrush.Reset();
        cachedDimBrush.Reset();
        cachedWhiteBrush.Reset();
        cachedDarkTextBrush.Reset();
        cachedSheenBrush.Reset();
        cachedDropFillBrush.Reset();
        cachedGoldBrush.Reset();
        cachedChampBrush.Reset();
        cachedGlassBodyStops.Reset();
        cachedGlassBodyBrush.Reset();
        cachedGlassRimStops.Reset();
        cachedGlassRimBrush.Reset();
        cachedGlassTextStops.Reset();
        cachedGlassTextBrush.Reset();
        for (int i = 0; i <= NUM_WORKSPACES; ++i) {
            wsBackdrops[i].brush.Reset();
            wsBackdrops[i].bmp.Reset();
            wsBackdrops[i].capX = wsBackdrops[i].capY = 0;
        }
        cachedBackdropBrush.Reset();
        cachedBackdropBmp.Reset();
        prevBackdropBrush.Reset();
        prevBackdropBmp.Reset();
        backdropXfadeStart = -10.0;
        glassTransStart = -10.0;
        glassTransDir = 0;
        glassNewPending = false;
        backdropValid = false;
        brushColorsValid = false;
    }

    void releaseDeviceResources() {
        resetCachedBrushes();
        dwTitleFont.Reset();
        dwCountdownFont.Reset();
        dwSmallFont.Reset();
        dwPillFont.Reset();
        dwFontDpiScale = -1.0f;
        dwriteFactory.Reset();
        noCullRS.Reset();
        premulBlend.Reset();
        borderCB.Reset();
        borderPS.Reset();
        borderVS.Reset();
        backBufRtv.Reset();
        dcompVisual.Reset();
        dcompTarget.Reset();
        dcompDev.Reset();
        targetBmp.Reset();
        d2dCtx.Reset();
        d2dDev.Reset();
        d2dFactory.Reset();
        swapChain.Reset();
        dxgiDev.Reset();
        d3dCtx.Reset();
        d3dDev.Reset();
        lastWasEmpty = true;
        lastDrawnHadBorder = false;
    }

    HMONITOR targetMon = nullptr;

    void updateMonitorMetrics(HMONITOR mon = nullptr) {
        if (mon) targetMon = mon;
        HMONITOR useMon = targetMon ? targetMon : MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(mi) };
        if (!GetMonitorInfoW(useMon, &mi)) {
            useMon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
            targetMon = useMon;
            GetMonitorInfoW(useMon, &mi);
        }
        originX = mi.rcMonitor.left;
        originY = mi.rcMonitor.top;
        width = std::max(1, static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left));
        height = std::max(1, static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top));
        if (hwnd) {
            UINT dpi = GetDpiForWindow(hwnd);
            dpiScale = (dpi > 0) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;
        }
    }

    void ensureDWriteFonts() {
        if (!dwriteFactory) return;
        if (std::abs(dwFontDpiScale - dpiScale) < 0.01f && dwPillFont && dwSmallFont && dwTitleFont && dwCountdownFont) {
            return;
        }
        dwPillFont.Reset();
        dwSmallFont.Reset();
        dwTitleFont.Reset();
        dwCountdownFont.Reset();

        auto makeFmt = [&](float pxSize, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& out) {
            if (SUCCEEDED(dwriteFactory->CreateTextFormat(
                    L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, pxSize * dpiScale, L"", &out))) {
                out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING trimOpt{};
                trimOpt.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                ComPtr<IDWriteInlineObject> ellipsis;
                if (SUCCEEDED(dwriteFactory->CreateEllipsisTrimmingSign(out.Get(), &ellipsis))) {
                    out->SetTrimming(&trimOpt, ellipsis.Get());
                }
            }
        };
        makeFmt(12.5f, DWRITE_FONT_WEIGHT_BOLD, dwPillFont);
        makeFmt(11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, dwSmallFont);
        makeFmt(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, dwTitleFont);
        if (SUCCEEDED(dwriteFactory->CreateTextFormat(
                L"Cascadia Mono", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, 13.5f * dpiScale, L"", &dwCountdownFont))) {
            dwCountdownFont->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            dwCountdownFont->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            dwCountdownFont->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        dwFontDpiScale = dpiScale;
    }

    bool compileBorderShaders() {
        ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
        size_t srcLen = std::strlen(kBorderShaderHLSL);
        if (FAILED(D3DCompile(kBorderShaderHLSL, srcLen, nullptr, nullptr, nullptr,
                              "VSMain", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                              &vsBlob, &errBlob))) {
            return false;
        }
        errBlob.Reset();
        if (FAILED(D3DCompile(kBorderShaderHLSL, srcLen, nullptr, nullptr, nullptr,
                              "PSMain", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                              &psBlob, &errBlob))) {
            return false;
        }
        if (FAILED(d3dDev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                              nullptr, &borderVS))) {
            return false;
        }
        if (FAILED(d3dDev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(),
                                             nullptr, &borderPS))) {
            return false;
        }

        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(BorderShaderCB);
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(d3dDev->CreateBuffer(&cbDesc, nullptr, &borderCB))) return false;

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(d3dDev->CreateBlendState(&bd, &premulBlend))) return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.ScissorEnable = FALSE;
        rd.DepthClipEnable = FALSE;
        if (FAILED(d3dDev->CreateRasterizerState(&rd, &noCullRS))) return false;
        return true;
    }

    bool createBackBufferTarget() {
        if (!swapChain || !d2dCtx || !d3dDev) return false;
        backBufRtv.Reset();
        targetBmp.Reset();
        d2dCtx->SetTarget(nullptr);
        if (d3dCtx) d3dCtx->OMSetRenderTargets(0, nullptr, nullptr);

        ComPtr<ID3D11Texture2D> backTex;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backTex)))) return false;
        d3dDev->CreateRenderTargetView(backTex.Get(), nullptr, &backBufRtv);

        ComPtr<IDXGISurface> backBuf;
        if (FAILED(backTex.As(&backBuf))) return false;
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
                                       nullptr, 0, D3D11_SDK_VERSION, &d3dDev, &fl, &d3dCtx);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                                   nullptr, 0, D3D11_SDK_VERSION, &d3dDev, &fl, &d3dCtx);
            if (FAILED(hr)) return false;
        }
        if (FAILED(d3dDev.As(&dxgiDev))) return false;
        ComPtr<IDXGIDevice1> dxgiDev1;
        if (SUCCEEDED(dxgiDev.As(&dxgiDev1))) {
            // Cut DXGI compositor queue from default 3 frames down to 1 for instant response.
            dxgiDev1->SetMaximumFrameLatency(1);
        }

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

        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()));
        ensureDWriteFonts();

        // Compile HLSL SDF shader (optional — falls back seamlessly to D2D border if unavailable)
        if (!compileBorderShaders()) {
            borderVS.Reset();
            borderPS.Reset();
            borderCB.Reset();
            premulBlend.Reset();
            noCullRS.Reset();
        }

        if (FAILED(DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&dcompDev)))) return false;
        if (FAILED(dcompDev->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget))) return false;
        if (FAILED(dcompDev->CreateVisual(&dcompVisual))) return false;
        if (FAILED(dcompVisual->SetContent(swapChain.Get()))) return false;
        if (FAILED(dcompTarget->SetRoot(dcompVisual.Get()))) return false;
        if (FAILED(dcompDev->Commit())) return false;

        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.06f, 0.06f, 0.09f, 1.0f), &cachedHudBgBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &cachedEmptyDotBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.94f, 1.0f, 1.0f), &cachedOccDotBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), &cachedDimBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &cachedWhiteBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.06f, 0.07f, 0.11f, 1.0f), &cachedDarkTextBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f), &cachedSheenBrush);
        d2dCtx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), &cachedDropFillBrush);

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

    bool init(HINSTANCE hInst, HMONITOR mon = nullptr) {
        updateMonitorMetrics(mon);

        static bool s_classReg = false;
        if (!s_classReg) {
            WNDCLASSEXW wc{ sizeof(wc) };
            wc.lpfnWndProc = WndProc;
            wc.hInstance = hInst;
            wc.lpszClassName = L"SuprlandGpuOverlayClass";
            RegisterClassExW(&wc);
            s_classReg = true;
        }

        DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                        WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP;
        hwnd = CreateWindowExW(exStyle, L"SuprlandGpuOverlayClass", L"SuprlandOverlay",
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

    void resizeToMonitor(HMONITOR mon) {
        if (!hwnd) return;
        updateMonitorMetrics(mon);
        SetWindowPos(hwnd, HWND_TOPMOST, originX, originY, width, height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ensureDWriteFonts();
        if (!swapChain || !d2dCtx) {
            createDeviceResources();
            return;
        }
        backBufRtv.Reset();
        targetBmp.Reset();
        d2dCtx->SetTarget(nullptr);
        if (d3dCtx) {
            d3dCtx->OMSetRenderTargets(0, nullptr, nullptr);
            d3dCtx->Flush();
        }
        HRESULT hr = swapChain->ResizeBuffers(2, static_cast<UINT>(width), static_cast<UINT>(height),
                                              DXGI_FORMAT_B8G8R8A8_UNORM, 0);
        if (FAILED(hr) || !createBackBufferTarget()) {
            createDeviceResources();
        }
        lastDrawnHadBorder = false;
    }

    void resizeToPrimaryMonitor() {
        resizeToMonitor(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    }

    void resolveAccentPalette(const Config& cfg, BorderAccentKind kind,
                              ColorRGB& c1, ColorRGB& c2, ColorRGB& c3, bool& use3) const {
        if (kind == BorderAccentKind::Floating) {
            c1 = cfg.colFloat1;
            c2 = cfg.colFloat2;
            c3 = cfg.colFloat1;
            use3 = false;
        } else if (kind == BorderAccentKind::Scratchpad) {
            c1 = cfg.colScratch1;
            c2 = cfg.colScratch2;
            c3 = cfg.colScratch1;
            use3 = false;
        } else {
            c1 = cfg.col1;
            c2 = cfg.col2;
            c3 = cfg.col3;
            use3 = cfg.useCol3;
        }
    }

    void ensureGradientBrushes(const Config& cfg) {
        if (brushColorsValid &&
            colorEq(cachedC1, cfg.col1) && colorEq(cachedC2, cfg.col2) &&
            colorEq(cachedC3, cfg.col3) && cachedUseCol3 == cfg.useCol3 &&
            colorEq(cachedInactiveCol, cfg.colInactive) &&
            cachedGradBrush && cachedSweepBrush && cachedInactiveBrush) {
            return;
        }

        cachedGradStops.Reset();
        cachedGradBrush.Reset();
        cachedSweepStops.Reset();
        cachedSweepBrush.Reset();
        cachedInactiveBrush.Reset();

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

        d2dCtx->CreateSolidColorBrush(
            D2D1::ColorF(cfg.colInactive.r, cfg.colInactive.g, cfg.colInactive.b, 0.62f),
            &cachedInactiveBrush);

        cachedC1 = cfg.col1;
        cachedC2 = cfg.col2;
        cachedC3 = cfg.col3;
        cachedInactiveCol = cfg.colInactive;
        cachedUseCol3 = cfg.useCol3;
        brushColorsValid = (cachedGradBrush != nullptr && cachedSweepBrush != nullptr && cachedInactiveBrush != nullptr);
    }

    D2D1_RECT_F toLocal(const RECT& r) const {
        return D2D1::RectF(
            static_cast<float>(r.left - originX),
            static_cast<float>(r.top - originY),
            static_cast<float>(r.right - originX),
            static_cast<float>(r.bottom - originY));
    }

    void triggerPulse(const RECT& r) {
        pulse.rect = toLocal(r);
        pulse.startTime = nowSeconds();
        pulse.active = true;
    }

    void triggerBurst(const RECT& r, bool opening) {
        if ((r.right - r.left) < 40 || (r.bottom - r.top) < 30) return;
        WindowBurstAnim b;
        b.rect = toLocal(r);
        b.startTime = nowSeconds();
        b.duration = opening ? 0.24 : 0.20;
        b.opening = opening;
        bursts.push_back(b);
        if (bursts.size() > 16) bursts.erase(bursts.begin());
    }

    void triggerSplitHud(const RECT& workArea, bool vertical, float splitPos, float ratio) {
        splitHud.startTime = nowSeconds();
        splitHud.area = toLocal(workArea);
        splitHud.vertical = vertical;
        splitHud.splitPos = splitPos - static_cast<float>(vertical ? originX : originY);
        splitHud.ratio = ratio;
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

    static int64_t secondsUntilNewYear2027() {
        SYSTEMTIME stNow{};
        GetLocalTime(&stNow);
        FILETIME ftNow{};
        SystemTimeToFileTime(&stNow, &ftNow);
        SYSTEMTIME stTarget{};
        stTarget.wYear = 2027;
        stTarget.wMonth = 1;
        stTarget.wDay = 1;
        FILETIME ftTarget{};
        SystemTimeToFileTime(&stTarget, &ftTarget);
        ULARGE_INTEGER uNow{}, uTarget{};
        uNow.LowPart = ftNow.dwLowDateTime;
        uNow.HighPart = ftNow.dwHighDateTime;
        uTarget.LowPart = ftTarget.dwLowDateTime;
        uTarget.HighPart = ftTarget.dwHighDateTime;
        if (uNow.QuadPart >= uTarget.QuadPart) return 0;
        return static_cast<int64_t>((uTarget.QuadPart - uNow.QuadPart) / 10000000ULL);
    }

    void triggerCountdown() {
        double now = nowSeconds();
        if (!backdropValid || (now - countdownStart) >= COUNTDOWN_DURATION) {
            needBackdropCapture = true;
        }
        countdownStart = now;
    }

    void cancelCountdown() {
        countdownStart = -10.0;
        needBackdropCapture = false;
        backdropValid = false;
        pendingBackdropRefreshAt = -1.0;
        backdropCaptureAfterPresent = false;
        lastBackdropWs = -1;
        cachedBackdropBrush.Reset();
        cachedBackdropBmp.Reset();
        prevBackdropBrush.Reset();
        prevBackdropBmp.Reset();
        backdropXfadeStart = -10.0;
        glassTransStart = -10.0;
        glassTransDir = 0;
        glassNewPending = false;
    }

    static void boxBlurH(const std::vector<uint32_t>& src, std::vector<uint32_t>& dst, int w, int h, int r) {
        const float inv = 1.0f / static_cast<float>(r * 2 + 1);
        for (int y = 0; y < h; ++y) {
            const int row = y * w;
            float sb = 0.0f, sg = 0.0f, sr = 0.0f;
            for (int k = -r; k <= r; ++k) {
                uint32_t px = src[static_cast<size_t>(row + std::clamp(k, 0, w - 1))];
                sb += static_cast<float>(px & 0xFFu);
                sg += static_cast<float>((px >> 8) & 0xFFu);
                sr += static_cast<float>((px >> 16) & 0xFFu);
            }
            for (int x = 0; x < w; ++x) {
                uint32_t ob = static_cast<uint32_t>(std::clamp(sb * inv, 0.0f, 255.0f));
                uint32_t og = static_cast<uint32_t>(std::clamp(sg * inv, 0.0f, 255.0f));
                uint32_t or_ = static_cast<uint32_t>(std::clamp(sr * inv, 0.0f, 255.0f));
                dst[static_cast<size_t>(row + x)] = 0xFF000000u | (or_ << 16) | (og << 8) | ob;
                uint32_t pOut = src[static_cast<size_t>(row + std::clamp(x - r, 0, w - 1))];
                uint32_t pIn  = src[static_cast<size_t>(row + std::clamp(x + r + 1, 0, w - 1))];
                sb += static_cast<float>(pIn & 0xFFu) - static_cast<float>(pOut & 0xFFu);
                sg += static_cast<float>((pIn >> 8) & 0xFFu) - static_cast<float>((pOut >> 8) & 0xFFu);
                sr += static_cast<float>((pIn >> 16) & 0xFFu) - static_cast<float>((pOut >> 16) & 0xFFu);
            }
        }
    }

    static void boxBlurV(const std::vector<uint32_t>& src, std::vector<uint32_t>& dst, int w, int h, int r) {
        const float inv = 1.0f / static_cast<float>(r * 2 + 1);
        for (int x = 0; x < w; ++x) {
            float sb = 0.0f, sg = 0.0f, sr = 0.0f;
            for (int k = -r; k <= r; ++k) {
                uint32_t px = src[static_cast<size_t>(std::clamp(k, 0, h - 1) * w + x)];
                sb += static_cast<float>(px & 0xFFu);
                sg += static_cast<float>((px >> 8) & 0xFFu);
                sr += static_cast<float>((px >> 16) & 0xFFu);
            }
            for (int y = 0; y < h; ++y) {
                uint32_t ob = static_cast<uint32_t>(std::clamp(sb * inv, 0.0f, 255.0f));
                uint32_t og = static_cast<uint32_t>(std::clamp(sg * inv, 0.0f, 255.0f));
                uint32_t or_ = static_cast<uint32_t>(std::clamp(sr * inv, 0.0f, 255.0f));
                dst[static_cast<size_t>(y * w + x)] = 0xFF000000u | (or_ << 16) | (og << 8) | ob;
                uint32_t pOut = src[static_cast<size_t>(std::clamp(y - r, 0, h - 1) * w + x)];
                uint32_t pIn  = src[static_cast<size_t>(std::clamp(y + r + 1, 0, h - 1) * w + x)];
                sb += static_cast<float>(pIn & 0xFFu) - static_cast<float>(pOut & 0xFFu);
                sg += static_cast<float>((pIn >> 8) & 0xFFu) - static_cast<float>((pOut >> 8) & 0xFFu);
                sr += static_cast<float>((pIn >> 16) & 0xFFu) - static_cast<float>((pOut >> 16) & 0xFFu);
            }
        }
    }

    void captureCountdownBackdrop(int localX, int localY, int w, int h, int targetWs, bool targetScratch, bool allowXfade) {
        if (!d2dCtx || w <= 4 || h <= 4) return;
        const int pad = static_cast<int>(std::lround(18.0f * dpiScale));
        int x0 = std::clamp(localX - pad, 0, std::max(0, width - 1));
        int y0 = std::clamp(localY - pad, 0, std::max(0, height - 1));
        int x1 = std::clamp(localX + w + pad, x0 + 1, width);
        int y1 = std::clamp(localY + h + pad, y0 + 1, height);
        int cw = x1 - x0;
        int ch = y1 - y0;

        HDC scrDC = GetDC(nullptr);
        if (!scrDC) return;
        HDC memDC = CreateCompatibleDC(scrDC);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = cw;
        bmi.bmiHeader.biHeight = -ch; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* rawBits = nullptr;
        HBITMAP dib = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &rawBits, nullptr, 0);
        bool ok = false;
        std::vector<uint32_t> bufA, bufB;
        if (memDC && dib && rawBits) {
            HGDIOBJ old = SelectObject(memDC, dib);
            ok = (BitBlt(memDC, 0, 0, cw, ch, scrDC, originX + x0, originY + y0, SRCCOPY) != FALSE);
            if (ok) {
                const size_t n = static_cast<size_t>(cw) * static_cast<size_t>(ch);
                bufA.assign(static_cast<const uint32_t*>(rawBits),
                            static_cast<const uint32_t*>(rawBits) + n);
                bufB.resize(n);
            }
            SelectObject(memDC, old);
        }
        if (dib) DeleteObject(dib);
        if (memDC) DeleteDC(memDC);
        ReleaseDC(nullptr, scrDC);
        if (!ok || bufA.empty()) return;

        // 3-pass separable box blur approximates a silky Gaussian blur (~sigma 7px)
        const int r = std::clamp(static_cast<int>(std::lround(7.0f * dpiScale)), 3, 12);
        for (int pass = 0; pass < 3; ++pass) {
            boxBlurH(bufA, bufB, cw, ch, r);
            boxBlurV(bufB, bufA, cw, ch, r);
        }

        // Gentle saturation boost + subtle frosted pearl lift so liquid glass glows cleanly
        for (uint32_t& px : bufA) {
            float b = static_cast<float>(px & 0xFFu);
            float g = static_cast<float>((px >> 8) & 0xFFu);
            float rr = static_cast<float>((px >> 16) & 0xFFu);
            float luma = 0.2126f * rr + 0.7152f * g + 0.0722f * b;
            constexpr float sat = 1.42f;
            rr = std::clamp(luma + (rr - luma) * sat + 10.0f, 0.0f, 255.0f);
            g  = std::clamp(luma + (g  - luma) * sat + 10.0f, 0.0f, 255.0f);
            b  = std::clamp(luma + (b  - luma) * sat + 12.0f, 0.0f, 255.0f);
            px = 0xFF000000u |
                 (static_cast<uint32_t>(rr) << 16) |
                 (static_cast<uint32_t>(g) << 8) |
                 static_cast<uint32_t>(b);
        }

        if (allowXfade && backdropValid && cachedBackdropBrush && cachedBackdropBmp) {
            prevBackdropBmp = cachedBackdropBmp;
            prevBackdropBrush = cachedBackdropBrush;
            prevBackdropCapX = backdropCapX;
            prevBackdropCapY = backdropCapY;
            backdropXfadeStart = nowSeconds();
        } else if (allowXfade) {
            prevBackdropBrush.Reset();
            prevBackdropBmp.Reset();
            backdropXfadeStart = -10.0;
        }
        cachedBackdropBrush.Reset();
        cachedBackdropBmp.Reset();
        D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        if (SUCCEEDED(d2dCtx->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(cw), static_cast<UINT32>(ch)),
                bufA.data(), static_cast<UINT32>(cw * 4), props, &cachedBackdropBmp))) {
            D2D1_BITMAP_BRUSH_PROPERTIES bp = D2D1::BitmapBrushProperties(
                D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            d2dCtx->CreateBitmapBrush(cachedBackdropBmp.Get(), bp, &cachedBackdropBrush);
        }
        backdropCapX = x0;
        backdropCapY = y0;
        backdropValid = (cachedBackdropBrush != nullptr);
        if (backdropValid && !targetScratch && targetWs >= 1 && targetWs <= NUM_WORKSPACES) {
            wsBackdrops[targetWs].bmp = cachedBackdropBmp;
            wsBackdrops[targetWs].brush = cachedBackdropBrush;
            wsBackdrops[targetWs].capX = x0;
            wsBackdrops[targetWs].capY = y0;
        }
        if (glassNewPending && backdropValid) {
            glassNewPending = false;
            backdropXfadeStart = nowSeconds();
        }
        needBackdropCapture = false;
    }

    void ensureGlassBrushes() {
        if (!d2dCtx) return;
        if (!cachedGlassBodyBrush) {
            D2D1_GRADIENT_STOP stops[4] = {
                { 0.00f, D2D1::ColorF(1.000f, 1.000f, 1.000f, 0.17f) },
                { 0.34f, D2D1::ColorF(0.950f, 0.945f, 0.940f, 0.06f) },
                { 0.72f, D2D1::ColorF(0.100f, 0.095f, 0.090f, 0.09f) },
                { 1.00f, D2D1::ColorF(0.060f, 0.055f, 0.050f, 0.24f) }
            };
            if (SUCCEEDED(d2dCtx->CreateGradientStopCollection(stops, 4, &cachedGlassBodyStops))) {
                d2dCtx->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 48)),
                    cachedGlassBodyStops.Get(), &cachedGlassBodyBrush);
            }
        }
        if (!cachedGlassRimBrush) {
            D2D1_GRADIENT_STOP stops[3] = {
                { 0.00f, D2D1::ColorF(1.000f, 1.000f, 1.000f, 0.68f) },
                { 0.48f, D2D1::ColorF(1.000f, 1.000f, 1.000f, 0.22f) },
                { 1.00f, D2D1::ColorF(0.898f, 0.706f, 0.329f, 0.62f) }
            };
            if (SUCCEEDED(d2dCtx->CreateGradientStopCollection(stops, 3, &cachedGlassRimStops))) {
                d2dCtx->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(400, 48)),
                    cachedGlassRimStops.Get(), &cachedGlassRimBrush);
            }
        }
        if (!cachedGlassTextBrush) {
            D2D1_GRADIENT_STOP stops[4] = {
                { 0.00f, D2D1::ColorF(0.957f, 0.937f, 0.922f, 1.0f) },
                { 0.42f, D2D1::ColorF(0.835f, 0.788f, 0.730f, 1.0f) },
                { 0.74f, D2D1::ColorF(0.898f, 0.706f, 0.329f, 1.0f) },
                { 1.00f, D2D1::ColorF(1.000f, 0.949f, 0.698f, 1.0f) }
            };
            if (SUCCEEDED(d2dCtx->CreateGradientStopCollection(stops, 4, &cachedGlassTextStops))) {
                d2dCtx->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(400, 0)),
                    cachedGlassTextStops.Get(), &cachedGlassTextBrush);
            }
        }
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

    void drawShaderBorder(const Config& cfg, BorderAccentKind accentKind, double now,
                          bool isMovingHighlight, bool hasActive, float dimAlpha,
                          const std::vector<RECT>* inactiveRects, int shaderInactCount,
                          bool overwriteTarget) {
        if (!d3dCtx || !backBufRtv || !borderVS || !borderPS || !borderCB || !premulBlend || !noCullRS) {
            return;
        }
        float s = dpiScale;
        float stroke = cfg.borderSize * s;
        float glowSz = cfg.glowSize * s;
        float moveBoost = isMovingHighlight ? 1.35f : 1.0f;
        float pad = glowSz * moveBoost * 2.8f + stroke + 6.0f * s;
        float inStroke = cfg.borderInactiveSize * s;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(d3dCtx->Map(borderCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;

        ColorRGB c1{}, c2{}, c3{};
        bool use3 = true;
        resolveAccentPalette(cfg, accentKind, c1, c2, c3, use3);

        auto* cb = static_cast<BorderShaderCB*>(mapped.pData);
        if (dimAlpha > 0.001f || overwriteTarget) {
            cb->uQuad[0] = 0.0f;
            cb->uQuad[1] = 0.0f;
            cb->uQuad[2] = static_cast<float>(width);
            cb->uQuad[3] = static_cast<float>(height);
        } else {
            float ql = hasActive ? (curRect.left - pad) : static_cast<float>(width);
            float qt = hasActive ? (curRect.top - pad) : static_cast<float>(height);
            float qr = hasActive ? (curRect.right + pad) : 0.0f;
            float qb = hasActive ? (curRect.bottom + pad) : 0.0f;
            for (int k = 0; k < shaderInactCount; ++k) {
                D2D1_RECT_F ir = toLocal((*inactiveRects)[static_cast<size_t>(k)]);
                ql = std::min(ql, ir.left - inStroke - 2.0f);
                qt = std::min(qt, ir.top - inStroke - 2.0f);
                qr = std::max(qr, ir.right + inStroke + 2.0f);
                qb = std::max(qb, ir.bottom + inStroke + 2.0f);
            }
            cb->uQuad[0] = std::max(0.0f, ql);
            cb->uQuad[1] = std::max(0.0f, qt);
            cb->uQuad[2] = std::min(static_cast<float>(width), qr);
            cb->uQuad[3] = std::min(static_cast<float>(height), qb);
        }
        cb->uRect[0] = curRect.left;
        cb->uRect[1] = curRect.top;
        cb->uRect[2] = curRect.right;
        cb->uRect[3] = curRect.bottom;
        cb->uScreen[0] = static_cast<float>(width);
        cb->uScreen[1] = static_cast<float>(height);
        cb->uScreen[2] = static_cast<float>(std::fmod(now, 3600.0));
        cb->uScreen[3] = cfg.borderRadius * s;
        cb->uParams[0] = stroke;
        cb->uParams[1] = glowSz;
        cb->uParams[2] = cfg.glowIntensity;
        cb->uParams[3] = cfg.gradientSpeed;
        cb->uFlags[0] = use3 ? 1.0f : 0.0f;
        cb->uFlags[1] = (cfg.borderStyle == "linear") ? 0.0f : 1.0f;
        cb->uFlags[2] = cfg.borderShimmer ? 1.0f : 0.0f;
        cb->uFlags[3] = cfg.glowBreathe ? 1.0f : 0.0f;
        cb->uCol1[0] = c1.r; cb->uCol1[1] = c1.g; cb->uCol1[2] = c1.b;
        cb->uCol1[3] = isMovingHighlight ? 0.99f : 0.96f;
        cb->uCol2[0] = c2.r; cb->uCol2[1] = c2.g; cb->uCol2[2] = c2.b;
        cb->uCol2[3] = moveBoost;
        cb->uCol3[0] = c3.r; cb->uCol3[1] = c3.g; cb->uCol3[2] = c3.b;
        cb->uCol3[3] = cfg.innerRim;
        cb->uDim[0] = dimAlpha;
        cb->uDim[1] = inStroke;
        cb->uDim[2] = hasActive ? 1.0f : 0.0f;
        cb->uDim[3] = static_cast<float>(shaderInactCount);
        cb->uInactCol[0] = cfg.colInactive.r;
        cb->uInactCol[1] = cfg.colInactive.g;
        cb->uInactCol[2] = cfg.colInactive.b;
        cb->uInactCol[3] = 0.62f;
        cb->uExtra[0] = cfg.newyearGala ? 1.0f : 0.0f;
        cb->uExtra[1] = 0.0f;
        cb->uExtra[2] = 0.0f;
        cb->uExtra[3] = 0.0f;
        for (int k = 0; k < shaderInactCount; ++k) {
            D2D1_RECT_F ir = toLocal((*inactiveRects)[static_cast<size_t>(k)]);
            cb->uInactive[k][0] = ir.left;
            cb->uInactive[k][1] = ir.top;
            cb->uInactive[k][2] = ir.right;
            cb->uInactive[k][3] = ir.bottom;
        }
        d3dCtx->Unmap(borderCB.Get(), 0);

        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(width);
        vp.Height = static_cast<float>(height);
        vp.MaxDepth = 1.0f;

        ID3D11RenderTargetView* rtv = backBufRtv.Get();
        d3dCtx->OMSetRenderTargets(1, &rtv, nullptr);
        d3dCtx->RSSetViewports(1, &vp);
        d3dCtx->RSSetState(noCullRS.Get());
        float blendFactor[4]{};
        d3dCtx->OMSetBlendState(overwriteTarget ? nullptr : premulBlend.Get(), blendFactor, 0xFFFFFFFF);
        d3dCtx->IASetInputLayout(nullptr);
        d3dCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        d3dCtx->VSSetShader(borderVS.Get(), nullptr, 0);
        d3dCtx->VSSetConstantBuffers(0, 1, borderCB.GetAddressOf());
        d3dCtx->PSSetShader(borderPS.Get(), nullptr, 0);
        d3dCtx->PSSetConstantBuffers(0, 1, borderCB.GetAddressOf());
        d3dCtx->Draw(4, 0);
        d3dCtx->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void drawD2DFallbackBorder(const Config& cfg, double now, bool isMovingHighlight) {
        float s = dpiScale;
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
                        curRect.left - expand * 0.5f, curRect.top - expand * 0.5f,
                        curRect.right + expand * 0.5f, curRect.bottom + expand * 0.5f);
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

    static bool rectClose(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
        return std::abs(a.left - b.left) <= 0.5f && std::abs(a.top - b.top) <= 0.5f &&
               std::abs(a.right - b.right) <= 0.5f && std::abs(a.bottom - b.bottom) <= 0.5f;
    }

    bool render(const Config& cfg, uint64_t cfgVersion, const OverlayFrameInput& in) {
        double now = nowSeconds();
        if (!d2dCtx || !swapChain) {
            if (hwnd && (now - lastInitAttempt) >= 1.0) {
                createDeviceResources();
            }
            return false;
        }

        // Prune expired trails & bursts
        if (cfg.borderTrail) {
            trail.erase(std::remove_if(trail.begin(), trail.end(), [&](const TrailSample& ts) {
                return (now - ts.time) >= 0.19;
            }), trail.end());
        } else {
            trail.clear();
        }
        if (cfg.windowBurst) {
            bursts.erase(std::remove_if(bursts.begin(), bursts.end(), [&](const WindowBurstAnim& b) {
                return (now - b.startTime) >= b.duration;
            }), bursts.end());
        } else {
            bursts.clear();
        }

        bool hudActive = cfg.wsHud && ((now - hud.lastTriggerTime) < 1.55);
        bool sweepActive = cfg.wsSweep && hud.sweepDir != 0 && ((now - hud.sweepStart) < 0.34);
        bool pulseActive = cfg.focusPulse && pulse.active && ((now - pulse.startTime) < pulse.duration);
        bool splitActive = cfg.splitHud && ((now - splitHud.startTime) < splitHud.duration);
        bool countdownActive = cfg.newyearGala && in.showCountdown &&
                               ((now - countdownStart) >= 0.0) && ((now - countdownStart) < COUNTDOWN_DURATION);
        int64_t remainingSec = countdownActive ? secondsUntilNewYear2027() : -1;
        if (!countdownActive && (backdropValid || cachedBackdropBmp || pendingBackdropRefreshAt >= 0.0 || lastBackdropWs != -1)) {
            backdropValid = false;
            needBackdropCapture = false;
            pendingBackdropRefreshAt = -1.0;
            backdropCaptureAfterPresent = false;
            lastBackdropWs = -1;
            cachedBackdropBrush.Reset();
            cachedBackdropBmp.Reset();
            prevBackdropBrush.Reset();
            prevBackdropBmp.Reset();
            backdropXfadeStart = -10.0;
            glassTransStart = -10.0;
            glassTransDir = 0;
            glassNewPending = false;
        }
        if (countdownActive) {
            if (lastBackdropWs != -1 &&
                (in.activeWs != lastBackdropWs || in.scratchpadVisible != lastBackdropScratch)) {
                int newDir = (in.activeWs > lastBackdropWs) ? 1 : ((in.activeWs < lastBackdropWs) ? -1 : 0);
                // Immediately begin the exact same workspace slide/fade inside the liquid-glass capsule at t=0
                if (cachedBackdropBrush && cachedBackdropBmp) {
                    prevBackdropBmp = cachedBackdropBmp;
                    prevBackdropBrush = cachedBackdropBrush;
                    prevBackdropCapX = backdropCapX;
                    prevBackdropCapY = backdropCapY;
                }
                glassTransDir = newDir;
                glassTransStart = now;
                backdropXfadeStart = -10.0;

                bool hasCached = (!in.scratchpadVisible && in.activeWs >= 1 && in.activeWs <= NUM_WORKSPACES &&
                                  wsBackdrops[in.activeWs].brush != nullptr);
                if (hasCached) {
                    cachedBackdropBmp = wsBackdrops[in.activeWs].bmp;
                    cachedBackdropBrush = wsBackdrops[in.activeWs].brush;
                    backdropCapX = wsBackdrops[in.activeWs].capX;
                    backdropCapY = wsBackdrops[in.activeWs].capY;
                    backdropValid = true;
                    glassNewPending = false;
                } else {
                    cachedBackdropBrush.Reset();
                    cachedBackdropBmp.Reset();
                    backdropValid = false;
                    glassNewPending = true;
                }

                // Refresh captured strip once windows finish settling so content stays up to date
                double settleDelay = (cfg.wsAnim != "none" && cfg.wsAnimMs > 0)
                                         ? (cfg.wsAnimMs / 1000.0 + 0.05)
                                         : 0.05;
                pendingBackdropRefreshAt = now + settleDelay;
            }
            lastBackdropWs = in.activeWs;
            lastBackdropScratch = in.scratchpadVisible;
            if (pendingBackdropRefreshAt >= 0.0 && now >= pendingBackdropRefreshAt) {
                pendingBackdropRefreshAt = -1.0;
                backdropCaptureAfterPresent = true;
            }
        }
        bool hasTrail = cfg.borderTrail && !trail.empty();
        bool hasBursts = cfg.windowBurst && !bursts.empty();
        bool hasDrop = cfg.dropPreview && in.dropPreview.has_value();
        size_t inactTotal = in.inactiveRects ? in.inactiveRects->size() : 0;
        bool hasInactive = cfg.inactiveBorders && cfg.borderInactiveSize > 0.1f && inactTotal > 0;
        float dimAlpha = in.scratchpadVisible ? cfg.dimScratchpad
                                              : (in.targetBorder.has_value() ? cfg.dimInactive : 0.0f);
        bool hasDim = dimAlpha > 0.005f && cachedDimBrush != nullptr;
        if (!pulseActive) pulse.active = false;

        bool hasAnything = in.targetBorder.has_value() || hudActive || sweepActive || pulseActive ||
                           splitActive || countdownActive || hasTrail || hasBursts || hasDrop || hasInactive || hasDim;
        if (!hasAnything && lastWasEmpty) {
            return false;
        }

        bool ambientAnim = in.targetBorder.has_value() &&
                           (std::abs(cfg.gradientSpeed) > 0.0001f || cfg.borderShimmer ||
                            cfg.glowBreathe || cfg.newyearGala);

        if (in.targetBorder.has_value()) {
            D2D1_RECT_F dst = toLocal(*in.targetBorder);

            if (!hasBorderRect || in.snapBorder || cfg.borderGlideMs <= 0) {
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
                    if (cfg.borderTrail && (now - lastTrailPush) >= 0.014) {
                        trail.push_back(TrailSample{ curRect, now });
                        if (trail.size() > 8) trail.erase(trail.begin());
                        lastTrailPush = now;
                        hasTrail = true;
                    }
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

            if (!hudActive && !sweepActive && !pulseActive && !splitActive && !countdownActive && !hasTrail &&
                !hasBursts && !hasDrop && !gliding && !ambientAnim && !lastWasEmpty &&
                lastDrawnHadBorder && lastCfgVersion == cfgVersion &&
                lastDrawnAccent == in.accentKind &&
                lastDrawnMoveHighlight == in.isMovingHighlight &&
                lastDrawnScratchpad == in.scratchpadVisible &&
                lastDrawnCountdownActive == countdownActive &&
                lastDrawnInactiveCount == inactTotal &&
                rectClose(lastDrawnRect, curRect)) {
                return false;
            }
        } else {
            hasBorderRect = false;
            gliding = false;
        }

        ensureGradientBrushes(cfg);
        float s = dpiScale;
        float rad = cfg.borderRadius * s;
        bool shaderReady = borderVS && borderPS && borderCB && premulBlend && noCullRS && backBufRtv;
        bool useShaderPass = shaderReady && (in.targetBorder.has_value() || hasDim || hasInactive);
        int shaderInactCount = (useShaderPass && hasInactive)
                                   ? static_cast<int>(std::min(inactTotal, static_cast<size_t>(MAX_SHADER_INACTIVE)))
                                   : 0;
        bool hasD2DInactiveOverflow = hasInactive && (static_cast<int>(inactTotal) > shaderInactCount);
        bool hasD2DDimFallback = !useShaderPass && hasDim;
        bool hasD2DBorderFallback = !useShaderPass && in.targetBorder.has_value();

        // ---- Pass 1 (background): ONLY when D2D fallback / drop preview / trails / bursts are active ----
        // In steady state, dim veil + up to 8 inactive borders + active glowing border ALL run in 1 shader draw!
        bool needPass1 = hasD2DDimFallback || hasD2DInactiveOverflow || hasDrop || hasTrail || hasBursts || hasD2DBorderFallback;
        if (needPass1) {
            d2dCtx->BeginDraw();
            d2dCtx->Clear(D2D1::ColorF(0, 0, 0, 0));

            if (hasD2DDimFallback && cachedDimBrush) {
                cachedDimBrush->SetOpacity(dimAlpha);
                D2D1_RECT_F fullScreen = D2D1::RectF(0, 0, static_cast<float>(width), static_cast<float>(height));
                if (in.targetBorder.has_value() && d2dFactory) {
                    ComPtr<ID2D1RectangleGeometry> outerGeo;
                    ComPtr<ID2D1RoundedRectangleGeometry> holeGeo;
                    ComPtr<ID2D1GeometryGroup> cutoutGeo;
                    if (SUCCEEDED(d2dFactory->CreateRectangleGeometry(fullScreen, &outerGeo)) &&
                        SUCCEEDED(d2dFactory->CreateRoundedRectangleGeometry(
                            D2D1::RoundedRect(curRect, rad, rad), &holeGeo))) {
                        ID2D1Geometry* geos[2] = { outerGeo.Get(), holeGeo.Get() };
                        if (SUCCEEDED(d2dFactory->CreateGeometryGroup(
                                D2D1_FILL_MODE_ALTERNATE, geos, 2, &cutoutGeo))) {
                            d2dCtx->FillGeometry(cutoutGeo.Get(), cachedDimBrush.Get());
                        }
                    }
                } else {
                    d2dCtx->FillRectangle(fullScreen, cachedDimBrush.Get());
                }
            }

            if (hasD2DInactiveOverflow && cachedInactiveBrush) {
                float inStroke = cfg.borderInactiveSize * s;
                for (size_t k = static_cast<size_t>(shaderInactCount); k < inactTotal; ++k) {
                    D2D1_RECT_F lr = toLocal((*in.inactiveRects)[k]);
                    d2dCtx->DrawRoundedRectangle(
                        D2D1::RoundedRect(lr, rad, rad), cachedInactiveBrush.Get(), inStroke);
                }
            }

            // 1c. Drag-to-swap drop-zone preview card
            if (hasDrop) {
                D2D1_RECT_F dr = toLocal(*in.dropPreview);
                if (cachedDropFillBrush) {
                    cachedDropFillBrush->SetOpacity(0.14f);
                    d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(dr, rad, rad), cachedDropFillBrush.Get());
                }
                auto* db = getRotatingGradient(dr, cfg, now, 0.28f);
                if (db) {
                    d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(dr, rad, rad), db);
                }
                auto* dRim = getRotatingGradient(dr, cfg, now, 0.90f);
                if (dRim) {
                    d2dCtx->DrawRoundedRectangle(
                        D2D1::RoundedRect(dr, rad, rad), dRim, std::max(2.0f * s, cfg.borderSize * s));
                }
            }

            // 1d. Motion comet trail ghosts during glide/swap
            if (hasTrail) {
                for (const auto& ts : trail) {
                    double age = (now - ts.time) / 0.19;
                    if (age < 0.0 || age >= 1.0) continue;
                    float a = static_cast<float>((1.0 - age) * (1.0 - age)) * 0.38f;
                    auto* tb = getRotatingGradient(ts.rect, cfg, now, a);
                    if (tb) {
                        d2dCtx->DrawRoundedRectangle(
                            D2D1::RoundedRect(ts.rect, rad, rad), tb,
                            std::max(1.0f * s, cfg.borderSize * s * (1.0f - static_cast<float>(age) * 0.5f)));
                    }
                }
            }

            // 1e. Window open/close wireframe burst outlines
            if (hasBursts) {
                for (const auto& b : bursts) {
                    double t = std::clamp((now - b.startTime) / b.duration, 0.0, 1.0);
                    float ease = static_cast<float>(1.0 - std::pow(1.0 - t, 3.0));
                    float alpha = static_cast<float>((1.0 - t) * (1.0 - t)) * 0.72f;
                    float w = b.rect.right - b.rect.left;
                    float h = b.rect.bottom - b.rect.top;
                    float cx = (b.rect.left + b.rect.right) * 0.5f;
                    float cy = (b.rect.top + b.rect.bottom) * 0.5f;
                    float scale = b.opening ? (0.90f + 0.12f * ease) : (1.0f - 0.14f * ease);
                    D2D1_RECT_F br = D2D1::RectF(
                        cx - w * 0.5f * scale, cy - h * 0.5f * scale,
                        cx + w * 0.5f * scale, cy + h * 0.5f * scale);
                    auto* bb = getRotatingGradient(br, cfg, now, alpha);
                    if (bb) {
                        d2dCtx->DrawRoundedRectangle(
                            D2D1::RoundedRect(br, rad * scale, rad * scale), bb,
                            std::max(1.2f * s, cfg.borderSize * s * (1.3f - 0.6f * ease)));
                    }
                }
            }

            // Fallback D2D border if HLSL shader is unavailable
            if (hasD2DBorderFallback) {
                drawD2DFallbackBorder(cfg, now, in.isMovingHighlight);
            }

            HRESULT hr1 = d2dCtx->EndDraw();
            if (hr1 == D2DERR_RECREATE_TARGET) {
                releaseDeviceResources();
                return false;
            }
        } else if (d3dCtx && backBufRtv && !(useShaderPass && dimAlpha > 0.001f)) {
            const float clearZero[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
            d3dCtx->ClearRenderTargetView(backBufRtv.Get(), clearZero);
        }

        // ---- Pass 2 (hero): Single D3D11 HLSL pass for dim veil + inactive borders + active SDF border ----
        if (useShaderPass) {
            bool overwriteTarget = (!needPass1 && dimAlpha > 0.001f);
            drawShaderBorder(cfg, in.accentKind, now, in.isMovingHighlight,
                             in.targetBorder.has_value(), hasDim ? dimAlpha : 0.0f,
                             in.inactiveRects, shaderInactCount, overwriteTarget);
        }

        // ---- Pass 3 (foreground): pulse ripple + split HUD + workspace sweep + frosted pill HUD + 5s liquid-glass countdown ----
        bool needPass3 = pulseActive || splitActive || sweepActive || hudActive || countdownActive;
        if (needPass3) {
            float galaPillY = static_cast<float>(cfg.barTop > 0 ? cfg.barTop + static_cast<int>(10.0f * s)
                                                                : static_cast<int>(20.0f * s));
            d2dCtx->BeginDraw();

            // 3a. Focus Pulse Ripple
            if (pulseActive) {
                double t = std::clamp((now - pulse.startTime) / pulse.duration, 0.0, 1.0);
                float ease = static_cast<float>(1.0 - std::pow(1.0 - t, 3.0));
                float expand = (2.0f + ease * 24.0f) * s;
                float alpha = static_cast<float>((1.0 - t) * (1.0 - t)) * 0.65f;
                auto* pBrush = getRotatingGradient(pulse.rect, cfg, now, alpha);
                if (pBrush) {
                    D2D1_RECT_F pr = D2D1::RectF(
                        pulse.rect.left - expand, pulse.rect.top - expand,
                        pulse.rect.right + expand, pulse.rect.bottom + expand);
                    d2dCtx->DrawRoundedRectangle(
                        D2D1::RoundedRect(pr, rad + expand * 0.4f, rad + expand * 0.4f),
                        pBrush, std::max(1.2f * s, cfg.borderSize * s * (1.1f - ease * 0.6f)));
                }
            }

            // 3b. Split-Ratio Glowing Divider & Glass Pill
            if (splitActive) {
                double age = now - splitHud.startTime;
                float alpha = 1.0f;
                if (age < 0.08) alpha = static_cast<float>(age / 0.08);
                else if (age > 0.65) alpha = static_cast<float>(std::max(0.0, 1.0 - (age - 0.65) / 0.30));

                D2D1_RECT_F glowBar{}, coreBar{};
                float midX = (splitHud.area.left + splitHud.area.right) * 0.5f;
                float midY = (splitHud.area.top + splitHud.area.bottom) * 0.5f;
                if (splitHud.vertical) {
                    glowBar = D2D1::RectF(splitHud.splitPos - 6.0f * s, splitHud.area.top,
                                          splitHud.splitPos + 6.0f * s, splitHud.area.bottom);
                    coreBar = D2D1::RectF(splitHud.splitPos - 1.75f * s, splitHud.area.top,
                                          splitHud.splitPos + 1.75f * s, splitHud.area.bottom);
                    midX = splitHud.splitPos;
                } else {
                    glowBar = D2D1::RectF(splitHud.area.left, splitHud.splitPos - 6.0f * s,
                                          splitHud.area.right, splitHud.splitPos + 6.0f * s);
                    coreBar = D2D1::RectF(splitHud.area.left, splitHud.splitPos - 1.75f * s,
                                          splitHud.area.right, splitHud.splitPos + 1.75f * s);
                    midY = splitHud.splitPos;
                }
                auto* gb = getRotatingGradient(glowBar, cfg, now, 0.28f * alpha);
                if (gb) d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(glowBar, 6.0f * s, 6.0f * s), gb);
                auto* cb = getRotatingGradient(coreBar, cfg, now, 0.92f * alpha);
                if (cb) d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(coreBar, 2.0f * s, 2.0f * s), cb);

                float pillW = 86.0f * s;
                float pillH = 26.0f * s;
                D2D1_RECT_F spRect = D2D1::RectF(midX - pillW * 0.5f, midY - pillH * 0.5f,
                                                 midX + pillW * 0.5f, midY + pillH * 0.5f);
                if (cachedHudBgBrush) {
                    cachedHudBgBrush->SetOpacity(0.86f * alpha);
                    d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(spRect, 13.0f * s, 13.0f * s), cachedHudBgBrush.Get());
                }
                auto* rimB = getRotatingGradient(spRect, cfg, now, 0.80f * alpha);
                if (rimB) d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(spRect, 13.0f * s, 13.0f * s), rimB, 1.4f * s);

                if (dwSmallFont && cachedWhiteBrush) {
                    int pA = static_cast<int>(std::lround(splitHud.ratio * 100.0f));
                    wchar_t txt[32]{};
                    swprintf_s(txt, L"%d%% | %d%%", pA, 100 - pA);
                    cachedWhiteBrush->SetOpacity(0.95f * alpha);
                    d2dCtx->DrawTextW(txt, static_cast<UINT32>(wcslen(txt)),
                                      dwSmallFont.Get(), spRect, cachedWhiteBrush.Get());
                }
            }

            // 3c. Directional Workspace Edge Light-Sweep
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

            // 3d. Frosted Glass Workspace Switcher Pill OSD (with DirectWrite numbers & window title)
            if (hudActive) {
                ensureDWriteFonts();
                double age = now - hud.lastTriggerTime;
                float alpha = 1.0f;
                if (age < 0.14) alpha = static_cast<float>(age / 0.14);
                else if (age > 1.15) alpha = static_cast<float>(std::max(0.0, 1.0 - (age - 1.15) / 0.40));

                double pT = std::clamp((now - hud.pillAnimStart) / 0.24, 0.0, 1.0);
                float pEase = static_cast<float>(cfg.wsBezier.eval(pT));
                hud.currentPillPos = hud.fromPillPos + (hud.targetPillPos - hud.fromPillPos) * pEase;

                float hudW = 368.0f * s;
                float hudH = 46.0f * s;
                float slideUp = (1.0f - alpha) * 12.0f * s;
                float hx = (static_cast<float>(width) - hudW) * 0.5f;
                float hy = static_cast<float>(height) - 88.0f * s - static_cast<float>(cfg.barBottom) + slideUp;
                D2D1_RECT_F hr = D2D1::RectF(hx, hy, hx + hudW, hy + hudH);

                // Subtle focused window title capsule above the workspace pill
                if (!in.activeTitle.empty() && dwTitleFont && cachedHudBgBrush && cachedWhiteBrush) {
                    std::wstring disp = in.activeTitle;
                    if (disp.size() > 42) disp = disp.substr(0, 41) + L"\u2026";
                    float tw = std::clamp(static_cast<float>(disp.size()) * 7.4f + 28.0f, 96.0f, 340.0f) * s;
                    float th = 24.0f * s;
                    D2D1_RECT_F tr = D2D1::RectF(
                        (static_cast<float>(width) - tw) * 0.5f, hy - th - 8.0f * s,
                        (static_cast<float>(width) + tw) * 0.5f, hy - 8.0f * s);
                    cachedHudBgBrush->SetOpacity(0.72f * alpha);
                    d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(tr, 12.0f * s, 12.0f * s), cachedHudBgBrush.Get());
                    if (cachedSheenBrush) {
                        cachedSheenBrush->SetOpacity(0.16f * alpha);
                        d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(tr, 12.0f * s, 12.0f * s), cachedSheenBrush.Get(), 1.0f * s);
                    }
                    cachedWhiteBrush->SetOpacity(0.88f * alpha);
                    d2dCtx->DrawTextW(disp.c_str(), static_cast<UINT32>(disp.size()),
                                      dwTitleFont.Get(), tr, cachedWhiteBrush.Get());
                }

                // Soft outer pill glow
                auto* hudGlow = getRotatingGradient(hr, cfg, now, 0.24f * alpha);
                if (hudGlow) {
                    D2D1_RECT_F ghr = D2D1::RectF(hr.left - 4 * s, hr.top - 4 * s, hr.right + 4 * s, hr.bottom + 4 * s);
                    d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(ghr, 26.0f * s, 26.0f * s), hudGlow, 9.0f * s);
                }

                // Frosted pill body
                if (cachedHudBgBrush) {
                    cachedHudBgBrush->SetOpacity(0.82f * alpha);
                    d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(hr, 23.0f * s, 23.0f * s), cachedHudBgBrush.Get());
                }

                // Glass inner top sheen
                if (cachedSheenBrush) {
                    cachedSheenBrush->SetOpacity(0.20f * alpha);
                    d2dCtx->DrawLine(
                        D2D1::Point2F(hr.left + 22.0f * s, hr.top + 1.2f * s),
                        D2D1::Point2F(hr.right - 22.0f * s, hr.top + 1.2f * s),
                        cachedSheenBrush.Get(), 1.0f * s);
                }

                // Gradient pill rim
                auto* rimBrush = getRotatingGradient(hr, cfg, now, 0.72f * alpha);
                if (rimBrush) {
                    d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(hr, 23.0f * s, 23.0f * s), rimBrush, 1.5f * s);
                }

                float padX = 28.0f * s;
                float span = hudW - padX * 2.0f;
                float step = span / static_cast<float>(NUM_WORKSPACES - 1);
                float cy = hy + hudH * 0.5f;

                // Sliding active neon capsule
                float pillCx = hx + padX + step * hud.currentPillPos;
                D2D1_RECT_F pr = D2D1::RectF(pillCx - 16.0f * s, cy - 13.0f * s, pillCx + 16.0f * s, cy + 13.0f * s);
                auto* pillBrush = getRotatingGradient(pr, cfg, now, 0.96f * alpha);
                if (pillBrush) {
                    d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(pr, 13.0f * s, 13.0f * s), pillBrush);
                }

                if (cachedEmptyDotBrush) cachedEmptyDotBrush->SetOpacity(0.28f * alpha);
                if (cachedOccDotBrush) cachedOccDotBrush->SetOpacity(0.82f * alpha);

                for (int ws = 1; ws <= NUM_WORKSPACES; ++ws) {
                    float cx = hx + padX + step * static_cast<float>(ws - 1);
                    float dist = std::abs(static_cast<float>(ws - 1) - hud.currentPillPos);
                    bool isUnderPill = (dist < 0.42f);
                    bool isOcc = (in.occupied && in.occupied[ws]);

                    if (dwPillFont && cachedWhiteBrush && cachedDarkTextBrush) {
                        D2D1_RECT_F cell = D2D1::RectF(cx - 14.0f * s, cy - 14.0f * s, cx + 14.0f * s, cy + 12.0f * s);
                        wchar_t digit[2] = { static_cast<wchar_t>(L'0' + ws), L'\0' };
                        if (isUnderPill) {
                            cachedDarkTextBrush->SetOpacity(0.95f * alpha);
                            d2dCtx->DrawTextW(digit, 1, dwPillFont.Get(), cell, cachedDarkTextBrush.Get());
                        } else {
                            cachedWhiteBrush->SetOpacity((isOcc ? 0.88f : 0.30f) * alpha);
                            d2dCtx->DrawTextW(digit, 1, dwPillFont.Get(), cell, cachedWhiteBrush.Get());
                        }
                    }

                    if (!isUnderPill && isOcc && cachedOccDotBrush) {
                        d2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 12.0f * s), 2.3f * s, 2.3f * s),
                                            cachedOccDotBrush.Get());
                    }
                }

                // Compact gold "2027" badge beside the workspace pill in New Year theme
                if (cfg.newyearGala && dwSmallFont && cachedHudBgBrush) {
                    ComPtr<ID2D1SolidColorBrush> brBadgeGold;
                    d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0.898f, 0.706f, 0.329f, 0.95f * alpha), &brBadgeGold);
                    if (brBadgeGold) {
                        D2D1_RECT_F br = D2D1::RectF(hr.right + 10.0f * s, cy - 13.0f * s,
                                                     hr.right + 60.0f * s, cy + 13.0f * s);
                        cachedHudBgBrush->SetOpacity(0.86f * alpha);
                        d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(br, 13.0f * s, 13.0f * s), cachedHudBgBrush.Get());
                        d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(br, 13.0f * s, 13.0f * s), brBadgeGold.Get(), 1.2f * s);
                        d2dCtx->DrawTextW(L"2027", 4, dwSmallFont.Get(), br, brBadgeGold.Get());
                    }
                }
            }

            // 3e. 5-Second New Year 2027 Liquid-Glass Countdown Pill (Alt+X, `suprctl countdown`, theme switch, startup)
            if (countdownActive) {
                ensureDWriteFonts();
                ensureGlassBrushes();
                IDWriteTextFormat* fmt = dwCountdownFont ? dwCountdownFont.Get() : dwSmallFont.Get();
                if (fmt && dwriteFactory && cachedGlassBodyBrush && cachedGlassRimBrush && cachedGlassTextBrush) {
                    double elapsed = now - countdownStart;
                    float alpha = 1.0f;
                    float slideY = 0.0f;
                    if (elapsed < 0.24) {
                        double u = std::clamp(elapsed / 0.24, 0.0, 1.0);
                        float ease = static_cast<float>(1.0 - std::pow(1.0 - u, 3.0));
                        alpha = ease;
                        slideY = (1.0f - ease) * -10.0f * s;
                    } else if (elapsed > (COUNTDOWN_DURATION - 0.45)) {
                        double u = std::clamp((COUNTDOWN_DURATION - elapsed) / 0.45, 0.0, 1.0);
                        alpha = static_cast<float>(u * u);
                        slideY = (1.0f - alpha) * -6.0f * s;
                    }

                    wchar_t cbuf[128]{};
                    if (remainingSec > 0) {
                        int64_t days = remainingSec / 86400;
                        int64_t hrs = (remainingSec % 86400) / 3600;
                        int64_t mins = (remainingSec % 3600) / 60;
                        int64_t secs = remainingSec % 60;
                        swprintf_s(cbuf,
                                   L"%02lld %ls, %02lld %ls, %02lld %ls and %02lld %ls left till new year.",
                                   static_cast<long long>(days), days == 1 ? L"Day" : L"Days",
                                   static_cast<long long>(hrs), hrs == 1 ? L"Hour" : L"Hours",
                                   static_cast<long long>(mins), mins == 1 ? L"Minute" : L"Minutes",
                                   static_cast<long long>(secs), secs == 1 ? L"Second" : L"Seconds");
                    } else {
                        swprintf_s(cbuf, L"2027");
                    }
                    UINT32 clen = static_cast<UINT32>(std::wcslen(cbuf));

                    ComPtr<IDWriteTextLayout> layout;
                    float pillW = 540.0f * s;
                    if (SUCCEEDED(dwriteFactory->CreateTextLayout(
                            cbuf, clen, fmt, static_cast<float>(width) - 48.0f * s, 48.0f * s, &layout))) {
                        DWRITE_TEXT_METRICS tm{};
                        if (SUCCEEDED(layout->GetMetrics(&tm))) {
                            pillW = std::clamp(tm.widthIncludingTrailingWhitespace + 64.0f * s,
                                               116.0f * s, static_cast<float>(width) - 32.0f * s);
                        }
                    }
                    float pillH = 48.0f * s;
                    float pillRad = pillH * 0.5f;
                    float px = (static_cast<float>(width) - pillW) * 0.5f;
                    float py = galaPillY + slideY;
                    D2D1_RECT_F pill = D2D1::RectF(px, py, px + pillW, py + pillH);

                    lastBackdropX = static_cast<int>(std::lround(px));
                    lastBackdropY = static_cast<int>(std::lround(galaPillY));
                    lastBackdropW = static_cast<int>(std::lround(pillW));
                    lastBackdropH = static_cast<int>(std::lround(pillH));

                    if (!backdropCaptureAfterPresent) {
                        if (needBackdropCapture) {
                            captureCountdownBackdrop(lastBackdropX, lastBackdropY, lastBackdropW, lastBackdropH,
                                                     in.activeWs, in.scratchpadVisible, false);
                        }

                        // Soft floating shadow beneath the capsule
                        if (cachedDarkTextBrush) {
                            D2D1_RECT_F shRect = D2D1::RectF(pill.left + 2.0f * s, pill.top + 4.0f * s,
                                                             pill.right - 2.0f * s, pill.bottom + 6.0f * s);
                            cachedDarkTextBrush->SetOpacity(0.32f * alpha);
                            d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(shRect, pillRad, pillRad), cachedDarkTextBrush.Get());
                        }

                        // Real Gaussian-blurred desktop backdrop synced 1:1 with workspace slide/fade curve
                        double wsDur = (cfg.wsAnim != "none" && cfg.wsAnimMs > 0)
                                           ? (cfg.wsAnimMs / 1000.0)
                                           : 0.001;
                        double transAge = now - glassTransStart;
                        bool sliding = (prevBackdropBrush != nullptr) && (transAge >= 0.0) && (transAge < wsDur);
                        double xfadeAge = now - backdropXfadeStart;
                        bool xfading = !sliding && (cachedBackdropBrush != nullptr) &&
                                       (xfadeAge >= 0.0) && (xfadeAge < BACKDROP_XFADE_DUR);

                        if (sliding && d2dFactory) {
                            double t = std::clamp(transAge / wsDur, 0.0, 1.0);
                            float e = (cfg.wsAnim == "none") ? 1.0f : static_cast<float>(cfg.wsBezier.eval(t));
                            bool doSlideX = (cfg.wsAnim == "slide" || cfg.wsAnim == "slidefade");
                            bool doSlideY = (cfg.wsAnim == "slidevert");
                            bool doFade   = (cfg.wsAnim == "fade" || cfg.wsAnim == "slidefade");
                            float dir = static_cast<float>(glassTransDir != 0 ? glassTransDir : 1);

                            ComPtr<ID2D1RoundedRectangleGeometry> clipGeo;
                            if (SUCCEEDED(d2dFactory->CreateRoundedRectangleGeometry(
                                    D2D1::RoundedRect(pill, pillRad, pillRad), &clipGeo))) {
                                d2dCtx->PushLayer(D2D1::LayerParameters(pill, clipGeo.Get()), nullptr);

                                float ox = doSlideX ? (-dir * e * pillW) : 0.0f;
                                float oy = doSlideY ? (-dir * e * pillH) : 0.0f;
                                float oa = doFade ? std::clamp(1.0f - e, 0.0f, 1.0f) : 1.0f;
                                prevBackdropBrush->SetTransform(D2D1::Matrix3x2F::Translation(
                                    static_cast<float>(prevBackdropCapX) + ox,
                                    static_cast<float>(prevBackdropCapY) + oy));
                                prevBackdropBrush->SetOpacity(alpha * oa);
                                d2dCtx->FillRectangle(
                                    D2D1::RectF(pill.left + ox, pill.top + oy, pill.right + ox, pill.bottom + oy),
                                    prevBackdropBrush.Get());
                                prevBackdropBrush->SetOpacity(1.0f);

                                if (!glassNewPending && cachedBackdropBrush) {
                                    float nx = doSlideX ? (dir * (1.0f - e) * pillW) : 0.0f;
                                    float ny = doSlideY ? (dir * (1.0f - e) * pillH) : 0.0f;
                                    float na = doFade ? std::clamp(e, 0.0f, 1.0f) : 1.0f;
                                    cachedBackdropBrush->SetTransform(D2D1::Matrix3x2F::Translation(
                                        static_cast<float>(backdropCapX) + nx,
                                        static_cast<float>(backdropCapY) + ny));
                                    cachedBackdropBrush->SetOpacity(alpha * na);
                                    d2dCtx->FillRectangle(
                                        D2D1::RectF(pill.left + nx, pill.top + ny, pill.right + nx, pill.bottom + ny),
                                        cachedBackdropBrush.Get());
                                    cachedBackdropBrush->SetOpacity(1.0f);
                                }
                                d2dCtx->PopLayer();
                            }
                        } else if (xfading) {
                            float u = static_cast<float>(std::clamp(xfadeAge / BACKDROP_XFADE_DUR, 0.0, 1.0));
                            float ease = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
                            if (prevBackdropBrush) {
                                prevBackdropBrush->SetTransform(D2D1::Matrix3x2F::Translation(
                                    static_cast<float>(prevBackdropCapX), static_cast<float>(prevBackdropCapY)));
                                prevBackdropBrush->SetOpacity(alpha * (1.0f - ease));
                                d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(pill, pillRad, pillRad), prevBackdropBrush.Get());
                                prevBackdropBrush->SetOpacity(1.0f);
                            }
                            cachedBackdropBrush->SetTransform(D2D1::Matrix3x2F::Translation(
                                static_cast<float>(backdropCapX), static_cast<float>(backdropCapY)));
                            cachedBackdropBrush->SetOpacity(alpha * ease);
                            d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(pill, pillRad, pillRad), cachedBackdropBrush.Get());
                            cachedBackdropBrush->SetOpacity(1.0f);
                        } else if (!glassNewPending && cachedBackdropBrush) {
                            if (prevBackdropBrush) {
                                prevBackdropBrush.Reset();
                                prevBackdropBmp.Reset();
                            }
                            cachedBackdropBrush->SetTransform(D2D1::Matrix3x2F::Translation(
                                static_cast<float>(backdropCapX), static_cast<float>(backdropCapY)));
                            cachedBackdropBrush->SetOpacity(alpha);
                            d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(pill, pillRad, pillRad), cachedBackdropBrush.Get());
                            cachedBackdropBrush->SetOpacity(1.0f);
                        }

                        // Translucent liquid-glass tint & vertical light gradient
                        cachedGlassBodyBrush->SetStartPoint(D2D1::Point2F(pill.left, pill.top));
                        cachedGlassBodyBrush->SetEndPoint(D2D1::Point2F(pill.left, pill.bottom));
                        cachedGlassBodyBrush->SetOpacity(alpha);
                        d2dCtx->FillRoundedRectangle(D2D1::RoundedRect(pill, pillRad, pillRad), cachedGlassBodyBrush.Get());

                        // Upper specular glass sheen line
                        if (cachedSheenBrush) {
                            cachedSheenBrush->SetOpacity(0.50f * alpha);
                            d2dCtx->DrawLine(
                                D2D1::Point2F(pill.left + pillRad, pill.top + 1.3f * s),
                                D2D1::Point2F(pill.right - pillRad, pill.top + 1.3f * s),
                                cachedSheenBrush.Get(), 1.25f * s);
                        }

                        // Diagonal pearl-white to champagne-gold liquid-glass border
                        cachedGlassRimBrush->SetStartPoint(D2D1::Point2F(pill.left, pill.top));
                        cachedGlassRimBrush->SetEndPoint(D2D1::Point2F(pill.right, pill.bottom));
                        cachedGlassRimBrush->SetOpacity(alpha);
                        d2dCtx->DrawRoundedRectangle(D2D1::RoundedRect(pill, pillRad, pillRad), cachedGlassRimBrush.Get(), 1.3f * s);

                        // Subtle text shadow for contrast on bright wallpapers
                        if (cachedDarkTextBrush) {
                            D2D1_RECT_F trSh = D2D1::RectF(pill.left + 1.0f, pill.top + 1.0f, pill.right + 1.0f, pill.bottom + 1.0f);
                            cachedDarkTextBrush->SetOpacity(0.34f * alpha);
                            d2dCtx->DrawTextW(cbuf, clen, fmt, trSh, cachedDarkTextBrush.Get());
                        }

                        // Left-to-right pearl-ivory -> champagne-gold text gradient
                        cachedGlassTextBrush->SetStartPoint(D2D1::Point2F(pill.left + 28.0f * s, pill.top));
                        cachedGlassTextBrush->SetEndPoint(D2D1::Point2F(pill.right - 28.0f * s, pill.top));
                        cachedGlassTextBrush->SetOpacity(alpha);
                        d2dCtx->DrawTextW(cbuf, clen, fmt, pill, cachedGlassTextBrush.Get());
                        cachedGlassTextBrush->SetOpacity(1.0f);
                        cachedGlassRimBrush->SetOpacity(1.0f);
                        cachedGlassBodyBrush->SetOpacity(1.0f);
                    }
                }
            }

            HRESULT hr3 = d2dCtx->EndDraw();
            if (hr3 == D2DERR_RECREATE_TARGET) {
                releaseDeviceResources();
                return false;
            }
        }

        HRESULT hrPres = swapChain->Present(1, 0);
        if (hrPres == DXGI_ERROR_DEVICE_REMOVED || hrPres == DXGI_ERROR_DEVICE_RESET) {
            releaseDeviceResources();
            return false;
        }
        if (backdropCaptureAfterPresent) {
            backdropCaptureAfterPresent = false;
            DwmFlush();
            captureCountdownBackdrop(lastBackdropX, lastBackdropY, lastBackdropW, lastBackdropH,
                                     in.activeWs, in.scratchpadVisible, false);
        }

        lastWasEmpty = !hasAnything;
        lastDrawnHadBorder = in.targetBorder.has_value();
        lastDrawnRect = curRect;
        lastDrawnAccent = in.accentKind;
        lastDrawnMoveHighlight = in.isMovingHighlight;
        lastDrawnScratchpad = in.scratchpadVisible;
        lastDrawnCountdownActive = countdownActive;
        lastCountdownSec = remainingSec;
        lastDrawnInactiveCount = inactTotal;
        lastCfgVersion = cfgVersion;

        return hudActive || sweepActive || pulseActive || splitActive || countdownActive ||
               hasTrail || hasBursts || gliding || ambientAnim;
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
    int padL = 0;
    int padT = 0;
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
    RECT lastRect{};
    bool hasAppliedRule = false;
    bool hasSizeRule = false;
    bool hasAppliedDwm = false;
    bool everPlaced = false;
};

struct MonitorState {
    HMONITOR hmon = nullptr;
    int id = 0;
    bool isPrimary = false;
    RECT rcMonitor{};
    RECT rcWork{};
    UINT dpi = 96;
    float dpiScale = 1.0f;
    int activeWs = 1;
    std::unique_ptr<GpuOverlay> overlay;
};

// Global WM State
static Config g_cfg;
static uint64_t g_cfgVersion = 1;
static std::vector<std::unique_ptr<MonitorState>> g_monitors;
static int g_focusedMonIdx = 0;
static int g_wsMonitor[NUM_WORKSPACES + 1]{};
static HWND g_wsMonocle[NUM_WORKSPACES + 1]{};
static bool g_paused = false;
static bool g_overlayNeedsFrames = false;
static HWND g_msgHwnd = nullptr;
static HHOOK g_kbHook = nullptr;
static HWINEVENTHOOK g_evHookSys = nullptr;
static HWINEVENTHOOK g_evHookShowHide = nullptr;
static HWINEVENTHOOK g_evHookDestroy = nullptr;
static HWINEVENTHOOK g_evHookLoc = nullptr;
static bool g_swallowedVk[256]{};

static bool g_scratchpadVisible = false;
static HWND g_focusedHwnd = nullptr;
static HWND g_prevDwmFocused = nullptr;
static HWND g_lastTiledFocus[NUM_WORKSPACES + 1]{};
static bool g_geomDirty = true;
static double g_lastGeomRefresh = -10.0;
static bool g_activeIsFullscreen = false;

static const GUID kTrayIconGuid = {
    0x8f4c2a91, 0x6b3e, 0x4d17, { 0x9e, 0x24, 0x5a, 0x71, 0xc8, 0x3b, 0x0f, 0x62 }
};
static NOTIFYICONDATAW g_trayNid{};
static HICON g_trayIcon = nullptr;
static bool g_trayAdded = false;
static bool g_trayUsesGuid = false;

static std::unordered_map<HWND, ManagedWin> g_wins;
static std::vector<HWND> g_wsOrder[NUM_WORKSPACES + 1];
static std::unordered_map<HWND, WinAnim> g_anims;
static float g_wsSplitBias[NUM_WORKSPACES + 1]{};

// Drag / Move Translucency State
static HWND g_dragHwnd = nullptr;
static RECT g_dragStartRect{};
static bool g_dragIsResize = false;

// Multi-Monitor Helpers
static int primaryMonitorIdx() {
    for (size_t i = 0; i < g_monitors.size(); ++i) {
        if (g_monitors[i]->isPrimary) return static_cast<int>(i);
    }
    return 0;
}

static int activeWs() {
    if (g_monitors.empty()) return 1;
    int idx = std::clamp(g_focusedMonIdx, 0, static_cast<int>(g_monitors.size()) - 1);
    return g_monitors[static_cast<size_t>(idx)]->activeWs;
}

static bool isWsVisible(int ws) {
    for (const auto& m : g_monitors) {
        if (m->activeWs == ws) return true;
    }
    return false;
}

static int visibleMonitorIdxForWs(int ws) {
    for (size_t i = 0; i < g_monitors.size(); ++i) {
        if (g_monitors[i]->activeWs == ws) return static_cast<int>(i);
    }
    return -1;
}

static int monitorIdxForHmon(HMONITOR hm) {
    for (size_t i = 0; i < g_monitors.size(); ++i) {
        if (g_monitors[i]->hmon == hm) return static_cast<int>(i);
    }
    return primaryMonitorIdx();
}

static int monitorIdxForWs(int ws) {
    int vis = visibleMonitorIdxForWs(ws);
    if (vis >= 0) return vis;
    if (ws >= 1 && ws <= NUM_WORKSPACES && g_wsMonitor[ws] >= 0 &&
        g_wsMonitor[ws] < static_cast<int>(g_monitors.size())) {
        return g_wsMonitor[ws];
    }
    return primaryMonitorIdx();
}

static int monitorIdxForWindow(HWND hwnd) {
    if (hwnd && IsWindow(hwnd)) {
        auto it = g_wins.find(hwnd);
        if (it != g_wins.end() && !it->second.scratchpad) {
            return monitorIdxForWs(it->second.workspace);
        }
        return monitorIdxForHmon(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
    }
    return std::clamp(g_focusedMonIdx, 0, std::max(0, static_cast<int>(g_monitors.size()) - 1));
}

static bool isOverlayHwnd(HWND hwnd) {
    for (const auto& m : g_monitors) {
        if (m->overlay && m->overlay->hwnd == hwnd) return true;
    }
    return false;
}

static GpuOverlay* overlayForMon(int monIdx) {
    if (g_monitors.empty()) return nullptr;
    int idx = std::clamp(monIdx, 0, static_cast<int>(g_monitors.size()) - 1);
    return g_monitors[static_cast<size_t>(idx)]->overlay.get();
}

static GpuOverlay* overlayForWs(int ws) {
    return overlayForMon(monitorIdxForWs(ws));
}

// Load the official embedded logo icon (src/suprland.ico, resource ID 1) at tray DPI.
static HICON loadTrayIcon() {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    int cx = GetSystemMetrics(SM_CXSMICON);
    int cy = GetSystemMetrics(SM_CYSMICON);
    HICON icon = reinterpret_cast<HICON>(
        LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
    if (!icon) {
        icon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    }
    return icon;
}

static void updateTrayTooltip() {
    if (!g_trayAdded) return;
    std::wstring tip = L"s\uA4F5prland — WS " + std::to_wstring(activeWs());
    if (g_paused) tip += L" (Paused)";
    wcsncpy_s(g_trayNid.szTip, tip.c_str(), _TRUNCATE);
    g_trayNid.uFlags = NIF_TIP | (g_trayUsesGuid ? NIF_GUID : 0);
    Shell_NotifyIconW(NIM_MODIFY, &g_trayNid);
}

static void addTrayIcon(HWND hwnd) {
    if (!hwnd) return;
    if (!g_trayIcon) g_trayIcon = loadTrayIcon();
    g_trayNid = {};
    g_trayNid.cbSize = sizeof(g_trayNid);
    g_trayNid.hWnd = hwnd;
    g_trayNid.uID = 1;
    g_trayNid.guidItem = kTrayIconGuid;
    // Clear any stale icon left behind by a previous crash or force-kill.
    g_trayNid.uFlags = NIF_GUID;
    Shell_NotifyIconW(NIM_DELETE, &g_trayNid);

    g_trayNid.uFlags = NIF_GUID | NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_trayNid.uCallbackMessage = WM_APP_TRAY;
    g_trayNid.hIcon = g_trayIcon ? g_trayIcon : LoadIconW(nullptr, IDI_APPLICATION);
    std::wstring tip = L"s\uA4F5prland — WS " + std::to_wstring(activeWs());
    wcsncpy_s(g_trayNid.szTip, tip.c_str(), _TRUNCATE);

    g_trayUsesGuid = true;
    if (Shell_NotifyIconW(NIM_ADD, &g_trayNid) || Shell_NotifyIconW(NIM_MODIFY, &g_trayNid)) {
        g_trayAdded = true;
        return;
    }

    // Fallback without NIF_GUID if Explorer rejects the GUID binding.
    g_trayUsesGuid = false;
    g_trayNid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_trayAdded = (Shell_NotifyIconW(NIM_ADD, &g_trayNid) != FALSE);
}

static void removeTrayIcon() {
    if (g_trayAdded) {
        g_trayNid.uFlags = g_trayUsesGuid ? NIF_GUID : 0;
        Shell_NotifyIconW(NIM_DELETE, &g_trayNid);
        g_trayAdded = false;
        g_trayUsesGuid = false;
    }
    if (g_trayIcon) {
        DestroyIcon(g_trayIcon);
        g_trayIcon = nullptr;
    }
}

static void syncMonitors(HINSTANCE hInst, bool initial);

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

static void hideTooltipsForPid(DWORD targetPid) {
    if (!targetPid) return;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == static_cast<DWORD>(lp) && IsWindowVisible(h)) {
            std::string cls = getWindowClassUtf8(h);
            if (cls == "MicrosoftWindowsTooltip" || cls == "tooltips_class32") {
                ShowWindow(h, SW_HIDE);
            }
        }
        return TRUE;
    }, static_cast<LPARAM>(targetPid));
}

static void hideWindowForWs(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    auto it = g_wins.find(hwnd);
    if (it != g_wins.end()) it->second.hiddenByWm = true;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    hideTooltipsForPid(pid);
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
    if (isOverlayHwnd(hwnd) || hwnd == g_msgHwnd) return false;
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
        cls == "MicrosoftWindowsTooltip" || cls == "tooltips_class32" ||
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

static COLORREF colorToColorRef(const ColorRGB& c) {
    BYTE r = static_cast<BYTE>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f);
    BYTE g = static_cast<BYTE>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f);
    BYTE b = static_cast<BYTE>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f);
    return RGB(r, g, b);
}

static void applyDwmBorderColor(HWND hwnd, bool focused) {
    if (!hwnd || !IsWindow(hwnd)) return;
    COLORREF col = SUPR_DWMWA_COLOR_DEFAULT;
    if (g_cfg.dwmBorderSync) {
        auto it = g_wins.find(hwnd);
        if (focused && it != g_wins.end()) {
            if (it->second.scratchpad) col = colorToColorRef(g_cfg.colScratch1);
            else if (it->second.floating) col = colorToColorRef(g_cfg.colFloat1);
            else col = colorToColorRef(g_cfg.col1);
        } else if (focused) {
            col = colorToColorRef(g_cfg.col1);
        } else {
            col = colorToColorRef(g_cfg.colInactive);
        }
    }
    DwmSetWindowAttribute(hwnd, SUPR_DWMWA_BORDER_COLOR, &col, sizeof(col));
}

static void syncAllDwmBorders(bool forceAll = false) {
    if (forceAll) {
        for (auto& [h, mw] : g_wins) {
            if (IsWindow(h) && !mw.hiddenByWm) {
                applyDwmBorderColor(h, h == g_focusedHwnd);
            }
        }
        g_prevDwmFocused = g_focusedHwnd;
        return;
    }
    if (g_prevDwmFocused != g_focusedHwnd) {
        if (g_prevDwmFocused && IsWindow(g_prevDwmFocused)) {
            applyDwmBorderColor(g_prevDwmFocused, false);
        }
        if (g_focusedHwnd && IsWindow(g_focusedHwnd)) {
            applyDwmBorderColor(g_focusedHwnd, true);
        }
        g_prevDwmFocused = g_focusedHwnd;
    }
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
    applyDwmBorderColor(hwnd, hwnd == g_focusedHwnd);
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
        if (!mw.hiddenByWm && (isWsVisible(mw.workspace) || (mw.scratchpad && g_scratchpadVisible))) {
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

static RECT getWorkArea(int monIdx = -1) {
    RECT r{};
    if (!g_monitors.empty()) {
        int idx = (monIdx >= 0) ? std::clamp(monIdx, 0, static_cast<int>(g_monitors.size()) - 1)
                                : std::clamp(g_focusedMonIdx, 0, static_cast<int>(g_monitors.size()) - 1);
        r = g_monitors[static_cast<size_t>(idx)]->rcWork;
    } else {
        HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        r = mi.rcWork;
    }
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
    RECT primaryWa = getWorkArea(primaryMonitorIdx());
    for (auto& [h, mw] : g_wins) {
        if (!IsWindow(h)) continue;
        COLORREF defCol = SUPR_DWMWA_COLOR_DEFAULT;
        DwmSetWindowAttribute(h, SUPR_DWMWA_BORDER_COLOR, &defCol, sizeof(defCol));
        mw.hiddenByWm = false;
        if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOWNOACTIVATE);
        if (IsIconic(h)) continue;
        RECT r = getVisualRect(h);
        bool onAnyMon = false;
        for (size_t i = 0; i < g_monitors.size(); ++i) {
            RECT wa = getWorkArea(static_cast<int>(i));
            if (!(r.right < wa.left + 40 || r.left > wa.right - 40 ||
                  r.bottom < wa.top + 40 || r.top > wa.bottom - 40)) {
                onAnyMon = true;
                break;
            }
        }
        if (g_monitors.empty()) {
            onAnyMon = !(r.right < primaryWa.left + 40 || r.left > primaryWa.right - 40 ||
                         r.bottom < primaryWa.top + 40 || r.top > primaryWa.bottom - 40);
        }
        if (!onAnyMon) {
            setWindowVisualRect(h, mw.floating ? mw.floatRect : primaryWa, true);
        }
    }
    persistHiddenWindows();
}

static BOOL CALLBACK enumMonitorsProc(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* out = reinterpret_cast<std::vector<HMONITOR>*>(lp);
    out->push_back(hmon);
    return TRUE;
}

static void syncMonitors(HINSTANCE hInst, bool initial) {
    std::vector<HMONITOR> rawMons;
    EnumDisplayMonitors(nullptr, nullptr, enumMonitorsProc, reinterpret_cast<LPARAM>(&rawMons));
    if (rawMons.empty()) {
        rawMons.push_back(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    }

    struct MonInfo {
        HMONITOR hmon = nullptr;
        RECT rcMonitor{};
        RECT rcWork{};
        bool isPrimary = false;
        UINT dpi = 96;
    };
    std::vector<MonInfo> infos;
    infos.reserve(rawMons.size());
    for (HMONITOR hm : rawMons) {
        MONITORINFO mi{ sizeof(mi) };
        if (!GetMonitorInfoW(hm, &mi)) continue;
        MonInfo info;
        info.hmon = hm;
        info.rcMonitor = mi.rcMonitor;
        info.rcWork = mi.rcWork;
        info.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        info.dpi = 96;
        infos.push_back(info);
    }

    // Sort spatially left-to-right, then top-to-bottom so focusmonitor matches desk order.
    std::sort(infos.begin(), infos.end(), [](const MonInfo& a, const MonInfo& b) {
        if (a.rcMonitor.left != b.rcMonitor.left) return a.rcMonitor.left < b.rcMonitor.left;
        return a.rcMonitor.top < b.rcMonitor.top;
    });

    HMONITOR prevFocusedHmon = (!g_monitors.empty() && g_focusedMonIdx >= 0 &&
                                g_focusedMonIdx < static_cast<int>(g_monitors.size()))
                                   ? g_monitors[static_cast<size_t>(g_focusedMonIdx)]->hmon
                                   : nullptr;

    // Match existing MonitorState entries by HMONITOR
    std::vector<std::unique_ptr<MonitorState>> next;
    std::vector<bool> oldUsed(g_monitors.size(), false);
    bool usedWs[NUM_WORKSPACES + 1]{};

    for (size_t i = 0; i < infos.size(); ++i) {
        const auto& info = infos[i];
        int matchIdx = -1;
        for (size_t j = 0; j < g_monitors.size(); ++j) {
            if (!oldUsed[j] && g_monitors[j]->hmon == info.hmon) {
                matchIdx = static_cast<int>(j);
                break;
            }
        }
        std::unique_ptr<MonitorState> ms;
        if (matchIdx >= 0) {
            oldUsed[static_cast<size_t>(matchIdx)] = true;
            ms = std::move(g_monitors[static_cast<size_t>(matchIdx)]);
            bool changed = (std::memcmp(&ms->rcMonitor, &info.rcMonitor, sizeof(RECT)) != 0 ||
                            std::memcmp(&ms->rcWork, &info.rcWork, sizeof(RECT)) != 0);
            ms->rcMonitor = info.rcMonitor;
            ms->rcWork = info.rcWork;
            ms->isPrimary = info.isPrimary;
            ms->id = static_cast<int>(i);
            if (ms->overlay) {
                if (changed) ms->overlay->resizeToMonitor(info.hmon);
                ms->dpiScale = ms->overlay->dpiScale;
            }
        } else {
            ms = std::make_unique<MonitorState>();
            ms->hmon = info.hmon;
            ms->id = static_cast<int>(i);
            ms->isPrimary = info.isPrimary;
            ms->rcMonitor = info.rcMonitor;
            ms->rcWork = info.rcWork;
            ms->activeWs = 0; // assigned below
            ms->overlay = std::make_unique<GpuOverlay>();
            if (hInst) ms->overlay->init(hInst, info.hmon);
            ms->dpiScale = ms->overlay ? ms->overlay->dpiScale : 1.0f;
        }
        if (ms->activeWs >= 1 && ms->activeWs <= NUM_WORKSPACES && !usedWs[ms->activeWs]) {
            usedWs[ms->activeWs] = true;
        } else if (!initial) {
            ms->activeWs = 0;
        }
        next.push_back(std::move(ms));
    }

    // Destroy disconnected overlays
    for (size_t j = 0; j < g_monitors.size(); ++j) {
        if (!oldUsed[j] && g_monitors[j] && g_monitors[j]->overlay) {
            g_monitors[j]->overlay->destroy();
        }
    }

    g_monitors = std::move(next);
    if (g_monitors.empty()) return;

    int primIdx = primaryMonitorIdx();
    if (initial) {
        // Assign WS 1 to primary monitor, then 2.. to remaining displays left-to-right.
        g_monitors[static_cast<size_t>(primIdx)]->activeWs = 1;
        usedWs[1] = true;
        int nextWs = 2;
        for (size_t i = 0; i < g_monitors.size(); ++i) {
            if (static_cast<int>(i) == primIdx) continue;
            while (nextWs <= NUM_WORKSPACES && usedWs[nextWs]) ++nextWs;
            int assigned = (nextWs <= NUM_WORKSPACES) ? nextWs : 1;
            g_monitors[i]->activeWs = assigned;
            usedWs[assigned] = true;
        }
        for (int ws = 1; ws <= NUM_WORKSPACES; ++ws) g_wsMonitor[ws] = primIdx;
        g_focusedMonIdx = primIdx;
    } else {
        // Assign lowest unused workspace to newly connected monitors
        for (auto& m : g_monitors) {
            if (m->activeWs < 1 || m->activeWs > NUM_WORKSPACES) {
                int assigned = 1;
                for (int ws = 1; ws <= NUM_WORKSPACES; ++ws) {
                    if (!usedWs[ws]) { assigned = ws; break; }
                }
                m->activeWs = assigned;
                usedWs[assigned] = true;
            }
        }
        // Clamp g_wsMonitor entries for disconnected displays back to primary
        for (int ws = 1; ws <= NUM_WORKSPACES; ++ws) {
            int vis = visibleMonitorIdxForWs(ws);
            if (vis >= 0) g_wsMonitor[ws] = vis;
            else if (g_wsMonitor[ws] < 0 || g_wsMonitor[ws] >= static_cast<int>(g_monitors.size())) {
                g_wsMonitor[ws] = primIdx;
            }
        }
        g_focusedMonIdx = prevFocusedHmon ? monitorIdxForHmon(prevFocusedHmon) : primIdx;
    }

    for (const auto& m : g_monitors) {
        g_wsMonitor[m->activeWs] = m->id;
    }

    // Pull any floating windows left offscreen by a disconnected monitor back onto primary
    if (!initial) {
        RECT primWa = getWorkArea(primIdx);
        for (auto& [h, mw] : g_wins) {
            if (!IsWindow(h) || mw.hiddenByWm || !mw.floating) continue;
            bool visible = false;
            for (size_t i = 0; i < g_monitors.size(); ++i) {
                RECT wa = getWorkArea(static_cast<int>(i));
                if (!(mw.floatRect.right < wa.left + 40 || mw.floatRect.left > wa.right - 40 ||
                      mw.floatRect.bottom < wa.top + 40 || mw.floatRect.top > wa.bottom - 40)) {
                    visible = true;
                    break;
                }
            }
            if (!visible) {
                int w = std::min(static_cast<int>(mw.floatRect.right - mw.floatRect.left),
                                 static_cast<int>(primWa.right - primWa.left));
                int ht = std::min(static_cast<int>(mw.floatRect.bottom - mw.floatRect.top),
                                  static_cast<int>(primWa.bottom - primWa.top));
                int cx = (primWa.left + primWa.right) / 2;
                int cy = (primWa.top + primWa.bottom) / 2;
                mw.floatRect = { cx - w / 2, cy - ht / 2, cx + w / 2, cy + ht / 2 };
                setWindowVisualRect(h, mw.floatRect, true);
            }
        }
    }
    g_geomDirty = true;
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

static void setWindowPosFast(HWND hwnd, const RECT& target, int padL, int padT) {
    if (!hwnd || !IsWindow(hwnd)) return;
    SetWindowPos(hwnd, nullptr, target.left - padL, target.top - padT, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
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

    // Cache DWM frame padding once so animation ticks need zero DwmGetWindowAttribute calls.
    int padL = 0, padT = 0;
    RECT win{}, ext{};
    if (GetWindowRect(hwnd, &win) &&
        SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext)))) {
        padL = std::clamp(static_cast<int>(ext.left - win.left), 0, 32);
        padT = std::clamp(static_cast<int>(ext.top - win.top), 0, 32);
    }

    WinAnim a;
    a.start = from;
    a.start.right = a.start.left + (to.right - to.left);
    a.start.bottom = a.start.top + (to.bottom - to.top);
    a.end = to;
    a.padL = padL;
    a.padT = padT;
    a.startTime = nowSeconds();
    a.duration = std::max(0.05, durationSec);
    a.fadeIn = fadeIn;
    a.fadeOut = fadeOut;
    a.hideOnEnd = hideOnEnd;
    a.isWsAnim = isWs;
    a.moveTranslucent = moveTranslucent && posChanged;
    g_anims[hwnd] = a;
    g_geomDirty = true;

    if (a.moveTranslucent && g_cfg.moveOpacityOnAnim && !fadeIn && !fadeOut) {
        syncWindowOpacity(hwnd);
    }
}

static void retileWorkspace(int ws, bool allowAnim = true, bool markSwapMove = false) {
    if (g_paused) return;
    if (ws < 1 || ws > NUM_WORKSPACES) return;

    auto& order = g_wsOrder[ws];
    order.erase(std::remove_if(order.begin(), order.end(), [&](HWND h) {
        auto it = g_wins.find(h);
        return !IsWindow(h) || it == g_wins.end() || it->second.workspace != ws ||
               it->second.floating || it->second.scratchpad;
    }), order.end());

    // Validate monocle target on this workspace
    if (g_wsMonocle[ws]) {
        HWND mh = g_wsMonocle[ws];
        auto mit = g_wins.find(mh);
        if (!IsWindow(mh) || mit == g_wins.end() || mit->second.workspace != ws ||
            mit->second.floating || mit->second.scratchpad) {
            g_wsMonocle[ws] = nullptr;
        }
    }

    int monIdx = visibleMonitorIdxForWs(ws);
    if (monIdx < 0) return;

    RECT area = getWorkArea(monIdx);
    if (g_wsMonocle[ws]) {
        HWND mh = g_wsMonocle[ws];
        auto& mw = g_wins[mh];
        showWindowForWs(mh);
        if (!mw.everPlaced || !allowAnim || !g_cfg.animateWindows || g_cfg.animMs <= 0) {
            g_anims.erase(mh);
            setWindowVisualRect(mh, area, true);
            mw.everPlaced = true;
        } else {
            RECT cur = getVisualRect(mh);
            scheduleWindowAnim(mh, cur, area, g_cfg.animMs / 1000.0,
                               false, false, false, false, markSwapMove);
        }
        SetWindowPos(mh, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }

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
    int curWs = activeWs();
    bool monocleOn = (curWs >= 1 && curWs <= NUM_WORKSPACES && g_wsMonocle[curWs] != nullptr);
    std::string title = (g_focusedHwnd && IsWindow(g_focusedHwnd)) ? getWindowTitleUtf8(g_focusedHwnd) : "";
    if (title.empty()) title = "Desktop";

    std::ostringstream ss;
    ss << "{\"type\":\"suprland_state\""
       << ",\"active\":" << curWs
       << ",\"activeMonitor\":" << g_focusedMonIdx
       << ",\"paused\":" << (g_paused ? "true" : "false")
       << ",\"monocle\":" << (monocleOn ? "true" : "false")
       << ",\"scratchpadCount\":" << scratchCount
       << ",\"scratchpadVisible\":" << (g_scratchpadVisible ? "true" : "false")
       << ",\"populated\":[";
    for (size_t i = 0; i < occ.size(); ++i) {
        if (i > 0) ss << ",";
        ss << occ[i];
    }
    ss << "],\"monitors\":[";
    for (size_t i = 0; i < g_monitors.size(); ++i) {
        const auto& m = g_monitors[i];
        if (i > 0) ss << ",";
        ss << "{\"id\":" << m->id
           << ",\"active\":" << m->activeWs
           << ",\"primary\":" << (m->isPrimary ? "true" : "false")
           << ",\"x\":" << m->rcMonitor.left
           << ",\"y\":" << m->rcMonitor.top
           << ",\"w\":" << (m->rcMonitor.right - m->rcMonitor.left)
           << ",\"h\":" << (m->rcMonitor.bottom - m->rcMonitor.top)
           << "}";
    }
    ss << "],\"title\":\"" << jsonEscape(title) << "\"}";
    return ss.str();
}

static void broadcastState() {
    updateTrayTooltip();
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
        int ws = it->second.workspace;
        g_lastTiledFocus[ws] = hwnd;
        int vis = visibleMonitorIdxForWs(ws);
        if (vis >= 0) g_focusedMonIdx = vis;
        // Transfer monocle cleanly when focusing a tiled sibling on the same workspace.
        if (!g_paused && !it->second.floating && g_wsMonocle[ws] && g_wsMonocle[ws] != hwnd) {
            g_wsMonocle[ws] = hwnd;
            retileWorkspace(ws, true, false);
        }
    } else if (!g_monitors.empty()) {
        g_focusedMonIdx = monitorIdxForHmon(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
    }
    if (pulse && g_cfg.focusPulse) {
        if (GpuOverlay* ov = overlayForMon(g_focusedMonIdx)) {
            ov->triggerPulse(getVisualRect(hwnd));
        }
    }
    syncAllOpacities();
    syncAllDwmBorders();
    broadcastState();
}

static void registerWindow(HWND hwnd, bool initialScan = false) {
    if (!initialScan && g_paused) return;
    if (!shouldManageWindow(hwnd)) return;
    if (g_wins.find(hwnd) != g_wins.end()) return;

    ManagedWin mw;
    mw.hwnd = hwnd;
    if (initialScan && !g_monitors.empty()) {
        int mIdx = monitorIdxForHmon(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
        mw.workspace = g_monitors[static_cast<size_t>(mIdx)]->activeWs;
    } else {
        mw.workspace = activeWs();
    }
    mw.floatRect = getVisualRect(hwnd);
    mw.lastRect = mw.floatRect;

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
            RECT wa = getWorkArea(monitorIdxForWs(mw.workspace));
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
        // Opening a new tiled window exits monocle so the user immediately sees the new app.
        if (!initialScan && g_wsMonocle[mw.workspace]) {
            g_wsMonocle[mw.workspace] = nullptr;
        }
    }

    if (!isWsVisible(mw.workspace)) {
        hideWindowForWs(hwnd);
    } else if (!mw.floating) {
        retileWorkspace(mw.workspace, !initialScan, false);
    }
    if (!initialScan && g_cfg.windowBurst && isWsVisible(mw.workspace)) {
        if (GpuOverlay* ov = overlayForWs(mw.workspace)) {
            ov->triggerBurst(mw.lastRect, true);
        }
    }
    syncWindowOpacity(hwnd);
    broadcastState();
}

static void unregisterWindow(HWND hwnd) {
    auto it = g_wins.find(hwnd);
    if (it == g_wins.end()) return;
    int ws = it->second.workspace;
    bool wasHidden = it->second.hiddenByWm;
    bool wasScratch = it->second.scratchpad;
    RECT lastRect = it->second.lastRect;
    g_wins.erase(it);
    if (g_wsMonocle[ws] == hwnd) g_wsMonocle[ws] = nullptr;
    if (g_cfg.windowBurst && !wasHidden && (isWsVisible(ws) || (wasScratch && g_scratchpadVisible))) {
        if (GpuOverlay* ov = overlayForWs(ws)) {
            ov->triggerBurst(lastRect, false);
        }
    }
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
        if (g_focusedHwnd && isWsVisible(ws)) focusWindow(g_focusedHwnd, false);
    }

    if (isWsVisible(ws)) retileWorkspace(ws, true, false);
    broadcastState();
}

static HWND bestFocusWindowForWs(int ws) {
    if (g_lastTiledFocus[ws] && IsWindow(g_lastTiledFocus[ws]) &&
        g_wins.count(g_lastTiledFocus[ws]) &&
        g_wins[g_lastTiledFocus[ws]].workspace == ws &&
        !g_wins[g_lastTiledFocus[ws]].hiddenByWm) {
        return g_lastTiledFocus[ws];
    }
    auto& ord = g_wsOrder[ws];
    for (HWND h : ord) {
        if (IsWindow(h) && g_wins.count(h) && !g_wins[h].hiddenByWm) return h;
    }
    for (auto& [h, mw] : g_wins) {
        if (IsWindow(h) && !mw.scratchpad && mw.workspace == ws && !mw.hiddenByWm) return h;
    }
    return nullptr;
}

static void focusMonitorIdx(int monIdx) {
    if (g_monitors.empty()) return;
    int idx = std::clamp(monIdx, 0, static_cast<int>(g_monitors.size()) - 1);
    g_focusedMonIdx = idx;
    int ws = g_monitors[static_cast<size_t>(idx)]->activeWs;
    HWND toFocus = bestFocusWindowForWs(ws);
    if (toFocus) {
        focusWindow(toFocus, true);
    } else {
        g_focusedHwnd = nullptr;
        broadcastState();
    }
}

static void switchWorkspace(int targetWs, HWND followWin = nullptr) {
    if (targetWs < 1 || targetWs > NUM_WORKSPACES) return;
    if (g_monitors.empty()) return;

    // Shared 1..9 pool invariant: if targetWs is already visible on another monitor,
    // focus that monitor (or place followWin directly onto it) rather than duplicating targetWs.
    int visIdx = visibleMonitorIdxForWs(targetWs);
    if (visIdx >= 0) {
        if (!followWin) {
            focusMonitorIdx(visIdx);
            return;
        }
        g_focusedMonIdx = visIdx;
        showWindowForWs(followWin);
        retileWorkspace(targetWs, true, true);
        focusWindow(followWin, true);
        return;
    }

    int monIdx = std::clamp(g_focusedMonIdx, 0, static_cast<int>(g_monitors.size()) - 1);
    auto& mon = g_monitors[static_cast<size_t>(monIdx)];
    int oldWs = mon->activeWs;
    if (targetWs == oldWs && !followWin) return;

    int dir = (targetWs > oldWs) ? 1 : -1;
    RECT wa = getWorkArea(monIdx);
    int monW = static_cast<int>(mon->rcMonitor.right - mon->rcMonitor.left);
    int monH = static_cast<int>(mon->rcMonitor.bottom - mon->rcMonitor.top);

    bool useAnim  = (!g_paused && g_cfg.wsAnim != "none" && g_cfg.wsAnimMs > 0 && oldWs != targetWs);
    bool doFade   = (g_cfg.wsAnim == "fade" || g_cfg.wsAnim == "slidefade");
    bool doSlideX = (g_cfg.wsAnim == "slide" || g_cfg.wsAnim == "slidefade");
    bool doSlideY = (g_cfg.wsAnim == "slidevert");
    double dur = g_cfg.wsAnimMs / 1000.0;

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

    mon->activeWs = targetWs;
    g_wsMonitor[targetWs] = monIdx;
    if (oldWs != targetWs && mon->overlay) {
        mon->overlay->triggerWorkspaceHud(oldWs, targetWs);
    }

    // 2. Compute target tiled rects for targetWs on this monitor
    auto& newOrd = g_wsOrder[targetWs];
    newOrd.erase(std::remove_if(newOrd.begin(), newOrd.end(), [&](HWND h) {
        auto it = g_wins.find(h);
        return !IsWindow(h) || it == g_wins.end() || it->second.workspace != targetWs ||
               it->second.floating || it->second.scratchpad;
    }), newOrd.end());

    std::unordered_map<HWND, RECT> dstRects;
    if (g_wsMonocle[targetWs] && IsWindow(g_wsMonocle[targetWs])) {
        dstRects[g_wsMonocle[targetWs]] = wa;
    } else {
        g_wsMonocle[targetWs] = nullptr;
        buildDwindleRects(newOrd, wa, g_wsSplitBias[targetWs], dstRects);
    }

    // 3. Unhide & slide/fade in target workspace windows
    for (auto& [h, mw] : g_wins) {
        if (!IsWindow(h) || mw.scratchpad || mw.workspace != targetWs) continue;
        g_anims.erase(h);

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
                applyWindowAlpha(h, 5);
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
        toFocus = bestFocusWindowForWs(targetWs);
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

    if (g_wsMonocle[oldWs] == h) g_wsMonocle[oldWs] = nullptr;
    auto& oldOrd = g_wsOrder[oldWs];
    oldOrd.erase(std::remove(oldOrd.begin(), oldOrd.end(), h), oldOrd.end());

    it->second.scratchpad = false;
    it->second.workspace = targetWs;
    if (!it->second.floating) {
        g_wsOrder[targetWs].push_back(h);
        if (g_wsMonocle[targetWs]) g_wsMonocle[targetWs] = nullptr;
    } else {
        // Re-center floating window onto target monitor's work area when moving across monitors
        int oldMon = monitorIdxForWs(oldWs);
        int dstMon = monitorIdxForWs(targetWs);
        if (oldMon != dstMon) {
            RECT dstWa = getWorkArea(dstMon);
            int w = std::min(static_cast<int>(it->second.floatRect.right - it->second.floatRect.left),
                             static_cast<int>(dstWa.right - dstWa.left));
            int ht = std::min(static_cast<int>(it->second.floatRect.bottom - it->second.floatRect.top),
                              static_cast<int>(dstWa.bottom - dstWa.top));
            int cx = (dstWa.left + dstWa.right) / 2;
            int cy = (dstWa.top + dstWa.bottom) / 2;
            it->second.floatRect = { cx - w / 2, cy - ht / 2, cx + w / 2, cy + ht / 2 };
            setWindowVisualRect(h, it->second.floatRect, true);
        }
    }

    if (isWsVisible(oldWs) && oldWs != targetWs) {
        retileWorkspace(oldWs, true, false);
    }
    switchWorkspace(targetWs, h);
}

static int findMonitorInDir(int fromMonIdx, const std::string& dir) {
    if (g_monitors.size() <= 1) return fromMonIdx;
    int n = static_cast<int>(g_monitors.size());
    int cur = std::clamp(fromMonIdx, 0, n - 1);
    if (dir == "next") return (cur + 1) % n;
    if (dir == "prev") return (cur - 1 + n) % n;

    const RECT& fr = g_monitors[static_cast<size_t>(cur)]->rcMonitor;
    double fcx = (fr.left + fr.right) * 0.5;
    double fcy = (fr.top + fr.bottom) * 0.5;
    int best = -1;
    double bestScore = 1e18;
    for (int i = 0; i < n; ++i) {
        if (i == cur) continue;
        const RECT& r = g_monitors[static_cast<size_t>(i)]->rcMonitor;
        double dx = (r.left + r.right) * 0.5 - fcx;
        double dy = (r.top + r.bottom) * 0.5 - fcy;
        bool ok = false;
        double primary = 0.0, perp = 0.0;
        if (dir == "l")      { ok = dx < -10.0; primary = -dx; perp = std::abs(dy); }
        else if (dir == "r") { ok = dx >  10.0; primary =  dx; perp = std::abs(dy); }
        else if (dir == "u") { ok = dy < -10.0; primary = -dy; perp = std::abs(dx); }
        else if (dir == "d") { ok = dy >  10.0; primary =  dy; perp = std::abs(dx); }
        if (ok) {
            double score = primary + perp * 2.0;
            if (score < bestScore) { bestScore = score; best = i; }
        }
    }
    return best >= 0 ? best : cur;
}

static void focusMonitorDir(const std::string& dir) {
    int target = findMonitorInDir(g_focusedMonIdx, dir);
    if (target != g_focusedMonIdx || !g_focusedHwnd) {
        focusMonitorIdx(target);
    }
}

static void moveActiveToMonitorDir(const std::string& dir) {
    if (g_monitors.size() <= 1) return;
    int dstMon = findMonitorInDir(g_focusedMonIdx, dir);
    if (dstMon == g_focusedMonIdx) return;
    int targetWs = g_monitors[static_cast<size_t>(dstMon)]->activeWs;
    moveActiveToWorkspace(targetWs);
}

static void toggleMonocle() {
    if (g_paused) return;
    HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    if (!h) return;
    if (g_wins.find(h) == g_wins.end()) registerWindow(h);
    auto it = g_wins.find(h);
    if (it == g_wins.end() || it->second.floating || it->second.scratchpad) return;

    int ws = it->second.workspace;
    g_wsMonocle[ws] = (g_wsMonocle[ws] == h) ? nullptr : h;
    retileWorkspace(ws, true, false);
    focusWindow(h, true);
}

static void togglePause() {
    g_paused = !g_paused;
    if (g_paused) {
        // Complete/cancel pending hide animations cleanly so nothing stays stuck mid-transition
        for (auto& [h, a] : g_anims) {
            if (IsWindow(h)) {
                if (a.hideOnEnd) {
                    hideWindowForWs(h);
                    applyWindowAlpha(h, 255);
                } else {
                    setWindowVisualRect(h, a.end, false);
                    syncWindowOpacity(h);
                }
            }
        }
        g_anims.clear();
    } else {
        for (const auto& m : g_monitors) {
            retileWorkspace(m->activeWs, true, false);
        }
    }
    g_geomDirty = true;
    broadcastState();
}

static HWND findNeighbor(HWND from, const std::string& dir, bool allowCrossMonitor = false) {
    if (!from) return nullptr;
    RECT fr = getVisualRect(from);
    double fcx = (fr.left + fr.right) * 0.5;
    double fcy = (fr.top + fr.bottom) * 0.5;
    int curWs = activeWs();

    HWND best = nullptr;
    double bestScore = 1e18;
    for (HWND h : g_wsOrder[curWs]) {
        if (h == from || !IsWindow(h)) continue;
        RECT r = getVisualRect(h);
        double dx = (r.left + r.right) * 0.5 - fcx;
        double dy = (r.top + r.bottom) * 0.5 - fcy;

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

    if (!best && allowCrossMonitor && g_monitors.size() > 1) {
        int dstMon = findMonitorInDir(g_focusedMonIdx, dir);
        if (dstMon != g_focusedMonIdx) {
            int dstWs = g_monitors[static_cast<size_t>(dstMon)]->activeWs;
            best = bestFocusWindowForWs(dstWs);
            if (!best) focusMonitorIdx(dstMon);
        }
    }
    return best;
}

static void focusDirection(const std::string& dir) {
    HWND cur = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    HWND nb = findNeighbor(cur, dir, true);
    if (nb) focusWindow(nb, true);
}

static void swapDirection(const std::string& dir) {
    if (g_paused) return;
    int ws = activeWs();
    HWND cur = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    HWND nb = findNeighbor(cur, dir, false);
    if (!cur || !nb) return;

    auto& ord = g_wsOrder[ws];
    auto it1 = std::find(ord.begin(), ord.end(), cur);
    auto it2 = std::find(ord.begin(), ord.end(), nb);
    if (it1 != ord.end() && it2 != ord.end()) {
        std::iter_swap(it1, it2);
        if (g_wsMonocle[ws]) g_wsMonocle[ws] = nullptr;
        retileWorkspace(ws, true, true);
        if (g_cfg.focusPulse) {
            if (GpuOverlay* ov = overlayForWs(ws)) ov->triggerPulse(getVisualRect(cur));
        }
    }
}

static void toggleFloating() {
    HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    if (!h) return;
    if (g_wins.find(h) == g_wins.end()) registerWindow(h);
    auto it = g_wins.find(h);
    if (it == g_wins.end() || it->second.scratchpad) return;

    int ws = it->second.workspace;
    it->second.floating = !it->second.floating;
    auto& ord = g_wsOrder[ws];
    if (it->second.floating) {
        if (g_wsMonocle[ws] == h) g_wsMonocle[ws] = nullptr;
        ord.erase(std::remove(ord.begin(), ord.end(), h), ord.end());
        RECT wa = getWorkArea(monitorIdxForWs(ws));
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
        if (g_wsMonocle[ws]) g_wsMonocle[ws] = nullptr;
    }
    retileWorkspace(ws, true, true);
    focusWindow(h, true);
}

static void toggleMoveScratchpad() {
    HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
    if (!h) return;
    if (g_wins.find(h) == g_wins.end()) registerWindow(h);
    auto it = g_wins.find(h);
    if (it == g_wins.end()) return;

    g_anims.erase(h);
    int curWs = activeWs();
    if (!it->second.scratchpad) {
        int oldWs = it->second.workspace;
        if (g_wsMonocle[oldWs] == h) g_wsMonocle[oldWs] = nullptr;
        auto& ord = g_wsOrder[oldWs];
        ord.erase(std::remove(ord.begin(), ord.end(), h), ord.end());
        it->second.scratchpad = true;
        it->second.floating = true;
        if (!it->second.hasSizeRule) {
            RECT wa = getWorkArea(monitorIdxForWs(oldWs));
            int w = static_cast<int>((wa.right - wa.left) * 0.72);
            int height = static_cast<int>((wa.bottom - wa.top) * 0.72);
            int cx = (wa.left + wa.right) / 2;
            int cy = (wa.top + wa.bottom) / 2;
            it->second.floatRect = { cx - w / 2, cy - height / 2, cx + w / 2, cy + height / 2 };
        }
        hideWindowForWs(h);
        applyWindowAlpha(h, 255);
        g_scratchpadVisible = false;
        retileWorkspace(oldWs, true, false);
    } else {
        it->second.scratchpad = false;
        it->second.floating = false;
        it->second.workspace = curWs;
        if (g_wsMonocle[curWs]) g_wsMonocle[curWs] = nullptr;
        showWindowForWs(h);
        syncWindowOpacity(h);
        g_wsOrder[curWs].push_back(h);
        retileWorkspace(curWs, true, true);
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
    g_geomDirty = true;
    for (const auto& m : g_monitors) {
        retileWorkspace(m->activeWs, true, false);
    }
    syncAllOpacities();
    syncAllDwmBorders(true);
    if (!g_cfg.newyearGala) {
        for (const auto& m : g_monitors) {
            if (m && m->overlay) m->overlay->cancelCountdown();
        }
    }
    if (g_focusedHwnd && IsWindow(g_focusedHwnd)) {
        if (GpuOverlay* ov = overlayForMon(g_focusedMonIdx)) {
            ov->triggerPulse(getVisualRect(g_focusedHwnd));
        }
    }
    broadcastState();
}

static void cleanExit() {
    g_running = false;
    g_anims.clear();
    removeTrayIcon();
    unhideAllWindows();
    removeIpcTokenFile();
    g_cleanedUp = true;
    PostQuitMessage(0);
}

static void applyThemeLiveFromTray(const std::string& name) {
    applyThemePreset(g_cfg, name);
    ++g_cfgVersion;
    syncAllDwmBorders(true);
    if (g_cfg.newyearGala) {
        if (GpuOverlay* ov = overlayForMon(primaryMonitorIdx())) ov->triggerCountdown();
    } else {
        for (const auto& m : g_monitors) {
            if (m && m->overlay) m->overlay->cancelCountdown();
        }
    }
    if (g_focusedHwnd && IsWindow(g_focusedHwnd)) {
        if (GpuOverlay* ov = overlayForMon(g_focusedMonIdx)) {
            ov->triggerPulse(getVisualRect(g_focusedHwnd));
        }
    }
    g_geomDirty = true;
}

static void openConfigInEditor() {
    std::string target = g_cfg.loadedPath;
    if (target.empty()) {
        wchar_t buf[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
            fs::path p = fs::path(buf) / L"Suprland" / L"suprland.conf";
            ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        return;
    }
    ShellExecuteW(nullptr, L"open", utf8ToWide(target).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void showTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING | (g_paused ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_PAUSE, g_paused ? L"Resume Tiling\tAlt+P" : L"Pause Tiling\tAlt+P");

    HMENU themeMenu = CreatePopupMenu();
    if (themeMenu) {
        static const wchar_t* kLabels[7] = {
            L"Peach Neon", L"Catppuccin", L"Tokyo Night", L"Cyberpunk", L"Nord", L"Mono", L"New Year (2027)"
        };
        for (int i = 0; i < 7; ++i) {
            AppendMenuW(themeMenu, MF_STRING, ID_TRAY_THEME_BASE + i, kLabels[i]);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themeMenu), L"Theme (Live)");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_CONF, L"Open Config (suprland.conf)");
    AppendMenuW(menu, MF_STRING, ID_TRAY_RELOAD, L"Reload Config\tAlt+R");
    AppendMenuW(menu, MF_STRING, ID_TRAY_RECOVER, L"Recover Hidden Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit s\uA4F5prland\tAlt+Shift+E");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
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
            int ws = activeWs();
            int monIdx = monitorIdxForWs(ws);
            float d = std::stof(args);
            g_wsSplitBias[ws] = std::clamp(g_wsSplitBias[ws] + d, -0.32f, 0.32f);
            retileWorkspace(ws, true, false);
            if (g_cfg.splitHud && g_wsOrder[ws].size() >= 2 && !g_wsMonocle[ws]) {
                RECT wa = getWorkArea(monIdx);
                int w = wa.right - wa.left;
                int h = wa.bottom - wa.top;
                bool vertical = (w >= h);
                float ratio = std::clamp(0.5f + g_wsSplitBias[ws], 0.18f, 0.82f);
                float splitPos = vertical
                                     ? (static_cast<float>(wa.left) + static_cast<float>(w - g_cfg.gapsIn) * ratio + static_cast<float>(g_cfg.gapsIn) * 0.5f)
                                     : (static_cast<float>(wa.top) + static_cast<float>(h - g_cfg.gapsIn) * ratio + static_cast<float>(g_cfg.gapsIn) * 0.5f);
                if (GpuOverlay* ov = overlayForMon(monIdx)) {
                    ov->triggerSplitHud(wa, vertical, splitPos, ratio);
                }
            }
        } catch (...) {}
    } else if (action == "focusmonitor") {
        focusMonitorDir(args.empty() ? "next" : toLowerA(args));
    } else if (action == "movetomonitor") {
        moveActiveToMonitorDir(args.empty() ? "next" : toLowerA(args));
    } else if (action == "togglemonocle" || action == "monocle") {
        toggleMonocle();
    } else if (action == "togglepause" || action == "pause") {
        togglePause();
    } else if (action == "togglefloating") {
        toggleFloating();
    } else if (action == "movetospecial") {
        toggleMoveScratchpad();
    } else if (action == "togglespecial") {
        toggleShowScratchpad();
    } else if (action == "killactive") {
        HWND h = g_focusedHwnd ? g_focusedHwnd : GetForegroundWindow();
        if (h && !isOverlayHwnd(h) && h != g_msgHwnd) PostMessageW(h, WM_CLOSE, 0, 0);
    } else if (action == "countdown" || action == "newyear") {
        if (GpuOverlay* ov = overlayForMon(primaryMonitorIdx())) {
            ov->triggerCountdown();
        }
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
    if (isOverlayHwnd(hwnd) || hwnd == g_msgHwnd) return;

    switch (event) {
        case EVENT_SYSTEM_MOVESIZESTART: {
            g_geomDirty = true;
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root && !isOverlayHwnd(root) && root != g_msgHwnd && g_wins.count(root)) {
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
            g_geomDirty = true;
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
                    if (it->second.floating || it->second.scratchpad || g_paused) {
                        it->second.floatRect = getVisualRect(root);
                    } else if (isWsVisible(it->second.workspace)) {
                        int ws = it->second.workspace;
                        POINT pt{};
                        GetCursorPos(&pt);
                        int dropMon = monitorIdxForHmon(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST));
                        int dropWs = g_monitors.empty() ? ws : g_monitors[static_cast<size_t>(dropMon)]->activeWs;
                        if (dropWs != ws) {
                            // Dragged window onto another monitor: move it there
                            g_focusedHwnd = root;
                            moveActiveToWorkspace(dropWs);
                        } else {
                            auto& ord = g_wsOrder[ws];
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
                                if (g_wsMonocle[ws]) g_wsMonocle[ws] = nullptr;
                            }
                            retileWorkspace(ws, true, true);
                        }
                    }
                }
            }
            break;
        }
        case EVENT_SYSTEM_FOREGROUND: {
            g_geomDirty = true;
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root && g_wins.count(root) && !g_wins[root].hiddenByWm) {
                bool changed = (g_focusedHwnd != root);
                g_focusedHwnd = root;
                auto& mw = g_wins[root];
                if (!mw.scratchpad) {
                    int ws = mw.workspace;
                    g_lastTiledFocus[ws] = root;
                    int vis = visibleMonitorIdxForWs(ws);
                    if (vis >= 0) g_focusedMonIdx = vis;
                    if (!g_paused && !mw.floating && g_wsMonocle[ws] && g_wsMonocle[ws] != root) {
                        g_wsMonocle[ws] = root;
                        retileWorkspace(ws, true, false);
                    }
                } else if (!g_monitors.empty()) {
                    g_focusedMonIdx = monitorIdxForHmon(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST));
                }
                if (changed && g_cfg.focusPulse) {
                    if (GpuOverlay* ov = overlayForMon(g_focusedMonIdx)) {
                        ov->triggerPulse(getVisualRect(root));
                    }
                }
                syncAllOpacities();
                syncAllDwmBorders();
                broadcastState();
            } else {
                g_focusedHwnd = root;
                if (root && !g_monitors.empty()) {
                    g_focusedMonIdx = monitorIdxForHmon(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST));
                }
                syncAllOpacities();
                syncAllDwmBorders();
                broadcastState();
            }
            break;
        }
        case EVENT_OBJECT_SHOW:
        case EVENT_SYSTEM_MINIMIZEEND: {
            g_geomDirty = true;
            auto it = g_wins.find(hwnd);
            if (it != g_wins.end()) {
                if (it->second.hiddenByWm) {
                    // Window was shown externally (e.g., tray icon / deep link): keep WM state in sync.
                    it->second.hiddenByWm = false;
                    int curWs = activeWs();
                    if (!it->second.scratchpad && !isWsVisible(it->second.workspace)) {
                        auto& oldOrd = g_wsOrder[it->second.workspace];
                        oldOrd.erase(std::remove(oldOrd.begin(), oldOrd.end(), hwnd), oldOrd.end());
                        it->second.workspace = curWs;
                        if (!it->second.floating) {
                            g_wsOrder[curWs].push_back(hwnd);
                            if (g_wsMonocle[curWs]) g_wsMonocle[curWs] = nullptr;
                            retileWorkspace(curWs, true, false);
                        }
                    }
                    syncWindowOpacity(hwnd);
                    persistHiddenWindows();
                    broadcastState();
                }
            } else if (!g_paused && shouldManageWindow(hwnd)) {
                registerWindow(hwnd, false);
            }
            break;
        }
        case EVENT_OBJECT_HIDE:
        case EVENT_SYSTEM_MINIMIZESTART: {
            g_geomDirty = true;
            auto it = g_wins.find(hwnd);
            if (it != g_wins.end() && !it->second.hiddenByWm) {
                unregisterWindow(hwnd);
            }
            break;
        }
        case EVENT_OBJECT_DESTROY:
            g_geomDirty = true;
            if (g_wins.count(hwnd)) {
                unregisterWindow(hwnd);
            }
            break;
        default:
            break;
    }
}

static LRESULT CALLBACK MsgWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_msgTaskbarCreated != 0 && m == g_msgTaskbarCreated) {
        g_trayAdded = false;
        addTrayIcon(h);
        return 0;
    }
    if (m == WM_CLOSE) {
        cleanExit();
        return 0;
    }
    if (m == WM_APP_TRAY) {
        UINT ev = LOWORD(l);
        if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU || ev == WM_LBUTTONDBLCLK) {
            showTrayMenu(h);
        }
        return 0;
    }
    if (m == WM_COMMAND) {
        UINT cmd = LOWORD(w);
        if (cmd == ID_TRAY_PAUSE) togglePause();
        else if (cmd == ID_TRAY_OPEN_CONF) openConfigInEditor();
        else if (cmd == ID_TRAY_RELOAD) reloadConfigLive();
        else if (cmd == ID_TRAY_RECOVER) {
            unhideAllWindows();
            broadcastState();
        } else if (cmd == ID_TRAY_EXIT) cleanExit();
        else if (cmd >= ID_TRAY_THEME_BASE && cmd < ID_TRAY_THEME_BASE + 7) {
            static const char* kThemes[7] = {
                "peach-neon", "catppuccin", "tokyo", "cyberpunk", "nord", "mono", "newyear"
            };
            applyThemeLiveFromTray(kThemes[cmd - ID_TRAY_THEME_BASE]);
        }
        return 0;
    }
    if (m == WM_DISPLAYCHANGE || m == WM_DPICHANGED || m == WM_APP_DISPLAYCHANGE) {
        syncMonitors(g_hInstRef, false);
        for (const auto& mon : g_monitors) {
            retileWorkspace(mon->activeWs, false, false);
        }
        broadcastState();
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
            bool isAllowedUnauth = (normAct == "status" || normAct == "hello" ||
                                    normAct == "workspace" || normAct == "focus" ||
                                    normAct == "focusmonitor");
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
            setWindowPosFast(h, cur, a.padL, a.padT);
            auto wit = g_wins.find(h);
            if (wit != g_wins.end()) wit->second.lastRect = cur;
            g_geomDirty = true;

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
    bool hasVisibleScratch = false;
    static std::vector<RECT> s_inactiveRects;

    HWND active = g_dragHwnd ? g_dragHwnd : g_focusedHwnd;
    double now = nowSeconds();
    bool refreshGeom = g_geomDirty || (now - g_lastGeomRefresh) >= 0.15;
    if (refreshGeom) {
        g_geomDirty = false;
        g_lastGeomRefresh = now;
        g_activeIsFullscreen = (active && IsWindow(active)) ? isFullscreenWindow(active) : false;
    } else if (active == g_dragHwnd && active && IsWindow(active)) {
        auto dit = g_wins.find(active);
        if (dit != g_wins.end()) dit->second.lastRect = getVisualRect(active);
    }

    for (auto& [h, mw] : g_wins) {
        if (!IsWindow(h)) continue;
        if (!mw.scratchpad && mw.workspace >= 1 && mw.workspace <= NUM_WORKSPACES) {
            occupied[mw.workspace] = true;
        }
        bool visibleAnywhere = !mw.hiddenByWm && IsWindowVisible(h) && !IsIconic(h) &&
                               (isWsVisible(mw.workspace) || (mw.scratchpad && g_scratchpadVisible));
        if (!visibleAnywhere) continue;
        if (refreshGeom && g_anims.find(h) == g_anims.end()) {
            mw.lastRect = getVisualRect(h);
        }
        if (mw.scratchpad) hasVisibleScratch = true;
    }

    int activeMonIdx = (active && IsWindow(active)) ? monitorIdxForWindow(active) : g_focusedMonIdx;
    int primaryIdx = primaryMonitorIdx();
    bool anyNeedsFrames = false;

    for (size_t mi = 0; mi < g_monitors.size(); ++mi) {
        auto& mon = g_monitors[mi];
        if (!mon || !mon->overlay) continue;

        int monWs = mon->activeWs;
        s_inactiveRects.clear();
        for (const auto& [h, mw] : g_wins) {
            if (!IsWindow(h) || mw.hiddenByWm || !IsWindowVisible(h) || IsIconic(h)) continue;
            bool onMon = (mw.workspace == monWs && !mw.scratchpad) ||
                         (mw.scratchpad && g_scratchpadVisible && monitorIdxForHmon(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)) == static_cast<int>(mi));
            if (!onMon) continue;
            if (g_wsMonocle[monWs] && !mw.scratchpad && h != g_wsMonocle[monWs]) continue;
            if (h != active && g_cfg.inactiveBorders && !g_paused) {
                s_inactiveRects.push_back(mw.lastRect);
            }
        }

        OverlayFrameInput in;
        in.activeWs = monWs;
        in.occupied = occupied;
        in.inactiveRects = &s_inactiveRects;
        in.scratchpadVisible = g_scratchpadVisible && hasVisibleScratch && (static_cast<int>(mi) == activeMonIdx);
        in.showCountdown = g_cfg.newyearGala && !g_paused && !g_activeIsFullscreen &&
                           (static_cast<int>(mi) == primaryIdx);

        if (!g_paused && static_cast<int>(mi) == activeMonIdx &&
            active && IsWindow(active) && IsWindowVisible(active) && !IsIconic(active) &&
            !g_activeIsFullscreen) {
            auto it = g_wins.find(active);
            bool onCurrent = (it != g_wins.end() &&
                              !it->second.hiddenByWm &&
                              (it->second.workspace == monWs ||
                               (it->second.scratchpad && g_scratchpadVisible)));
            if (onCurrent) {
                in.targetBorder = it->second.lastRect;
                in.snapBorder = (active == g_dragHwnd) || (g_anims.find(active) != g_anims.end());
                in.isMovingHighlight = (active == g_dragHwnd && !g_dragIsResize) ||
                                       (g_anims.count(active) && g_anims[active].moveTranslucent);
                if (it->second.scratchpad) in.accentKind = BorderAccentKind::Scratchpad;
                else if (it->second.floating) in.accentKind = BorderAccentKind::Floating;
                else in.accentKind = BorderAccentKind::Tiled;

                if (g_cfg.dropPreview && active == g_dragHwnd && !g_dragIsResize &&
                    !it->second.floating && !it->second.scratchpad && it->second.workspace == monWs) {
                    POINT pt{};
                    GetCursorPos(&pt);
                    for (HWND other : g_wsOrder[monWs]) {
                        if (other == active || !IsWindow(other)) continue;
                        auto oit = g_wins.find(other);
                        if (oit == g_wins.end() || oit->second.hiddenByWm) continue;
                        if (PtInRect(&oit->second.lastRect, pt)) {
                            in.dropPreview = oit->second.lastRect;
                            break;
                        }
                    }
                }
            }
        }

        if (g_cfg.wsHud && ((nowSeconds() - mon->overlay->hud.lastTriggerTime) < 1.55) &&
            active && IsWindow(active) && static_cast<int>(mi) == activeMonIdx) {
            wchar_t tbuf[256]{};
            int tlen = GetWindowTextW(active, tbuf, 256);
            if (tlen > 0) in.activeTitle.assign(tbuf, static_cast<size_t>(tlen));
        }

        if (mon->overlay->render(g_cfg, g_cfgVersion, in)) {
            anyNeedsFrames = true;
        }
    }

    g_overlayNeedsFrames = anyNeedsFrames;
}

// ============================================================================
// Console Safe-Exit Handler, Crash Recovery, Autostart Helpers & Entry Point
// ============================================================================

static LONG WINAPI CrashCleanupFilter(EXCEPTION_POINTERS*) {
    if (!g_cleanedUp) {
        removeTrayIcon();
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
    g_hInstRef = hInst;
    g_cfg = loadConfig();
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW mwc{ sizeof(mwc) };
    mwc.lpfnWndProc = MsgWndProc;
    mwc.hInstance = hInst;
    mwc.lpszClassName = L"SuprlandMsgClass";
    RegisterClassExW(&mwc);
    g_msgHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, mwc.lpszClassName, L"SuprlandMsg",
                                WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    g_msgHwndRef = g_msgHwnd;

    syncMonitors(hInst, true);
    bool anyOverlayOk = false;
    for (const auto& m : g_monitors) {
        if (m->overlay && m->overlay->hwnd) anyOverlayOk = true;
    }
    if (!anyOverlayOk && !silent) {
        std::cerr << "[WARN] GPU overlay failed to initialize; tiling will continue without borders.\n";
    }
    addTrayIcon(g_msgHwnd);
    if (!g_trayAdded && !silent) {
        std::cerr << "[WARN] System tray icon could not be registered.\n";
    }

    EnumWindows(enumInitProc, 0);
    for (const auto& m : g_monitors) {
        retileWorkspace(m->activeWs, false, false);
    }
    if (HWND fg = GetForegroundWindow(); fg && g_wins.count(fg)) {
        g_focusedHwnd = fg;
        g_focusedMonIdx = monitorIdxForWindow(fg);
    }
    if (g_cfg.newyearGala) {
        if (GpuOverlay* ov = overlayForMon(primaryMonitorIdx())) ov->triggerCountdown();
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
    removeTrayIcon();
    removeIpcTokenFile();
    for (auto& m : g_monitors) {
        if (m && m->overlay) m->overlay->destroy();
    }
    g_monitors.clear();
    for (int i = 0; i < 40 && g_ipcActiveThreads.load() > 0; ++i) {
        Sleep(25);
    }
    if (hInstMutex) CloseHandle(hInstMutex);
    return 0;
}