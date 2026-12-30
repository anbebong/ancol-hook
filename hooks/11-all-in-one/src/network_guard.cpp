// Gop tu hooks/07-network-monitor/src/hookdll.cpp (xem README o do de biet chi tiet/gioi
// han) - hook connect/WSAConnect/send/WSASend/sendto/WSASendTo/getaddrinfo/GetAddrInfoW de
// phat hien ket noi toi dia chi la, cong voi co che ghep nhom cha-con (chia se trang thai
// qua shared memory ten theo PID goc) de cac process con/anh em cung mot app (vd Chrome)
// cung bi gioi han chung.
// winsock2.h PHAI duoc include TRUOC bat ky header nao keo theo <windows.h> (vd common.h,
// network_guard.h) - neu khong, <windows.h> se tu include <winsock.h> (ban cu) truoc, gay
// xung dot dinh nghia trung (sockaddr, fd_set...) khi winsock2.h duoc include sau.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include "network_guard.h"
#include "common.h"
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "ntdll.lib")

// ============================================================================
// Ghep nhom process cha-con (xem giai thich day du trong 07-network-monitor/src/hookdll.cpp)
// ============================================================================

struct FullProcessBasicInformation {
    PVOID Reserved1;
    PVOID PebBaseAddress;
    PVOID Reserved2[2];
    ULONG_PTR UniqueProcessId;
    ULONG_PTR InheritedFromUniqueProcessId;
};

static DWORD GetParentPid(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    FullProcessBasicInformation pbi = {0};
    ULONG retLen = 0;
    NTSTATUS st = NtQueryInformationProcess(h, ProcessBasicInformation, &pbi, sizeof(pbi), &retLen);
    CloseHandle(h);
    if (st != 0) return 0;
    return (DWORD)pbi.InheritedFromUniqueProcessId;
}

static bool GetProcessImageBaseName(DWORD pid, wchar_t* outName, size_t outCch)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(h, 0, path, &size);
    CloseHandle(h);
    if (!ok) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    wcsncpy_s(outName, outCch, slash ? slash + 1 : path, outCch - 1);
    return true;
}

static DWORD GetRootAncestorPid()
{
    DWORD current = GetCurrentProcessId();
    for (int i = 0; i < 16; i++) {
        DWORD parent = GetParentPid(current);
        if (parent == 0) break;
        wchar_t parentName[MAX_PATH];
        if (!GetProcessImageBaseName(parent, parentName, _countof(parentName))) break;
        if (_wcsicmp(parentName, g_processName) != 0) break;
        current = parent;
    }
    return current;
}

struct SharedMarkState {
    volatile LONG marked;
    wchar_t address[64];
};

static CRITICAL_SECTION g_sharedCs;
static HANDLE g_hSharedMap = nullptr;
static HANDLE g_hSharedMutex = nullptr;
static volatile LONG g_sharedHandlesReady = 0;

// CHI mo/tao DUNG 1 LAN cho ca doi process - xem canh bao ro ri handle trong 07-network-
// monitor/src/hookdll.cpp (ham nay bi goi o MOI LAN NtCreateFile).
static void EnsureSharedHandles(DWORD rootPid)
{
    if (g_sharedHandlesReady) return;
    EnterCriticalSection(&g_sharedCs);
    if (!g_sharedHandlesReady) {
        wchar_t mutexName[64], mapName[64];
        swprintf_s(mutexName, L"Local\\AllInOne11_NetMutex_%lu", rootPid);
        swprintf_s(mapName, L"Local\\AllInOne11_NetShared_%lu", rootPid);
        g_hSharedMutex = CreateMutexW(nullptr, FALSE, mutexName);
        // KHONG CloseHandle: xem ly do trong 07-network-monitor/src/hookdll.cpp.
        g_hSharedMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedMarkState), mapName);
        InterlockedExchange(&g_sharedHandlesReady, 1);
    }
    LeaveCriticalSection(&g_sharedCs);
}

static void TryMarkSharedState(DWORD rootPid, const wchar_t* address)
{
    EnsureSharedHandles(rootPid);
    if (!g_hSharedMutex || !g_hSharedMap) return;
    WaitForSingleObject(g_hSharedMutex, INFINITE);
    SharedMarkState* p = (SharedMarkState*)MapViewOfFile(g_hSharedMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedMarkState));
    if (p) {
        if (InterlockedExchange(&p->marked, 1) == 0) {
            wcsncpy_s(p->address, _countof(p->address), address, _countof(p->address) - 1);
        }
        UnmapViewOfFile(p);
    }
    ReleaseMutex(g_hSharedMutex);
}

static bool IsSharedStateMarked(DWORD rootPid, wchar_t* outAddress, size_t outCch)
{
    EnsureSharedHandles(rootPid);
    if (!g_hSharedMap) return false;
    SharedMarkState* p = (SharedMarkState*)MapViewOfFile(g_hSharedMap, FILE_MAP_READ, 0, 0, sizeof(SharedMarkState));
    bool marked = false;
    if (p) {
        marked = (p->marked != 0);
        if (marked && outAddress) wcsncpy_s(outAddress, outCch, p->address, outCch - 1);
        UnmapViewOfFile(p);
    }
    return marked;
}

// ============================================================================
// Danh sach dia chi tin/la (trusted_ips.txt, cung thu muc maindll.dll) - xem giai thich
// WHITELIST/BLACKLIST day du trong 07-network-monitor/src/hookdll.cpp.
// ============================================================================

enum class FilterMode { Whitelist, Blacklist };
static FilterMode g_mode = FilterMode::Whitelist;
static std::vector<std::string> g_listIps;
static std::vector<std::string> g_listDomains;
static CRITICAL_SECTION g_listIpsLock;

struct CidrEntry {
    int family;
    unsigned char addr[16];
    int prefixLen;
};
static std::vector<CidrEntry> g_listCidrs;

static bool IsIpLiteral(const char* s)
{
    unsigned char buf[16];
    if (inet_pton(AF_INET, s, buf) == 1) return true;
    if (inet_pton(AF_INET6, s, buf) == 1) return true;
    return false;
}

static bool ParseCidr(const char* s, CidrEntry& out)
{
    const char* slash = strchr(s, '/');
    if (!slash) return false;
    char ipPart[64];
    size_t ipLen = slash - s;
    if (ipLen >= sizeof(ipPart)) return false;
    memcpy(ipPart, s, ipLen);
    ipPart[ipLen] = '\0';
    int prefixLen = atoi(slash + 1);

    if (inet_pton(AF_INET, ipPart, out.addr) == 1) {
        out.family = AF_INET;
        if (prefixLen < 0 || prefixLen > 32) return false;
    } else if (inet_pton(AF_INET6, ipPart, out.addr) == 1) {
        out.family = AF_INET6;
        if (prefixLen < 0 || prefixLen > 128) return false;
    } else {
        return false;
    }
    out.prefixLen = prefixLen;
    return true;
}

static void ResolveDomainIntoList(const char* domain)
{
    std::string lowerEarly = domain;
    for (auto& c : lowerEarly) c = (char)tolower((unsigned char)c);
    g_listDomains.push_back(lowerEarly);

    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    addrinfo* result = nullptr;
    if (getaddrinfo(domain, nullptr, &hints, &result) != 0) {
        LogLine(L"network_guard: khong resolve duoc ten mien \"%hs\" trong trusted_ips.txt luc load\n", domain);
        return;
    }
    size_t count = 0;
    for (addrinfo* p = result; p; p = p->ai_next) {
        char ip[INET6_ADDRSTRLEN] = {0};
        if (p->ai_family == AF_INET) {
            inet_ntop(AF_INET, &((sockaddr_in*)p->ai_addr)->sin_addr, ip, sizeof(ip));
        } else if (p->ai_family == AF_INET6) {
            inet_ntop(AF_INET6, &((sockaddr_in6*)p->ai_addr)->sin6_addr, ip, sizeof(ip));
        } else {
            continue;
        }
        g_listIps.push_back(ip);
        count++;
    }
    freeaddrinfo(result);
    LogLine(L"network_guard: resolve ten mien \"%hs\" ra %zu IP\n", domain, count);
}

static bool IsConfiguredDomain(const char* host)
{
    if (!host) return false;
    std::string lower = host;
    for (auto& c : lower) c = (char)tolower((unsigned char)c);
    for (auto& d : g_listDomains) if (d == lower) return true;
    return false;
}

static void CheckAndMarkDomainResolve(const char* host, const addrinfo* result)
{
    if (g_listDomains.empty() || !IsConfiguredDomain(host)) return;

    EnterCriticalSection(&g_listIpsLock);
    size_t added = 0;
    for (const addrinfo* p = result; p; p = p->ai_next) {
        char ip[INET6_ADDRSTRLEN] = {0};
        if (p->ai_family == AF_INET) {
            inet_ntop(AF_INET, &((sockaddr_in*)p->ai_addr)->sin_addr, ip, sizeof(ip));
        } else if (p->ai_family == AF_INET6) {
            inet_ntop(AF_INET6, &((sockaddr_in6*)p->ai_addr)->sin6_addr, ip, sizeof(ip));
        } else {
            continue;
        }
        bool exists = false;
        for (auto& e : g_listIps) if (_stricmp(e.c_str(), ip) == 0) { exists = true; break; }
        if (!exists) { g_listIps.push_back(ip); added++; }
    }
    LeaveCriticalSection(&g_listIpsLock);

    if (added > 0) {
        LogLine(L"network_guard: app tu resolve \"%hs\" - them %zu IP moi vao danh sach\n", host, added);
    }
}

static void LoadTrustedIps(const wchar_t* dllDir)
{
    wchar_t cfgPath[MAX_PATH];
    swprintf_s(cfgPath, L"%strusted_ips.txt", dllDir);
    FILE* f = _wfopen(cfgPath, L"r");
    if (!f) {
        LogLine(L"network_guard: khong co trusted_ips.txt - mac dinh WHITELIST, chi tin loopback/LAN rieng\n");
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;
        if (_strnicmp(line, "MODE:", 5) == 0) {
            const char* val = line + 5;
            g_mode = (_stricmp(val, "BLACKLIST") == 0) ? FilterMode::Blacklist : FilterMode::Whitelist;
            continue;
        }
        CidrEntry cidr;
        if (strchr(line, '/') && ParseCidr(line, cidr)) {
            g_listCidrs.push_back(cidr);
        } else if (IsIpLiteral(line)) {
            g_listIps.push_back(line);
        } else {
            WSADATA wsa;
            bool startedHere = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
            ResolveDomainIntoList(line);
            if (startedHere) WSACleanup();
        }
    }
    fclose(f);
    LogLine(L"network_guard: doc trusted_ips.txt - che do %s - %zu dia chi + %zu dai CIDR\n",
             g_mode == FilterMode::Blacklist ? L"BLACKLIST" : L"WHITELIST", g_listIps.size(), g_listCidrs.size());
}

static bool GetIpOnly(const sockaddr* sa, char* outIp, size_t outIpCch)
{
    if (!sa) return false;
    if (sa->sa_family == AF_INET) {
        const sockaddr_in* sin = (const sockaddr_in*)sa;
        return inet_ntop(AF_INET, &sin->sin_addr, outIp, outIpCch) != nullptr;
    }
    if (sa->sa_family == AF_INET6) {
        const sockaddr_in6* sin6 = (const sockaddr_in6*)sa;
        return inet_ntop(AF_INET6, &sin6->sin6_addr, outIp, outIpCch) != nullptr;
    }
    return false;
}

static void FormatSockAddr(const sockaddr* sa, wchar_t* outBuf, size_t outBufChars)
{
    outBuf[0] = L'\0';
    if (!sa) return;
    char ipStr[INET6_ADDRSTRLEN] = {0};
    int port = 0;
    if (sa->sa_family == AF_INET) {
        const sockaddr_in* sin = (const sockaddr_in*)sa;
        inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr));
        port = ntohs(sin->sin_port);
    } else if (sa->sa_family == AF_INET6) {
        const sockaddr_in6* sin6 = (const sockaddr_in6*)sa;
        inet_ntop(AF_INET6, &sin6->sin6_addr, ipStr, sizeof(ipStr));
        port = ntohs(sin6->sin6_port);
    } else {
        swprintf_s(outBuf, outBufChars, L"(khong phai IPv4/IPv6, family=%d)", sa->sa_family);
        return;
    }
    swprintf_s(outBuf, outBufChars, L"%hs:%d", ipStr, port);
}

static bool IsPrivateOrLoopback(const char* ip)
{
    if (!ip || !ip[0]) return false;
    if (strncmp(ip, "127.", 4) == 0) return true;
    if (strcmp(ip, "::1") == 0) return true;
    if (strncmp(ip, "10.", 3) == 0) return true;
    if (strncmp(ip, "192.168.", 8) == 0) return true;
    if (strncmp(ip, "169.254.", 8) == 0) return true;
    if (_strnicmp(ip, "fe80:", 5) == 0) return true;
    if ((ip[0] == 'f' || ip[0] == 'F') && (ip[1] == 'c' || ip[1] == 'C' || ip[1] == 'd' || ip[1] == 'D'))
        return true;
    if (strncmp(ip, "172.", 4) == 0) {
        int second = atoi(ip + 4);
        if (second >= 16 && second <= 31) return true;
    }
    return false;
}

static bool CidrContains(const CidrEntry& e, const char* ip)
{
    unsigned char addr[16];
    if (inet_pton(e.family, ip, addr) != 1) return false;
    int fullBytes = e.prefixLen / 8;
    int remBits = e.prefixLen % 8;
    if (fullBytes > 0 && memcmp(addr, e.addr, fullBytes) != 0) return false;
    if (remBits > 0) {
        unsigned char mask = (unsigned char)(0xFF << (8 - remBits));
        if ((addr[fullBytes] & mask) != (e.addr[fullBytes] & mask)) return false;
    }
    return true;
}

static bool IsInList(const char* ip)
{
    EnterCriticalSection(&g_listIpsLock);
    bool found = false;
    for (auto& t : g_listIps) if (_stricmp(t.c_str(), ip) == 0) { found = true; break; }
    if (!found) for (auto& c : g_listCidrs) if (CidrContains(c, ip)) { found = true; break; }
    LeaveCriticalSection(&g_listIpsLock);
    return found;
}

static bool IsUnknownAddress(const char* ip)
{
    if (IsPrivateOrLoopback(ip)) return false;
    if (g_mode == FilterMode::Blacklist) return IsInList(ip);
    return !IsInList(ip);
}

// Co nho BEN VUNG suot doi process - xem giai thich trong 07-network-monitor/src/hookdll.cpp.
static volatile LONG g_connectedToUnknownAddress = 0;
static wchar_t g_unknownAddress[64] = {0};

static void CheckAndMarkUnknownAddress(const sockaddr* sa, const wchar_t* apiName)
{
    char ip[INET6_ADDRSTRLEN] = {0};
    if (!GetIpOnly(sa, ip, sizeof(ip))) return;
    if (!IsUnknownAddress(ip)) return;

    if (InterlockedExchange(&g_connectedToUnknownAddress, 1) == 0) {
        wchar_t addrStr[64];
        FormatSockAddr(sa, addrStr, _countof(addrStr));
        wcsncpy_s(g_unknownAddress, addrStr, _countof(g_unknownAddress) - 1);
        LogLine(L"%s - ket noi toi DIA CHI LA %s - process nay tu gio bi gioi han (khong duoc mo/doc file), pid=%lu\n",
                 apiName, addrStr, GetCurrentProcessId());

        DWORD rootPid = GetRootAncestorPid();
        TryMarkSharedState(rootPid, addrStr);
        LogLine(L"%s - da ghi danh dau vao nhom chung (root pid=%lu) - moi process con/anh em cung nhom cung bi gioi han\n",
                 apiName, rootPid);
    }
}

bool NetworkGuard_IsBlocked(wchar_t* outAddr, size_t outAddrCch)
{
    if (g_connectedToUnknownAddress) {
        if (outAddr) wcsncpy_s(outAddr, outAddrCch, g_unknownAddress, outAddrCch - 1);
        return true;
    }
    wchar_t sharedAddr[64] = {0};
    if (IsSharedStateMarked(GetRootAncestorPid(), sharedAddr, _countof(sharedAddr))) {
        if (outAddr) wcsncpy_s(outAddr, outAddrCch, sharedAddr, outAddrCch - 1);
        return true;
    }
    return false;
}

// ============================================================================
// Hooks
// ============================================================================

static int (WSAAPI *TrueConnect)(SOCKET, const sockaddr*, int) = connect;
static int (WSAAPI *TrueWSAConnect)(
    SOCKET, const sockaddr*, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS) = WSAConnect;
static int (WSAAPI *Truesend)(SOCKET, const char*, int, int) = send;
static int (WSAAPI *TrueWSASend)(
    SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE) = WSASend;
static int (WSAAPI *Truesendto)(SOCKET, const char*, int, int, const sockaddr*, int) = sendto;
static int (WSAAPI *TrueWSASendTo)(
    SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const sockaddr*, int, LPWSAOVERLAPPED,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE) = WSASendTo;
static int (WSAAPI *Truegetaddrinfo)(const char*, const char*, const addrinfo*, addrinfo**) = getaddrinfo;
static INT (WSAAPI *TrueGetAddrInfoW)(PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW*) = GetAddrInfoW;

static int WSAAPI DetourConnect(SOCKET s, const sockaddr* name, int namelen)
{
    int ret = TrueConnect(s, name, namelen);
    int savedErr = WSAGetLastError();
    wchar_t addrStr[64];
    FormatSockAddr(name, addrStr, _countof(addrStr));
    LogLine(L"connect - socket=%p -> %s ret=%d pid=%lu\n", (void*)s, addrStr, ret, GetCurrentProcessId());
    if (ret == 0) CheckAndMarkUnknownAddress(name, L"connect");
    WSASetLastError(savedErr);
    return ret;
}

static int WSAAPI DetourWSAConnect(
    SOCKET s, const sockaddr* name, int namelen, LPWSABUF lpCallerData, LPWSABUF lpCalleeData,
    LPQOS lpSQOS, LPQOS lpGQOS)
{
    int ret = TrueWSAConnect(s, name, namelen, lpCallerData, lpCalleeData, lpSQOS, lpGQOS);
    int savedErr = WSAGetLastError();
    wchar_t addrStr[64];
    FormatSockAddr(name, addrStr, _countof(addrStr));
    LogLine(L"WSAConnect - socket=%p -> %s ret=%d pid=%lu\n", (void*)s, addrStr, ret, GetCurrentProcessId());
    if (ret == 0) CheckAndMarkUnknownAddress(name, L"WSAConnect");
    WSASetLastError(savedErr);
    return ret;
}

static int WSAAPI Detoursend(SOCKET s, const char* buf, int len, int flags)
{
    int ret = Truesend(s, buf, len, flags);
    int savedErr = WSAGetLastError();
    WSASetLastError(savedErr);
    return ret;
}

static int WSAAPI DetourWSASend(
    SOCKET s, LPWSABUF lpBuffers, DWORD dwBufferCount, LPDWORD lpNumberOfBytesSent,
    DWORD dwFlags, LPWSAOVERLAPPED lpOverlapped, LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine)
{
    int ret = TrueWSASend(s, lpBuffers, dwBufferCount, lpNumberOfBytesSent, dwFlags, lpOverlapped, lpCompletionRoutine);
    int savedErr = WSAGetLastError();
    WSASetLastError(savedErr);
    return ret;
}

static int WSAAPI Detoursendto(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen)
{
    int ret = Truesendto(s, buf, len, flags, to, tolen);
    int savedErr = WSAGetLastError();
    if (ret != SOCKET_ERROR) CheckAndMarkUnknownAddress(to, L"sendto");
    WSASetLastError(savedErr);
    return ret;
}

static int WSAAPI DetourWSASendTo(
    SOCKET s, LPWSABUF lpBuffers, DWORD dwBufferCount, LPDWORD lpNumberOfBytesSent, DWORD dwFlags,
    const sockaddr* lpTo, int iTolen, LPWSAOVERLAPPED lpOverlapped,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine)
{
    int ret = TrueWSASendTo(s, lpBuffers, dwBufferCount, lpNumberOfBytesSent, dwFlags, lpTo, iTolen,
                             lpOverlapped, lpCompletionRoutine);
    int savedErr = WSAGetLastError();
    if (ret == 0) CheckAndMarkUnknownAddress(lpTo, L"WSASendTo");
    WSASetLastError(savedErr);
    return ret;
}

static int WSAAPI Detourgetaddrinfo(const char* pNodeName, const char* pServiceName, const addrinfo* pHints, addrinfo** ppResult)
{
    int ret = Truegetaddrinfo(pNodeName, pServiceName, pHints, ppResult);
    if (ret == 0 && ppResult && *ppResult) CheckAndMarkDomainResolve(pNodeName, *ppResult);
    return ret;
}

static INT WSAAPI DetourGetAddrInfoW(PCWSTR pNodeName, PCWSTR pServiceName, const ADDRINFOW* pHints, PADDRINFOW* ppResult)
{
    INT ret = TrueGetAddrInfoW(pNodeName, pServiceName, pHints, ppResult);
    if (ret == 0 && ppResult && *ppResult && pNodeName) {
        char hostA[256];
        wcstombs(hostA, pNodeName, sizeof(hostA) - 1);
        hostA[sizeof(hostA) - 1] = '\0';
        CheckAndMarkDomainResolve(hostA, (const addrinfo*)*ppResult);
    }
    return ret;
}

void NetworkGuard_Init(HMODULE hModule)
{
    InitializeCriticalSection(&g_sharedCs);
    InitializeCriticalSection(&g_listIpsLock);

    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (!lastSlash) return;
    wchar_t dllDir[MAX_PATH];
    size_t dirLen = lastSlash - dllPath + 1;
    wcsncpy_s(dllDir, MAX_PATH, dllPath, dirLen);
    LoadTrustedIps(dllDir);
}

void NetworkGuard_Attach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&)TrueConnect, DetourConnect);
    DetourAttach(&(PVOID&)TrueWSAConnect, DetourWSAConnect);
    DetourAttach(&(PVOID&)Truesend, Detoursend);
    DetourAttach(&(PVOID&)TrueWSASend, DetourWSASend);
    DetourAttach(&(PVOID&)Truesendto, Detoursendto);
    DetourAttach(&(PVOID&)TrueWSASendTo, DetourWSASendTo);
    DetourAttach(&(PVOID&)Truegetaddrinfo, Detourgetaddrinfo);
    DetourAttach(&(PVOID&)TrueGetAddrInfoW, DetourGetAddrInfoW);
    DetourTransactionCommit();
}

void NetworkGuard_Detach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&(PVOID&)TrueConnect, DetourConnect);
    DetourDetach(&(PVOID&)TrueWSAConnect, DetourWSAConnect);
    DetourDetach(&(PVOID&)Truesend, Detoursend);
    DetourDetach(&(PVOID&)TrueWSASend, DetourWSASend);
    DetourDetach(&(PVOID&)Truesendto, Detoursendto);
    DetourDetach(&(PVOID&)TrueWSASendTo, DetourWSASendTo);
    DetourDetach(&(PVOID&)Truegetaddrinfo, Detourgetaddrinfo);
    DetourDetach(&(PVOID&)TrueGetAddrInfoW, DetourGetAddrInfoW);
    DetourTransactionCommit();
    DeleteCriticalSection(&g_listIpsLock);
    DeleteCriticalSection(&g_sharedCs);
}
