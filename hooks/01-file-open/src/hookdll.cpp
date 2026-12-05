// Hook CreateFileW - chan mo file neu TEN FILE (khong tinh duong dan) chua tu khoa
// cam (vd "anpt"). Ap dung cho moi lenh mo file cua process bi inject, bat ke mo
// de doc/ghi hay bang app nao (Notepad, Word, du lieu nguoi dung tu viet...).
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

static HANDLE (WINAPI *TrueCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;

static const wchar_t* kBlockedKeyword = L"anpt"; // chan mo file neu TEN FILE chua tu khoa nay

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

// Lay phan ten file (bo duong dan) de so khop, tranh chan nham vi duong dan chua
// tu khoa (vd thu muc ten "anpt_backup" nhung file ben trong khong lien quan).
static const wchar_t* FileNameOnly(const wchar_t* path)
{
    const wchar_t* slash1 = wcsrchr(path, L'\\');
    const wchar_t* slash2 = wcsrchr(path, L'/');
    const wchar_t* last = slash1 > slash2 ? slash1 : slash2;
    return last ? last + 1 : path;
}

HANDLE WINAPI DetourCreateFileW(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    const wchar_t* name = lpFileName ? FileNameOnly(lpFileName) : L"";

    if (ContainsCaseInsensitive(name, kBlockedKeyword)) {
        LogLine(L"BLOCKED CreateFileW - ten file chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                 kBlockedKeyword, lpFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }

    HANDLE h = TrueCreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
                                lpSecurityAttributes, dwCreationDisposition,
                                dwFlagsAndAttributes, hTemplateFile);
    DWORD savedErr = GetLastError();
    LogLine(L"CreateFileW - mo file \"%s\" handle=%p pid=%lu\n", lpFileName, h, GetCurrentProcessId());
    SetLastError(savedErr);
    return h;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitLogPath(hModule);
        InitializeCriticalSection(&g_cs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
