// Hook in an o tang GDI (StartDocW/EndPage/EndDoc/AbortDoc) - diem vao chuan moi
// app dung khi goi lenh in, bat ke in ra may in thuc hay PDF/XPS ao.
//
// LY DO KET HOP THEM HOOK MO FILE (CreateFileW/NtCreateFile, giong 01-file-open):
// Ban dau vi du nay chi chan in dua vao DOCINFOW.lpszDocName (ten job in app tu dat) -
// day la THONG TIN KHONG DANG TIN: no khong phai duong dan file that tren dia, chi la
// chuoi hien thi app tu dien (ten cua so/tieu de tai lieu voi Word, document.title voi
// Chrome...) - doi ten file hoac mo bang app khac la ne duoc ngay ma noi dung file cam
// khong he thay doi.
//
// Hook o tang GDI (StartDocW) LA DUNG CHO (phai giu, khong chuyen xuong spoolsv.exe -
// xem hooks/README.md: chuyen xuong diem hop luu thap hon se MAT ngu canh "day la file
// nao", giong bai hoc o 02-copy-saveas), nhung CAN BIET DUNG FILE THAT thay vi tin ten
// job. Giai phap: hook them CreateFileW/NtCreateFile NGAY TRONG CUNG PROCESS DANG BI
// INJECT nay de tu theo doi "process nay hien dang co file cam nao dang mo" (dua theo
// ten file that, khong phai ten job in). Khi StartDocW duoc goi, chan neu CA tai HAI
// dieu kien - ten job chua tu khoa CAM (giu de tuong thich nguoc) LAN co file cam dang
// mo trong process (dang tin cay hon nhieu, vi la duong dan that tren dia).
#include <windows.h>
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "ntdll.lib")

// NtCreateFile khong co trong winternl.h day du - tu khai bao prototype, giong 01-file-open.
extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

extern "C" __declspec(dllexport) void DummyExport() {}

static CRITICAL_SECTION g_cs;
static __declspec(thread) bool t_inLog = false;
static wchar_t g_logPath[MAX_PATH] = {0};

// File/thu muc duoc bao ve, xac dinh theo VI TRI THAT TREN DIA - khong con so khop
// theo tu khoa trong ten file nua. g_protectedFile la duong dan day du toi anpt.txt
// (cung thu muc voi hookdll.dll - noi file test nay dang nam that su); g_protectedDir
// la thu muc chua no (co dau \ cuoi) - BAT KY file nao trong thu muc nay cung bi chan,
// khong rieng anpt.txt.
static wchar_t g_protectedFile[MAX_PATH] = {0};
static wchar_t g_protectedDir[MAX_PATH] = {0};

static void InitPaths(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (lastSlash) {
        size_t dirLen = lastSlash - dllPath + 1;
        wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
        wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");
        wcsncpy_s(g_protectedDir, MAX_PATH, dllPath, dirLen);
        wcsncpy_s(g_protectedFile, MAX_PATH, dllPath, dirLen);
        wcscat_s(g_protectedFile, MAX_PATH, L"anpt.txt");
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

static const wchar_t* kBlockedKeyword = L"anpt"; // chan in neu ten tai lieu HOAC ten file chua tu khoa nay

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

// Chuan hoa duong dan ve dang tuyet doi de so sanh - xu ly ca duong dan NT kieu
// "\??\C:\..." ma ObjectAttributes->ObjectName cua NtCreateFile tra ve (khong phai
// duong dan Win32 binh thuong, GetFullPathNameW se hieu sai neu khong bo tien to nay
// truoc). Tra ve true va ghi vao outNormalized neu chuyen doi thanh cong.
static bool NormalizeAbsolutePath(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    if (!rawPath || !rawPath[0]) return false;
    const wchar_t* p = rawPath;
    if (wcsncmp(p, L"\\??\\", 4) == 0) p += 4;
    else if (wcsncmp(p, L"\\\\?\\", 4) == 0) p += 4;

    wchar_t full[MAX_PATH];
    DWORD n = GetFullPathNameW(p, MAX_PATH, full, nullptr);
    if (n == 0 || n >= MAX_PATH) return false;
    wcsncpy_s(outNormalized, outCch, full, outCch - 1);
    return true;
}

// File cam duoc xac dinh theo VI TRI THAT (g_protectedFile/g_protectedDir, xem InitPaths),
// khong con so khop theo tu khoa trong ten nua: chan dung file anpt.txt hien tai, HOAC
// bat ky file nao nam trong cung thu muc chua no.
static bool IsForbiddenPath(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    if (!NormalizeAbsolutePath(rawPath, outNormalized, outCch)) return false;
    if (_wcsicmp(outNormalized, g_protectedFile) == 0) return true;
    size_t dirLen = wcslen(g_protectedDir);
    return _wcsnicmp(outNormalized, g_protectedDir, dirLen) == 0;
}

// --- Theo doi file cam dang mo trong CHINH process nay (dua theo VI TRI THAT tren
// dia, qua CreateFileW/NtCreateFile), de StartDocW kiem tra duoc "co file cam dang mo
// khong" thay vi chi tin ten job in. Khong chan viec MO file o day (file thuong van mo
// binh thuong) - chi chan luc IN (StartDocW) neu dang co file cam mo.
struct TrackedHandle { HANDLE h; wchar_t path[MAX_PATH]; };
static TrackedHandle g_tracked[64];
static int g_trackedCount = 0;
static CRITICAL_SECTION g_trackCs;

static void TrackIfForbidden(HANDLE h, const wchar_t* fullPath)
{
    if (h == INVALID_HANDLE_VALUE || h == nullptr || !fullPath) return;
    wchar_t normalized[MAX_PATH];
    if (!IsForbiddenPath(fullPath, normalized, _countof(normalized))) return;

    EnterCriticalSection(&g_trackCs);
    if (g_trackedCount < _countof(g_tracked)) {
        g_tracked[g_trackedCount].h = h;
        wcsncpy_s(g_tracked[g_trackedCount].path, normalized, MAX_PATH - 1);
        g_trackedCount++;
    }
    LeaveCriticalSection(&g_trackCs);
    LogLine(L"Theo doi file cam dang mo (cho kiem tra luc in): \"%s\" handle=%p pid=%lu\n",
             normalized, h, GetCurrentProcessId());
}

static void UntrackHandle(HANDLE h)
{
    EnterCriticalSection(&g_trackCs);
    for (int i = 0; i < g_trackedCount; i++) {
        if (g_tracked[i].h == h) {
            LogLine(L"Ngung theo doi (da dong) file cam: \"%s\" handle=%p pid=%lu\n",
                     g_tracked[i].path, h, GetCurrentProcessId());
            g_tracked[i] = g_tracked[g_trackedCount - 1];
            g_trackedCount--;
            break;
        }
    }
    LeaveCriticalSection(&g_trackCs);
}

// Co it nhat 1 file cam dang mo trong process nay khong - tra ve duong dan dau tien
// tim thay (de log) qua outPath neu khac null.
static bool ProcessHasForbiddenFileOpen(wchar_t* outPath, size_t outPathCch)
{
    EnterCriticalSection(&g_trackCs);
    bool found = g_trackedCount > 0;
    if (found && outPath) wcsncpy_s(outPath, outPathCch, g_tracked[0].path, outPathCch - 1);
    LeaveCriticalSection(&g_trackCs);
    return found;
}

static HANDLE (WINAPI *TrueCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;

HANDLE WINAPI DetourCreateFileW(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    // KHONG chan o day - vi du nay chi chan luc IN, viec mo file (de xem/sua) van cho
    // phep binh thuong. KHONG tu goi TrackIfForbidden o day: CreateFileW noi bo di qua
    // NtCreateFile (hook ben duoi) nen se duoc theo doi dung 1 lan tai do - goi them o
    // day se theo doi TRUNG 2 lan cho cung 1 handle, trong khi CloseHandle chi go theo
    // doi 1 lan => con sot 1 ban ghi "ma" mai mai, gay chan nham cac lan in sau du file
    // da dong that su. Chi la pass-through, giu lai de log neu can trong tuong lai.
    HANDLE h = TrueCreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
                                lpSecurityAttributes, dwCreationDisposition,
                                dwFlagsAndAttributes, hTemplateFile);
    return h;
}

static NTSTATUS (NTAPI *TrueNtCreateFile)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
    ULONG, ULONG, ULONG, ULONG, PVOID, ULONG) = NtCreateFile;

NTSTATUS NTAPI DetourNtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength)
{
    NTSTATUS st = TrueNtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                                    AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                                    CreateOptions, EaBuffer, EaLength);
    // KHONG tu parse ObjectAttributes->ObjectName: da gap thuc te no co the la duong
    // dan day du (NT "\??\C:\..."), co the la ten TUONG DOI so voi mot RootDirectory
    // handle khac (vd mo file bang duong dan tuong doi that, hoac mo cac object/device
    // noi bo nhu "MountPointManager") - tu suy ra duong dan tuyet doi tu chuoi tho de
    // dong doan truong hop nay rat de sai (da thuc te bi chan nham/bo sot do hieu lam
    // "MountPointManager" la file nam trong thu muc bao ve). Thay vao do, sau khi mo
    // THANH CONG, dung GetFinalPathNameByHandleW tren CHINH handle vua mo - OS tra ve
    // dung duong dan chuan tuyet doi neu day la file that tren dia, va se THAT BAI (bo
    // qua) voi cac object khong phai file he thong tap tin (device, pipe...) - tu dong
    // loai tru dung cac truong hop gay nham lan o tren ma khong can tu doan dinh dang.
    if (NT_SUCCESS(st) && FileHandle && *FileHandle) {
        wchar_t finalPath[MAX_PATH];
        DWORD n = GetFinalPathNameByHandleW(*FileHandle, finalPath, MAX_PATH, FILE_NAME_NORMALIZED);
        if (n > 0 && n < MAX_PATH) TrackIfForbidden(*FileHandle, finalPath);
    }
    return st;
}

static BOOL (WINAPI *TrueCloseHandle)(HANDLE) = CloseHandle;

BOOL WINAPI DetourCloseHandle(HANDLE h)
{
    UntrackHandle(h);
    return TrueCloseHandle(h);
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

    wchar_t forbiddenPath[MAX_PATH] = L"";
    bool hasForbiddenOpen = ProcessHasForbiddenFileOpen(forbiddenPath, _countof(forbiddenPath));

    if (ContainsCaseInsensitive(docName, kBlockedKeyword)) {
        LogLine(L"BLOCKED StartDocW - ten tai lieu chua tu khoa cam \"%s\": \"%s\" pid=%lu\n",
                 kBlockedKeyword, docName, GetCurrentProcessId());
        MarkBlocked(hdc);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0; // <=0 bao hieu loi, spooler huy job ngay, chua ghi trang nao
    }

    // Kiem tra DANG TIN CAY HON: du ten job in khong he lien quan toi tu khoa cam
    // (vd doi ten tai lieu, hoac Chrome dat ten job theo tieu de trang web khong lien
    // quan), neu process nay dang co 1 file cam THAT SU dang mo (biet qua CreateFileW/
    // NtCreateFile o tren) thi van chan - vi rat co kha nang day la lenh in chinh file do.
    if (hasForbiddenOpen) {
        LogLine(L"BLOCKED StartDocW - process dang mo file cam \"%s\" (ten job in: \"%s\"), pid=%lu\n",
                 forbiddenPath, docName, GetCurrentProcessId());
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
        InitPaths(hModule);
        SymInitialize(GetCurrentProcess(), NULL, TRUE);
        InitializeCriticalSection(&g_cs);
        InitializeCriticalSection(&g_blockCs);
        InitializeCriticalSection(&g_trackCs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueStartDocW, DetourStartDocW);
        DetourAttach(&(PVOID&)TrueEndPage, DetourEndPage);
        DetourAttach(&(PVOID&)TrueEndDoc, DetourEndDoc);
        DetourAttach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
        DetourAttach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourAttach(&(PVOID&)TrueCloseHandle, DetourCloseHandle);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu === file bao ve: \"%s\", thu muc bao ve: \"%s\"\n",
                 GetCurrentProcessId(), g_protectedFile, g_protectedDir);
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueStartDocW, DetourStartDocW);
        DetourDetach(&(PVOID&)TrueEndPage, DetourEndPage);
        DetourDetach(&(PVOID&)TrueEndDoc, DetourEndDoc);
        DetourDetach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
        DetourDetach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourDetach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourDetach(&(PVOID&)TrueCloseHandle, DetourCloseHandle);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_trackCs);
        DeleteCriticalSection(&g_blockCs);
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
