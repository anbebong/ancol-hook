#include "common.h"
#include "../../common/dlp_label.h"
#include <cstdio>
#include <cstdarg>

wchar_t g_logPath[MAX_PATH] = {0};
wchar_t g_processName[MAX_PATH] = {0}; // ten file .exe cua process bi inject, vd "WINWORD.EXE"
static wchar_t g_configPath[MAX_PATH] = {0};
static wchar_t g_dllDir[MAX_PATH] = {0};

static CRITICAL_SECTION g_cs;
static __declspec(thread) bool t_inLog = false;

static void InitProcessName()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const wchar_t* base = wcsrchr(exePath, L'\\');
    wcscpy_s(g_processName, base ? base + 1 : exePath);
}

static void InitPaths(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (!lastSlash) {
        wcscpy_s(g_logPath, MAX_PATH, L"hook_log.txt");
        wcscpy_s(g_configPath, MAX_PATH, L"dlp_config.txt");
        wcscpy_s(g_dllDir, MAX_PATH, L"");
        return;
    }

    size_t dirLen = lastSlash - dllPath + 1;
    wcsncpy_s(g_dllDir, MAX_PATH, dllPath, dirLen);
    wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");
    wcsncpy_s(g_configPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_configPath, MAX_PATH, L"dlp_config.txt");
}

// ============================================================================
// Cau hinh (UnifiedConfig) - co che tu dong nap lai. Xem thiet ke day du (ly do, rang
// buoc, luong xu ly, ket qua test rieng truoc khi ap dung vao day) trong
// hooks/11-reload-config/DESIGN.md. BAN RUT GON: 1 lan check, khong cho xac nhan on dinh
// lan 2 (viec sua file da duoc gioi han nen chap nhan rui ro con lai doi lay do tre chi
// ~N giay thay vi ~2N).
// ============================================================================

static const LONGLONG kConfigCheckIntervalMs = 30000;

static ucfg::UnifiedConfig* volatile g_cfgPtr = nullptr;
static SRWLOCK g_cfgLock = SRWLOCK_INIT;

static volatile LONG64 g_lastCheckTick = 0;
static FILETIME g_lastKnownWriteTime = {0, 0};

static IpConfigChangedCallback g_ipConfigCallback = nullptr;

static bool SameFileTime(const FILETIME& a, const FILETIME& b)
{
    return a.dwLowDateTime == b.dwLowDateTime && a.dwHighDateTime == b.dwHighDateTime;
}

// Parse toan bo dlp_config.txt (dinh dang GOP) thanh 1 UnifiedConfig MOI, cap phat heap,
// hoan toan doc lap voi g_cfgPtr dang dung. Neu khong doc duoc/0 rule hop le, dien gia tri
// mac dinh (giong hanh vi cu) de luon co it nhat 1 rule hoat dong ngay ca khi chua tao
// file cau hinh.
static ucfg::UnifiedConfig* ParseConfigFresh(bool* ok)
{
    ucfg::UnifiedConfig* cfg = new ucfg::UnifiedConfig();
    *ok = ucfg::LoadUnified(g_dllDir, *cfg);
    if (!*ok) {
        cfg->file.keywords.push_back(L"anpt");
        wchar_t defaultFile[MAX_PATH];
        wcscpy_s(defaultFile, g_dllDir);
        wcscat_s(defaultFile, L"anpt.txt");
        cfg->file.files.push_back(defaultFile);
        cfg->file.dirs.push_back(g_dllDir);
    }
    return cfg;
}

void Config_MaybeReload()
{
    LONGLONG now = (LONGLONG)GetTickCount64();
    LONGLONG last = g_lastCheckTick;
    if (now - last < kConfigCheckIntervalMs) return;
    if (InterlockedCompareExchange64(&g_lastCheckTick, now, last) != last) return;

    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(g_configPath, GetFileExInfoStandard, &attr)) {
        LogLine(L"RELOAD config - khong doc duoc thuoc tinh \"%s\" (file bi xoa?) - giu cau hinh cu\n", g_configPath);
        return;
    }
    FILETIME ftNow = attr.ftLastWriteTime;
    if (SameFileTime(ftNow, g_lastKnownWriteTime)) return;

    LogLine(L"RELOAD config - phat hien timestamp doi - dang doc lai dlp_config.txt...\n");
    bool ok;
    ucfg::UnifiedConfig* fresh = ParseConfigFresh(&ok);

    ucfg::UnifiedConfig* current = g_cfgPtr;
    size_t currentRuleCount = current ? ucfg::RuleCount(*current) : 0;

    if (!ok && currentRuleCount > 0) {
        LogLine(L"RELOAD config - config moi khong hop le/rong (dang dung co %zu rule) - BO QUA, giu cau hinh cu\n",
                 currentRuleCount);
        delete fresh;
        g_lastKnownWriteTime = ftNow;
        return;
    }

    AcquireSRWLockExclusive(&g_cfgLock);
    ucfg::UnifiedConfig* old = g_cfgPtr;
    g_cfgPtr = fresh;
    g_lastKnownWriteTime = ftNow;
    ReleaseSRWLockExclusive(&g_cfgLock);
    delete old;

    LogLine(L"RELOAD config - DA AP DUNG: %zu file, %zu dir, %zu filename, %zu keyword, %zu ip, %zu cidr, %zu domain (mode=%s)\n",
             fresh->file.files.size(), fresh->file.dirs.size(), fresh->file.filenames.size(),
             fresh->file.keywords.size(), fresh->ips.size(), fresh->cidrs.size(), fresh->domains.size(),
             fresh->ipBlacklist ? L"BLACKLIST" : L"WHITELIST");

    if (g_ipConfigCallback) g_ipConfigCallback(*fresh);
}

bool IsForbiddenPathSafe(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    AcquireSRWLockShared(&g_cfgLock);
    ucfg::UnifiedConfig* cfg = g_cfgPtr;
    bool forbidden = cfg && dlp::IsForbiddenPath(cfg->file, rawPath, outNormalized, outCch);
    ReleaseSRWLockShared(&g_cfgLock);
    return forbidden;
}

void Config_GetCounts(size_t* outFiles, size_t* outDirs, size_t* outFilenames,
                       size_t* outKeywords, size_t* outIps, size_t* outCidrs, size_t* outDomains)
{
    AcquireSRWLockShared(&g_cfgLock);
    ucfg::UnifiedConfig* cfg = g_cfgPtr;
    if (outFiles) *outFiles = cfg ? cfg->file.files.size() : 0;
    if (outDirs) *outDirs = cfg ? cfg->file.dirs.size() : 0;
    if (outFilenames) *outFilenames = cfg ? cfg->file.filenames.size() : 0;
    if (outKeywords) *outKeywords = cfg ? cfg->file.keywords.size() : 0;
    if (outIps) *outIps = cfg ? cfg->ips.size() : 0;
    if (outCidrs) *outCidrs = cfg ? cfg->cidrs.size() : 0;
    if (outDomains) *outDomains = cfg ? cfg->domains.size() : 0;
    ReleaseSRWLockShared(&g_cfgLock);
}

void Config_SubscribeIpChanges(IpConfigChangedCallback cb)
{
    g_ipConfigCallback = cb;
    AcquireSRWLockShared(&g_cfgLock);
    ucfg::UnifiedConfig* cfg = g_cfgPtr;
    if (cfg && cb) cb(*cfg); // dong bo NGAY voi config da nap san (vd luc NetworkGuard_Attach chay sau Common_Init)
    ReleaseSRWLockShared(&g_cfgLock);
}

void LogLine(const wchar_t* fmt, ...)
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

bool HasRealContentReadAccess(ACCESS_MASK desiredAccess)
{
    return (desiredAccess & (FILE_READ_DATA | GENERIC_READ)) != 0;
}

// ============================================================================
// Theo doi "file cam dang mo" + nhan noi dung (dlp_label) - dung CHUNG cho moi tinh nang.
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

static RestrictionDetectedCallback g_restrictionCallback = nullptr;

void RegisterRestrictionDetectedCallback(RestrictionDetectedCallback cb)
{
    g_restrictionCallback = cb;
}

// DINH NGHIA DUY NHAT cho "file nhay cam" - xem giai thich day du trong common.h. Ham nay
// la STATELESS (chi xet dung file "rawPath" ngay luc goi, khong nho gi ve qua khu) - dung
// cho moi noi can xac dinh dung doi tuong, ke ca cac ham TrackIfForbidden/TrackLabelIfHigh
// (kieu "sticky") lan CopyFileW/chan doc sau ket noi mang la (kieu "ngay file hien tai").
bool IsFileSensitive(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    if (IsForbiddenPathSafe(rawPath, outNormalized, outCch)) return true;
    if (!dlp_label::HasScannableExtension(outNormalized)) return false;

    dlp_label::Label lbl = dlp_label::GetLabel(outNormalized);
    if (!lbl.found || !lbl.verified) return false;
    return lbl.level >= LABEL_BLOCK_THRESHOLD;
}

void TrackLabelIfHigh(const wchar_t* normalizedPath, ACCESS_MASK desiredAccess)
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

    if (firstTime && g_restrictionCallback) g_restrictionCallback(L"phat hien nhan muc cao");
}

void TrackIfForbidden(HANDLE h, const wchar_t* fullPath, ACCESS_MASK desiredAccess)
{
    if (h == INVALID_HANDLE_VALUE || h == nullptr || !fullPath) return;
    wchar_t normalized[MAX_PATH];
    if (!IsForbiddenPathSafe(fullPath, normalized, _countof(normalized))) return;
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

    if (firstTime && g_restrictionCallback) g_restrictionCallback(L"phat hien file cam");
}

void UntrackHandle(HANDLE h)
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

bool ProcessHasForbiddenFileOpen(wchar_t* outPath, size_t outPathCch)
{
    EnterCriticalSection(&g_trackCs);
    bool found = g_everOpenedForbidden;
    if (found && outPath) wcsncpy_s(outPath, outPathCch, g_everOpenedForbiddenPath, outPathCch - 1);
    LeaveCriticalSection(&g_trackCs);
    return found;
}

bool ProcessHasHighLabelOpen(wchar_t* outPath, size_t outPathCch, unsigned char* outLevel)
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

bool IsProcessRestricted()
{
    return ProcessHasForbiddenFileOpen(nullptr, 0) || ProcessHasHighLabelOpen(nullptr, 0, nullptr);
}

void Common_Init(HMODULE hModule)
{
    InitProcessName();
    InitPaths(hModule);
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_trackCs);

    // Nap cau hinh LAN DAU - ghi luon g_lastKnownWriteTime = timestamp that cua file NGAY
    // LUC NAY, de lan check DAU TIEN sau nay thay "giong" neu khong ai sua gi them - tranh
    // 1 lan reload "khong can thiet" ngay sau khi vua moi nap. Xem chi tiet trong
    // hooks/11-reload-config/DESIGN.md.
    bool initOk;
    g_cfgPtr = ParseConfigFresh(&initOk);
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (GetFileAttributesExW(g_configPath, GetFileExInfoStandard, &attr)) {
        g_lastKnownWriteTime = attr.ftLastWriteTime;
    }
}

void Common_Shutdown()
{
    delete g_cfgPtr;
    g_cfgPtr = nullptr;
    DeleteCriticalSection(&g_trackCs);
    DeleteCriticalSection(&g_cs);
}
