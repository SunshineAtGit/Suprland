#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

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

    std::string cmd = "suprctl";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (i == 1 && a == "dispatch") continue; // allow Hyprland-style `suprctl dispatch ...`
        cmd += " " + a;
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(6123);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "[suprctl] Could not connect to sꓵprland on 127.0.0.1:6123\n";
        closesocket(s);
        WSACleanup();
        return 1;
    }

    std::string handshake =
        "GET / HTTP/1.1\r\n"
        "Host: 127.0.0.1:6123\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: c3VwcmN0bGtleTEyMzQ1Ng==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    sendAll(s, handshake.data(), handshake.size());

    std::string resp;
    char ch;
    while (resp.find("\r\n\r\n") == std::string::npos && recv(s, &ch, 1, 0) == 1) resp.push_back(ch);

    // Send RFC 6455 masked client text frame
    uint8_t mask[4] = { 0x13, 0x37, 0x42, 0x99 };
    std::string frame;
    frame.push_back(static_cast<char>(0x81));
    size_t len = cmd.size();
    if (len < 126) {
        frame.push_back(static_cast<char>(0x80 | len));
    } else {
        frame.push_back(static_cast<char>(0x80 | 126));
        frame.push_back(static_cast<char>((len >> 8) & 0xFF));
        frame.push_back(static_cast<char>(len & 0xFF));
    }
    frame.append(reinterpret_cast<char*>(mask), 4);
    for (size_t i = 0; i < len; ++i) frame.push_back(cmd[i] ^ static_cast<char>(mask[i % 4]));
    sendAll(s, frame.data(), frame.size());

    // Read server reply frame
    uint8_t hdr[2]{};
    if (recvExact(s, hdr, 2)) {
        uint64_t rlen = hdr[1] & 0x7F;
        if (rlen == 126) {
            uint8_t ext[2]{};
            recvExact(s, ext, 2);
            rlen = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        }
        std::string reply(static_cast<size_t>(rlen), '\0');
        if (rlen > 0) recvExact(s, reply.data(), static_cast<size_t>(rlen));
        std::cout << reply << "\n";
    }

    closesocket(s);
    WSACleanup();
    return 0;
}