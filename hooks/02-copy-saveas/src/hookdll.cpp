// Hook CopyFileW/CopyFileExW - chan copy/save-as NEU file nguon nam trong 1 THU MUC BAO
// VE (DIR: trong dlp_config.txt) MA dich KHONG nam trong thu muc bao ve nao - tuc la chan
// dua file ra ngoai thu muc bao ve, van cho phep copy/save-as QUA LAI trong noi bo thu muc
// bao ve. Hook ca 2 ham vi CopyFileW khong luon forward qua CopyFileExW (da kiem chung
// thuc nghiem - xem README.md).
//
// CHUA DU: nhieu app (vd Notepad) "Save As" KHONG goi CopyFile* - no mo file nguon de
// DOC (CreateFileW GENERIC_READ), doc noi dung vao buffer rieng, dong handle, roi
// CreateFileW GENERIC_WRITE/CREATE_ALWAYS ra file dich va WriteFile thang noi dung do.
// Khong co buoc "copy file co san" nao de CopyFileW/CopyFileExW bat duoc. Vi vay phai
// hook THEM CreateFileW, dung dung pattern "co nho ben vung" da chung minh dung o
// 04-clipboard/src/hookdll.cpp: khi process mo 1 file trong thu muc bao ve de doc, bat 1
// co nho g_hasOpenedProtectedFile va KHONG bao gio tu tat (vi nhieu app chi giu noi dung
// trong buffer rieng sau khi dong handle, theo doi theo "con handle dang mo" la sai). Khi
// co nay dang bat, CreateFileW nao tao file MOI de GHI (CREATE_ALWAYS/CREATE_NEW) ra ngoai
// thu muc bao ve se bi chan luon - bat ke app dung CopyFile* hay CreateFileW+WriteFile.
#include <windows.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#include <vector>
#include <string>
#include "../../common/dlp_config.h"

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

// Danh sach thu muc bao ve (da chuan hoa, co \ cuoi) - lay tu DIR: trong dlp_config.txt,
// neu khong co file cau hinh (hoac khong co rule DIR nao) thi fallback ve
// "<thu muc chua hookdll.dll>\protected\" de vi du van chay duoc ngay khi chua cau hinh.
static std::vector<std::wstring> g_protectedDirs;

static void InitProtectedDirs(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    wchar_t dllDir[MAX_PATH] = {0};
    if (lastSlash) wcsncpy_s(dllDir, MAX_PATH, dllPath, lastSlash - dllPath + 1);

    dlp::Config cfg;
    if (dlp::LoadConfig(dllDir, cfg) && !cfg.dirs.empty()) {
        g_protectedDirs = cfg.dirs;
        LogLine(L"Doc duoc dlp_config.txt - %zu thu muc bao ve (DIR:):\n", g_protectedDirs.size());
        for (auto& d : g_protectedDirs) LogLine(L"  DIR: %s\n", d.c_str());
    } else {
        g_protectedDirs.push_back(std::wstring(dllDir) + L"protected\\");
        LogLine(L"Khong co dlp_config.txt (hoac khong co rule DIR:) - dung mac dinh: %s\n",
                 g_protectedDirs[0].c_str());
    }
}

// true neu rawPath nam trong (hoac ngay ben trong) 1 thu muc bao ve bat ky. outNormalized
// nhan duong dan da chuan hoa (dung tiep cho log).
static bool IsUnderProtectedDir(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    if (!dlp::NormalizeAbsolutePath(rawPath, outNormalized, outCch)) return false;
    for (auto& dir : g_protectedDirs) {
        if (_wcsnicmp(outNormalized, dir.c_str(), dir.size()) == 0) return true;
    }
    return false;
}

// Co nho BEN VUNG suot doi process: "da tung mo 1 file trong thu muc bao ve de doc".
// Giong het ly do o 04-clipboard - khong theo doi theo handle con dang mo hay khong, vi
// nhieu app doc xong 1 lan la dong handle ngay nhung van giu noi dung trong buffer rieng.
static volatile LONG g_hasOpenedProtectedFile = 0;

static HANDLE (WINAPI *TrueCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;

// Chi coi la "tao file moi de ghi noi dung" (kieu Save As) neu KHONG PHAI dung disposition
// OPEN_EXISTING - day la gia tri DUY NHAT khong bao gio tao file moi/ghi de (chi mo lai
// file co san). Moi gia tri khac (CREATE_NEW, CREATE_ALWAYS, OPEN_ALWAYS, TRUNCATE_EXISTING)
// deu CO THE tao/ghi de file - LUC DAU chi liet ke CREATE_ALWAYS/CREATE_NEW, BO SOT
// OPEN_ALWAYS: da phat hien dung loai bug nay (dung sai danh sach disposition) khi gop logic
// nay sang 10-print-clipboard-screenshot (hook o tang NtCreateFile) - Notepad that dung
// OPEN_ALWAYS, khong phai CREATE_ALWAYS nhu doan ban dau. Sua luon o day cho nhat quan,
// tranh lap lai cung 1 loai sai sot o ca 2 noi.
static bool LooksLikeCreatingNewFile(DWORD dwCreationDisposition)
{
    return dwCreationDisposition != OPEN_EXISTING;
}

HANDLE WINAPI DetourCreateFileW(LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    wchar_t norm[MAX_PATH];
    bool underProtected = lpFileName && IsUnderProtectedDir(lpFileName, norm, MAX_PATH);

    if (underProtected && (dwDesiredAccess & GENERIC_READ)) {
        if (InterlockedExchange(&g_hasOpenedProtectedFile, 1) == 0) {
            LogLine(L"CreateFileW mo file trong thu muc bao ve \"%s\" pid=%lu - process nay tu gio bi gioi han (khong duoc tao file moi ra ngoai)\n",
                     lpFileName, GetCurrentProcessId());
        }
    }

    if (!underProtected && (dwDesiredAccess & GENERIC_WRITE) && LooksLikeCreatingNewFile(dwCreationDisposition)
        && g_hasOpenedProtectedFile) {
        LogLine(L"BLOCKED CreateFileW - process da tung mo file trong thu muc bao ve, khong duoc tao file moi \"%s\" o ngoai pid=%lu\n",
                 lpFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }

    HANDLE h = TrueCreateFileW(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
                                dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    DWORD savedErr = GetLastError();
    SetLastError(savedErr);
    return h;
}

BOOL WINAPI DetourCopyFileW(LPCWSTR lpExistingFileName, LPCWSTR lpNewFileName, BOOL bFailIfExists)
{
    wchar_t srcNorm[MAX_PATH], dstNorm[MAX_PATH];
    bool srcProtected = lpExistingFileName && IsUnderProtectedDir(lpExistingFileName, srcNorm, MAX_PATH);
    bool dstProtected = lpNewFileName && IsUnderProtectedDir(lpNewFileName, dstNorm, MAX_PATH);

    if (srcProtected && !dstProtected) {
        LogLine(L"BLOCKED CopyFileW - nguon trong thu muc bao ve, dich o ngoai: \"%s\" -> \"%s\" pid=%lu\n",
                 lpExistingFileName, lpNewFileName, GetCurrentProcessId());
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
    wchar_t srcNorm[MAX_PATH], dstNorm[MAX_PATH];
    bool srcProtected = lpExistingFileName && IsUnderProtectedDir(lpExistingFileName, srcNorm, MAX_PATH);
    bool dstProtected = lpNewFileName && IsUnderProtectedDir(lpNewFileName, dstNorm, MAX_PATH);

    if (srcProtected && !dstProtected) {
        LogLine(L"BLOCKED CopyFileExW - nguon trong thu muc bao ve, dich o ngoai: \"%s\" -> \"%s\" pid=%lu\n",
                 lpExistingFileName, lpNewFileName, GetCurrentProcessId());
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
        InitProtectedDirs(hModule);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueCopyFileW, DetourCopyFileW);
        DetourAttach(&(PVOID&)TrueCopyFileExW, DetourCopyFileExW);
        DetourAttach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueCopyFileW, DetourCopyFileW);
        DetourDetach(&(PVOID&)TrueCopyFileExW, DetourCopyFileExW);
        DetourDetach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
