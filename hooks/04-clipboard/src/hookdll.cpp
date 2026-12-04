// Hook clipboard: cho phep copy/paste BINH THUONG trong cung 1 process, nhung
// CHAN paste sang process khac neu process do dang co file nhay cam dang MO
// (vd "text.txt"). Biet file nao dang mo bang cach hook CreateFileW/CloseHandle
// de theo doi dung handle thuc te - KHONG doan qua title bar (cach cu sai, vi
// title bar la chu hien thi, khong phai du lieu he thong, de bi sai/trung ten).
#include <windows.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>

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

// ---- Shared memory giua cac process co inject hook nay ----
struct SharedState {
    volatile LONG restricted;
    volatile DWORD ownerPid;
};
static HANDLE g_hMapping = NULL;
static SharedState* g_shared = NULL;

static void InitSharedState()
{
    g_hMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                     0, sizeof(SharedState), L"ClipGuardSharedState_v1");
    if (g_hMapping) {
        g_shared = (SharedState*)MapViewOfFile(g_hMapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState));
    }
}

static HANDLE (WINAPI *TrueCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;
static BOOL   (WINAPI *TrueOpenClipboard)(HWND) = OpenClipboard;
static BOOL   (WINAPI *TrueCloseClipboard)() = CloseClipboard;
static HANDLE (WINAPI *TrueSetClipboardData)(UINT, HANDLE) = SetClipboardData;
static HANDLE (WINAPI *TrueGetClipboardData)(UINT) = GetClipboardData;
static BOOL   (WINAPI *TrueEmptyClipboard)() = EmptyClipboard;

static const wchar_t* kSensitiveFileName = L"text.txt"; // ten file can bao ve (so sanh dung ten file, khong phai title bar)

// ---- Co nho "process nay DA TUNG mo file nhay cam" ----
// Nhieu app (vd WordPad) chi doc file 1 lan luc mo roi dong handle ngay, giu noi
// dung trong buffer rieng - KHONG giu HANDLE mo suot qua trinh soan thao. Vi vay
// theo doi theo "con handle co dang mo" la sai: can mot co nho BEN VUNG suot doi
// process, bat len 1 lan va khong bao gio tat, dung voi ngu nghia "process nay da
// tiep xuc voi du lieu nhay cam, nen van con rui ro du da dong file".
static volatile LONG g_hasOpenedSensitiveFile = 0;

static bool FileNameMatches(LPCWSTR path, const wchar_t* fileName)
{
    if (!path) return false;
    const wchar_t* base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path; // lay ten file, bo phan thu muc
    return _wcsicmp(base, fileName) == 0;
}

// Chi coi la "mo 1 tai lieu" neu dung ext van ban - loai tru .dll/.exe/file he thong
// ma app tu doc noi bo (vd WordPad tu doc tzres.dll, chinh WORDPAD.EXE...) de tranh
// bi hieu nham la user mo tai lieu moi.
static bool HasDocumentExtension(LPCWSTR path)
{
    if (!path) return false;
    const wchar_t* dot = wcsrchr(path, L'.');
    if (!dot) return false;
    static const wchar_t* kDocExts[] = { L".txt", L".rtf", L".doc", L".docx", L".odt", L".log" };
    for (auto ext : kDocExts) if (_wcsicmp(dot, ext) == 0) return true;
    return false;
}

HANDLE WINAPI DetourCreateFileW(LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    HANDLE h = TrueCreateFileW(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
                                dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    DWORD savedErr = GetLastError();

    if (h != INVALID_HANDLE_VALUE) {
        // Pattern dien hinh cua "mo 1 tai lieu de doc/soan thao" (khac voi mo file
        // tam, log, settings... thuong dung co GENERIC_WRITE/CREATE_ALWAYS...)
        bool looksLikeOpeningDocument = (dwDesiredAccess & GENERIC_READ) && dwCreationDisposition == OPEN_EXISTING
                                         && HasDocumentExtension(lpFileName);

        if (FileNameMatches(lpFileName, kSensitiveFileName)) {
            InterlockedExchange(&g_hasOpenedSensitiveFile, 1);
            LogLine(L"CreateFileW mo file nhay cam \"%s\" handle=0x%p pid=%lu - process nay tu gio bi gioi han\n",
                     lpFileName, h, GetCurrentProcessId());
        } else if (looksLikeOpeningDocument) {
            // User co the da chuyen sang tai lieu khac (File > Open file moi trong
            // cung window) - tai lieu nhay cam khong con la tai lieu dang mo nua.
            if (InterlockedExchange(&g_hasOpenedSensitiveFile, 0) == 1) {
                LogLine(L"CreateFileW mo file khac \"%s\" pid=%lu - GO gioi han (tai lieu nhay cam khong con dang mo)\n",
                         lpFileName, GetCurrentProcessId());
            }
        }
    }

    SetLastError(savedErr);
    return h;
}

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

BOOL WINAPI DetourOpenClipboard(HWND hWndNewOwner)
{
    BOOL ok = TrueOpenClipboard(hWndNewOwner);
    DWORD savedErr = GetLastError();
    LogLine(L"OpenClipboard hwnd=0x%p ok=%d pid=%lu\n", hWndNewOwner, ok, GetCurrentProcessId());
    SetLastError(savedErr);
    return ok;
}

BOOL WINAPI DetourCloseClipboard()
{
    BOOL ok = TrueCloseClipboard();
    DWORD savedErr = GetLastError();
    LogLine(L"CloseClipboard ok=%d pid=%lu\n", ok, GetCurrentProcessId());
    SetLastError(savedErr);
    return ok;
}

HANDLE WINAPI DetourSetClipboardData(UINT uFormat, HANDLE hMem)
{
    bool hasSensitiveFileOpen = (g_hasOpenedSensitiveFile != 0);

    if (g_shared) {
        if (hasSensitiveFileOpen) {
            InterlockedExchange(&g_shared->restricted, 1);
            g_shared->ownerPid = GetCurrentProcessId();
            LogLine(L"SetClipboardData (COPY) - process nay dang mo file nhay cam \"%s\" - DANH DAU restricted, owner pid=%lu\n",
                     kSensitiveFileName, GetCurrentProcessId());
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

HANDLE WINAPI DetourGetClipboardData(UINT uFormat)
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

BOOL WINAPI DetourEmptyClipboard()
{
    BOOL ok = TrueEmptyClipboard();
    DWORD savedErr = GetLastError();
    LogLine(L"EmptyClipboard ok=%d pid=%lu\n", ok, GetCurrentProcessId());
    SetLastError(savedErr);
    return ok;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitLogPath(hModule);
        InitializeCriticalSection(&g_cs);
        setlocale(LC_ALL, ".UTF8");
        InitSharedState();
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourAttach(&(PVOID&)TrueOpenClipboard, DetourOpenClipboard);
        DetourAttach(&(PVOID&)TrueCloseClipboard, DetourCloseClipboard);
        DetourAttach(&(PVOID&)TrueSetClipboardData, DetourSetClipboardData);
        DetourAttach(&(PVOID&)TrueGetClipboardData, DetourGetClipboardData);
        DetourAttach(&(PVOID&)TrueEmptyClipboard, DetourEmptyClipboard);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourDetach(&(PVOID&)TrueOpenClipboard, DetourOpenClipboard);
        DetourDetach(&(PVOID&)TrueCloseClipboard, DetourCloseClipboard);
        DetourDetach(&(PVOID&)TrueSetClipboardData, DetourSetClipboardData);
        DetourDetach(&(PVOID&)TrueGetClipboardData, DetourGetClipboardData);
        DetourDetach(&(PVOID&)TrueEmptyClipboard, DetourEmptyClipboard);
        DetourTransactionCommit();
        if (g_shared) UnmapViewOfFile(g_shared);
        if (g_hMapping) CloseHandle(g_hMapping);
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
