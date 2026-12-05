// Hook CopyFileExW - chan copy/save-as file neu TEN FILE NGUON (lpExistingFileName,
// khong tinh duong dan) chua tu khoa cam (vd "anpt"). Hook o CopyFileExW vi CopyFileW
// (va nhieu luong "Save As" ben trong app dung CopyFile de luu ban sao) deu di qua
// entry point nay trong KERNEL32/KERNELBASE.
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

static BOOL (WINAPI *TrueCopyFileW)(LPCWSTR, LPCWSTR, BOOL) = CopyFileW;
static BOOL (WINAPI *TrueCopyFileExW)(LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, LPBOOL, DWORD) = CopyFileExW;

static const wchar_t* kBlockedKeyword = L"anpt"; // chan copy/save-as neu TEN FILE NGUON chua tu khoa nay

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

static const wchar_t* FileNameOnly(const wchar_t* path)
{
    const wchar_t* slash1 = wcsrchr(path, L'\\');
    const wchar_t* slash2 = wcsrchr(path, L'/');
    const wchar_t* last = slash1 > slash2 ? slash1 : slash2;
    return last ? last + 1 : path;
}

BOOL WINAPI DetourCopyFileW(LPCWSTR lpExistingFileName, LPCWSTR lpNewFileName, BOOL bFailIfExists)
{
    const wchar_t* srcName = lpExistingFileName ? FileNameOnly(lpExistingFileName) : L"";

    if (ContainsCaseInsensitive(srcName, kBlockedKeyword)) {
        LogLine(L"BLOCKED CopyFileW - ten file nguon chua tu khoa cam \"%s\": \"%s\" -> \"%s\" pid=%lu\n",
                 kBlockedKeyword, lpExistingFileName, lpNewFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    BOOL ret = TrueCopyFileW(lpExistingFileName, lpNewFileName, bFailIfExists);
    DWORD savedErr = GetLastError();
    LogLine(L"CopyFileW - copy \"%s\" -> \"%s\" ret=%d pid=%lu\n",
             lpExistingFileName, lpNewFileName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

BOOL WINAPI DetourCopyFileExW(
    LPCWSTR lpExistingFileName, LPCWSTR lpNewFileName, LPPROGRESS_ROUTINE lpProgressRoutine,
    LPVOID lpData, LPBOOL pbCancel, DWORD dwCopyFlags)
{
    const wchar_t* srcName = lpExistingFileName ? FileNameOnly(lpExistingFileName) : L"";

    if (ContainsCaseInsensitive(srcName, kBlockedKeyword)) {
        LogLine(L"BLOCKED CopyFileExW - ten file nguon chua tu khoa cam \"%s\": \"%s\" -> \"%s\" pid=%lu\n",
                 kBlockedKeyword, lpExistingFileName, lpNewFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    BOOL ret = TrueCopyFileExW(lpExistingFileName, lpNewFileName, lpProgressRoutine, lpData, pbCancel, dwCopyFlags);
    DWORD savedErr = GetLastError();
    LogLine(L"CopyFileExW - copy \"%s\" -> \"%s\" ret=%d pid=%lu\n",
             lpExistingFileName, lpNewFileName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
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
        DetourAttach(&(PVOID&)TrueCopyFileW, DetourCopyFileW);
        DetourAttach(&(PVOID&)TrueCopyFileExW, DetourCopyFileExW);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueCopyFileW, DetourCopyFileW);
        DetourDetach(&(PVOID&)TrueCopyFileExW, DetourCopyFileExW);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
