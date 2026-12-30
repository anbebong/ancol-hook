// App test: ket noi TCP (hoac gui UDP neu co them "udp" lam argv[4]) toi host:port
// (argv[1]:argv[2]), roi thu MO file (argv[3]) de DOC, trong CUNG 1 process - mo phong dung
// kich ban "app ket noi/gui du lieu ra ngoai (vd C2 server) roi moi doc file nhay cam de
// gui di". Dung de kiem tra hook co chan duoc mo/doc file SAU KHI da ket noi/gui UDP toi dia
// chi la hay khong, khong can inject vao app that/dung IFEO.
//
// Che do "spawnchild": netfiletest.exe spawnchild <hookdll.dll> <host> <port> <file>
// Tu ket noi toi host:port (bi danh dau "process nay"), SAU DO tu SPAWN 1 process con CUNG
// TEN exe (dung DetourCreateProcessWithDllExW de con cung duoc tiem hookdll.dll ngay tu dau,
// giong cach Chrome tu nhan ban chinh no de tao process con --type=renderer/...). Con chi thu
// mo file, KHONG tu ket noi gi - dung de kiem tra co che ghep nhom cha-con (shared state theo
// PID goc) co hoat dong dung khong: con phai bi chan dù chinh con khong he ket noi gi ca.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <detours.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#pragma comment(lib, "ws2_32.lib")

static int RunSpawnChildMode(int argc, wchar_t* argv[])
{
    if (argc < 6) {
        wprintf(L"Dung: netfiletest.exe spawnchild <hookdll.dll> <host> <port> <file>\n");
        return 1;
    }
    const wchar_t* dllPath = argv[2];
    const wchar_t* host = argv[3];
    const wchar_t* port = argv[4];
    const wchar_t* file = argv[5];

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    char hostA[256], portA[16];
    wcstombs(hostA, host, sizeof(hostA));
    wcstombs(portA, port, sizeof(portA));
    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(hostA, portA, &hints, &result) == 0) {
        SOCKET sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
        if (sock != INVALID_SOCKET) {
            connect(sock, result->ai_addr, (int)result->ai_addrlen);
            wprintf(L"[CHA] Da thu ket noi toi %s:%s\n", host, port);
            closesocket(sock);
        }
        freeaddrinfo(result);
    }
    WSACleanup();

    wchar_t selfPath[MAX_PATH];
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);

    wchar_t cmdLine[1024];
    swprintf_s(cmdLine, L"\"%s\" onlyopen \"%s\"", selfPath, file);

    char dllPathA[MAX_PATH];
    wcstombs(dllPathA, dllPath, sizeof(dllPathA));

    STARTUPINFOW si = {0}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};
    LPCSTR dlls[1] = { dllPathA };
    BOOL ok = DetourCreateProcessWithDllsW(
        selfPath, cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr,
        &si, &pi, 1, dlls, nullptr);
    if (!ok) {
        wprintf(L"[CHA] Spawn process con that bai, error=%lu\n", GetLastError());
        return 1;
    }
    wprintf(L"[CHA] Da spawn process con (pid=%lu), cho ket qua...\n", pi.dwProcessId);
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

// Che do "handleleaktest": tu ket noi 1 lan toi dia chi la, roi MO/DOC 1 file N LAN LIEN
// TIEP trong vong lap (file co the mo duoc hay khong khong quan trong, chi can goi
// NtCreateFile nhieu lan) - in ra so handle cua CHINH process truoc/sau vong lap
// (GetProcessHandleCount) de kiem chung bang so that: neu moi lan NtCreateFile deu ro ri 1
// handle vung nho chung, so handle se tang DUNG BANG N; neu sua dung (chi mo 1 lan, dung
// lai), so handle gan nhu khong doi du goi NtCreateFile bao nhieu lan.
static int RunHandleLeakTestMode(int argc, wchar_t* argv[])
{
    if (argc < 6) {
        wprintf(L"Dung: netfiletest.exe handleleaktest <host> <port> <file> <so lan lap>\n");
        return 1;
    }
    const wchar_t* host = argv[2];
    const wchar_t* port = argv[3];
    const wchar_t* file = argv[4];
    int loops = _wtoi(argv[5]);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    char hostA[256], portA[16];
    wcstombs(hostA, host, sizeof(hostA));
    wcstombs(portA, port, sizeof(portA));
    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(hostA, portA, &hints, &result) == 0) {
        SOCKET sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
        if (sock != INVALID_SOCKET) {
            connect(sock, result->ai_addr, (int)result->ai_addrlen);
            closesocket(sock);
        }
        freeaddrinfo(result);
    }
    WSACleanup();

    DWORD before = 0;
    GetProcessHandleCount(GetCurrentProcess(), &before);
    wprintf(L"So handle TRUOC vong lap: %lu\n", before);

    for (int i = 0; i < loops; i++) {
        HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }

    DWORD after = 0;
    GetProcessHandleCount(GetCurrentProcess(), &after);
    wprintf(L"So handle SAU %d lan goi NtCreateFile: %lu (tang %ld)\n", loops, after, (long)after - (long)before);
    return 0;
}

// Che do "spawnchain": netfiletest.exe spawnchain <dll> <host> <port> <file> <do sau N>
// Giong spawnchild nhung cho phep N CAP (ong-cha-con-chau...) thay vi chi 1 cap - CHI cap
// DAU TIEN (goi boi nguoi dung) tu ket noi dia chi la, cac cap SAU (spawnchain_nc) KHONG tu
// ket noi gi ca, chi tiep tuc spawn cap tiep theo, toi cap cuoi cung moi thu MO file (onlyopen)
// - dung de kiem chung GetRootAncestorPid dung voi chuoi nhieu cap, khong chi 1 cap cha-con.
static int RunSpawnNoConnectChain(const wchar_t* dllPath, const wchar_t* file, int depth);

static int SpawnNextLevel(const wchar_t* dllPath, const wchar_t* cmdLine)
{
    wchar_t selfPath[MAX_PATH];
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    char dllPathA[MAX_PATH];
    wcstombs(dllPathA, dllPath, sizeof(dllPathA));
    STARTUPINFOW si = {0}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};
    LPCSTR dlls[1] = { dllPathA };
    BOOL ok = DetourCreateProcessWithDllsW(
        selfPath, (LPWSTR)cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr,
        &si, &pi, 1, dlls, nullptr);
    if (!ok) {
        wprintf(L"Spawn cap tiep theo that bai, error=%lu\n", GetLastError());
        return 1;
    }
    wprintf(L"Da spawn cap tiep theo (pid=%lu), cho ket qua...\n", pi.dwProcessId);
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

static int RunSpawnNoConnectChain(const wchar_t* dllPath, const wchar_t* file, int depth)
{
    wchar_t selfPath[MAX_PATH];
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    wchar_t cmdLine[1024];
    if (depth <= 1) {
        swprintf_s(cmdLine, L"\"%s\" onlyopen \"%s\"", selfPath, file);
    } else {
        swprintf_s(cmdLine, L"\"%s\" spawnchain_nc \"%s\" \"%s\" %d", selfPath, dllPath, file, depth - 1);
    }
    return SpawnNextLevel(dllPath, cmdLine);
}

static int RunSpawnChainMode(int argc, wchar_t* argv[])
{
    if (argc < 7) {
        wprintf(L"Dung: netfiletest.exe spawnchain <hookdll.dll> <host> <port> <file> <do sau>\n");
        return 1;
    }
    const wchar_t* dllPath = argv[2];
    const wchar_t* host = argv[3];
    const wchar_t* port = argv[4];
    const wchar_t* file = argv[5];
    int depth = _wtoi(argv[6]);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    char hostA[256], portA[16];
    wcstombs(hostA, host, sizeof(hostA));
    wcstombs(portA, port, sizeof(portA));
    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(hostA, portA, &hints, &result) == 0) {
        SOCKET sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
        if (sock != INVALID_SOCKET) {
            connect(sock, result->ai_addr, (int)result->ai_addrlen);
            wprintf(L"[CAP GOC] Da thu ket noi toi %s:%s\n", host, port);
            closesocket(sock);
        }
        freeaddrinfo(result);
    }
    WSACleanup();

    return RunSpawnNoConnectChain(dllPath, file, depth);
}

static int RunSpawnChainNoConnectMode(int argc, wchar_t* argv[])
{
    if (argc < 5) return 1;
    const wchar_t* dllPath = argv[2];
    const wchar_t* file = argv[3];
    int depth = _wtoi(argv[4]);
    wprintf(L"[CAP TRUNG GIAN] Khong tu ket noi gi, chi chuyen tiep xuong cap sau.\n");
    return RunSpawnNoConnectChain(dllPath, file, depth);
}

static int RunOnlyOpenMode(const wchar_t* filePath)
{
    HANDLE h = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        wprintf(L"[CON] Khong mo/doc duoc file \"%s\", error=%lu\n", filePath, GetLastError());
        return 1;
    }
    char buf[256];
    DWORD read = 0;
    ReadFile(h, buf, sizeof(buf), &read, nullptr);
    CloseHandle(h);
    wprintf(L"[CON] Da mo/doc duoc file \"%s\" (%lu byte)\n", filePath, read);
    return 0;
}

int wmain(int argc, wchar_t* argv[])
{
    if (argc >= 2 && wcscmp(argv[1], L"spawnchild") == 0) {
        return RunSpawnChildMode(argc, argv);
    }
    if (argc >= 2 && wcscmp(argv[1], L"handleleaktest") == 0) {
        return RunHandleLeakTestMode(argc, argv);
    }
    if (argc >= 2 && wcscmp(argv[1], L"spawnchain") == 0) {
        return RunSpawnChainMode(argc, argv);
    }
    if (argc >= 2 && wcscmp(argv[1], L"spawnchain_nc") == 0) {
        return RunSpawnChainNoConnectMode(argc, argv);
    }
    if (argc >= 3 && wcscmp(argv[1], L"onlyopen") == 0) {
        return RunOnlyOpenMode(argv[2]);
    }

    if (argc < 4) {
        wprintf(L"Dung: netfiletest.exe <host> <port> <file can mo doc> [udp]\n");
        return 1;
    }

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    char hostA[256], portA[16];
    wcstombs(hostA, argv[1], sizeof(hostA));
    wcstombs(portA, argv[2], sizeof(portA));

    bool useUdp = (argc >= 5 && wcscmp(argv[4], L"udp") == 0);

    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = useUdp ? SOCK_DGRAM : SOCK_STREAM;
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

    if (useUdp) {
        const char msg[] = "netfiletest UDP";
        int sent = sendto(sock, msg, sizeof(msg), 0, result->ai_addr, (int)result->ai_addrlen);
        if (sent == SOCKET_ERROR) {
            wprintf(L"Gui UDP toi %s:%s that bai, error=%d\n", argv[1], argv[2], WSAGetLastError());
            closesocket(sock);
            freeaddrinfo(result);
            WSACleanup();
            return 1;
        }
        wprintf(L"Da gui UDP toi %s:%s (%d byte)\n", argv[1], argv[2], sent);
    } else {
        if (connect(sock, result->ai_addr, (int)result->ai_addrlen) != 0) {
            wprintf(L"Ket noi toi %s:%s that bai, error=%d\n", argv[1], argv[2], WSAGetLastError());
            closesocket(sock);
            freeaddrinfo(result);
            WSACleanup();
            return 1;
        }
        wprintf(L"Da ket noi toi %s:%s\n", argv[1], argv[2]);
    }
    freeaddrinfo(result);
    closesocket(sock);
    WSACleanup();

    const wchar_t* filePath = argv[3];
    HANDLE h = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        wprintf(L"Khong mo/doc duoc file \"%s\", error=%lu\n", filePath, GetLastError());
        return 1;
    }
    char buf[256];
    DWORD read = 0;
    ReadFile(h, buf, sizeof(buf), &read, nullptr);
    CloseHandle(h);
    wprintf(L"Da mo/doc duoc file \"%s\" (%lu byte)\n", filePath, read);
    return 0;
}
