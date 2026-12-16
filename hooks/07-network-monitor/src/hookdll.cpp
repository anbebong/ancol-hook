// Hook connect/WSAConnect va send/WSASend (ws2_32.dll) - log IP:port dich khi process
// mo ket noi ra ngoai, va kich thuoc du lieu gui di tren tung socket. MUC DICH: xem
// mot app cu the dang ket noi/gui du lieu ra dau - KHONG chan, chi quan sat (giam sat).
//
// GIOI HAN QUAN TRONG (khong phai bug):
// - Neu app dung TLS/HTTPS, du lieu da duoc ma hoa TRUOC KHI goi send() - hook nay chi
//   thay byte da ma hoa, KHONG doc duoc noi dung that (vd khong biet "co file X trong
//   request nay khong"). Chi tra loi duoc "gui di dau" (IP:port), khong tra loi duoc
//   "gui cai gi".
// - send() khong luon duoc goi - nhieu app/runtime dung WSASend thay vi send (vd .NET,
//   mot so thu vien async I/O). Hook ca 2 de khong bo sot.
// - Chi ap dung cho process bi withdll.exe tiem truc tiep, khong anh huong process con.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#pragma comment(lib, "ws2_32.lib")

extern "C" __declspec(dllexport) void DummyExport() {}

static CRITICAL_SECTION g_cs;
static __declspec(thread) bool t_inLog = false;
static wchar_t g_logPath[MAX_PATH] = {0};

static void InitLogPath(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (lastSlash) {
        size_t dirLen = lastSlash - dllPath + 1;
        wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
        wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");
    } else {
        wcscpy_s(g_logPath, MAX_PATH, L"hook_log.txt");
    }
}

static void LogLine(const wchar_t* fmt, ...)
{
    if (t_inLog) return;
    t_inLog = true;
    EnterCriticalSection(&g_cs);
    FILE* f = _wfopen(g_logPath, L"a");
    if (f) {
        SYSTEMTIME st; GetLocalTime(&st);
        fwprintf(f, L"[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list args;
        va_start(args, fmt);
        vfwprintf(f, fmt, args);
        va_end(args);
        fclose(f);
    }
    LeaveCriticalSection(&g_cs);
    t_inLog = false;
}

// Dien dia chi/port tu sockaddr thanh chuoi doc duoc, ho tro ca IPv4 va IPv6.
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

static int (WSAAPI *TrueConnect)(SOCKET, const sockaddr*, int) = connect;
static int (WSAAPI *TrueWSAConnect)(
    SOCKET, const sockaddr*, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS) = WSAConnect;
static int (WSAAPI *Truesend)(SOCKET, const char*, int, int) = send;
static int (WSAAPI *TrueWSASend)(
    SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE) = WSASend;

int WSAAPI DetourConnect(SOCKET s, const sockaddr* name, int namelen)
{
    int ret = TrueConnect(s, name, namelen);
    int savedErr = WSAGetLastError();

    wchar_t addrStr[64];
    FormatSockAddr(name, addrStr, _countof(addrStr));
    LogLine(L"connect - socket=%p -> %s ret=%d pid=%lu\n", (void*)s, addrStr, ret, GetCurrentProcessId());

    WSASetLastError(savedErr);
    return ret;
}

int WSAAPI DetourWSAConnect(
    SOCKET s, const sockaddr* name, int namelen, LPWSABUF lpCallerData, LPWSABUF lpCalleeData,
    LPQOS lpSQOS, LPQOS lpGQOS)
{
    int ret = TrueWSAConnect(s, name, namelen, lpCallerData, lpCalleeData, lpSQOS, lpGQOS);
    int savedErr = WSAGetLastError();

    wchar_t addrStr[64];
    FormatSockAddr(name, addrStr, _countof(addrStr));
    LogLine(L"WSAConnect - socket=%p -> %s ret=%d pid=%lu\n", (void*)s, addrStr, ret, GetCurrentProcessId());

    WSASetLastError(savedErr);
    return ret;
}

int WSAAPI Detoursend(SOCKET s, const char* buf, int len, int flags)
{
    int ret = Truesend(s, buf, len, flags);
    int savedErr = WSAGetLastError();

    LogLine(L"send - socket=%p %d bytes ret=%d pid=%lu\n", (void*)s, len, ret, GetCurrentProcessId());

    WSASetLastError(savedErr);
    return ret;
}

int WSAAPI DetourWSASend(
    SOCKET s, LPWSABUF lpBuffers, DWORD dwBufferCount, LPDWORD lpNumberOfBytesSent,
    DWORD dwFlags, LPWSAOVERLAPPED lpOverlapped, LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine)
{
    DWORD totalLen = 0;
    for (DWORD i = 0; i < dwBufferCount; i++) totalLen += lpBuffers[i].len;

    int ret = TrueWSASend(s, lpBuffers, dwBufferCount, lpNumberOfBytesSent, dwFlags, lpOverlapped, lpCompletionRoutine);
    int savedErr = WSAGetLastError();

    LogLine(L"WSASend - socket=%p %lu bytes (tong %lu buffer) ret=%d pid=%lu\n",
             (void*)s, totalLen, dwBufferCount, ret, GetCurrentProcessId());

    WSASetLastError(savedErr);
    return ret;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitLogPath(hModule);
        InitializeCriticalSection(&g_cs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueConnect, DetourConnect);
        DetourAttach(&(PVOID&)TrueWSAConnect, DetourWSAConnect);
        DetourAttach(&(PVOID&)Truesend, Detoursend);
        DetourAttach(&(PVOID&)TrueWSASend, DetourWSASend);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueConnect, DetourConnect);
        DetourDetach(&(PVOID&)TrueWSAConnect, DetourWSAConnect);
        DetourDetach(&(PVOID&)Truesend, Detoursend);
        DetourDetach(&(PVOID&)TrueWSASend, DetourWSASend);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
