// Ban GOP 09-print-clipboard + 03-screenshot-protection vao 1 DLL duy nhat - tiep tuc
// huong toi muc tieu "1 DLL lam tat ca" (xem hooks/MEMORY.md). 09-print-clipboard va
// 03-screenshot-protection VAN GIU NGUYEN, khong dong cham - thu muc nay la BAN MOI, doc
// lap, de doi chieu khi can.
//
// Phan in + clipboard (StartDocW/EndPage/EndDoc/AbortDoc, OpenClipboard/CloseClipboard/
// SetClipboardData/GetClipboardData/EmptyClipboard, theo doi file cam qua NtCreateFile)
// LAY NGUYEN TU 09-print-clipboard, khong doi gi.
//
// Phan chong chup man hinh (hook CreateWindowExW) LAY TU 03-screenshot-protection, kem
// fallback WDA_MONITOR neu may chay Windows cu hon 2004 (xem giai thich trong
// 03-screenshot-protection/src/hookdll.cpp). KHAC voi ban goc: o day CHI chan chup khi
// process dang/da tung mo file cam hoac nhan muc cao (dung chung IsProcessRestricted()
// voi logic chan in/clipboard) - window cua process "sach" van chup binh thuong.
#include <windows.h>
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#include <dbghelp.h>
#include "../../common/dlp_config.h"
#include "../../common/dlp_label.h"
#pragma comment(lib, "ntdll.lib")
// KHONG link tinh dbghelp.lib - xem giai thich trong hooks/05-printing/src/hookdll.cpp
// (loi "entry point not found" khi inject vao WINWORD.EXE do Word mang ban dbghelp.dll
// rieng, thieu ham). Nap dong tu System32 qua InitDbgHelp thay vi import table.

// NtCreateFile khong co trong winternl.h day du - tu khai bao prototype.
extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

extern "C" __declspec(dllexport) void DummyExport() {}

static CRITICAL_SECTION g_cs;
static __declspec(thread) bool t_inLog = false;
static wchar_t g_logPath[MAX_PATH] = {0};
static wchar_t g_processName[MAX_PATH] = {0}; // ten file .exe cua process bi inject, vd "WINWORD.EXE"

static void InitProcessName()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const wchar_t* base = wcsrchr(exePath, L'\\');
    wcscpy_s(g_processName, base ? base + 1 : exePath);
}

// Con tro ham dbghelp.dll - nap dong tu System32, giong 05-printing (xem InitDbgHelp).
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

// Cau hinh file/thu muc/tu khoa can bao ve - doc tu "dlp_config.txt", giong 05-printing.
static dlp::Config g_cfg;

static void InitPaths(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (!lastSlash) {
        wcscpy_s(g_logPath, MAX_PATH, L"hook_log.txt");
        return;
    }

    wchar_t dllDir[MAX_PATH];
    size_t dirLen = lastSlash - dllPath + 1;
    wcsncpy_s(dllDir, MAX_PATH, dllPath, dirLen);
    wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");

    if (!dlp::LoadConfig(dllDir, g_cfg)) {
        g_cfg.keywords.push_back(L"anpt");
        wchar_t defaultFile[MAX_PATH];
        wcscpy_s(defaultFile, dllDir);
        wcscat_s(defaultFile, L"anpt.txt");
        g_cfg.files.push_back(defaultFile);
        g_cfg.dirs.push_back(dllDir);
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
        fwprintf(f, L"[%02d:%02d:%02d.%03d] [%s] ", st.wHour, st.wMinute, st.wSecond,
                 st.wMilliseconds, g_processName[0] ? g_processName : L"?");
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

// ============================================================================
// Theo doi "file cam dang mo" - LAY NGUYEN TU 09-print-clipboard, dung CHUNG cho ca in
// lan clipboard (khong lien quan gi toi phan chong chup man hinh ben duoi).
// ============================================================================

struct TrackedHandle { HANDLE h; wchar_t path[MAX_PATH]; };
static TrackedHandle g_tracked[64];
static int g_trackedCount = 0;
static CRITICAL_SECTION g_trackCs;

static bool g_everOpenedForbidden = false;
static wchar_t g_everOpenedForbiddenPath[MAX_PATH] = {0};

static const unsigned char LABEL_BLOCK_THRESHOLD = 1;

static bool g_everOpenedHighLabel = false;
static wchar_t g_everOpenedHighLabelPath[MAX_PATH] = {0};
static unsigned char g_everOpenedHighLabelLevel = 0;

// Chi coi la "mo that" (co kha nang doc noi dung) khi DesiredAccess co FILE_READ_DATA/
// GENERIC_READ - xem giai thich chi tiet (Word tu cham Recent Files) trong
// hooks/05-printing/src/hookdll.cpp.
static bool HasRealContentReadAccess(ACCESS_MASK desiredAccess)
{
    return (desiredAccess & (FILE_READ_DATA | GENERIC_READ)) != 0;
}

// ============================================================================
// Danh sach top-level window CUA PROCESS NAY - de ap lai SetWindowDisplayAffinity cho
// window DA TUNG TON TAI TU TRUOC khi phat hien file cam/nhan cao (xem giai thich: HWND
// la 1 con so hop le mai mai, goi lai ham nay bat cu luc nao cung co tac dung, khong bat
// buoc phai goi dung luc CreateWindowExW).
// ============================================================================

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

static HWND g_windows[64];
static int g_windowCount = 0;
static CRITICAL_SECTION g_windowCs;

static void RememberWindow(HWND hwnd)
{
    EnterCriticalSection(&g_windowCs);
    bool exists = false;
    for (int i = 0; i < g_windowCount; i++) if (g_windows[i] == hwnd) { exists = true; break; }
    if (!exists && g_windowCount < _countof(g_windows)) g_windows[g_windowCount++] = hwnd;
    LeaveCriticalSection(&g_windowCs);
}

// Goi SetWindowDisplayAffinity (uu tien WDA_EXCLUDEFROMCAPTURE, fallback WDA_MONITOR neu
// may cu hon Windows 10 2004) len 1 window - dung chung cho ca luc tao window moi LAN luc
// ap lai hoi to cho window cu.
static void ApplyCaptureBlock(HWND hwnd, const wchar_t* reason)
{
    if (!IsWindow(hwnd)) return; // window co the da dong roi
    BOOL ok = SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
    DWORD affinityUsed = WDA_EXCLUDEFROMCAPTURE;
    if (!ok) {
        ok = SetWindowDisplayAffinity(hwnd, WDA_MONITOR);
        affinityUsed = WDA_MONITOR;
    }
    LogLine(L"SetWindowDisplayAffinity hwnd=%p (%s): affinity=0x%X ok=%d (err=%lu) pid=%lu\n",
             hwnd, reason, affinityUsed, ok, ok ? 0 : GetLastError(), GetCurrentProcessId());
}

// Goi NGAY KHI phat hien file cam/nhan cao LAN DAU - quet lai toan bo window da tung thay
// (ke ca window tao TRUOC khi file cam duoc mo) va ap chan chup cho tat ca.
static void ApplyCaptureBlockToAllTrackedWindows(const wchar_t* reason)
{
    EnterCriticalSection(&g_windowCs);
    HWND copy[64];
    int count = g_windowCount;
    for (int i = 0; i < count; i++) copy[i] = g_windows[i];
    LeaveCriticalSection(&g_windowCs);

    for (int i = 0; i < count; i++) ApplyCaptureBlock(copy[i], reason);
}

// EnumWindows callback - chay 1 lan luc DLL_PROCESS_ATTACH de nap san cac window DA TON
// TAI TU TRUOC khi DLL duoc inject (vd inject vao Notepad dang chay san) - nhung window
// nay khong bao gio di qua DetourCreateWindowExW.
static BOOL CALLBACK EnumWindowsCallback(HWND hwnd, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) RememberWindow(hwnd);
    return TRUE;
}

static void TrackLabelIfHigh(const wchar_t* normalizedPath, ACCESS_MASK desiredAccess)
{
    if (!normalizedPath || _wcsicmp(normalizedPath, g_logPath) == 0) return;
    if (!dlp_label::HasScannableExtension(normalizedPath)) return;

    dlp_label::Label lbl = dlp_label::GetLabel(normalizedPath);
    if (!lbl.found) {
        LogLine(L"Nhan noi dung: chua co nhan cho \"%s\" - coi la an toan, cho qua, pid=%lu\n",
                 normalizedPath, GetCurrentProcessId());
        return;
    }
    if (!lbl.verified) {
        LogLine(L"Nhan noi dung: co ADS nhung CHU KY SAI/khong doc duoc khoa cho \"%s\" - khong tin, cho qua, pid=%lu\n",
                 normalizedPath, GetCurrentProcessId());
        return;
    }
    LogLine(L"Nhan noi dung: \"%s\" level=%u (nguong chan=%u) DesiredAccess=0x%08X pid=%lu\n",
             normalizedPath, (unsigned)lbl.level, (unsigned)LABEL_BLOCK_THRESHOLD,
             (unsigned)desiredAccess, GetCurrentProcessId());
    if (lbl.level < LABEL_BLOCK_THRESHOLD) return;
    if (!HasRealContentReadAccess(desiredAccess)) {
        LogLine(L"Nhan noi dung: level cao nhung chi doc thuoc tinh (khong doc noi dung that) - BO QUA, khong tinh la da mo, \"%s\" pid=%lu\n",
                 normalizedPath, GetCurrentProcessId());
        return;
    }

    bool firstTime = false;
    EnterCriticalSection(&g_trackCs);
    if (!g_everOpenedHighLabel) {
        g_everOpenedHighLabel = true;
        g_everOpenedHighLabelLevel = lbl.level;
        wcsncpy_s(g_everOpenedHighLabelPath, normalizedPath, MAX_PATH - 1);
        firstTime = true;
    }
    LeaveCriticalSection(&g_trackCs);

    // Lan dau phat hien nhan cao - ap lai chan chup HOI TO cho moi window da tung thay,
    // ke ca window tao TU TRUOC luc nay (xem giai thich trong README: HWND van dung
    // duoc, goi lai SetWindowDisplayAffinity bat cu luc nao cung co tac dung).
    if (firstTime) ApplyCaptureBlockToAllTrackedWindows(L"phat hien nhan muc cao");
}

static void TrackIfForbidden(HANDLE h, const wchar_t* fullPath, ACCESS_MASK desiredAccess)
{
    if (h == INVALID_HANDLE_VALUE || h == nullptr || !fullPath) return;
    wchar_t normalized[MAX_PATH];
    if (!dlp::IsForbiddenPath(g_cfg, fullPath, normalized, _countof(normalized))) return;
    if (_wcsicmp(normalized, g_logPath) == 0) return;

    if (!HasRealContentReadAccess(desiredAccess)) {
        LogLine(L"File cam \"%s\" bi mo nhung CHI DOC THUOC TINH (DesiredAccess=0x%08X, khong co FILE_READ_DATA/GENERIC_READ) - BO QUA, khong tinh la da mo, pid=%lu\n",
                 normalized, (unsigned)desiredAccess, GetCurrentProcessId());
        return;
    }

    bool firstTime = false;
    EnterCriticalSection(&g_trackCs);
    if (g_trackedCount < _countof(g_tracked)) {
        g_tracked[g_trackedCount].h = h;
        wcsncpy_s(g_tracked[g_trackedCount].path, normalized, MAX_PATH - 1);
        g_trackedCount++;
    }
    if (!g_everOpenedForbidden) {
        g_everOpenedForbidden = true;
        wcsncpy_s(g_everOpenedForbiddenPath, normalized, MAX_PATH - 1);
        firstTime = true;
    }
    LeaveCriticalSection(&g_trackCs);
    LogLine(L"Theo doi file cam dang mo: \"%s\" handle=%p DesiredAccess=0x%08X pid=%lu\n",
             normalized, h, (unsigned)desiredAccess, GetCurrentProcessId());

    // Lan dau phat hien file cam - ap lai chan chup HOI TO cho moi window da tung thay.
    if (firstTime) ApplyCaptureBlockToAllTrackedWindows(L"phat hien file cam");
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

static bool ProcessHasForbiddenFileOpen(wchar_t* outPath, size_t outPathCch)
{
    EnterCriticalSection(&g_trackCs);
    bool found = g_everOpenedForbidden;
    if (found && outPath) wcsncpy_s(outPath, outPathCch, g_everOpenedForbiddenPath, outPathCch - 1);
    LeaveCriticalSection(&g_trackCs);
    return found;
}

static bool ProcessHasHighLabelOpen(wchar_t* outPath, size_t outPathCch, unsigned char* outLevel)
{
    EnterCriticalSection(&g_trackCs);
    bool found = g_everOpenedHighLabel;
    if (found) {
        if (outPath) wcsncpy_s(outPath, outPathCch, g_everOpenedHighLabelPath, outPathCch - 1);
        if (outLevel) *outLevel = g_everOpenedHighLabelLevel;
    }
    LeaveCriticalSection(&g_trackCs);
    return found;
}

// True neu process nay dang (hoac da tung) co file cam/nhan muc cao mo - dung CHUNG cho
// ca quyet dinh chan in LAN chan clipboard, thay vi moi nhom hook tu hoi rieng.
static bool IsProcessRestricted()
{
    return ProcessHasForbiddenFileOpen(nullptr, 0) || ProcessHasHighLabelOpen(nullptr, 0, nullptr);
}

static HANDLE (WINAPI *TrueCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;

HANDLE WINAPI DetourCreateFileW(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    // Pass-through - viec theo doi THUC SU xay ra o NtCreateFile ben duoi (xem giai
    // thich trong 05-printing/src/hookdll.cpp: goi them o day se theo doi TRUNG 2 lan).
    return TrueCreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
                            lpSecurityAttributes, dwCreationDisposition,
                            dwFlagsAndAttributes, hTemplateFile);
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
    if (NT_SUCCESS(st) && FileHandle && *FileHandle) {
        wchar_t finalPath[MAX_PATH];
        DWORD n = GetFinalPathNameByHandleW(*FileHandle, finalPath, MAX_PATH, FILE_NAME_NORMALIZED);
        if (n > 0 && n < MAX_PATH) {
            TrackIfForbidden(*FileHandle, finalPath, DesiredAccess);
            TrackLabelIfHigh(finalPath, DesiredAccess);
        }
    }
    return st;
}

static BOOL (WINAPI *TrueCloseHandle)(HANDLE) = CloseHandle;

BOOL WINAPI DetourCloseHandle(HANDLE h)
{
    UntrackHandle(h);
    return TrueCloseHandle(h);
}

// ============================================================================
// Chan IN - LAY NGUYEN TU 09-print-clipboard (StartDocW/EndPage/EndDoc/AbortDoc), 3 dieu
// kien song song: tu khoa cam trong ten job, file cam (dlp_config), nhan muc cao (dlp_label).
// ============================================================================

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
        if (pSymFromAddr && pSymFromAddr(proc, addr, &disp, sym)) {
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

// ============================================================================
// Chan CLIPBOARD - LAY NGUYEN TU 09-print-clipboard, dung IsProcessRestricted() (chung
// voi in). Co che shared memory lien-process GIU NGUYEN.
// ============================================================================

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

// ============================================================================
// Chong chup man hinh - LAY TU 03-screenshot-protection, hook CreateWindowExW. Dung
// chung ApplyCaptureBlock/RememberWindow voi phan "ap lai hoi to" o tren.
// ============================================================================

static HWND (WINAPI *TrueCreateWindowExW)(
    DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID) = CreateWindowExW;

HWND WINAPI DetourCreateWindowExW(
    DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
    HINSTANCE hInstance, LPVOID lpParam)
{
    HWND hwnd = TrueCreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle,
                                     X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);

    // Chi ap dung cho top-level window (khong co parent) - tranh spam len cac control con
    // (button, edit, ...) ma app tao rat nhieu.
    //
    // KHAC voi 03-screenshot-protection goc (ap dung cho MOI window khong dieu kien):
    // o day chi chan chup khi process DANG/DA tung mo file cam (dlp_config) hoac file co
    // nhan muc do >= nguong (dlp_label) - dung CHUNG dieu kien IsProcessRestricted() voi
    // chan in/clipboard. Neu process "sach" (chua tung mo file nhay cam), window tao ra
    // van chup duoc binh thuong, khong bi an - nhung van duoc GHI NHO (RememberWindow) de
    // sau nay, neu process do moi mo file cam, co the ap lai hoi to (xem
    // ApplyCaptureBlockToAllTrackedWindows).
    if (hwnd && hWndParent == NULL) {
        RememberWindow(hwnd);
        bool restricted = IsProcessRestricted();
        if (restricted) {
            ApplyCaptureBlock(hwnd, L"tao window luc da restricted");
            LogLine(L"CreateWindowExW - class=\"%s\" title=\"%s\" hwnd=%p - process dang/da mo "
                     L"file cam hoac nhan muc cao, pid=%lu\n",
                     lpClassName ? lpClassName : L"", lpWindowName ? lpWindowName : L"",
                     hwnd, GetCurrentProcessId());
        } else {
            LogLine(L"CreateWindowExW - class=\"%s\" title=\"%s\" hwnd=%p - process con \"sach\", "
                     L"KHONG chan chup, pid=%lu\n",
                     lpClassName ? lpClassName : L"", lpWindowName ? lpWindowName : L"",
                     hwnd, GetCurrentProcessId());
        }
    }

    return hwnd;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitProcessName();
        InitPaths(hModule);
        InitDbgHelp();
        InitializeCriticalSection(&g_cs);
        InitializeCriticalSection(&g_blockCs);
        InitializeCriticalSection(&g_trackCs);
        InitializeCriticalSection(&g_windowCs);
        setlocale(LC_ALL, ".UTF8");
        InitSharedState();
        // Nap san cac top-level window DA TON TAI TU TRUOC (vd inject vao app dang chay
        // san) - cac window nay khong bao gio di qua DetourCreateWindowExW.
        EnumWindows(EnumWindowsCallback, 0);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueStartDocW, DetourStartDocW);
        DetourAttach(&(PVOID&)TrueEndPage, DetourEndPage);
        DetourAttach(&(PVOID&)TrueEndDoc, DetourEndDoc);
        DetourAttach(&(PVOID&)TrueAbortDoc, DetourAbortDoc);
        DetourAttach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
        DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourAttach(&(PVOID&)TrueCloseHandle, DetourCloseHandle);
        DetourAttach(&(PVOID&)TrueOpenClipboard, DetourOpenClipboard);
        DetourAttach(&(PVOID&)TrueCloseClipboard, DetourCloseClipboard);
        DetourAttach(&(PVOID&)TrueSetClipboardData, DetourSetClipboardData);
        DetourAttach(&(PVOID&)TrueGetClipboardData, DetourGetClipboardData);
        DetourAttach(&(PVOID&)TrueEmptyClipboard, DetourEmptyClipboard);
        DetourAttach(&(PVOID&)TrueCreateWindowExW, DetourCreateWindowExW);
        DetourTransactionCommit();
        LogLine(L"=== attached (print+clipboard+screenshot), pid=%lu === cau hinh: %zu keyword, %zu file, %zu thu muc\n",
                 GetCurrentProcessId(), g_cfg.keywords.size(), g_cfg.files.size(), g_cfg.dirs.size());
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
        DetourDetach(&(PVOID&)TrueOpenClipboard, DetourOpenClipboard);
        DetourDetach(&(PVOID&)TrueCloseClipboard, DetourCloseClipboard);
        DetourDetach(&(PVOID&)TrueSetClipboardData, DetourSetClipboardData);
        DetourDetach(&(PVOID&)TrueGetClipboardData, DetourGetClipboardData);
        DetourDetach(&(PVOID&)TrueEmptyClipboard, DetourEmptyClipboard);
        DetourDetach(&(PVOID&)TrueCreateWindowExW, DetourCreateWindowExW);
        DetourTransactionCommit();
        if (g_shared) UnmapViewOfFile(g_shared);
        if (g_hMapping) CloseHandle(g_hMapping);
        DeleteCriticalSection(&g_trackCs);
        DeleteCriticalSection(&g_blockCs);
        DeleteCriticalSection(&g_windowCs);
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
