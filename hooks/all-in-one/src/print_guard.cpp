#include "print_guard.h"
#include "common.h"
#include <detours.h>
#include <dbghelp.h>

// KHONG link tinh dbghelp.lib - xem giai thich trong hooks/05-printing/src/hookdll.cpp
// (loi "entry point not found" khi inject vao WINWORD.EXE do Word mang ban dbghelp.dll
// rieng, thieu ham). Nap dong tu System32 qua InitDbgHelp thay vi import table.

static BOOL (WINAPI *pSymInitialize)(HANDLE, PCSTR, BOOL) = nullptr;
static BOOL (WINAPI *pSymFromAddr)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO) = nullptr;

static void InitDbgHelp()
{
    wchar_t sysDir[MAX_PATH];
    if (GetSystemDirectoryW(sysDir, MAX_PATH) == 0) return;
    wchar_t dbghelpPath[MAX_PATH];
    swprintf_s(dbghelpPath, L"%s\\dbghelp.dll", sysDir);

    HMODULE hDbgHelp = LoadLibraryW(dbghelpPath);
    if (!hDbgHelp) return;
    pSymInitialize = (decltype(pSymInitialize))GetProcAddress(hDbgHelp, "SymInitialize");
    pSymFromAddr = (decltype(pSymFromAddr))GetProcAddress(hDbgHelp, "SymFromAddr");
    if (pSymInitialize) pSymInitialize(GetCurrentProcess(), NULL, TRUE);
}

static int (WINAPI *TrueStartDocW)(HDC, const DOCINFOW*) = StartDocW;
static int (WINAPI *TrueEndPage)(HDC) = EndPage;
static int (WINAPI *TrueEndDoc)(HDC) = EndDoc;
static int (WINAPI *TrueAbortDoc)(HDC) = AbortDoc;

static HDC g_blockedHdc[8] = {0};
static int g_blockedCount = 0;
static CRITICAL_SECTION g_blockCs;

static void MarkBlocked(HDC hdc)
{
    EnterCriticalSection(&g_blockCs);
    if (g_blockedCount < 8) g_blockedHdc[g_blockedCount++] = hdc;
    LeaveCriticalSection(&g_blockCs);
}

static bool IsBlocked(HDC hdc)
{
    EnterCriticalSection(&g_blockCs);
    bool found = false;
    for (int i = 0; i < g_blockedCount; i++) if (g_blockedHdc[i] == hdc) { found = true; break; }
    LeaveCriticalSection(&g_blockCs);
    return found;
}

static void Unmark(HDC hdc)
{
    EnterCriticalSection(&g_blockCs);
    for (int i = 0; i < g_blockedCount; i++) {
        if (g_blockedHdc[i] == hdc) {
            g_blockedHdc[i] = g_blockedHdc[g_blockedCount - 1];
            g_blockedCount--;
            break;
        }
    }
    LeaveCriticalSection(&g_blockCs);
}

static int WINAPI DetourStartDocW(HDC hdc, const DOCINFOW* lpdi)
{
    const wchar_t* docName = (lpdi && lpdi->lpszDocName) ? lpdi->lpszDocName : L"(khong ten)";

    wchar_t forbiddenPath[MAX_PATH] = L"";
    bool hasForbiddenOpen = ProcessHasForbiddenFileOpen(forbiddenPath, _countof(forbiddenPath));

    if (dlp::ContainsForbiddenKeyword(g_cfg, docName)) {
        LogLine(L"BLOCKED StartDocW - ten tai lieu chua tu khoa cam: \"%s\" pid=%lu\n",
                 docName, GetCurrentProcessId());
        MarkBlocked(hdc);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }

    if (hasForbiddenOpen) {
        LogLine(L"BLOCKED StartDocW - process dang mo file cam \"%s\" (ten job in: \"%s\"), pid=%lu\n",
                 forbiddenPath, docName, GetCurrentProcessId());
        MarkBlocked(hdc);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }

    wchar_t labelPath[MAX_PATH] = L"";
    unsigned char labelLevel = 0;
    if (ProcessHasHighLabelOpen(labelPath, _countof(labelPath), &labelLevel)) {
        LogLine(L"BLOCKED StartDocW - process dang mo file co nhan muc do %u \"%s\" (ten job in: \"%s\"), pid=%lu\n",
                 (unsigned)labelLevel, labelPath, docName, GetCurrentProcessId());
        MarkBlocked(hdc);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }

    int ret = TrueStartDocW(hdc, lpdi);
    DWORD savedErr = GetLastError();
    LogLine(L"StartDocW - bat dau in tai lieu \"%s\" jobId=%d pid=%lu\n", docName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

static int WINAPI DetourEndPage(HDC hdc)
{
    if (IsBlocked(hdc)) return 0;
    int ret = TrueEndPage(hdc);
    DWORD savedErr = GetLastError();
    LogLine(L"EndPage - xong 1 trang, pid=%lu\n", GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

static void LogCallStack()
{
    void* frames[12];
    USHORT n = CaptureStackBackTrace(1, 12, frames, nullptr);
    HANDLE proc = GetCurrentProcess();
    for (USHORT i = 0; i < n; i++) {
        DWORD64 addr = (DWORD64)frames[i];
        char buf[sizeof(SYMBOL_INFO) + 256] = {0};
        SYMBOL_INFO* sym = (SYMBOL_INFO*)buf;
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 256;
        DWORD64 disp = 0;
        wchar_t modName[MAX_PATH] = L"?";
        HMODULE hMod = NULL;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)addr, &hMod) && hMod) {
            GetModuleFileNameW(hMod, modName, MAX_PATH);
        }
        wchar_t* base = wcsrchr(modName, L'\\');
        base = base ? base + 1 : modName;
        if (pSymFromAddr && pSymFromAddr(proc, addr, &disp, sym)) {
            LogLine(L"    #%d %s!%hs+0x%llx\n", i, base, sym->Name, disp);
        } else {
            LogLine(L"    #%d %s+0x%p\n", i, base, (void*)addr);
        }
    }
}

static int WINAPI DetourEndDoc(HDC hdc)
{
    LogLine(L"EndDoc - GOI VAO, hdc=%p tid=%lu pid=%lu\n", hdc, GetCurrentThreadId(), GetCurrentProcessId());
    LogCallStack();
    if (IsBlocked(hdc)) {
        Unmark(hdc);
        return 0;
    }
    int ret = TrueEndDoc(hdc);
    DWORD savedErr = GetLastError();
    LogLine(L"EndDoc - ket thuc in, hdc=%p tid=%lu ret=%d pid=%lu\n", hdc, GetCurrentThreadId(), ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

static int WINAPI DetourAbortDoc(HDC hdc)
{
    bool wasBlocked = IsBlocked(hdc);
    if (wasBlocked) Unmark(hdc);
    int ret = wasBlocked ? 1 : TrueAbortDoc(hdc);
    DWORD savedErr = GetLastError();
    LogLine(L"AbortDoc - huy in, pid=%lu\n", GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

void PrintGuard_Init()
{
    InitDbgHelp();
    InitializeCriticalSection(&g_blockCs);
}

void PrintGuard_Attach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&)TrueStartDocW, DetourStartDocW);
    DetourAttach(&(PVOID&)TrueEndPage, DetourEndPage);
    DetourAttach(&(PVOID&)TrueEndDoc, DetourEndDoc);
    DetourAttach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
    DetourTransactionCommit();
}

void PrintGuard_Detach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&(PVOID&)TrueStartDocW, DetourStartDocW);
    DetourDetach(&(PVOID&)TrueEndPage, DetourEndPage);
    DetourDetach(&(PVOID&)TrueEndDoc, DetourEndDoc);
    DetourDetach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
    DetourTransactionCommit();
}

void PrintGuard_Shutdown()
{
    DeleteCriticalSection(&g_blockCs);
}
