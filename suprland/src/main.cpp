#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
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
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <queue>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

constexpr UINT WM_APP_VBLANK = WM_APP + 1;
constexpr UINT WM_APP_HOTKEY = WM_APP + 2;
constexpr UINT WM_APP_EXEC   = WM_APP + 3;

enum class Action : WPARAM {
    FocusLeft = 1, FocusRight, FocusUp, FocusDown,
    SwapLeft, SwapRight, SwapUp, SwapDown,
    GrowSplit, ShrinkSplit,
    ToggleFloat, ToggleScratchpadWindow, ToggleScratchpadOverlay,
    CloseWindow, SpawnTerminal, ReloadConfig, Quit,
    WorkspaceBase = 100, // 100..108 => WS 0..8
    MoveToWsBase  = 200  // 200..208 => Move to WS 0..8
};

enum class WsAnimStyle { Slide, SlideFade, SlideVert, Fade, None };

enum WINDOWCOMPOSITIONATTRIB_LOCAL : int { WCA_CLOAK_LOCAL = 17 };
struct WINDOWCOMPOSITIONATTRIBDATA_LOCAL {
    WINDOWCOMPOSITIONATTRIB_LOCAL Attrib;
    PVOID pvData;
    SIZE_T cbData;
};
using PFN_SetWindowCompositionAttribute = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA_LOCAL*);

// ==================== Helpers & Autostart ====================

static std::filesystem::path getExePath() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(std::wstring(buf, len));
}

static std::string getConfigPath() {
    auto p = getExePath().parent_path() / L"suprland.conf";
    if (std::filesystem::exists(p)) return p.string();
    return "suprland.conf";
}

static bool setAutostart(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enable) {
        std::wstring cmd = L"\"" + getExePath().wstring() + L"\" --silent";
        ok = RegSetValueExW(hKey, L"Suprland", 0, REG_SZ,
                reinterpret_cast<const BYTE*>(cmd.c_str()),
                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    } else {
        LSTATUS st = RegDeleteValueW(hKey, L"Suprland");
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

static std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

static std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

static std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

static std::string trimStr(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

static bool captureRectBGRA(RECT r, std::vector<uint8_t>& outPixels, int& outW, int& outH) {
    outW = static_cast<int>(r.right - r.left);
    outH = static_cast<int>(r.bottom - r.top);
    if (outW <= 0 || outH <= 0) return false;

    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return false;
    HDC memDC = CreateCompatibleDC(screenDC);
    if (!memDC) { ReleaseDC(nullptr, screenDC); return false; }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = outW;
    bmi.bmiHeader.biHeight = -outH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbm = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbm || !bits) {
        if (hbm) DeleteObject(hbm);
        DeleteDC(memDC);
        ReleaseDC(nullptr, screenDC);
        return false;
    }

    HGDIOBJ old = SelectObject(memDC, hbm);
    BOOL ok = BitBlt(memDC, 0, 0, outW, outH, screenDC, r.left, r.top, SRCCOPY);
    if (ok) {
        size_t bytes = static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4;
        outPixels.resize(bytes);
        std::memcpy(outPixels.data(), bits, bytes);
    }

    SelectObject(memDC, old);
    DeleteObject(hbm);
    DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);
    return ok != FALSE;
}

// ==================== Bezier & Config + Window Rules ====================

struct CubicBezier {
    float x1 = 0.05f, y1 = 0.9f, x2 = 0.1f, y2 = 1.05f;

    float sampleX(float t) const {
        float u = 1.0f - t;
        return 3.0f * u * u * t * x1 + 3.0f * u * t * t * x2 + t * t * t;
    }
    float sampleY(float t) const {
        float u = 1.0f - t;
        return 3.0f * u * u * t * y1 + 3.0f * u * t * t * y2 + t * t * t;
    }
    float sampleDerivX(float t) const {
        float u = 1.0f - t;
        return 3.0f * u * u * x1 + 6.0f * u * t * (x2 - x1) + 3.0f * t * t * (1.0f - x2);
    }
    float eval(float x) const {
        if (x <= 0.0f) return 0.0f;
        if (x >= 1.0f) return 1.0f;
        float t = x;
        for (int i = 0; i < 6; ++i) {
            float err = sampleX(t) - x;
            if (std::fabs(err) < 1e-4f) break;
            float d = sampleDerivX(t);
            if (std::fabs(d) < 1e-5f) break;
            t = std::clamp(t - err / d, 0.0f, 1.0f);
        }
        if (std::fabs(sampleX(t) - x) > 1e-3f) {
            float lo = 0.0f, hi = 1.0f;
            t = x;
            for (int i = 0; i < 12; ++i) {
                if (sampleX(t) < x) lo = t;
                else hi = t;
                t = 0.5f * (lo + hi);
            }
        }
        return sampleY(t);
    }
};

struct ColorRGB {
    float r = 0.2f, g = 0.8f, b = 1.0f;
    static ColorRGB fromHex(const std::string& hex) {
        std::string s = hex;
        if (!s.empty() && s[0] == '#') s.erase(0, 1);
        uint32_t v = 0;
        std::stringstream ss;
        ss << std::hex << s;
        ss >> v;
        return { ((v >> 16) & 0xFF) / 255.0f, ((v >> 8) & 0xFF) / 255.0f, (v & 0xFF) / 255.0f };
    }
};

struct WindowRule {
    enum class Field { Proc, Class, Title } field = Field::Proc;
    std::string pattern;
    bool setFloat = false;
    bool setScratchpad = false;
    int targetWorkspace = -1;
    int width = 0, height = 0;

    bool matches(const std::string& proc, const std::string& cls, const std::string& title) const {
        const std::string& hay = (field == Field::Proc) ? proc : (field == Field::Class ? cls : title);
        if (hay.empty() || pattern.empty()) return false;
        try {
            std::regex re(pattern, std::regex_constants::icase);
            return std::regex_search(hay, re);
        } catch (...) {
            return toLowerCopy(hay).find(toLowerCopy(pattern)) != std::string::npos;
        }
    }
};

struct WMConfig {
    int gapsIn = 8;
    int gapsOut = 14;
    int barTop = 0;
    int barBottom = 0;
    float borderSize = 3.0f;
    float borderRadius = 10.0f;
    float animMs = 240.0f;
    bool animateWindows = true;
    CubicBezier bezier{};

    WsAnimStyle wsAnim = WsAnimStyle::Slide;
    float wsAnimMs = 260.0f;
    CubicBezier wsBezier{ 0.05f, 0.9f, 0.1f, 1.05f };

    ColorRGB colActive1 = ColorRGB::fromHex("33CCFF");
    ColorRGB colActive2 = ColorRGB::fromHex("00FF99");
    float gradientSpeed = 1.6f;
    std::wstring terminal = L"wt.exe";
    std::vector<WindowRule> rules;

    static void parseRule(const std::string& raw, std::vector<WindowRule>& out) {
        auto comma = raw.find(',');
        if (comma == std::string::npos) return;
        std::string action = trimStr(raw.substr(0, comma));
        std::string selector = trimStr(raw.substr(comma + 1));

        WindowRule r;
        if (selector.rfind("proc:", 0) == 0) { r.field = WindowRule::Field::Proc; r.pattern = trimStr(selector.substr(5)); }
        else if (selector.rfind("class:", 0) == 0) { r.field = WindowRule::Field::Class; r.pattern = trimStr(selector.substr(6)); }
        else if (selector.rfind("title:", 0) == 0) { r.field = WindowRule::Field::Title; r.pattern = trimStr(selector.substr(6)); }
        else { r.field = WindowRule::Field::Proc; r.pattern = selector; }

        std::string actLow = toLowerCopy(action);
        if (actLow == "float") r.setFloat = true;
        else if (actLow == "scratchpad" || actLow == "special") r.setScratchpad = true;
        else if (actLow.rfind("workspace", 0) == 0) {
            int ws = std::atoi(actLow.c_str() + 9);
            if (ws >= 1 && ws <= 9) r.targetWorkspace = ws - 1;
        } else if (actLow.rfind("size", 0) == 0) {
            std::istringstream iss(actLow.substr(4));
            if ((iss >> r.width >> r.height) && r.width >= 160 && r.height >= 100) r.setFloat = true;
        }
        if (!r.pattern.empty()) out.push_back(std::move(r));
    }

    bool load(const std::string& path) {
        std::ifstream file(path);
        if (!file.is_open()) return false;

        std::vector<WindowRule> parsedRules;
        std::string line;
        while (std::getline(file, line)) {
            auto hash = line.find('#');
            if (hash != std::string::npos) line = line.substr(0, hash);
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;

            std::string key = trimStr(line.substr(0, eq));
            std::string val = trimStr(line.substr(eq + 1));

            try {
                if (key == "gaps_in") gapsIn = std::stoi(val);
                else if (key == "gaps_out") gapsOut = std::stoi(val);
                else if (key == "bar_top") barTop = std::stoi(val);
                else if (key == "bar_bottom") barBottom = std::stoi(val);
                else if (key == "border_size") borderSize = std::stof(val);
                else if (key == "border_radius") borderRadius = std::stof(val);
                else if (key == "anim_ms") animMs = (std::max<float>)(1.0f, std::stof(val));
                else if (key == "animate_windows") animateWindows = (val == "1" || val == "true");
                else if (key == "ws_anim_ms") wsAnimMs = (std::max<float>)(1.0f, std::stof(val));
                else if (key == "ws_anim") {
                    std::string v = toLowerCopy(val);
                    if (v == "slide") wsAnim = WsAnimStyle::Slide;
                    else if (v == "slidefade") wsAnim = WsAnimStyle::SlideFade;
                    else if (v == "slidevert") wsAnim = WsAnimStyle::SlideVert;
                    else if (v == "fade") wsAnim = WsAnimStyle::Fade;
                    else wsAnim = WsAnimStyle::None;
                }
                else if (key == "gradient_speed") gradientSpeed = std::stof(val);
                else if (key == "col_active_1") colActive1 = ColorRGB::fromHex(val);
                else if (key == "col_active_2") colActive2 = ColorRGB::fromHex(val);
                else if (key == "terminal") terminal = utf8ToWide(val);
                else if (key == "windowrule") parseRule(val, parsedRules);
                else if (key == "bezier") {
                    std::replace(val.begin(), val.end(), ',', ' ');
                    std::istringstream iss(val);
                    iss >> bezier.x1 >> bezier.y1 >> bezier.x2 >> bezier.y2;
                }
                else if (key == "ws_bezier") {
                    std::replace(val.begin(), val.end(), ',', ' ');
                    std::istringstream iss(val);
                    iss >> wsBezier.x1 >> wsBezier.y1 >> wsBezier.x2 >> wsBezier.y2;
                }
            } catch (...) {}
        }
        rules = std::move(parsedRules);
        return true;
    }
};

// ==================== Dwindle BSP Layout Engine ====================

struct BspNode {
    HWND hwnd = nullptr;
    bool splitVertical = true;
    float ratio = 0.5f;
    RECT lastRect{};
    std::unique_ptr<BspNode> first;
    std::unique_ptr<BspNode> second;
    bool isLeaf() const { return hwnd != nullptr; }
};

class BspTree {
public:
    std::unique_ptr<BspNode> root;

    bool contains(HWND hwnd) const { return findNode(root.get(), hwnd) != nullptr; }
    void collectWindows(std::vector<HWND>& out) const { collectRec(root.get(), out); }

    void insert(HWND newHwnd, HWND focusHwnd) {
        if (!newHwnd || contains(newHwnd)) return;
        if (!root) {
            root = std::make_unique<BspNode>();
            root->hwnd = newHwnd;
            return;
        }
        BspNode* target = focusHwnd ? findNode(root.get(), focusHwnd) : nullptr;
        int depth = 0;
        if (!target) {
            auto [leaf, d] = findShallowestLeaf(root.get());
            target = leaf;
            depth = d;
        }
        if (!target) return;

        int w = target->lastRect.right - target->lastRect.left;
        int h = target->lastRect.bottom - target->lastRect.top;

        auto leftChild = std::make_unique<BspNode>();
        leftChild->hwnd = target->hwnd;
        auto rightChild = std::make_unique<BspNode>();
        rightChild->hwnd = newHwnd;

        target->hwnd = nullptr;
        target->splitVertical = (w > 0 && h > 0) ? (w >= h) : (depth % 2 == 0);
        target->ratio = 0.5f;
        target->first = std::move(leftChild);
        target->second = std::move(rightChild);
    }

    bool remove(HWND target) { return removeRec(root, target); }

    void swap(HWND a, HWND b) {
        BspNode* na = findNode(root.get(), a);
        BspNode* nb = findNode(root.get(), b);
        if (na && nb) std::swap(na->hwnd, nb->hwnd);
    }

    void adjustSplitRatio(HWND focused, float delta) {
        BspNode* parent = findParent(root.get(), focused);
        if (parent) parent->ratio = std::clamp(parent->ratio + delta, 0.15f, 0.85f);
    }

    void computeLayout(RECT workArea, int gapsIn, int gapsOut, std::unordered_map<HWND, RECT>& outRects) {
        if (!root) return;
        RECT padded{
            workArea.left + gapsOut, workArea.top + gapsOut,
            workArea.right - gapsOut, workArea.bottom - gapsOut
        };
        if (padded.right - padded.left < 200 || padded.bottom - padded.top < 150) return;
        layoutRec(root.get(), padded, gapsIn, outRects);
    }

    HWND findNeighbor(HWND current, int dx, int dy) const {
        const BspNode* cur = findNode(root.get(), current);
        if (!cur) return nullptr;
        float cx = 0.5f * (cur->lastRect.left + cur->lastRect.right);
        float cy = 0.5f * (cur->lastRect.top + cur->lastRect.bottom);

        std::vector<HWND> all;
        collectWindows(all);
        HWND best = nullptr;
        float bestScore = 1e9f;

        for (HWND h : all) {
            if (h == current) continue;
            const BspNode* n = findNode(root.get(), h);
            if (!n) continue;
            float nx = 0.5f * (n->lastRect.left + n->lastRect.right);
            float ny = 0.5f * (n->lastRect.top + n->lastRect.bottom);
            float vx = nx - cx, vy = ny - cy;
            float proj = vx * dx + vy * dy;
            if (proj <= 1.0f) continue;
            float perp = std::fabs(vx * dy - vy * dx);
            float score = proj + perp * 2.5f;
            if (score < bestScore) { bestScore = score; best = h; }
        }
        return best;
    }

private:
    static BspNode* findNode(BspNode* node, HWND hwnd) {
        if (!node) return nullptr;
        if (node->isLeaf()) return node->hwnd == hwnd ? node : nullptr;
        if (auto* r = findNode(node->first.get(), hwnd)) return r;
        return findNode(node->second.get(), hwnd);
    }
    static BspNode* findParent(BspNode* node, HWND hwnd) {
        if (!node || node->isLeaf()) return nullptr;
        if ((node->first && node->first->isLeaf() && node->first->hwnd == hwnd) ||
            (node->second && node->second->isLeaf() && node->second->hwnd == hwnd)) return node;
        if (auto* r = findParent(node->first.get(), hwnd)) return r;
        return findParent(node->second.get(), hwnd);
    }
    static std::pair<BspNode*, int> findShallowestLeaf(BspNode* node) {
        if (!node) return { nullptr, 0 };
        std::queue<std::pair<BspNode*, int>> q;
        q.push({ node, 0 });
        while (!q.empty()) {
            auto [cur, depth] = q.front();
            q.pop();
            if (cur->isLeaf()) return { cur, depth };
            if (cur->first) q.push({ cur->first.get(), depth + 1 });
            if (cur->second) q.push({ cur->second.get(), depth + 1 });
        }
        return { nullptr, 0 };
    }
    static void collectRec(const BspNode* node, std::vector<HWND>& out) {
        if (!node) return;
        if (node->isLeaf()) { out.push_back(node->hwnd); return; }
        collectRec(node->first.get(), out);
        collectRec(node->second.get(), out);
    }
    static bool removeRec(std::unique_ptr<BspNode>& node, HWND target) {
        if (!node) return false;
        if (node->isLeaf()) {
            if (node->hwnd == target) { node.reset(); return true; }
            return false;
        }
        if (node->first && node->first->isLeaf() && node->first->hwnd == target) {
            node = std::move(node->second); return true;
        }
        if (node->second && node->second->isLeaf() && node->second->hwnd == target) {
            node = std::move(node->first); return true;
        }
        return removeRec(node->first, target) || removeRec(node->second, target);
    }
    static void layoutRec(BspNode* node, RECT area, int gapsIn, std::unordered_map<HWND, RECT>& outRects) {
        if (!node) return;
        node->lastRect = area;
        if (node->isLeaf()) {
            if (area.right - area.left < 160) area.right = area.left + 160;
            if (area.bottom - area.top < 100) area.bottom = area.top + 100;
            outRects[node->hwnd] = area;
            return;
        }
        LONG halfGap = gapsIn / 2;
        RECT r1 = area, r2 = area;
        if (node->splitVertical) {
            LONG splitX = area.left + static_cast<LONG>((area.right - area.left) * node->ratio);
            r1.right = (std::max<LONG>)(area.left + 160, splitX - halfGap);
            r2.left = (std::min<LONG>)(area.right - 160, splitX + (gapsIn - halfGap));
        } else {
            LONG splitY = area.top + static_cast<LONG>((area.bottom - area.top) * node->ratio);
            r1.bottom = (std::max<LONG>)(area.top + 100, splitY - halfGap);
            r2.top = (std::min<LONG>)(area.bottom - 100, splitY + (gapsIn - halfGap));
        }
        layoutRec(node->first.get(), r1, gapsIn, outRects);
        layoutRec(node->second.get(), r2, gapsIn, outRects);
    }
};

// ==================== DirectComposition GPU Overlay (Borders + Workspace Slide) ====================

class GpuBorderOverlay {
public:
    ~GpuBorderOverlay() { stop(); }

    void start(std::function<void()> onVBlankCallback) {
        onVBlank_ = std::move(onVBlankCallback);
        running_ = true;
        thread_ = std::thread(&GpuBorderOverlay::renderLoop, this);
    }
    void stop() {
        running_ = false;
        if (thread_.joinable()) thread_.join();
    }
    HWND getHwnd() const { return hwnd_.load(); }

    void updateConfig(const WMConfig& cfg) {
        std::lock_guard<std::mutex> lock(mtx_);
        cfg_ = cfg;
        configDirty_ = true;
    }

    void startWorkspaceTransition(std::vector<uint8_t>&& pixels, int w, int h, RECT workArea,
                                  int dir, std::chrono::steady_clock::time_point startTime) {
        std::lock_guard<std::mutex> lock(mtx_);
        wsPendingPixels_ = std::move(pixels);
        wsSnapW_ = w;
        wsSnapH_ = h;
        wsWorkArea_ = workArea;
        wsDir_ = dir;
        wsStart_ = startTime;
        wsUploadPending_ = true;
        wsActive_ = true;
    }

    void setTargetRect(bool visible, RECT rect, bool instant = false) {
        std::lock_guard<std::mutex> lock(mtx_);
        auto now = std::chrono::steady_clock::now();
        if (!visible) { visible_ = false; return; }
        FloatRect next{
            static_cast<float>(rect.left), static_cast<float>(rect.top),
            static_cast<float>(rect.right), static_cast<float>(rect.bottom)
        };
        if (!visible_ || !hasInit_ || instant) {
            curRect_ = startRect_ = targetRect_ = next;
            animStart_ = now;
            visible_ = hasInit_ = true;
            return;
        }
        if (std::fabs(next.l - targetRect_.l) > 0.5f || std::fabs(next.t - targetRect_.t) > 0.5f ||
            std::fabs(next.r - targetRect_.r) > 0.5f || std::fabs(next.b - targetRect_.b) > 0.5f) {
            startRect_ = curRect_;
            targetRect_ = next;
            animStart_ = now;
        }
        visible_ = true;
    }

private:
    struct FloatRect { float l, t, r, b; };
    static LRESULT CALLBACK OverlayWndProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

    bool initGraphics(int vx, int vy, int vw, int vh) {
        if (vw <= 0 || vh <= 0) return false;
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = OverlayWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Suprland_DCompOverlay";
        RegisterClassExW(&wc);

        HWND h = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP |
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            wc.lpszClassName, L"", WS_POPUP, vx, vy, vw, vh,
            nullptr, nullptr, wc.hInstance, nullptr);
        if (!h) return false;
        hwnd_ = h;
        ShowWindow(h, SW_SHOWNOACTIVATE);

        D3D_FEATURE_LEVEL fl;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d3dDevice_, &fl, nullptr))) return false;

        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(d3dDevice_.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return false;

        DXGI_SWAP_CHAIN_DESC1 scDesc{};
        scDesc.Width = static_cast<UINT>(vw);
        scDesc.Height = static_cast<UINT>(vh);
        scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scDesc.SampleDesc.Count = 1;
        scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scDesc.BufferCount = 2;
        scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(factory->CreateSwapChainForComposition(d3dDevice_.Get(), &scDesc, nullptr, &swapChain_))) return false;

        ComPtr<ID2D1Factory1> d2dFactory;
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&d2dFactory)))) return false;
        if (FAILED(d2dFactory->CreateDevice(dxgiDevice.Get(), &d2dDevice_))) return false;
        if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dCtx_))) return false;

        ComPtr<IDXGISurface> backBuffer;
        if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) return false;
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        if (FAILED(d2dCtx_->CreateBitmapFromDxgiSurface(backBuffer.Get(), &bp, &targetBmp_))) return false;
        d2dCtx_->SetTarget(targetBmp_.Get());
        d2dCtx_->SetDpi(96.0f, 96.0f);

        if (FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice_))) ||
            FAILED(dcompDevice_->CreateTargetForHwnd(h, TRUE, &dcompTarget_)) ||
            FAILED(dcompDevice_->CreateVisual(&dcompVisual_)) ||
            FAILED(dcompVisual_->SetContent(swapChain_.Get())) ||
            FAILED(dcompTarget_->SetRoot(dcompVisual_.Get())) ||
            FAILED(dcompDevice_->Commit())) return false;

        rebuildBrushes(cfg_);
        return true;
    }

    void rebuildBrushes(const WMConfig& c) {
        if (!d2dCtx_) return;
        D2D1_GRADIENT_STOP stops[2] = {
            { 0.0f, D2D1::ColorF(c.colActive1.r, c.colActive1.g, c.colActive1.b, 1.0f) },
            { 1.0f, D2D1::ColorF(c.colActive2.r, c.colActive2.g, c.colActive2.b, 1.0f) }
        };
        ComPtr<ID2D1GradientStopCollection> col;
        if (SUCCEEDED(d2dCtx_->CreateGradientStopCollection(stops, 2, &col))) {
            d2dCtx_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(100, 100)),
                col.Get(), &gradBrush_);
        }
        D2D1_GRADIENT_STOP glowStops[2] = {
            { 0.0f, D2D1::ColorF(c.colActive1.r, c.colActive1.g, c.colActive1.b, 0.22f) },
            { 1.0f, D2D1::ColorF(c.colActive2.r, c.colActive2.g, c.colActive2.b, 0.22f) }
        };
        ComPtr<ID2D1GradientStopCollection> glowCol;
        if (SUCCEEDED(d2dCtx_->CreateGradientStopCollection(glowStops, 2, &glowCol))) {
            d2dCtx_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(100, 100)),
                glowCol.Get(), &glowBrush_);
        }
    }

    void renderLoop() {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (!initGraphics(vx, vy, vw, vh)) return;

        auto t0 = std::chrono::steady_clock::now();
        while (running_) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }

            WMConfig cfgCopy;
            bool vis = false, needBrush = false;
            bool wsActive = false, uploadSnap = false;
            std::vector<uint8_t> snapPixels;
            int snapW = 0, snapH = 0, wsDir = 1;
            RECT wsWa{};
            float wsProgress = 1.0f;
            FloatRect drawRect{};

            auto now = std::chrono::steady_clock::now();
            float elapsedSec = std::chrono::duration<float>(now - t0).count();

            {
                std::lock_guard<std::mutex> lock(mtx_);
                cfgCopy = cfg_;
                if (configDirty_) { needBrush = true; configDirty_ = false; }

                if (wsUploadPending_) {
                    snapPixels = std::move(wsPendingPixels_);
                    snapW = wsSnapW_;
                    snapH = wsSnapH_;
                    wsUploadPending_ = false;
                    uploadSnap = true;
                }
                if (wsActive_) {
                    float dtMs = std::chrono::duration<float, std::milli>(now - wsStart_).count();
                    wsProgress = std::clamp(dtMs / cfg_.wsAnimMs, 0.0f, 1.0f);
                    wsWa = wsWorkArea_;
                    wsDir = wsDir_;
                    if (wsProgress >= 1.0f) {
                        wsActive_ = false;
                        wsActive = false;
                    } else {
                        wsActive = true;
                    }
                }

                vis = visible_;
                if (vis) {
                    float dtMs = std::chrono::duration<float, std::milli>(now - animStart_).count();
                    float k = cfg_.bezier.eval(std::clamp(dtMs / cfg_.animMs, 0.0f, 1.0f));
                    curRect_.l = startRect_.l + (targetRect_.l - startRect_.l) * k;
                    curRect_.t = startRect_.t + (targetRect_.t - startRect_.t) * k;
                    curRect_.r = startRect_.r + (targetRect_.r - startRect_.r) * k;
                    curRect_.b = startRect_.b + (targetRect_.b - startRect_.b) * k;
                    drawRect = curRect_;
                }
            }

            if (needBrush) rebuildBrushes(cfgCopy);
            if (uploadSnap && snapW > 0 && snapH > 0 && !snapPixels.empty()) {
                D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                    96.0f, 96.0f);
                d2dCtx_->CreateBitmap(
                    D2D1::SizeU(static_cast<UINT32>(snapW), static_cast<UINT32>(snapH)),
                    snapPixels.data(),
                    static_cast<UINT32>(snapW * 4),
                    &props,
                    wsSnapBmp_.ReleaseAndGetAddressOf());
            }

            d2dCtx_->BeginDraw();
            d2dCtx_->Clear(D2D1::ColorF(0, 0, 0, 0));

            // 1. Active window glowing gradient border
            if (vis && gradBrush_ && (drawRect.r - drawRect.l) > 8.0f && (drawRect.b - drawRect.t) > 8.0f) {
                if (wsActive) {
                    D2D1_RECT_F clipR = D2D1::RectF(
                        static_cast<float>(wsWa.left - vx), static_cast<float>(wsWa.top - vy),
                        static_cast<float>(wsWa.right - vx), static_cast<float>(wsWa.bottom - vy));
                    d2dCtx_->PushAxisAlignedClip(&clipR, D2D1_ANTIALIAS_MODE_ALIASED);
                }

                float halfB = cfgCopy.borderSize * 0.5f;
                D2D1_RECT_F r = D2D1::RectF(
                    drawRect.l - vx - halfB, drawRect.t - vy - halfB,
                    drawRect.r - vx + halfB, drawRect.b - vy + halfB);
                float cx = 0.5f * (r.left + r.right), cy = 0.5f * (r.top + r.bottom);
                float rad = 0.5f * std::hypot(r.right - r.left, r.bottom - r.top);
                float angle = elapsedSec * cfgCopy.gradientSpeed;
                auto p1 = D2D1::Point2F(cx - std::cos(angle) * rad, cy - std::sin(angle) * rad);
                auto p2 = D2D1::Point2F(cx + std::cos(angle) * rad, cy + std::sin(angle) * rad);
                gradBrush_->SetStartPoint(p1);
                gradBrush_->SetEndPoint(p2);
                D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, cfgCopy.borderRadius, cfgCopy.borderRadius);
                if (glowBrush_) {
                    glowBrush_->SetStartPoint(p1);
                    glowBrush_->SetEndPoint(p2);
                    d2dCtx_->DrawRoundedRectangle(rr, glowBrush_.Get(), cfgCopy.borderSize + 7.0f);
                }
                d2dCtx_->DrawRoundedRectangle(rr, gradBrush_.Get(), cfgCopy.borderSize);

                if (wsActive) d2dCtx_->PopAxisAlignedClip();
            }

            // 2. Outgoing workspace GPU snapshot sliding out cleanly
            if (wsActive && wsSnapBmp_ && cfgCopy.wsAnim != WsAnimStyle::None) {
                float k = cfgCopy.wsBezier.eval(wsProgress);
                float w = static_cast<float>(wsWa.right - wsWa.left);
                float h = static_cast<float>(wsWa.bottom - wsWa.top);
                float bx = static_cast<float>(wsWa.left - vx);
                float by = static_cast<float>(wsWa.top - vy);

                D2D1_RECT_F clipR = D2D1::RectF(bx, by, bx + w, by + h);
                d2dCtx_->PushAxisAlignedClip(&clipR, D2D1_ANTIALIAS_MODE_ALIASED);

                float offX = 0.0f, offY = 0.0f, opacity = 1.0f, scale = 1.0f;
                switch (cfgCopy.wsAnim) {
                    case WsAnimStyle::Slide:
                        offX = -static_cast<float>(wsDir) * w * k;
                        break;
                    case WsAnimStyle::SlideFade:
                        offX = -static_cast<float>(wsDir) * (w * 0.25f) * k;
                        opacity = std::clamp(1.0f - wsProgress, 0.0f, 1.0f);
                        scale = 1.0f - 0.04f * std::clamp(k, 0.0f, 1.1f);
                        break;
                    case WsAnimStyle::SlideVert:
                        offY = -static_cast<float>(wsDir) * h * k;
                        break;
                    case WsAnimStyle::Fade:
                        opacity = std::clamp(1.0f - wsProgress, 0.0f, 1.0f);
                        break;
                    default: break;
                }

                float cx = bx + w * 0.5f + offX;
                float cy = by + h * 0.5f + offY;
                float sw = w * scale * 0.5f;
                float sh = h * scale * 0.5f;
                D2D1_RECT_F dstR = D2D1::RectF(cx - sw, cy - sh, cx + sw, cy + sh);

                d2dCtx_->DrawBitmap(wsSnapBmp_.Get(), &dstR, opacity, D2D1_INTERPOLATION_MODE_LINEAR, nullptr);
                d2dCtx_->PopAxisAlignedClip();
            }

            d2dCtx_->EndDraw();
            swapChain_->Present(0, 0);
            if (onVBlank_) onVBlank_();
            DwmFlush();
        }
        if (HWND h = hwnd_.exchange(nullptr)) DestroyWindow(h);
    }

    std::atomic<bool> running_{false};
    std::atomic<HWND> hwnd_{nullptr};
    std::thread thread_;
    std::function<void()> onVBlank_;
    std::mutex mtx_;
    WMConfig cfg_;
    bool configDirty_ = false, visible_ = false, hasInit_ = false;
    FloatRect curRect_{}, startRect_{}, targetRect_{};
    std::chrono::steady_clock::time_point animStart_{};

    bool wsActive_ = false;
    bool wsUploadPending_ = false;
    std::vector<uint8_t> wsPendingPixels_;
    int wsSnapW_ = 0, wsSnapH_ = 0, wsDir_ = 1;
    RECT wsWorkArea_{};
    std::chrono::steady_clock::time_point wsStart_{};

    ComPtr<ID3D11Device> d3dDevice_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID2D1Device> d2dDevice_;
    ComPtr<ID2D1DeviceContext> d2dCtx_;
    ComPtr<ID2D1Bitmap1> targetBmp_;
    ComPtr<ID2D1Bitmap1> wsSnapBmp_;
    ComPtr<IDCompositionDevice> dcompDevice_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> dcompVisual_;
    ComPtr<ID2D1LinearGradientBrush> gradBrush_, glowBrush_;
};

// ==================== WebSocket IPC Server (Zebar + suprctl) ====================

class IpcServer {
public:
    using Handler = std::function<std::string(const std::string& msg)>;
    ~IpcServer() { stop(); }

    bool start(Handler handler, uint16_t port = 6123) {
        handler_ = std::move(handler);
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsaInit_ = true;

        listenSock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listenSock_ == INVALID_SOCKET) return false;
        int opt = 1;
        setsockopt(listenSock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (bind(listenSock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
            listen(listenSock_, SOMAXCONN) == SOCKET_ERROR) {
            closesocket(listenSock_);
            listenSock_ = INVALID_SOCKET;
            return false;
        }
        running_ = true;
        acceptThread_ = std::thread(&IpcServer::acceptLoop, this);
        return true;
    }

    void stop() {
        running_ = false;
        if (listenSock_ != INVALID_SOCKET) { closesocket(listenSock_); listenSock_ = INVALID_SOCKET; }
        {
            std::lock_guard<std::mutex> lock(clientsMtx_);
            for (auto& c : clients_) {
                if (c->sock != INVALID_SOCKET) {
                    shutdown(c->sock, SD_BOTH);
                    closesocket(c->sock);
                    c->sock = INVALID_SOCKET;
                }
            }
        }
        if (acceptThread_.joinable()) acceptThread_.join();
        if (wsaInit_) { WSACleanup(); wsaInit_ = false; }
    }

    void broadcast(const std::string& payload) {
        std::lock_guard<std::mutex> lock(clientsMtx_);
        for (auto& c : clients_) {
            if (c->sock != INVALID_SOCKET) {
                std::lock_guard<std::mutex> slock(c->sendMtx);
                sendWsFrame(c->sock, 0x1, payload);
            }
        }
    }

private:
    struct Client {
        SOCKET sock = INVALID_SOCKET;
        std::mutex sendMtx;
    };

    static std::string base64Encode(const uint8_t* data, size_t len) {
        static constexpr char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        for (size_t i = 0; i < len; i += 3) {
            uint32_t v = static_cast<uint32_t>(data[i]) << 16;
            if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
            if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
            out.push_back(tbl[(v >> 18) & 0x3F]);
            out.push_back(tbl[(v >> 12) & 0x3F]);
            out.push_back((i + 1 < len) ? tbl[(v >> 6) & 0x3F] : '=');
            out.push_back((i + 2 < len) ? tbl[v & 0x3F] : '=');
        }
        return out;
    }

    static std::string computeWsAccept(const std::string& key) {
        std::string combined = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        uint8_t digest[20]{};
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) == 0) {
            if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
                BCryptHashData(hash, reinterpret_cast<PUCHAR>(combined.data()), static_cast<ULONG>(combined.size()), 0);
                BCryptFinishHash(hash, digest, sizeof(digest), 0);
                BCryptDestroyHash(hash);
            }
            BCryptCloseAlgorithmProvider(alg, 0);
        }
        return base64Encode(digest, sizeof(digest));
    }

    static bool recvExact(SOCKET s, void* buf, size_t n) {
        char* p = static_cast<char*>(buf);
        size_t got = 0;
        while (got < n) {
            int r = recv(s, p + got, static_cast<int>(n - got), 0);
            if (r <= 0) return false;
            got += static_cast<size_t>(r);
        }
        return true;
    }

    static bool sendAll(SOCKET s, const char* data, size_t len) {
        size_t sent = 0;
        while (sent < len) {
            int r = send(s, data + sent, static_cast<int>(len - sent), 0);
            if (r <= 0) return false;
            sent += static_cast<size_t>(r);
        }
        return true;
    }

    static bool sendWsFrame(SOCKET s, uint8_t opcode, const std::string& payload) {
        std::string hdr;
        hdr.push_back(static_cast<char>(0x80 | (opcode & 0x0F)));
        size_t len = payload.size();
        if (len < 126) hdr.push_back(static_cast<char>(len));
        else if (len <= 0xFFFF) {
            hdr.push_back(static_cast<char>(126));
            hdr.push_back(static_cast<char>((len >> 8) & 0xFF));
            hdr.push_back(static_cast<char>(len & 0xFF));
        } else {
            hdr.push_back(static_cast<char>(127));
            uint64_t ulen = len;
            for (int i = 7; i >= 0; --i) hdr.push_back(static_cast<char>((ulen >> (i * 8)) & 0xFF));
        }
        return sendAll(s, hdr.data(), hdr.size()) && (payload.empty() || sendAll(s, payload.data(), payload.size()));
    }

    static bool performHandshake(SOCKET s) {
        std::string req;
        char ch[512];
        while (req.find("\r\n\r\n") == std::string::npos && req.size() < 8192) {
            int r = recv(s, ch, sizeof(ch), 0);
            if (r <= 0) return false;
            req.append(ch, r);
        }
        std::string lower = toLowerCopy(req);
        auto pos = lower.find("sec-websocket-key:");
        if (pos == std::string::npos) return false;
        pos += 18;
        auto end = req.find("\r\n", pos);
        if (end == std::string::npos) return false;
        std::string key = trimStr(req.substr(pos, end - pos));
        std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                           computeWsAccept(key) + "\r\n\r\n";
        return sendAll(s, resp.data(), resp.size());
    }

    void acceptLoop() {
        while (running_) {
            SOCKET cs = accept(listenSock_, nullptr, nullptr);
            if (cs == INVALID_SOCKET) { if (!running_) break; continue; }
            auto client = std::make_shared<Client>();
            client->sock = cs;
            { std::lock_guard<std::mutex> lock(clientsMtx_); clients_.push_back(client); }
            std::thread(&IpcServer::clientLoop, this, client).detach();
        }
    }

    void clientLoop(std::shared_ptr<Client> client) {
        SOCKET s = client->sock;
        if (performHandshake(s)) {
            while (running_) {
                uint8_t h[2]{};
                if (!recvExact(s, h, 2)) break;
                uint8_t opcode = h[0] & 0x0F;
                bool masked = (h[1] & 0x80) != 0;
                uint64_t len = h[1] & 0x7F;
                if (len == 126) {
                    uint8_t ext[2]{};
                    if (!recvExact(s, ext, 2)) break;
                    len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
                } else if (len == 127) {
                    uint8_t ext[8]{};
                    if (!recvExact(s, ext, 8)) break;
                    len = 0;
                    for (int i = 0; i < 8; ++i) len = (len << 8) | ext[i];
                }
                if (len > 1024 * 1024) break;
                uint8_t maskKey[4]{};
                if (masked && !recvExact(s, maskKey, 4)) break;
                std::string payload(static_cast<size_t>(len), '\0');
                if (len > 0 && !recvExact(s, payload.data(), static_cast<size_t>(len))) break;
                if (masked) {
                    for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= static_cast<char>(maskKey[i % 4]);
                }
                if (opcode == 0x8) break;
                if (opcode == 0x9) { std::lock_guard<std::mutex> sl(client->sendMtx); sendWsFrame(s, 0xA, payload); continue; }
                if (opcode == 0x1 && handler_) {
                    std::string reply = handler_(payload);
                    if (!reply.empty()) { std::lock_guard<std::mutex> sl(client->sendMtx); sendWsFrame(s, 0x1, reply); }
                }
            }
        }
        std::lock_guard<std::mutex> lock(clientsMtx_);
        if (client->sock != INVALID_SOCKET) { closesocket(client->sock); client->sock = INVALID_SOCKET; }
        clients_.erase(std::remove(clients_.begin(), clients_.end(), client), clients_.end());
    }

    Handler handler_;
    SOCKET listenSock_ = INVALID_SOCKET;
    bool wsaInit_ = false;
    std::atomic<bool> running_{false};
    std::thread acceptThread_;
    std::mutex clientsMtx_;
    std::vector<std::shared_ptr<Client>> clients_;
};

// ==================== Main Window Manager ====================

struct WindowAnim {
    RECT start{}, target{};
    std::chrono::steady_clock::time_point startTime{};
};

struct WsSlideState {
    bool active = false;
    int dir = 1;
    RECT workArea{};
    WsAnimStyle style = WsAnimStyle::Slide;
    std::chrono::steady_clock::time_point startTime{};
    std::vector<std::pair<HWND, RECT>> targets;
};

struct Workspace {
    BspTree tree;
    std::unordered_set<HWND> floating;
    HWND lastFocused = nullptr;
};

class WindowManager {
public:
    static WindowManager& instance() { static WindowManager wm; return wm; }

    bool init(bool silentMode) {
        mainThreadId_ = GetCurrentThreadId();
        configPath_ = getConfigPath();
        config_.load(configPath_);
        overlay_.updateConfig(config_);

        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            auto* self = reinterpret_cast<WindowManager*>(lp);
            if (self->isManageable(h)) self->admitNewWindow(h, true);
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));

        installHooks();

        bool ipcOk = ipc_.start([this](const std::string& msg) { return handleIpc(msg); }, 6123);
        overlay_.start([this]() {
            if (animActive_.load(std::memory_order_relaxed) && !vblankPending_.exchange(true)) {
                PostThreadMessageW(mainThreadId_, WM_APP_VBLANK, 0, 0);
            }
        });

        applyLayout(false);
        syncActiveBorder();

        if (!silentMode) {
            std::cout << "[sꓵprland] Running! " << (ipcOk ? "IPC ws://127.0.0.1:6123" : "Port 6123 busy") << "\n"
                      << "  Alt + Enter             : Terminal (" << wideToUtf8(config_.terminal) << ")\n"
                      << "  Alt + H/J/K/L           : Focus\n"
                      << "  Alt + Shift + H/J/K/L   : Swap\n"
                      << "  Alt + [ / ]             : Shrink / Grow Split\n"
                      << "  Alt + 1..9              : Switch Workspace (Hyprland Slide)\n"
                      << "  Alt + Shift + 1..9      : Move Window & Follow\n"
                      << "  Alt + F                 : Toggle Floating\n"
                      << "  Alt + S                 : Send/Remove Window to Scratchpad\n"
                      << "  Alt + Shift + S / Alt+` : Toggle Scratchpad Overlay\n"
                      << "  Alt + Q                 : Close Window\n"
                      << "  Alt + R                 : Reload suprland.conf\n"
                      << "  Alt + Shift + E         : Clean Exit\n";
        }
        return true;
    }

    void run() {
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_APP_VBLANK) {
                vblankPending_ = false;
                tickWorkspaceSlide();
                tickWindowAnimations();
                syncActiveBorder();
                if (!wsSlide_.active && activeAnims_.empty()) {
                    animActive_.store(false, std::memory_order_relaxed);
                }
            } else if (msg.message == WM_APP_HOTKEY) {
                handleAction(static_cast<Action>(msg.wParam), static_cast<int>(msg.lParam));
            } else if (msg.message == WM_APP_EXEC) {
                auto* cmd = reinterpret_cast<std::wstring*>(msg.wParam);
                if (cmd) {
                    std::wstring c = *cmd;
                    delete cmd;
                    std::thread([c]() {
                        ShellExecuteW(nullptr, L"open", c.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }).detach();
                }
            } else {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }

    void shutdown() {
        if (shuttingDown_.exchange(true)) return;
        finishWorkspaceSlideImmediate();
        ipc_.stop();
        overlay_.stop();
        if (kbHook_) { UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
        for (auto h : eventHooks_) { if (h) UnhookWinEvent(h); }
        eventHooks_.clear();

        std::lock_guard<std::mutex> lock(stateMtx_);
        for (HWND h : cloakedByUs_) setWindowCloak(h, false);
        cloakedByUs_.clear();
        for (HWND h : hiddenByUs_) if (IsWindow(h)) ShowWindowAsync(h, SW_SHOWNA);
        hiddenByUs_.clear();
        for (auto& ws : workspaces_) {
            std::vector<HWND> wins;
            ws.tree.collectWindows(wins);
            for (HWND h : wins) { setWindowCloak(h, false); if (IsWindow(h)) ShowWindowAsync(h, SW_SHOWNA); }
            for (HWND h : ws.floating) { setWindowCloak(h, false); if (IsWindow(h)) ShowWindowAsync(h, SW_SHOWNA); }
        }
        for (HWND h : scratchpad_) { setWindowCloak(h, false); if (IsWindow(h)) ShowWindowAsync(h, SW_SHOWNA); }
    }

private:
    static bool setWindowCloak(HWND h, bool cloak) {
        if (!IsWindow(h)) return false;
        static auto pSetWCA = reinterpret_cast<PFN_SetWindowCompositionAttribute>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
        if (!pSetWCA) return false;
        BOOL val = cloak ? TRUE : FALSE;
        WINDOWCOMPOSITIONATTRIBDATA_LOCAL data{ WCA_CLOAK_LOCAL, &val, sizeof(val) };
        return pSetWCA(h, &data) != FALSE;
    }

    void cloakWindow(HWND h, bool hide) {
        if (!IsWindow(h)) return;
        if (hide) {
            setWindowCloak(h, true);
            DWORD cloaked = 0;
            bool ok = SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
            if (ok) cloakedByUs_.insert(h);
            else { ShowWindowAsync(h, SW_HIDE); hiddenByUs_.insert(h); }
        } else {
            setWindowCloak(h, false);
            cloakedByUs_.erase(h);
            if (hiddenByUs_.erase(h) > 0 || !IsWindowVisible(h)) ShowWindowAsync(h, SW_SHOWNA);
        }
    }

    bool isCloakedByOS(HWND h) const {
        if (cloakedByUs_.count(h) || hiddenByUs_.count(h)) return false;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) return cloaked != 0;
        return false;
    }

    static std::string getProcessNameLower(HWND h) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (!pid) return {};
        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!proc) return {};
        wchar_t path[MAX_PATH]{};
        DWORD sz = MAX_PATH;
        std::wstring name;
        if (QueryFullProcessImageNameW(proc, 0, path, &sz)) {
            std::wstring full(path, sz);
            auto slash = full.find_last_of(L"\\/");
            name = (slash != std::wstring::npos) ? full.substr(slash + 1) : full;
        }
        CloseHandle(proc);
        return toLowerCopy(wideToUtf8(name));
    }

    static std::string getWindowTitleUtf8(HWND h) {
        int len = GetWindowTextLengthW(h);
        if (len <= 0) return {};
        std::wstring buf(len + 1, L'\0');
        int copied = GetWindowTextW(h, buf.data(), len + 1);
        buf.resize(copied);
        return wideToUtf8(buf);
    }

    static std::string getClassNameUtf8(HWND h) {
        wchar_t cls[256]{};
        int len = GetClassNameW(h, cls, 256);
        return wideToUtf8(std::wstring(cls, len));
    }

    static RECT getVisibleRect(HWND h) {
        RECT r{};
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
        return r;
    }

    static RECT compensateBorders(HWND h, RECT targetVisible) {
        RECT full{}, vis{};
        if (!GetWindowRect(h, &full) ||
            FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &vis, sizeof(vis)))) return targetVisible;
        int padL = std::clamp<int>(vis.left - full.left, 0, 20);
        int padT = std::clamp<int>(vis.top - full.top, 0, 20);
        int padR = std::clamp<int>(full.right - vis.right, 0, 20);
        int padB = std::clamp<int>(full.bottom - vis.bottom, 0, 20);
        return { targetVisible.left - padL, targetVisible.top - padT, targetVisible.right + padR, targetVisible.bottom + padB };
    }

    bool isManageable(HWND h) const {
        if (!h || h == overlay_.getHwnd() || !IsWindow(h)) return false;
        if (!IsWindowVisible(h) || IsIconic(h)) return false;
        if (isCloakedByOS(h)) return false;
        if (GetAncestor(h, GA_ROOT) != h) return false;
        if (GetWindow(h, GW_OWNER) != nullptr) return false;

        LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
        LONG_PTR exStyle = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if (style & WS_CHILD) return false;
        if (!(style & WS_THICKFRAME) || !(style & WS_MAXIMIZEBOX)) return false;
        if (exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST)) return false;

        if (toLowerCopy(getWindowTitleUtf8(h)).find("zebar") != std::string::npos) return false;

        std::string proc = getProcessNameLower(h);
        if (proc.empty() || proc.find("zebar") != std::string::npos) return false;

        static const std::unordered_set<std::string> ignored = {
            "suprland.exe", "flow.launcher.exe", "yasb.exe", "yasb_themes.exe", "komorebi-bar.exe",
            "searchhost.exe", "searchapp.exe", "startmenuexperiencehost.exe", "shellexperiencehost.exe",
            "textinputhost.exe", "lockapp.exe", "rainmeter.exe", "lively.exe", "powertoys.powerlauncher.exe"
        };
        if (ignored.count(proc)) return false;

        wchar_t cls[128]{};
        GetClassNameW(h, cls, 128);
        std::wstring cn(cls);
        if (cn == L"Shell_TrayWnd" || cn == L"Shell_SecondaryTrayWnd" || cn == L"Progman" ||
            cn == L"WorkerW" || cn == L"Windows.UI.Core.CoreWindow" || cn == L"Suprland_DCompOverlay" ||
            cn == L"TaskListThumbnailWnd" || cn == L"NotifyIconOverflowWindow") return false;
        if (proc == "explorer.exe" && cn != L"CabinetWClass") return false;

        RECT r = getVisibleRect(h);
        if ((r.right - r.left) < 120 || (r.bottom - r.top) < 80) return false;
        return true;
    }

    RECT getActiveWorkArea() const {
        MONITORINFO mi{ sizeof(mi) };
        HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        GetMonitorInfoW(mon, &mi);
        RECT wa = mi.rcWork;
        wa.top += config_.barTop;
        wa.bottom -= config_.barBottom;
        return wa;
    }

    void centerFloatingWindow(HWND h, int w, int hgt, int cascadeIdx = 0) {
        RECT wa = getActiveWorkArea();
        int cx = wa.left + ((wa.right - wa.left) - w) / 2 + cascadeIdx * 24;
        int cy = wa.top + ((wa.bottom - wa.top) - hgt) / 2 + cascadeIdx * 24;
        RECT actual = compensateBorders(h, { cx, cy, cx + w, cy + hgt });
        SetWindowPos(h, HWND_TOP, actual.left, actual.top,
                     (std::max<int>)(160, static_cast<int>(actual.right - actual.left)),
                     (std::max<int>)(100, static_cast<int>(actual.bottom - actual.top)),
                     SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }

    void admitNewWindow(HWND h, bool isStartup) {
        managed_.insert(h);
        std::string proc = getProcessNameLower(h);
        std::string cls = getClassNameUtf8(h);
        std::string title = getWindowTitleUtf8(h);

        bool ruleFloat = false, ruleScratch = false;
        int targetWs = isStartup ? 0 : activeWs_;
        int ruleW = 0, ruleH = 0;

        for (const auto& r : config_.rules) {
            if (r.matches(proc, cls, title)) {
                if (r.setFloat) ruleFloat = true;
                if (r.setScratchpad) ruleScratch = true;
                if (r.targetWorkspace >= 0) targetWs = r.targetWorkspace;
                if (r.width > 0 && r.height > 0) { ruleW = r.width; ruleH = r.height; }
            }
        }

        if (ruleScratch) {
            scratchpad_.insert(h);
            if (ruleW > 0) centerFloatingWindow(h, ruleW, ruleH);
            if (!scratchpadVisible_) cloakWindow(h, true);
            return;
        }
        if (ruleFloat) {
            workspaces_[targetWs].floating.insert(h);
            if (ruleW > 0) centerFloatingWindow(h, ruleW, ruleH);
        } else {
            workspaces_[targetWs].tree.insert(h, isStartup ? nullptr : workspaces_[targetWs].lastFocused);
        }
        if (targetWs != activeWs_) cloakWindow(h, true);
    }

    void finishWorkspaceSlideImmediate() {
        if (!wsSlide_.active) return;
        for (auto& [h, targetVis] : wsSlide_.targets) {
            if (!IsWindow(h) || IsHungAppWindow(h)) continue;
            RECT actual = compensateBorders(h, targetVis);
            SetWindowPos(h, nullptr, actual.left, actual.top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
        wsSlide_.targets.clear();
        wsSlide_.active = false;
    }

    void computeIncomingSlideOffset(float k, int& dx, int& dy) const {
        float w = static_cast<float>(wsSlide_.workArea.right - wsSlide_.workArea.left);
        float h = static_cast<float>(wsSlide_.workArea.bottom - wsSlide_.workArea.top);
        float rem = 1.0f - k;
        dx = 0;
        dy = 0;
        switch (wsSlide_.style) {
            case WsAnimStyle::Slide:
                dx = static_cast<int>(std::lround(static_cast<float>(wsSlide_.dir) * w * rem));
                break;
            case WsAnimStyle::SlideFade:
                dx = static_cast<int>(std::lround(static_cast<float>(wsSlide_.dir) * (w * 0.25f) * rem));
                break;
            case WsAnimStyle::SlideVert:
                dy = static_cast<int>(std::lround(static_cast<float>(wsSlide_.dir) * h * rem));
                break;
            default: break;
        }
    }

    void tickWorkspaceSlide() {
        if (!wsSlide_.active) return;
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float, std::milli>(now - wsSlide_.startTime).count();
        float p = std::clamp(dt / config_.wsAnimMs, 0.0f, 1.0f);
        float k = config_.wsBezier.eval(p);

        int dx = 0, dy = 0;
        if (p < 1.0f) computeIncomingSlideOffset(k, dx, dy);

        for (auto& [h, targetVis] : wsSlide_.targets) {
            if (!IsWindow(h) || !IsWindowVisible(h) || IsHungAppWindow(h)) continue;
            RECT shifted{ targetVis.left + dx, targetVis.top + dy, targetVis.right + dx, targetVis.bottom + dy };
            RECT actual = compensateBorders(h, shifted);
            SetWindowPos(h, nullptr, actual.left, actual.top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }

        if (p >= 1.0f) {
            wsSlide_.targets.clear();
            wsSlide_.active = false;
        }
    }

    void applyLayout(bool animate = true, HWND snapHwnd = nullptr) {
        finishWorkspaceSlideImmediate();
        std::unordered_map<HWND, RECT> targets;
        {
            std::lock_guard<std::mutex> lock(stateMtx_);
            workspaces_[activeWs_].tree.computeLayout(getActiveWorkArea(), config_.gapsIn, config_.gapsOut, targets);
        }
        auto now = std::chrono::steady_clock::now();

        if (!animate || !config_.animateWindows) {
            activeAnims_.clear();
            for (auto& [h, visTarget] : targets) {
                if (!IsWindow(h) || IsHungAppWindow(h)) continue;
                if (IsZoomed(h)) ShowWindowAsync(h, SW_RESTORE);
                RECT actual = compensateBorders(h, visTarget);
                SetWindowPos(h, nullptr, actual.left, actual.top,
                             (std::max<int>)(160, static_cast<int>(actual.right - actual.left)),
                             (std::max<int>)(100, static_cast<int>(actual.bottom - actual.top)),
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            }
            return;
        }

        for (auto& [h, visTarget] : targets) {
            if (!IsWindow(h) || IsHungAppWindow(h)) continue;
            if (IsZoomed(h)) ShowWindowAsync(h, SW_RESTORE);
            RECT cur = getVisibleRect(h);
            RECT actualTarget = compensateBorders(h, visTarget);
            int targetW = (std::max<int>)(160, static_cast<int>(actualTarget.right - actualTarget.left));
            int targetH = (std::max<int>)(100, static_cast<int>(actualTarget.bottom - actualTarget.top));

            // Snap brand-new apps in 1 call so startup never stalls on 200Hz resize reflows
            if (h == snapHwnd) {
                activeAnims_.erase(h);
                SetWindowPos(h, nullptr, actualTarget.left, actualTarget.top, targetW, targetH,
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                continue;
            }

            // Apply final width/height ONCE, then glide only X/Y with SWP_NOSIZE
            bool sizeChanged = (cur.right - cur.left) != (visTarget.right - visTarget.left) ||
                               (cur.bottom - cur.top) != (visTarget.bottom - visTarget.top);
            bool posChanged  = cur.left != visTarget.left || cur.top != visTarget.top;

            if (sizeChanged) {
                RECT posRef = posChanged ? compensateBorders(h, cur) : actualTarget;
                SetWindowPos(h, nullptr, posRef.left, posRef.top, targetW, targetH,
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            }
            if (posChanged) {
                activeAnims_[h] = WindowAnim{ cur, visTarget, now };
                animActive_.store(true, std::memory_order_relaxed);
            }
        }
    }

    void tickWindowAnimations() {
        if (wsSlide_.active || activeAnims_.empty()) return;
        auto now = std::chrono::steady_clock::now();
        std::vector<HWND> finished;

        for (auto& [h, anim] : activeAnims_) {
            if (!IsWindow(h) || !IsWindowVisible(h) || IsHungAppWindow(h) ||
                cloakedByUs_.count(h) || hiddenByUs_.count(h)) {
                finished.push_back(h);
                continue;
            }
            float dt = std::chrono::duration<float, std::milli>(now - anim.startTime).count();
            float p = std::clamp(dt / config_.animMs, 0.0f, 1.0f);
            float k = config_.bezier.eval(p);

            RECT targetVis = anim.target;
            if (p < 1.0f) {
                int x = anim.start.left + static_cast<int>((anim.target.left - anim.start.left) * k);
                int y = anim.start.top + static_cast<int>((anim.target.top - anim.start.top) * k);
                targetVis = { x, y, x + (anim.target.right - anim.target.left), y + (anim.target.bottom - anim.target.top) };
            }
            RECT actual = compensateBorders(h, targetVis);
            SetWindowPos(h, nullptr, actual.left, actual.top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            if (p >= 1.0f) finished.push_back(h);
        }
        for (HWND h : finished) activeAnims_.erase(h);
    }

    void syncActiveBorder() {
        HWND fg = GetForegroundWindow();
        bool track = false;
        RECT r{};
        {
            std::lock_guard<std::mutex> lock(stateMtx_);
            auto& ws = workspaces_[activeWs_];
            bool owned = ws.tree.contains(fg) || ws.floating.count(fg) ||
                         (scratchpadVisible_ && scratchpad_.count(fg));
            track = fg && IsWindowVisible(fg) && !IsIconic(fg) &&
                    !cloakedByUs_.count(fg) && !hiddenByUs_.count(fg) && owned;
            if (track) {
                if (!scratchpad_.count(fg)) ws.lastFocused = fg;
                r = getVisibleRect(fg);
            }
        }
        overlay_.setTargetRect(track, r, wsSlide_.active);
    }

    void switchWorkspace(int idx) {
        if (idx < 0 || idx >= 9 || idx == activeWs_) return;

        finishWorkspaceSlideImmediate();
        activeAnims_.clear();

        int dir = (idx > activeWs_) ? 1 : -1;
        RECT wa = getActiveWorkArea();
        bool doAnim = (config_.wsAnim != WsAnimStyle::None);

        std::vector<uint8_t> oldPixels;
        int snapW = 0, snapH = 0;
        if (doAnim) {
            doAnim = captureRectBGRA(wa, oldPixels, snapW, snapH);
        }

        auto startTime = std::chrono::steady_clock::now();
        lastWsSwitch_ = startTime;

        if (doAnim) {
            overlay_.startWorkspaceTransition(std::move(oldPixels), snapW, snapH, wa, dir, startTime);
        }

        HWND toFocus = nullptr;
        std::unordered_map<HWND, RECT> tiledTargets;
        std::vector<std::pair<HWND, RECT>> incomingRects;

        {
            std::lock_guard<std::mutex> lock(stateMtx_);
            auto& oldWs = workspaces_[activeWs_];
            std::vector<HWND> oldWins;
            oldWs.tree.collectWindows(oldWins);
            for (HWND h : oldWs.floating) oldWins.push_back(h);
            for (HWND h : oldWins) cloakWindow(h, true);

            activeWs_ = idx;
            auto& newWs = workspaces_[activeWs_];
            newWs.tree.computeLayout(wa, config_.gapsIn, config_.gapsOut, tiledTargets);

            for (auto& [h, rect] : tiledTargets) {
                if (IsWindow(h)) incomingRects.push_back({ h, rect });
            }
            for (HWND h : newWs.floating) {
                if (IsWindow(h) && !IsZoomed(h)) {
                    incomingRects.push_back({ h, getVisibleRect(h) });
                }
            }

            if (newWs.lastFocused && IsWindow(newWs.lastFocused)) toFocus = newWs.lastFocused;
            else if (!incomingRects.empty()) toFocus = incomingRects.front().first;

            wsSlide_.active = doAnim && (config_.wsAnim != WsAnimStyle::Fade) && !incomingRects.empty();
            wsSlide_.dir = dir;
            wsSlide_.workArea = wa;
            wsSlide_.style = config_.wsAnim;
            wsSlide_.startTime = startTime;
            wsSlide_.targets.clear();

            int initDx = 0, initDy = 0;
            if (wsSlide_.active) {
                computeIncomingSlideOffset(0.0f, initDx, initDy);
                animActive_.store(true, std::memory_order_relaxed);
            }

            for (auto& [h, targetVis] : incomingRects) {
                if (!IsWindow(h) || IsHungAppWindow(h)) continue;
                bool isTiled = tiledTargets.count(h) > 0;
                if (isTiled && IsZoomed(h)) ShowWindowAsync(h, SW_RESTORE);

                RECT shifted{ targetVis.left + initDx, targetVis.top + initDy,
                              targetVis.right + initDx, targetVis.bottom + initDy };
                RECT actual = compensateBorders(h, shifted);
                if (isTiled) {
                    SetWindowPos(h, nullptr, actual.left, actual.top,
                                 (std::max<int>)(160, static_cast<int>(actual.right - actual.left)),
                                 (std::max<int>)(100, static_cast<int>(actual.bottom - actual.top)),
                                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                } else if (wsSlide_.active) {
                    SetWindowPos(h, nullptr, actual.left, actual.top, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                }
                cloakWindow(h, false);
                if (wsSlide_.active) wsSlide_.targets.push_back({ h, targetVis });
            }
            for (HWND h : newWs.floating) {
                if (IsWindow(h) && IsZoomed(h)) cloakWindow(h, false);
            }
        }

        if (toFocus) SetForegroundWindow(toFocus);
        else if (HWND shell = GetShellWindow()) SetForegroundWindow(shell);
        syncActiveBorder();
        broadcastState();
    }

    void moveWindowToWorkspace(int targetIdx) {
        if (targetIdx < 0 || targetIdx >= 9 || targetIdx == activeWs_) return;
        HWND fg = GetForegroundWindow();
        if (!fg) return;

        bool moved = false;
        {
            std::lock_guard<std::mutex> lock(stateMtx_);
            auto& src = workspaces_[activeWs_];
            auto& dst = workspaces_[targetIdx];
            bool wasTiled = src.tree.remove(fg);
            bool wasFloat = src.floating.erase(fg) > 0;
            bool wasScratch = scratchpad_.erase(fg) > 0;
            if (!wasTiled && !wasFloat && !wasScratch) return;

            if (src.lastFocused == fg) src.lastFocused = nullptr;
            if (wasTiled) dst.tree.insert(fg, dst.lastFocused);
            else dst.floating.insert(fg);
            dst.lastFocused = fg;
            moved = true;
        }
        if (moved) switchWorkspace(targetIdx);
    }

    void toggleScratchpadWindow() {
        HWND fg = GetForegroundWindow();
        if (!fg) return;
        bool needLayout = false, changed = false;

        {
            std::lock_guard<std::mutex> lock(stateMtx_);
            if (scratchpad_.erase(fg) > 0) {
                workspaces_[activeWs_].tree.insert(fg, workspaces_[activeWs_].lastFocused);
                cloakWindow(fg, false);
                needLayout = changed = true;
            } else {
                auto& ws = workspaces_[activeWs_];
                if (ws.tree.remove(fg) || ws.floating.erase(fg) > 0) {
                    if (ws.lastFocused == fg) ws.lastFocused = nullptr;
                    scratchpad_.insert(fg);
                    cloakWindow(fg, true);
                    needLayout = changed = true;
                }
            }
        }
        if (needLayout) applyLayout(true);
        if (changed) { syncActiveBorder(); broadcastState(); }
    }

    void toggleScratchpadOverlay() {
        std::vector<HWND> toShow;
        HWND fallbackFocus = nullptr;
        {
            std::lock_guard<std::mutex> lock(stateMtx_);
            for (auto it = scratchpad_.begin(); it != scratchpad_.end();) {
                if (!IsWindow(*it)) it = scratchpad_.erase(it);
                else ++it;
            }
            if (scratchpad_.empty()) { scratchpadVisible_ = false; return; }

            scratchpadVisible_ = !scratchpadVisible_;
            if (scratchpadVisible_) {
                int idx = 0;
                for (HWND h : scratchpad_) {
                    cloakWindow(h, false);
                    toShow.push_back(h);
                    RECT r = getVisibleRect(h);
                    int w = std::clamp<int>(r.right - r.left, 500, 1100);
                    int hh = std::clamp<int>(r.bottom - r.top, 350, 720);
                    centerFloatingWindow(h, w, hh, idx++);
                }
            } else {
                for (HWND h : scratchpad_) cloakWindow(h, true);
                fallbackFocus = workspaces_[activeWs_].lastFocused;
            }
        }
        if (!toShow.empty()) SetForegroundWindow(toShow.front());
        else if (fallbackFocus && IsWindow(fallbackFocus)) SetForegroundWindow(fallbackFocus);
        syncActiveBorder();
        broadcastState();
    }

    // ---------- IPC & State JSON ----------

    std::string buildStateJson(HWND fg) const {
        std::string title = "Desktop";
        if (fg && (workspaces_[activeWs_].tree.contains(fg) ||
                   workspaces_[activeWs_].floating.count(fg) ||
                   (scratchpadVisible_ && scratchpad_.count(fg)))) {
            std::string t = getWindowTitleUtf8(fg);
            if (!t.empty()) title = t;
        }
        std::ostringstream os;
        os << "{\"type\":\"suprland_state\""
           << ",\"active\":" << (activeWs_ + 1)
           << ",\"scratchpadCount\":" << scratchpad_.size()
           << ",\"scratchpadVisible\":" << (scratchpadVisible_ ? "true" : "false")
           << ",\"populated\":[";
        bool first = true;
        for (int i = 0; i < 9; ++i) {
            std::vector<HWND> wins;
            workspaces_[i].tree.collectWindows(wins);
            if (!wins.empty() || !workspaces_[i].floating.empty()) {
                if (!first) os << ",";
                first = false;
                os << (i + 1);
            }
        }
        os << "],\"title\":\"" << jsonEscape(title) << "\"}";
        return os.str();
    }

    void broadcastState() {
        HWND fg = GetForegroundWindow();
        std::string json;
        { std::lock_guard<std::mutex> lock(stateMtx_); json = buildStateJson(fg); }
        ipc_.broadcast(json);
    }

    std::string handleIpc(const std::string& raw) {
        std::string msg = trimStr(raw);
        HWND fg = GetForegroundWindow();

        if (msg == "suprland hello" || msg == "suprctl status") {
            std::lock_guard<std::mutex> lock(stateMtx_);
            return buildStateJson(fg);
        }
        if (msg.rfind("suprland focus ", 0) == 0 || msg.rfind("suprctl workspace ", 0) == 0) {
            size_t pos = msg.find_last_of(' ');
            int ws = std::atoi(msg.c_str() + pos + 1);
            if (ws >= 1 && ws <= 9) {
                PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(100 + ws - 1), 0);
                return "OK";
            }
        }
        if (msg.rfind("suprctl movetoworkspace ", 0) == 0) {
            int ws = std::atoi(msg.c_str() + 24);
            if (ws >= 1 && ws <= 9) {
                PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(200 + ws - 1), 0);
                return "OK";
            }
        }
        if (msg == "suprctl focus l") { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::FocusLeft), 0); return "OK"; }
        if (msg == "suprctl focus r") { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::FocusRight), 0); return "OK"; }
        if (msg == "suprctl focus u") { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::FocusUp), 0); return "OK"; }
        if (msg == "suprctl focus d") { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::FocusDown), 0); return "OK"; }
        if (msg == "suprctl swap l")  { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::SwapLeft), 0); return "OK"; }
        if (msg == "suprctl swap r")  { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::SwapRight), 0); return "OK"; }
        if (msg == "suprctl swap u")  { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::SwapUp), 0); return "OK"; }
        if (msg == "suprctl swap d")  { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::SwapDown), 0); return "OK"; }
        if (msg.rfind("suprctl splitratio ", 0) == 0) {
            int pct = static_cast<int>(std::atof(msg.c_str() + 19) * 100.0);
            PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::GrowSplit), pct);
            return "OK";
        }
        if (msg == "suprctl togglefloating") { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::ToggleFloat), 0); return "OK"; }
        if (msg == "suprctl movetospecial")  { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::ToggleScratchpadWindow), 0); return "OK"; }
        if (msg == "suprctl togglespecial")  { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::ToggleScratchpadOverlay), 0); return "OK"; }
        if (msg == "suprctl killactive")     { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::CloseWindow), 0); return "OK"; }
        if (msg == "suprctl reload")         { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::ReloadConfig), 0); return "OK"; }
        if (msg == "suprctl exit")           { PostThreadMessageW(mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(Action::Quit), 0); return "OK"; }
        if (msg.rfind("suprctl exec ", 0) == 0) {
            auto* wcmd = new std::wstring(utf8ToWide(trimStr(msg.substr(13))));
            PostThreadMessageW(mainThreadId_, WM_APP_EXEC, reinterpret_cast<WPARAM>(wcmd), 0);
            return "OK";
        }
        return "ERR unknown command";
    }

    // ---------- Actions & WinEvents ----------

    void handleAction(Action act, int extra = 0) {
        HWND fg = GetForegroundWindow();
        int raw = static_cast<int>(act);
        if (raw >= 100 && raw < 109) { switchWorkspace(raw - 100); return; }
        if (raw >= 200 && raw < 209) { moveWindowToWorkspace(raw - 200); return; }

        auto focusDir = [&](int dx, int dy, bool doSwap) {
            HWND nb = nullptr;
            {
                std::lock_guard<std::mutex> lock(stateMtx_);
                auto& ws = workspaces_[activeWs_];
                if (!fg || !ws.tree.contains(fg)) return;
                nb = ws.tree.findNeighbor(fg, dx, dy);
                if (!nb) return;
                if (doSwap) ws.tree.swap(fg, nb);
            }
            if (doSwap) applyLayout(true);
            else { SetForegroundWindow(nb); syncActiveBorder(); broadcastState(); }
        };

        switch (act) {
            case Action::FocusLeft:  focusDir(-1, 0, false); break;
            case Action::FocusRight: focusDir(1, 0, false); break;
            case Action::FocusUp:    focusDir(0, -1, false); break;
            case Action::FocusDown:  focusDir(0, 1, false); break;
            case Action::SwapLeft:   focusDir(-1, 0, true); break;
            case Action::SwapRight:  focusDir(1, 0, true); break;
            case Action::SwapUp:     focusDir(0, -1, true); break;
            case Action::SwapDown:   focusDir(0, 1, true); break;
            case Action::GrowSplit:
                if (fg) {
                    float d = (extra != 0) ? (extra / 100.0f) : 0.05f;
                    { std::lock_guard<std::mutex> lock(stateMtx_); workspaces_[activeWs_].tree.adjustSplitRatio(fg, d); }
                    applyLayout(true);
                }
                break;
            case Action::ShrinkSplit:
                if (fg) {
                    { std::lock_guard<std::mutex> lock(stateMtx_); workspaces_[activeWs_].tree.adjustSplitRatio(fg, -0.05f); }
                    applyLayout(true);
                }
                break;
            case Action::ToggleFloat:
                if (!fg) break;
                {
                    std::lock_guard<std::mutex> lock(stateMtx_);
                    auto& ws = workspaces_[activeWs_];
                    if (ws.tree.remove(fg)) ws.floating.insert(fg);
                    else if (ws.floating.erase(fg)) ws.tree.insert(fg, ws.lastFocused);
                }
                applyLayout(true);
                syncActiveBorder();
                break;
            case Action::ToggleScratchpadWindow:
                toggleScratchpadWindow();
                break;
            case Action::ToggleScratchpadOverlay:
                toggleScratchpadOverlay();
                break;
            case Action::CloseWindow: {
                bool owned = false;
                {
                    std::lock_guard<std::mutex> lock(stateMtx_);
                    auto& ws = workspaces_[activeWs_];
                    owned = fg && (ws.tree.contains(fg) || ws.floating.count(fg) || scratchpad_.count(fg));
                }
                if (owned) PostMessageW(fg, WM_CLOSE, 0, 0);
                break;
            }
            case Action::SpawnTerminal: {
                std::wstring term = config_.terminal;
                std::thread([term]() {
                    ShellExecuteW(nullptr, L"open", term.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }).detach();
                break;
            }
            case Action::ReloadConfig:
                if (config_.load(configPath_)) {
                    overlay_.updateConfig(config_);
                    applyLayout(true);
                }
                break;
            case Action::Quit:
                PostQuitMessage(0);
                break;
            default: break;
        }
    }

    void onWinEvent(DWORD event, HWND hwnd) {
        if (!hwnd || hwnd == overlay_.getHwnd()) return;

        switch (event) {
            case EVENT_OBJECT_SHOW:
            case EVENT_SYSTEM_MINIMIZEEND: {
                bool added = false;
                {
                    std::lock_guard<std::mutex> lock(stateMtx_);
                    if (!managed_.count(hwnd) && isManageable(hwnd)) {
                        admitNewWindow(hwnd, false);
                        added = true;
                    }
                }
                if (added) { applyLayout(true, hwnd); syncActiveBorder(); broadcastState(); }
                break;
            }
            case EVENT_OBJECT_DESTROY:
            case EVENT_SYSTEM_MINIMIZESTART: {
                bool changed = false;
                {
                    std::lock_guard<std::mutex> lock(stateMtx_);
                    managed_.erase(hwnd);
                    cloakedByUs_.erase(hwnd);
                    hiddenByUs_.erase(hwnd);
                    if (scratchpad_.erase(hwnd) > 0) changed = true;
                    for (int i = 0; i < 9; ++i) {
                        if (workspaces_[i].tree.remove(hwnd) || workspaces_[i].floating.erase(hwnd) > 0) {
                            if (i == activeWs_) changed = true;
                        }
                    }
                }
                if (changed) { applyLayout(true); syncActiveBorder(); broadcastState(); }
                break;
            }
            case EVENT_SYSTEM_FOREGROUND: {
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - lastWsSwitch_).count();
                int ownerWs = -1;
                if (elapsed > static_cast<long long>(config_.wsAnimMs) + 150) {
                    std::lock_guard<std::mutex> lock(stateMtx_);
                    if (!cloakedByUs_.count(hwnd) && !hiddenByUs_.count(hwnd) && !scratchpad_.count(hwnd)) {
                        for (int i = 0; i < 9; ++i) {
                            if (i != activeWs_ && (workspaces_[i].tree.contains(hwnd) || workspaces_[i].floating.count(hwnd))) {
                                ownerWs = i;
                                break;
                            }
                        }
                    }
                }
                if (ownerWs >= 0) switchWorkspace(ownerWs);
                else { syncActiveBorder(); broadcastState(); }
                break;
            }
            case EVENT_OBJECT_LOCATIONCHANGE:
                if (hwnd == GetForegroundWindow()) syncActiveBorder();
                break;
            default: break;
        }
    }

    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
        if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
        instance().onWinEvent(event, hwnd);
    }

    static LRESULT CALLBACK LowLevelKbProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
            auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
            bool alt   = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            bool ctrl  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

            if (alt && !ctrl) {
                Action act = static_cast<Action>(0);
                DWORD vk = kb->vkCode;

                if (vk >= '1' && vk <= '9') {
                    int ws = static_cast<int>(vk - '1');
                    act = static_cast<Action>((shift ? 200 : 100) + ws);
                } else if (vk == 'H' || vk == VK_LEFT)  act = shift ? Action::SwapLeft  : Action::FocusLeft;
                else if (vk == 'L' || vk == VK_RIGHT)   act = shift ? Action::SwapRight : Action::FocusRight;
                else if (vk == 'K' || vk == VK_UP)      act = shift ? Action::SwapUp    : Action::FocusUp;
                else if (vk == 'J' || vk == VK_DOWN)    act = shift ? Action::SwapDown  : Action::FocusDown;
                else if (vk == VK_OEM_4)                act = Action::ShrinkSplit;
                else if (vk == VK_OEM_6)                act = Action::GrowSplit;
                else if (vk == 'F' && !shift)           act = Action::ToggleFloat;
                else if (vk == 'S')                     act = shift ? Action::ToggleScratchpadOverlay : Action::ToggleScratchpadWindow;
                else if (vk == VK_OEM_3)                act = Action::ToggleScratchpadOverlay;
                else if (vk == 'Q' && !shift)           act = Action::CloseWindow;
                else if (vk == 'R' && !shift)           act = Action::ReloadConfig;
                else if (vk == VK_RETURN && !shift)     act = Action::SpawnTerminal;
                else if (vk == 'E' && shift)            act = Action::Quit;

                if (static_cast<int>(act) != 0) {
                    PostThreadMessageW(instance().mainThreadId_, WM_APP_HOTKEY, static_cast<WPARAM>(act), 0);
                    return 1;
                }
            }
        }
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    void installHooks() {
        auto addHook = [&](DWORD minEv, DWORD maxEv) {
            eventHooks_.push_back(SetWinEventHook(
                minEv, maxEv, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS));
        };
        addHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND);
        addHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND);
        addHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_SHOW);
        addHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE);
        kbHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKbProc, GetModuleHandleW(nullptr), 0);
    }

    DWORD mainThreadId_ = 0;
    std::string configPath_;
    WMConfig config_;
    GpuBorderOverlay overlay_;
    IpcServer ipc_;

    mutable std::mutex stateMtx_;
    std::array<Workspace, 9> workspaces_;
    std::unordered_set<HWND> managed_;
    std::unordered_set<HWND> cloakedByUs_;
    std::unordered_set<HWND> hiddenByUs_;
    std::unordered_set<HWND> scratchpad_;
    bool scratchpadVisible_ = false;
    std::unordered_map<HWND, WindowAnim> activeAnims_;
    WsSlideState wsSlide_;
    std::chrono::steady_clock::time_point lastWsSwitch_{};
    int activeWs_ = 0;

    std::vector<HWINEVENTHOOK> eventHooks_;
    HHOOK kbHook_ = nullptr;
    std::atomic<bool> vblankPending_{false};
    std::atomic<bool> animActive_{false};
    std::atomic<bool> shuttingDown_{false};
};

static BOOL WINAPI ConsoleHandler(DWORD) {
    WindowManager::instance().shutdown();
    return FALSE;
}

int main(int argc, char** argv) {
    bool silent = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--silent") {
            silent = true;
        } else if (arg == "--install-autostart") {
            bool ok = setAutostart(true);
            std::cout << (ok ? "[sꓵprland] Autostart enabled (HKCU Run).\n" : "[sꓵprland] Failed to set autostart.\n");
            return ok ? 0 : 1;
        } else if (arg == "--remove-autostart") {
            bool ok = setAutostart(false);
            std::cout << (ok ? "[sꓵprland] Autostart removed.\n" : "[sꓵprland] Failed to remove autostart.\n");
            return ok ? 0 : 1;
        }
    }

    if (silent) {
        DWORD pids[2];
        if (GetConsoleProcessList(pids, 2) == 1) FreeConsole();
    } else {
        SetConsoleOutputCP(CP_UTF8);
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetConsoleCtrlHandler(ConsoleHandler, TRUE);

    auto& wm = WindowManager::instance();
    if (wm.init(silent)) wm.run();
    wm.shutdown();
    return 0;
}