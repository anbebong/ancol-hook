// App test: ket noi TCP toi host:port (argv[1]:argv[2]) va gui 1 doan text co dinh.
// Dung de kiem tra hook co log dung dia chi dich + kich thuoc du lieu gui khong.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#pragma comment(lib, "ws2_32.lib")

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 3) {
        wprintf(L"Dung: nettest.exe <host> <port>\n");
        return 1;
    }

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    char hostA[256], portA[16];
    wcstombs(hostA, argv[1], sizeof(hostA));
    wcstombs(portA, argv[2], sizeof(portA));

    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(hostA, portA, &hints, &result) != 0) {
        wprintf(L"Khong resolve duoc host \"%s\"\n", argv[1]);
        WSACleanup();
        return 1;
    }

    SOCKET sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (sock == INVALID_SOCKET) {
        wprintf(L"Tao socket that bai\n");
        freeaddrinfo(result);
        WSACleanup();
        return 1;
    }

    if (connect(sock, result->ai_addr, (int)result->ai_addrlen) != 0) {
        wprintf(L"Ket noi toi %s:%s that bai, error=%d\n", argv[1], argv[2], WSAGetLastError());
        closesocket(sock);
        freeaddrinfo(result);
        WSACleanup();
        return 1;
    }
    freeaddrinfo(result);

    const char* msg = "Day la du lieu test gui qua mang, khong lien quan gi den file anpt ca.\r\n";
    int sent = send(sock, msg, (int)strlen(msg), 0);
    wprintf(L"Da ket noi va gui %d byte toi %s:%s\n", sent, argv[1], argv[2]);

    closesocket(sock);
    WSACleanup();
    return 0;
}
