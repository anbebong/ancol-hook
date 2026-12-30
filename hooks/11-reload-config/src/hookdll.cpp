// Test RIENG co che tu dong nap lai (reload) dlp_config.txt khi DLL dang chay, KHONG can
// restart process - xem thiet ke day du (ly do, rang buoc, luong xu ly) trong
// ../DESIGN.md. Chi hook NtCreateFile, dung dinh dang config GOP (unified_config.h: ca
// file-rule FILE:/DIR:/FILENAME:/KEYWORD: LAN ip-rule IPMODE:/IP: trong CUNG 1 file) - de
// giu test don gian nhat co the - KHONG gop vao all-in-one cho toi khi xac nhan co che
// nay dung that.
//
// Chan mo/doc file neu duong dan nam trong vung cam (FILE:/DIR: trong dlp_config.txt).
// Phan ip-rule (IPMODE:/IP:) o ban nay CHI duoc PARSE + RELOAD de kiem chung, CHUA noi
// voi hook mang nao (do nam ngoai pham vi test reload).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#include "../../common/unified_config.h"

#pragma comment(lib, "ntdll.lib")

extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

extern "C" __declspec(dllexport) void DummyExport() {}

#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#endif

static CRITICAL_SECTION g_logCs;
static __declspec(thread) bool t_inLog = false;
static wchar_t g_logPath[MAX_PATH] = {0};
static wchar_t g_configPath[MAX_PATH] = {0};

static void LogLine(const wchar_t* fmt, ...)
{
    if (t_inLog) return;
    t_inLog = true;
    EnterCriticalSection(&g_logCs);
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
    LeaveCriticalSection(&g_logCs);
    t_inLog = false;
}

// ============================================================================
// Co che reload - xem DESIGN.md. N giay DAT NGAN (5s) de test nhanh - se tang len khi ap
// dung vao all-in-one (vd 30-60s).
// ============================================================================

static const LONGLONG kCheckIntervalMs = 5000;

static ucfg::UnifiedConfig* volatile g_cfgPtr = nullptr;
static SRWLOCK g_cfgLock = SRWLOCK_INIT;

static volatile LONG64 g_lastCheckTick = 0;
static FILETIME g_lastKnownWriteTime = {0, 0};

static bool SameFileTime(const FILETIME& a, const FILETIME& b)
{
    return a.dwLowDateTime == b.dwLowDateTime && a.dwHighDateTime == b.dwHighDateTime;
}

// Parse toan bo dlp_config.txt (dinh dang GOP - ca file-rule lan ip-rule) thanh 1
// UnifiedConfig MOI, cap phat heap, hoan toan doc lap voi g_cfgPtr dang dung - KHONG dung
// ham nay de ghi truc tiep len g_cfgPtr. Tra ve ket qua LoadUnified() (true neu co >=1
// rule hop le, file HOAC ip) qua *ok.
static ucfg::UnifiedConfig* ParseConfigFresh(bool* ok)
{
    ucfg::UnifiedConfig* cfg = new ucfg::UnifiedConfig();
    wchar_t dllDir[MAX_PATH];
    wcscpy_s(dllDir, g_configPath);
    wchar_t* lastSlash = wcsrchr(dllDir, L'\\');
    if (lastSlash) *(lastSlash + 1) = L'\0';
    *ok = ucfg::LoadUnified(dllDir, *cfg);
    return cfg;
}

// Chay o DAU moi lan hook duoc goi - xem DESIGN.md (ban rut gon, 1 lan check, khong cho
// xac nhan on dinh lan 2 - viec sua file da duoc gioi han nen chap nhan rui ro con lai,
// doi lay do tre chi ~N giay thay vi ~2N). Cuc re khi chua toi han check (1 phep so sanh
// GetTickCount64), chi "tra gia" (doc file, parse) dung 1 lan moi khi phat hien timestamp
// doi.
static void MaybeReloadConfig()
{
    // Buoc 1: GATE bang CAS - chi 1 thread duoc "thang" moi N giay.
    LONGLONG now = (LONGLONG)GetTickCount64();
    LONGLONG last = g_lastCheckTick;
    if (now - last < kCheckIntervalMs) return; // chua toi han, moi thread khac deu dung o day
    if (InterlockedCompareExchange64(&g_lastCheckTick, now, last) != last) return; // thread khac thang

    // Tu day chi CHINH thread nay (trong N giay nay) chay tiep.
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(g_configPath, GetFileExInfoStandard, &attr)) {
        LogLine(L"RELOAD - khong doc duoc thuoc tinh \"%s\" (file bi xoa?) - giu cau hinh cu\n", g_configPath);
        return;
    }
    FILETIME ftNow = attr.ftLastWriteTime;

    // Buoc 3: so voi ban DANG DUNG - giong het thi khong co gi doi, dung lai.
    if (SameFileTime(ftNow, g_lastKnownWriteTime)) return;

    // Buoc 4: CO THAY DOI - doc + parse NGAY, khong cho them lan check nao nua.
    LogLine(L"RELOAD - phat hien timestamp doi - dang doc lai dlp_config.txt...\n");
    bool ok;
    ucfg::UnifiedConfig* fresh = ParseConfigFresh(&ok);

    ucfg::UnifiedConfig* current = g_cfgPtr;
    size_t currentRuleCount = current ? ucfg::RuleCount(*current) : 0;

    // Buoc 4 (kiem tra): LoadConfig that bai (khong mo duoc/0 rule) trong khi dang dung co
    // rule - day la dau hieu "doc hong/file rong bat thuong" - HUY, giu cau hinh cu.
    if (!ok && currentRuleCount > 0) {
        LogLine(L"RELOAD - config moi khong hop le/rong (dang dung co %zu rule) - BO QUA, giu cau hinh cu\n",
                 currentRuleCount);
        delete fresh;
        g_lastKnownWriteTime = ftNow; // khong lap lai canh bao nay moi lan check neu khong doi them
        return;
    }

    // Buoc 5: ap dung - SRWLock Exclusive, xoa ban cu NGAY (an toan vi Exclusive dam bao
    // khong con ai dang doc).
    AcquireSRWLockExclusive(&g_cfgLock);
    ucfg::UnifiedConfig* old = g_cfgPtr;
    g_cfgPtr = fresh;
    g_lastKnownWriteTime = ftNow;
    ReleaseSRWLockExclusive(&g_cfgLock);
    delete old;

    LogLine(L"RELOAD - DA AP DUNG cau hinh moi: %zu file, %zu dir, %zu filename, %zu keyword, %zu ip, %zu cidr, %zu domain (mode=%s)\n",
             fresh->file.files.size(), fresh->file.dirs.size(), fresh->file.filenames.size(),
             fresh->file.keywords.size(), fresh->ips.size(), fresh->cidrs.size(), fresh->domains.size(),
             fresh->ipBlacklist ? L"BLACKLIST" : L"WHITELIST");
}

// ============================================================================
// Hook NtCreateFile - chan mo/doc file neu duong dan nam trong vung cam (FILE:/DIR:).
// ============================================================================

static NTSTATUS (NTAPI *TrueNtCreateFile)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
    ULONG, ULONG, ULONG, ULONG, PVOID, ULONG) = NtCreateFile;

NTSTATUS NTAPI DetourNtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength)
{
    MaybeReloadConfig(); // Buoc 1-7 (tu dung lai ngay o buoc 1 neu chua toi han check)

    wchar_t nameBuf[512] = L"";
    if (ObjectAttributes && ObjectAttributes->ObjectName && ObjectAttributes->ObjectName->Buffer) {
        USHORT len = ObjectAttributes->ObjectName->Length / sizeof(WCHAR);
        if (len >= _countof(nameBuf)) len = _countof(nameBuf) - 1;
        memcpy(nameBuf, ObjectAttributes->ObjectName->Buffer, len * sizeof(WCHAR));
        nameBuf[len] = L'\0';
    }

    // Buoc 8: doc g_cfgPtr qua SRWLock Shared - nhieu thread doc dong thoi duoc, chi chan
    // nhau dung luc buoc 7 (AcquireSRWLockExclusive) dang chay (hiem, vai chuc giay/lan).
    bool forbidden = false;
    wchar_t norm[MAX_PATH];
    AcquireSRWLockShared(&g_cfgLock);
    ucfg::UnifiedConfig* cfg = g_cfgPtr; // doc DUNG 1 LAN, dung bien cuc bo nay cho het ham
    if (cfg) forbidden = dlp::IsForbiddenPath(cfg->file, nameBuf, norm, _countof(norm));
    ReleaseSRWLockShared(&g_cfgLock);

    if (forbidden && (DesiredAccess & (FILE_READ_DATA | GENERIC_READ))) {
        LogLine(L"BLOCKED NtCreateFile - duong dan nam trong vung cam: \"%s\" pid=%lu\n",
                 nameBuf, GetCurrentProcessId());
        if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
        return STATUS_ACCESS_DENIED;
    }

    return TrueNtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                             AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                             CreateOptions, EaBuffer, EaLength);
}

static void InitPaths(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (!lastSlash) {
        wcscpy_s(g_logPath, MAX_PATH, L"hook_log.txt");
        wcscpy_s(g_configPath, MAX_PATH, L"dlp_config.txt");
        return;
    }
    wchar_t dllDir[MAX_PATH];
    size_t dirLen = lastSlash - dllPath + 1;
    wcsncpy_s(dllDir, MAX_PATH, dllPath, dirLen);
    wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");
    wcsncpy_s(g_configPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_configPath, MAX_PATH, L"dlp_config.txt");
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_logCs);
        InitPaths(hModule);
        setlocale(LC_ALL, ".UTF8");

        // Nap cau hinh LAN DAU (giong cach cac vi du khac lam o DllMain) - ghi luon
        // g_lastKnownWriteTime = timestamp that cua file NGAY LUC NAY, de lan check DAU
        // TIEN sau nay thay "giong" (buoc 3) neu khong ai sua gi them - tranh 1 lan reload
        // "khong can thiet" ngay sau khi vua moi nap.
        bool initOk;
        g_cfgPtr = ParseConfigFresh(&initOk);
        WIN32_FILE_ATTRIBUTE_DATA attr;
        if (GetFileAttributesExW(g_configPath, GetFileExInfoStandard, &attr)) {
            g_lastKnownWriteTime = attr.ftLastWriteTime;
        }

        LogLine(L"=== attached, pid=%lu === %zu file, %zu dir, %zu filename, %zu keyword, %zu ip, %zu cidr, %zu domain (mode=%s, chu ky check=%lldms)\n",
                 GetCurrentProcessId(), g_cfgPtr->file.files.size(), g_cfgPtr->file.dirs.size(),
                 g_cfgPtr->file.filenames.size(), g_cfgPtr->file.keywords.size(),
                 g_cfgPtr->ips.size(), g_cfgPtr->cidrs.size(), g_cfgPtr->domains.size(),
                 g_cfgPtr->ipBlacklist ? L"BLACKLIST" : L"WHITELIST", kCheckIntervalMs);

        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        delete g_cfgPtr;
        DeleteCriticalSection(&g_logCs);
    }
    return TRUE;
}
