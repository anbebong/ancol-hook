// Hook in an o tang GDI (StartDocW/EndPage/EndDoc/AbortDoc) - diem vao chuan moi
// app dung khi goi lenh in, bat ke in ra may in thuc hay PDF/XPS ao. Co kem vi du
// chan in neu ten tai lieu (DOCINFO.lpszDocName) chua tu khoa cam.
#include <windows.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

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

static int   (WINAPI *TrueStartDocW)(HDC, const DOCINFOW*) = StartDocW;
static int   (WINAPI *TrueEndPage)(HDC) = EndPage;
static int   (WINAPI *TrueEndDoc)(HDC) = EndDoc;
static int   (WINAPI *TrueAbortDoc)(HDC) = AbortDoc;

static const wchar_t* kBlockedKeyword = L"anpt"; // chan in neu ten tai lieu chua tu khoa nay

static bool ContainsCaseInsensitive(const wchar_t* haystack, const wchar_t* needle)
{
    if (!haystack || !needle) return false;
    size_t hLen = wcslen(haystack), nLen = wcslen(needle);
    if (nLen == 0 || nLen > hLen) return false;
    for (size_t i = 0; i <= hLen - nLen; i++) {
        size_t j = 0;
        for (; j < nLen; j++) if (towlower(haystack[i + j]) != towlower(needle[j])) break;
        if (j == nLen) return true;
    }
    return false;
}

// Theo doi cac HDC dang bi chan, de EndPage/EndDoc/AbortDoc tren cung HDC do
// khong goi tiep ham goc (job da bi huy ngay tu StartDocW).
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

int WINAPI DetourStartDocW(HDC hdc, const DOCINFOW* lpdi)
{
    const wchar_t* docName = (lpdi && lpdi->lpszDocName) ? lpdi->lpszDocName : L"(khong ten)";

    if (ContainsCaseInsensitive(docName, kBlockedKeyword)) {
        LogLine(L"BLOCKED StartDocW - ten tai lieu chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                 kBlockedKeyword, docName, GetCurrentProcessId());
        MarkBlocked(hdc);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0; // <=0 bao hieu loi, spooler huy job ngay, chua ghi trang nao
    }

    int ret = TrueStartDocW(hdc, lpdi);
    DWORD savedErr = GetLastError();
    LogLine(L"StartDocW - bat dau in tai lieu \"%s\" jobId=%d pid=%lu\n", docName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

int WINAPI DetourEndPage(HDC hdc)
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
        if (SymFromAddr(proc, addr, &disp, sym)) {
            LogLine(L"    #%d %s!%hs+0x%llx\n", i, base, sym->Name, disp);
        } else {
            LogLine(L"    #%d %s+0x%p\n", i, base, (void*)addr);
        }
    }
}

int WINAPI DetourEndDoc(HDC hdc)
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

int WINAPI DetourAbortDoc(HDC hdc)
{
    bool wasBlocked = IsBlocked(hdc);
    if (wasBlocked) Unmark(hdc);
    int ret = wasBlocked ? 1 : TrueAbortDoc(hdc);
    DWORD savedErr = GetLastError();
    LogLine(L"AbortDoc - huy in, pid=%lu\n", GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitLogPath(hModule);
        SymInitialize(GetCurrentProcess(), NULL, TRUE);
        InitializeCriticalSection(&g_cs);
        InitializeCriticalSection(&g_blockCs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueStartDocW, DetourStartDocW);
        DetourAttach(&(PVOID&)TrueEndPage, DetourEndPage);
        DetourAttach(&(PVOID&)TrueEndDoc, DetourEndDoc);
        DetourAttach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueStartDocW, DetourStartDocW);
        DetourDetach(&(PVOID&)TrueEndPage, DetourEndPage);
        DetourDetach(&(PVOID&)TrueEndDoc, DetourEndDoc);
        DetourDetach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_blockCs);
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
