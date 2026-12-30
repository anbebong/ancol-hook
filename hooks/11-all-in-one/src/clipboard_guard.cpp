#include "clipboard_guard.h"
#include "common.h"
#include <detours.h>

struct SharedState {
    volatile LONG restricted;
    volatile DWORD ownerPid;
};
static HANDLE g_hMapping = NULL;
static SharedState* g_shared = NULL;

static BOOL (WINAPI *TrueOpenClipboard)(HWND) = OpenClipboard;
static BOOL (WINAPI *TrueCloseClipboard)() = CloseClipboard;
static HANDLE (WINAPI *TrueSetClipboardData)(UINT, HANDLE) = SetClipboardData;
static HANDLE (WINAPI *TrueGetClipboardData)(UINT) = GetClipboardData;
static BOOL (WINAPI *TrueEmptyClipboard)() = EmptyClipboard;

static const wchar_t* FormatName(UINT fmt)
{
    switch (fmt) {
        case CF_TEXT: return L"CF_TEXT";
        case CF_UNICODETEXT: return L"CF_UNICODETEXT";
        case CF_BITMAP: return L"CF_BITMAP";
        case CF_DIB: return L"CF_DIB";
        case CF_HDROP: return L"CF_HDROP(files)";
        case CF_OEMTEXT: return L"CF_OEMTEXT";
        default: return L"OTHER";
    }
}

static BOOL WINAPI DetourOpenClipboard(HWND hWndNewOwner)
{
    BOOL ok = TrueOpenClipboard(hWndNewOwner);
    DWORD savedErr = GetLastError();
    LogLine(L"OpenClipboard hwnd=0x%p ok=%d pid=%lu\n", hWndNewOwner, ok, GetCurrentProcessId());
    SetLastError(savedErr);
    return ok;
}

static BOOL WINAPI DetourCloseClipboard()
{
    BOOL ok = TrueCloseClipboard();
    DWORD savedErr = GetLastError();
    LogLine(L"CloseClipboard ok=%d pid=%lu\n", ok, GetCurrentProcessId());
    SetLastError(savedErr);
    return ok;
}

static HANDLE WINAPI DetourSetClipboardData(UINT uFormat, HANDLE hMem)
{
    bool restricted = IsProcessRestricted();

    if (g_shared) {
        if (restricted) {
            InterlockedExchange(&g_shared->restricted, 1);
            g_shared->ownerPid = GetCurrentProcessId();
            LogLine(L"SetClipboardData (COPY) - process nay dang/da mo file cam hoac nhan muc cao - DANH DAU restricted, owner pid=%lu\n",
                     GetCurrentProcessId());
        } else {
            InterlockedExchange(&g_shared->restricted, 0);
        }
    }

    if (uFormat == CF_UNICODETEXT && hMem) {
        wchar_t* p = (wchar_t*)GlobalLock(hMem);
        if (p) {
            LogLine(L"SetClipboardData (COPY) format=%s text=\"%s\" pid=%lu\n", FormatName(uFormat), p, GetCurrentProcessId());
            GlobalUnlock(hMem);
        }
    } else {
        LogLine(L"SetClipboardData (COPY) format=%s pid=%lu\n", FormatName(uFormat), GetCurrentProcessId());
    }

    HANDLE h = TrueSetClipboardData(uFormat, hMem);
    DWORD savedErr = GetLastError();
    SetLastError(savedErr);
    return h;
}

static HANDLE WINAPI DetourGetClipboardData(UINT uFormat)
{
    if (g_shared && g_shared->restricted && g_shared->ownerPid != GetCurrentProcessId()) {
        LogLine(L"BLOCKED GetClipboardData (PASTE) - clipboard dang bi gioi han cho process %lu, process nay la %lu\n",
                 g_shared->ownerPid, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }

    HANDLE h = TrueGetClipboardData(uFormat);
    DWORD savedErr = GetLastError();

    if (uFormat == CF_UNICODETEXT && h) {
        wchar_t* p = (wchar_t*)GlobalLock(h);
        if (p) {
            LogLine(L"GetClipboardData (PASTE) format=%s text=\"%s\" pid=%lu\n", FormatName(uFormat), p, GetCurrentProcessId());
            GlobalUnlock(h);
        }
    } else {
        LogLine(L"GetClipboardData (PASTE) format=%s pid=%lu\n", FormatName(uFormat), GetCurrentProcessId());
    }

    SetLastError(savedErr);
    return h;
}

static BOOL WINAPI DetourEmptyClipboard()
{
    BOOL ok = TrueEmptyClipboard();
    DWORD savedErr = GetLastError();
    LogLine(L"EmptyClipboard ok=%d pid=%lu\n", ok, GetCurrentProcessId());
    SetLastError(savedErr);
    return ok;
}

void ClipboardGuard_Init()
{
    g_hMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                     0, sizeof(SharedState), L"ClipGuardSharedState_v1");
    if (g_hMapping) {
        g_shared = (SharedState*)MapViewOfFile(g_hMapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState));
    }
}

void ClipboardGuard_Attach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&)TrueOpenClipboard, DetourOpenClipboard);
    DetourAttach(&(PVOID&)TrueCloseClipboard, DetourCloseClipboard);
    DetourAttach(&(PVOID&)TrueSetClipboardData, DetourSetClipboardData);
    DetourAttach(&(PVOID&)TrueGetClipboardData, DetourGetClipboardData);
    DetourAttach(&(PVOID&)TrueEmptyClipboard, DetourEmptyClipboard);
    DetourTransactionCommit();
}

void ClipboardGuard_Detach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&(PVOID&)TrueOpenClipboard, DetourOpenClipboard);
    DetourDetach(&(PVOID&)TrueCloseClipboard, DetourCloseClipboard);
    DetourDetach(&(PVOID&)TrueSetClipboardData, DetourSetClipboardData);
    DetourDetach(&(PVOID&)TrueGetClipboardData, DetourGetClipboardData);
    DetourDetach(&(PVOID&)TrueEmptyClipboard, DetourEmptyClipboard);
    DetourTransactionCommit();
}

void ClipboardGuard_Shutdown()
{
    if (g_shared) UnmapViewOfFile(g_shared);
    if (g_hMapping) CloseHandle(g_hMapping);
}
