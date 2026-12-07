// Hook CreateFileW VA NtCreateFile - chan mo file neu TEN FILE (khong tinh duong dan)
// chua tu khoa cam (vd "anpt"). Hook ca NtCreateFile (ntdll.dll) de kiem chung xem day
// co phai diem hop luu chung cho CreateFileW/A/2 va CRT fopen hay khong (xem README).
#include <windows.h>
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>

#pragma comment(lib, "ntdll.lib")

// NtCreateFile khong co trong winternl.h day du - tu khai bao prototype (ntdll.lib
// cua WDK co export san ten ham nay, cac struct lien quan da co trong winternl.h).
extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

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

static NTSTATUS (NTAPI *TrueNtCreateFile)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
    ULONG, ULONG, ULONG, ULONG, PVOID, ULONG) = NtCreateFile;

// STATUS_ACCESS_DENIED (0xC0000022) - ma loi NTSTATUS tuong duong ERROR_ACCESS_DENIED
// o tang Nt*, de app phia tren (vd CreateFileW) tu dich lai thanh ERROR_ACCESS_DENIED.
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#endif

NTSTATUS NTAPI DetourNtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength)
{
    // ObjectAttributes->ObjectName la UNICODE_STRING, khong tat nhien ket thuc bang
    // '\0' va co the la duong dan NT kieu "\??\C:\...", nen copy ra buffer rieng.
    wchar_t nameBuf[512] = L"";
    if (ObjectAttributes && ObjectAttributes->ObjectName && ObjectAttributes->ObjectName->Buffer) {
        USHORT len = ObjectAttributes->ObjectName->Length / sizeof(WCHAR);
        if (len >= _countof(nameBuf)) len = _countof(nameBuf) - 1;
        memcpy(nameBuf, ObjectAttributes->ObjectName->Buffer, len * sizeof(WCHAR));
        nameBuf[len] = L'\0';
    }
    const wchar_t* name = FileNameOnly(nameBuf);

    if (ContainsCaseInsensitive(name, kBlockedKeyword)) {
        LogLine(L"BLOCKED NtCreateFile - ten file chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                 kBlockedKeyword, nameBuf, GetCurrentProcessId());
        return STATUS_ACCESS_DENIED;
    }

    NTSTATUS st = TrueNtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                                    AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                                    CreateOptions, EaBuffer, EaLength);
    LogLine(L"NtCreateFile - mo file \"%s\" status=0x%08lX pid=%lu\n", nameBuf, (unsigned long)st, GetCurrentProcessId());
    return st;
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
        DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourDetach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
