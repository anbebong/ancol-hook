#include "common.h"
#include "../../common/dlp_label.h"
#include <cstdio>
#include <cstdarg>

dlp::Config g_cfg;
wchar_t g_logPath[MAX_PATH] = {0};
wchar_t g_processName[MAX_PATH] = {0}; // ten file .exe cua process bi inject, vd "WINWORD.EXE"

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
}

void Common_Shutdown()
{
    DeleteCriticalSection(&g_trackCs);
    DeleteCriticalSection(&g_cs);
}
