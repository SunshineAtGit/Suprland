#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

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

static fs::path getExeDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(std::wstring(buf, len)).parent_path();
}

static fs::path getTokenPath() {
    wchar_t buf[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        return fs::path(buf) / L"Suprland" / L"ipc.token";
    }
    return getExeDir() / L"ipc.token";
}

static std::string readIpcToken() {
    std::vector<fs::path> candidates;
    candidates.push_back(getTokenPath());
    fs::path localFallback = getExeDir() / L"ipc.token";
    if (localFallback != candidates.front()) candidates.push_back(localFallback);

    for (const auto& p : candidates) {
        std::ifstream f(p);
        if (f.is_open()) {
            std::string tok;
            std::getline(f, tok);
            tok = trim(tok);
            if (!tok.empty()) return tok;
        }
    }
    return {};
}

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

static bool randomBytes(uint8_t* dst, ULONG len) {
    return BCryptGenRandom(nullptr, dst, len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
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

static std::string quoteArgIfNeeded(const std::string& a) {
    if (a.empty()) return "\"\"";
    bool needQuote = false;
    for (unsigned char c : a) {
        if (std::isspace(c) || c == '"') { needQuote = true; break; }
    }
    if (!needQuote) return a;
    std::string out = "\"";
    for (char c : a) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

static std::string getHeaderValue(const std::string& headers, const std::string& nameLower) {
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

static bool sendAll(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = send(s, data + sent, static_cast<int>(len - sent), 0);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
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

static bool sendMaskedFrame(SOCKET s, uint8_t opcode, const std::string& payload) {
    uint8_t mask[4]{};
    if (!randomBytes(mask, 4)) return false;

    std::string frame;
    frame.reserve(payload.size() + 14);
    frame.push_back(static_cast<char>(0x80 | (opcode & 0x0F)));
    uint64_t len = static_cast<uint64_t>(payload.size());
    if (len < 126) {
        frame.push_back(static_cast<char>(0x80 | len));
    } else if (len <= 65535) {
        frame.push_back(static_cast<char>(0x80 | 126));
        frame.push_back(static_cast<char>((len >> 8) & 0xFF));
        frame.push_back(static_cast<char>(len & 0xFF));
    } else {
        frame.push_back(static_cast<char>(0x80 | 127));
        for (int i = 7; i >= 0; --i) {
            frame.push_back(static_cast<char>((len >> (i * 8)) & 0xFF));
        }
    }
    frame.append(reinterpret_cast<const char*>(mask), 4);
    for (size_t i = 0; i < payload.size(); ++i) {
        frame.push_back(payload[i] ^ static_cast<char>(mask[i % 4]));
    }
    return sendAll(s, frame.data(), frame.size());
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        std::cout << "sꓵprctl — control sꓵprland over IPC\n"
                  << "Usage:\n"
                  << "  suprctl status\n"
                  << "  suprctl workspace <1..9>\n"
                  << "  suprctl movetoworkspace <1..9>\n"
                  << "  suprctl focus <l|r|u|d>\n"
                  << "  suprctl swap <l|r|u|d>\n"
                  << "  suprctl splitratio <delta>\n"
                  << "  suprctl togglefloating\n"
                  << "  suprctl movetospecial\n"
                  << "  suprctl togglespecial\n"
                  << "  suprctl killactive\n"
                  << "  suprctl exec <program>\n"
                  << "  suprctl reload\n"
                  << "  suprctl exit\n";
        return 0;
    }

    std::string primaryAction;
    std::string cmd = "suprctl";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (i == 1 && toLowerA(a) == "dispatch") continue; // allow Hyprland-style `suprctl dispatch ...`
        if (primaryAction.empty()) primaryAction = toLowerA(a);
        cmd += " " + quoteArgIfNeeded(a);
    }
    if (primaryAction.empty()) {
        std::cerr << "[suprctl] Missing command.\n";
        return 1;
    }
    bool wantStateReply = (primaryAction == "status" || primaryAction == "hello");

    std::string token = readIpcToken();

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    int exitCode = 1;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return 1;
    }

    DWORD timeoutMs = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(6123);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "[suprctl] Could not connect to sꓵprland on 127.0.0.1:6123\n";
        goto cleanup;
    }

    {
        uint8_t nonce[16]{};
        if (!randomBytes(nonce, 16)) {
            std::cerr << "[suprctl] Failed to generate WebSocket key.\n";
            goto cleanup;
        }
        std::string wsKey = base64Encode(nonce, sizeof(nonce));
        std::string expectedAccept = sha1Base64(wsKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");

        std::string handshake =
            "GET / HTTP/1.1\r\n"
            "Host: 127.0.0.1:6123\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: " + wsKey + "\r\n"
            "Sec-WebSocket-Version: 13\r\n";
        if (!token.empty()) {
            handshake += "X-Suprland-Token: " + token + "\r\n";
        }
        handshake += "\r\n";

        if (!sendAll(s, handshake.data(), handshake.size())) {
            std::cerr << "[suprctl] Failed to send handshake.\n";
            goto cleanup;
        }

        constexpr size_t MAX_HDR_BYTES = 16384;
        std::string resp;
        char ch = 0;
        while (resp.find("\r\n\r\n") == std::string::npos) {
            if (resp.size() >= MAX_HDR_BYTES || recv(s, &ch, 1, 0) != 1) {
                std::cerr << "[suprctl] Invalid or incomplete handshake response.\n";
                goto cleanup;
            }
            resp.push_back(ch);
        }

        size_t firstLineEnd = resp.find("\r\n");
        std::string statusLine = (firstLineEnd == std::string::npos) ? resp : resp.substr(0, firstLineEnd);
        if (statusLine.find(" 101") == std::string::npos) {
            std::cerr << "[suprctl] Server rejected connection: " << statusLine << "\n";
            goto cleanup;
        }
        std::string accept = getHeaderValue(resp, "sec-websocket-accept");
        if (accept != expectedAccept) {
            std::cerr << "[suprctl] Invalid Sec-WebSocket-Accept header.\n";
            goto cleanup;
        }
    }

    if (!sendMaskedFrame(s, 0x1, cmd)) {
        std::cerr << "[suprctl] Failed to send command.\n";
        goto cleanup;
    }

    // Read server frames until we receive the matching command reply
    {
        constexpr uint64_t MAX_FRAME_LEN = 4 * 1024 * 1024;
        std::string assembled;
        bool inFrag = false;

        for (int tries = 0; tries < 64; ++tries) {
            uint8_t hdr[2]{};
            if (!recvExact(s, hdr, 2)) {
                std::cerr << "[suprctl] Connection closed before reply.\n";
                goto cleanup;
            }
            bool fin = (hdr[0] & 0x80) != 0;
            uint8_t opcode = hdr[0] & 0x0F;
            bool masked = (hdr[1] & 0x80) != 0;
            uint64_t rlen = hdr[1] & 0x7F;
            if (rlen == 126) {
                uint8_t ext[2]{};
                if (!recvExact(s, ext, 2)) goto cleanup;
                rlen = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
            } else if (rlen == 127) {
                uint8_t ext[8]{};
                if (!recvExact(s, ext, 8)) goto cleanup;
                rlen = 0;
                for (int i = 0; i < 8; ++i) rlen = (rlen << 8) | ext[i];
            }
            if (rlen > MAX_FRAME_LEN) {
                std::cerr << "[suprctl] Reply frame too large.\n";
                goto cleanup;
            }
            uint8_t maskKey[4]{};
            if (masked && !recvExact(s, maskKey, 4)) goto cleanup;

            std::string payload(static_cast<size_t>(rlen), '\0');
            if (rlen > 0 && !recvExact(s, payload.data(), static_cast<size_t>(rlen))) goto cleanup;
            if (masked) {
                for (size_t i = 0; i < payload.size(); ++i) {
                    payload[i] ^= static_cast<char>(maskKey[i % 4]);
                }
            }

            if (opcode == 0x8) {
                std::cerr << "[suprctl] Server closed connection before reply.\n";
                goto cleanup;
            }
            if (opcode == 0x9) {
                sendMaskedFrame(s, 0xA, payload);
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
                    assembled += payload;
                    if (assembled.size() > MAX_FRAME_LEN) goto cleanup;
                    if (fin) inFrag = false;
                } else {
                    continue;
                }

                if (!fin) continue;

                bool isBroadcast = (assembled.find("\"type\":\"suprland_state\"") != std::string::npos);
                if (!wantStateReply && isBroadcast) {
                    // Skip unsolicited state broadcasts while waiting for command ack
                    continue;
                }

                std::cout << assembled << "\n";
                if (assembled.find("\"ok\":false") != std::string::npos) {
                    exitCode = 1;
                } else {
                    exitCode = 0;
                }
                break;
            }
        }
    }

cleanup:
    closesocket(s);
    WSACleanup();
    return exitCode;
}