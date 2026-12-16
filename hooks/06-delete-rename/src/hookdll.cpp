// Hook xoa/doi ten/di chuyen file theo TEN FILE chua tu khoa cam (vd "anpt"), chan o
// NHIEU DIEM vi "xoa file" tren Windows KHONG co 1 diem hop luu duy nhat (khac voi
// mo file o 01-file-open, chi can hook NtCreateFile la du). Da kiem chung bang thuc
// nghiem (hook quan sat + test that) 3 duong doc lap:
//
//   1. DeleteFileW (KERNEL32)          - app goi xoa truc tiep
//   2. MoveFileExW (KERNEL32)          - rename/move (doi ten = move cung thu muc)
//   3. NtCreateFile voi FILE_DELETE_ON_CLOSE trong CreateOptions (ntdll.dll)
//      - duong lach: mo file kem co nay roi dong handle, Windows tu xoa file, hoan
//        toan KHONG goi DeleteFileW. Da kiem chung bang app test (mode "bypass"):
//        neu chi hook DeleteFileW/MoveFileExW, duong nay lach qua hoan toan.
//
// NtSetInformationFile (FileDispositionInformation/FileRenameInformation) duoc hook
// o cac phien ban truoc de do thu them mot duong (app tu mo handle roi tu set
// disposition/rename thu cong, khong qua DeleteFileW/MoveFileExW) nhung khong con
// can thiet phai GIU LAI RIENG vi 2 API cao da hook deu di xuyen qua day - xem README
// phan "Lich su kiem chung" de biet chi tiet qua trinh thuc nghiem.
#include <windows.h>
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>

#pragma comment(lib, "ntdll.lib")

#ifndef FileDispositionInformation
#define FileDispositionInformation ((FILE_INFORMATION_CLASS)13)
#endif
#ifndef FileRenameInformation
#define FileRenameInformation ((FILE_INFORMATION_CLASS)10)
#endif
#ifndef FileDispositionInformationEx
#define FileDispositionInformationEx ((FILE_INFORMATION_CLASS)64)
#endif
#ifndef FILE_DELETE_ON_CLOSE
#define FILE_DELETE_ON_CLOSE 0x00001000
#endif

// Khong co san trong winternl.h - tu khai bao struct tuong ung.
typedef struct _FILE_DISPOSITION_INFORMATION {
    BOOLEAN DeleteFile;
} FILE_DISPOSITION_INFORMATION, *PFILE_DISPOSITION_INFORMATION;

typedef struct _FILE_RENAME_INFORMATION {
    BOOLEAN ReplaceIfExists;
    HANDLE RootDirectory;
    ULONG FileNameLength;
    WCHAR FileName[1];
} FILE_RENAME_INFORMATION, *PFILE_RENAME_INFORMATION;

extern "C" NTSTATUS NTAPI NtSetInformationFile(
    HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation,
    ULONG Length, FILE_INFORMATION_CLASS FileInformationClass);

extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#endif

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

static BOOL (WINAPI *TrueDeleteFileW)(LPCWSTR) = DeleteFileW;
static BOOL (WINAPI *TrueMoveFileExW)(LPCWSTR, LPCWSTR, DWORD) = MoveFileExW;
static NTSTATUS (NTAPI *TrueNtSetInformationFile)(
    HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS) = NtSetInformationFile;
static NTSTATUS (NTAPI *TrueNtCreateFile)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
    ULONG, ULONG, ULONG, ULONG, PVOID, ULONG) = NtCreateFile;

static const wchar_t* kBlockedKeyword = L"anpt"; // chan xoa/rename/move neu TEN FILE chua tu khoa nay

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

BOOL WINAPI DetourDeleteFileW(LPCWSTR lpFileName)
{
    const wchar_t* name = lpFileName ? FileNameOnly(lpFileName) : L"";

    if (ContainsCaseInsensitive(name, kBlockedKeyword)) {
        LogLine(L"BLOCKED DeleteFileW - ten file chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                 kBlockedKeyword, lpFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    BOOL ret = TrueDeleteFileW(lpFileName);
    DWORD savedErr = GetLastError();
    LogLine(L"DeleteFileW - xoa \"%s\" ret=%d pid=%lu\n", lpFileName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

// dwFlags thuong co MOVEFILE_REPLACE_EXISTING khi app "overwrite", hoac 0 khi rename don gian.
BOOL WINAPI DetourMoveFileExW(LPCWSTR lpExistingFileName, LPCWSTR lpNewFileName, DWORD dwFlags)
{
    const wchar_t* srcName = lpExistingFileName ? FileNameOnly(lpExistingFileName) : L"";
    const wchar_t* dstName = lpNewFileName ? FileNameOnly(lpNewFileName) : L"";

    // Chan ca khi TEN NGUON hoac TEN DICH chua tu khoa cam: chan xoa file co ten do
    // (rename/move di cho khac cung la 1 cach "xoa" file o vi tri/ten cu), va chan
    // ca viec DOI TEN mot file khac THANH ten chua tu khoa cam (tao moi file "anpt").
    if (ContainsCaseInsensitive(srcName, kBlockedKeyword) ||
        ContainsCaseInsensitive(dstName, kBlockedKeyword)) {
        LogLine(L"BLOCKED MoveFileExW - ten file lien quan chua tu khoa cam \"%s\": \"%s\" -> \"%s\" pid=%lu\n",
                 kBlockedKeyword, lpExistingFileName, lpNewFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    BOOL ret = TrueMoveFileExW(lpExistingFileName, lpNewFileName, dwFlags);
    DWORD savedErr = GetLastError();
    LogLine(L"MoveFileExW - doi ten/di chuyen \"%s\" -> \"%s\" flags=0x%lX ret=%d pid=%lu\n",
             lpExistingFileName, lpNewFileName, dwFlags, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

// Lay ten file hien tai cua 1 handle da mo, de so khop tu khoa cam khi app tu goi
// NtSetInformationFile truc tiep (khong qua DeleteFileW/MoveFileExW).
static void GetNameFromHandle(HANDLE h, wchar_t* outBuf, DWORD outBufChars)
{
    outBuf[0] = L'\0';
    GetFinalPathNameByHandleW(h, outBuf, outBufChars, FILE_NAME_NORMALIZED);
}

NTSTATUS NTAPI DetourNtSetInformationFile(
    HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation,
    ULONG Length, FILE_INFORMATION_CLASS FileInformationClass)
{
    // Chan xoa qua disposition thu cong: app tu mo handle, goi NtSetInformationFile
    // de danh dau "xoa khi dong handle" thay vi goi DeleteFileW.
    if ((FileInformationClass == FileDispositionInformation ||
         FileInformationClass == FileDispositionInformationEx) &&
        Length >= sizeof(FILE_DISPOSITION_INFORMATION) &&
        ((FILE_DISPOSITION_INFORMATION*)FileInformation)->DeleteFile) {

        wchar_t path[MAX_PATH];
        GetNameFromHandle(FileHandle, path, MAX_PATH);
        if (ContainsCaseInsensitive(FileNameOnly(path), kBlockedKeyword)) {
            LogLine(L"BLOCKED NtSetInformationFile(Disposition) - ten file chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                     kBlockedKeyword, path, GetCurrentProcessId());
            if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
            return STATUS_ACCESS_DENIED;
        }
    }

    // Chan rename thu cong: app tu mo handle, goi NtSetInformationFile voi
    // FileRenameInformation thay vi goi MoveFileExW. Kiem tra ca ten hien tai (nguon)
    // lan ten moi (dich, nam trong FileInformation->FileName) chua tu khoa cam.
    if (FileInformationClass == FileRenameInformation &&
        Length >= sizeof(FILE_RENAME_INFORMATION)) {
        FILE_RENAME_INFORMATION* ri = (FILE_RENAME_INFORMATION*)FileInformation;

        wchar_t curPath[MAX_PATH];
        GetNameFromHandle(FileHandle, curPath, MAX_PATH);

        wchar_t newName[MAX_PATH] = L"";
        ULONG newLenChars = ri->FileNameLength / sizeof(WCHAR);
        if (newLenChars >= _countof(newName)) newLenChars = _countof(newName) - 1;
        memcpy(newName, ri->FileName, newLenChars * sizeof(WCHAR));
        newName[newLenChars] = L'\0';

        if (ContainsCaseInsensitive(FileNameOnly(curPath), kBlockedKeyword) ||
            ContainsCaseInsensitive(FileNameOnly(newName), kBlockedKeyword)) {
            LogLine(L"BLOCKED NtSetInformationFile(Rename) - ten file lien quan chua tu khoa cam \"%s\": \"%s\" -> \"%s\" pid=%lu\n",
                     kBlockedKeyword, curPath, newName, GetCurrentProcessId());
            if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
            return STATUS_ACCESS_DENIED;
        }
    }

    return TrueNtSetInformationFile(FileHandle, IoStatusBlock, FileInformation, Length, FileInformationClass);
}

NTSTATUS NTAPI DetourNtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength)
{
    // Chan duong lach FILE_DELETE_ON_CLOSE: mo file kem co nay roi dong handle se
    // tu dong xoa file, hoan toan khong qua DeleteFileW/NtSetInformationFile. Da
    // kiem chung bang thuc nghiem - xem ghi chu dau file va README.
    if ((CreateOptions & FILE_DELETE_ON_CLOSE) &&
        ObjectAttributes && ObjectAttributes->ObjectName && ObjectAttributes->ObjectName->Buffer) {

        wchar_t nameBuf[512] = L"";
        USHORT len = ObjectAttributes->ObjectName->Length / sizeof(WCHAR);
        if (len >= _countof(nameBuf)) len = _countof(nameBuf) - 1;
        memcpy(nameBuf, ObjectAttributes->ObjectName->Buffer, len * sizeof(WCHAR));
        nameBuf[len] = L'\0';

        if (ContainsCaseInsensitive(FileNameOnly(nameBuf), kBlockedKeyword)) {
            LogLine(L"BLOCKED NtCreateFile(DELETE_ON_CLOSE) - ten file chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                     kBlockedKeyword, nameBuf, GetCurrentProcessId());
            if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
            return STATUS_ACCESS_DENIED;
        }
    }

    return TrueNtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                             AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                             CreateOptions, EaBuffer, EaLength);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitLogPath(hModule);
        InitializeCriticalSection(&g_cs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueDeleteFileW, DetourDeleteFileW);
        DetourAttach(&(PVOID&)TrueMoveFileExW, DetourMoveFileExW);
        DetourAttach(&(PVOID&)TrueNtSetInformationFile, DetourNtSetInformationFile);
        DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueDeleteFileW, DetourDeleteFileW);
        DetourDetach(&(PVOID&)TrueMoveFileExW, DetourMoveFileExW);
        DetourDetach(&(PVOID&)TrueNtSetInformationFile, DetourNtSetInformationFile);
        DetourDetach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
