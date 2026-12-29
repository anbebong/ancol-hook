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
#include "../../common/dlp_config.h"
#include "../../common/dlp_label.h"
#pragma comment(lib, "ntdll.lib")
// KHONG link tinh dbghelp.lib: da gap loi thuc nghiem khi inject vao WINWORD.EXE -
// "entry point not found" vi Word mang theo 1 ban dbghelp.dll RIENG trong thu muc cai
// Office (vd "...\Office16\dbghelp.dll", thieu ham can dung). Link tinh (import table)
// khien Windows loader tim theo thu tu chuan - thu muc tien trinh chinh (Office16)
// DUOC UU TIEN truoc System32 - nen nap NHAM ban Office cu/thieu ham, loi ngay tu luc
// nap DLL, truoc ca khi DllMain chay. Sua bang cach tu LoadLibraryW ban System32 theo
// DUONG DAN TUYET DOI (xem InitDbgHelp), roi GetProcAddress cac ham can, KHONG dung
// import table nua.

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
static wchar_t g_processName[MAX_PATH] = {0}; // ten file .exe cua process bi inject, vd "WINWORD.EXE"

static void InitProcessName()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const wchar_t* base = wcsrchr(exePath, L'\\');
    wcscpy_s(g_processName, base ? base + 1 : exePath);
}

// Con tro ham dbghelp.dll - nap dong tu System32 (xem InitDbgHelp), KHONG dung import
// table/link tinh. Neu nap that bai, 2 con tro nay van la nullptr - LogCallStack kiem
// tra null truoc khi goi, chi mat tinh nang in stack trace trong log, KHONG crash/loi
// nap DLL nhu truoc.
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

// Cau hinh file/thu muc/tu khoa can bao ve - doc tu "dlp_config.txt" (cung thu muc voi
// hookdll.dll, xem hooks/common/dlp_config.h). Neu khong co file cau hinh (chua tao,
// hoac rong), fallback ve mac dinh CU (giu hanh vi cu, de vi du nay van chay duoc ngay
// ca khi chua cau hinh gi): tu khoa "anpt" cho ten job, va file "anpt.txt" + ca thu muc
// chua hookdll.dll cho duong dan that.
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
        // Ghi them ten process (vd "WINWORD.EXE") truoc pid - chi co pid thi khong biet
        // dong log nay la cua app nao khi may dang chay nhieu process cung luc.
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

// ContainsCaseInsensitive / NormalizeAbsolutePath / kiem tra duong dan cam: dung thang
// cac ham trong namespace dlp (hooks/common/dlp_config.h), doc tu g_cfg - khong tu dinh
// nghia lai o day nua.

// --- Theo doi file cam dang mo trong CHINH process nay (dua theo VI TRI THAT tren
// dia, qua CreateFileW/NtCreateFile), de StartDocW kiem tra duoc "co file cam dang mo
// khong" thay vi chi tin ten job in. Khong chan viec MO file o day (file thuong van mo
// binh thuong) - chi chan luc IN (StartDocW) neu dang co file cam mo.
struct TrackedHandle { HANDLE h; wchar_t path[MAX_PATH]; };
static TrackedHandle g_tracked[64];
static int g_trackedCount = 0;
static CRITICAL_SECTION g_trackCs;

// Da tung mo QUA it nhat 1 file cam trong process nay chua - KHONG xoa khi dong handle
// (khac voi g_tracked o tren, chi theo doi handle DANG mo). Ly do: da phat hien bang
// thuc nghiem (WordPad that) rang app THAT thuong mo file, doc het noi dung vao bo nho,
// roi DONG HANDLE NGAY (vai chuc ms sau) - noi dung van con trong bo nho app, co the in
// ra bat ky luc nao sau do, kha nang lau sau moi bam in. Neu chi kiem tra "dang mo NGAY
// LUC in" (cach cu, dung g_tracked/g_trackedCount) thi gan nhu khong bao gio bat duoc
// app that (handle da dong tu lau) - chi dung voi printtest.exe demo vi no co tinh giu
// handle mo xuyen suot. Co che moi: 1 khi da mo QUA file cam, process nay bi coi la "co
// nhiem" MAI MAI (cho den khi thoat) - moi lan in sau deu bi chan, bat ke handle con mo
// hay khong.
static bool g_everOpenedForbidden = false;
static wchar_t g_everOpenedForbiddenPath[MAX_PATH] = {0};

// Nguong chung de quyet dinh chan dua tren NHAN NOI DUNG (level 0-3, doc qua
// dlp_label::GetLabel - xem hooks/common/dlp_label.h). Mot nguong CHUNG cho moi hanh
// dong (in, copy, keo-tha...) thay vi rieng tung loai - don gian hoa, chon theo thong
// nhat voi nguoi dung: "dung 1 nguong chung truoc". level >= nguong nay thi chan.
static const unsigned char LABEL_BLOCK_THRESHOLD = 1;

// Giong g_everOpenedForbidden (dua theo dlp_config.txt) nhung dua theo NHAN agent da
// gan san (dlp_label), chay SONG SONG - CA 2 dieu kien, dung 1 trong 2 dung la chan
// (xem hooks/MEMORY.md / hoi thoai thiet ke: "chay song song, cai nao dung cung chan").
// Day cung la co che "da tung mo" (sticky, khong xoa khi dong handle) giong het ly do o
// g_everOpenedForbidden: app that mo file, doc vao bo nho, dong handle gan nhu ngay lap
// tuc, roi in/luu tay sau do rat lau - kiem tra "dang mo NGAY LUC hanh dong" se bo sot.
static bool g_everOpenedHighLabel = false;
static wchar_t g_everOpenedHighLabelPath[MAX_PATH] = {0};
static unsigned char g_everOpenedHighLabelLevel = 0;

// Phat hien thuc nghiem (xem log VM thuc te): Word tu dong "cham" cac file trong Recent
// Files (vd de lay thumbnail/metadata cho man hinh Backstage) bang CreateFileW/
// NtCreateFile CHI VOI FILE_READ_ATTRIBUTES (+ SYNCHRONIZE), KHONG he co FILE_READ_DATA/
// GENERIC_READ - tuc la khong doc 1 byte noi dung nao ca. Neu van tinh day la "da mo file
// cam" (sticky), moi file trong Recent List deu co the lam "nhiem" ca process mai mai, gay
// chan nham moi lan in sau du khong lien quan. Chi coi la "mo that" (du dieu kien set co
// sticky) khi DesiredAccess co kha nang doc NOI DUNG - tranh nham voi loai truy van chi
// xem thuoc tinh/icon/thumbnail nay.
static bool HasRealContentReadAccess(ACCESS_MASK desiredAccess)
{
    return (desiredAccess & (FILE_READ_DATA | GENERIC_READ)) != 0;
}

// Kiem tra nhan noi dung cho MOI file duoc mo (khong gioi han trong danh sach
// dlp_config.txt - nhan la do agent rieng gan, doc lap voi cau hinh hook). Hook KHONG
// tu quet noi dung o day - chi doc ket qua co san (dlp_label::GetLabel). Neu chua co
// nhan (found=false) hoac chu ky sai (verified=false): coi la AN TOAN, CHO QUA, chi log
// lai - quyet dinh chinh sach da thong nhat, KHONG duoc tu suy dien thanh nguy hiem.
static void TrackLabelIfHigh(const wchar_t* normalizedPath, ACCESS_MASK desiredAccess)
{
    if (!normalizedPath || _wcsicmp(normalizedPath, g_logPath) == 0) return;
    // Agent chi quet .txt/.csv/.docx/.xlsx/.pptx (xem dlp_label::HasScannableExtension) -
    // cac duoi khac chac chan khong bao gio co nhan, bo qua som de khoi mo ADS that bai
    // va ghi log rac moi lan mo file khong lien quan.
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

    EnterCriticalSection(&g_trackCs);
    if (!g_everOpenedHighLabel) {
        g_everOpenedHighLabel = true;
        g_everOpenedHighLabelLevel = lbl.level;
        wcsncpy_s(g_everOpenedHighLabelPath, normalizedPath, MAX_PATH - 1);
    }
    LeaveCriticalSection(&g_trackCs);
}

static void TrackIfForbidden(HANDLE h, const wchar_t* fullPath, ACCESS_MASK desiredAccess)
{
    if (h == INVALID_HANDLE_VALUE || h == nullptr || !fullPath) return;
    wchar_t normalized[MAX_PATH];
    if (!dlp::IsForbiddenPath(g_cfg, fullPath, normalized, _countof(normalized))) return;

    // Loai tru file log CUA CHINH hookdll.dll: no thuong nam trong chinh thu muc duoc
    // bao ve (DIR:), nen moi lan DLL tu ghi log (LogLine mo hook_log.txt qua _wfopen ->
    // CreateFileW -> NtCreateFile, cung di qua hook nay) se tu "nhiem" process MAI MAI
    // (xem g_everOpenedForbidden), gay CHAN NHAM moi lan in sau du khong he dung toi file
    // cam that nao. Phat hien qua thuc nghiem: process khong mo gi ca van bi chan vi
    // chinh no ghi log.
    if (_wcsicmp(normalized, g_logPath) == 0) return;

    // Phat hien thuc nghiem tren VM that: Word tu "cham" file trong Recent Files
    // (DesiredAccess chi co FILE_READ_ATTRIBUTES+SYNCHRONIZE, vd 0x00100080) de lay
    // thumbnail/metadata cho Backstage, KHONG he doc noi dung - neu van tinh la "da mo
    // file cam" se gay chan nham MOI lan in sau trong ca phien Word, voi file HOAN TOAN
    // khong lien quan. Chi set co sticky khi THUC SU co kha nang doc noi dung.
    if (!HasRealContentReadAccess(desiredAccess)) {
        LogLine(L"File cam \"%s\" bi mo nhung CHI DOC THUOC TINH (DesiredAccess=0x%08X, khong co FILE_READ_DATA/GENERIC_READ) - BO QUA, khong tinh la da mo, pid=%lu\n",
                 normalized, (unsigned)desiredAccess, GetCurrentProcessId());
        return;
    }

    EnterCriticalSection(&g_trackCs);
    if (g_trackedCount < _countof(g_tracked)) {
        g_tracked[g_trackedCount].h = h;
        wcsncpy_s(g_tracked[g_trackedCount].path, normalized, MAX_PATH - 1);
        g_trackedCount++;
    }
    if (!g_everOpenedForbidden) {
        g_everOpenedForbidden = true;
        wcsncpy_s(g_everOpenedForbiddenPath, normalized, MAX_PATH - 1);
    }
    LeaveCriticalSection(&g_trackCs);
    LogLine(L"Theo doi file cam dang mo (cho kiem tra luc in): \"%s\" handle=%p DesiredAccess=0x%08X pid=%lu\n",
             normalized, h, (unsigned)desiredAccess, GetCurrentProcessId());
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

// Process nay DA TUNG mo file cam (bat ke hien con mo hay da dong tu lau) khong - xem
// ghi chu o g_everOpenedForbidden. Tra ve duong dan (de log) qua outPath neu khac null.
static bool ProcessHasForbiddenFileOpen(wchar_t* outPath, size_t outPathCch)
{
    EnterCriticalSection(&g_trackCs);
    bool found = g_everOpenedForbidden;
    if (found && outPath) wcsncpy_s(outPath, outPathCch, g_everOpenedForbiddenPath, outPathCch - 1);
    LeaveCriticalSection(&g_trackCs);
    return found;
}

// Tuong tu ProcessHasForbiddenFileOpen nhung dua theo nhan noi dung (dlp_label) thay vi
// dlp_config.txt - xem g_everOpenedHighLabel.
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
        if (n > 0 && n < MAX_PATH) {
            TrackIfForbidden(*FileHandle, finalPath, DesiredAccess);
            // Kiem tra nhan noi dung cho MOI file mo thanh cong (khong chi file nam trong
            // dlp_config.txt) - nhan la do agent rieng gan, doc lap voi danh sach path cam.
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
    // Log KHONG DIEU KIEN gia tri hasForbiddenOpen - de doi chieu voi cac dong "Theo doi
    // file cam dang mo" phia truoc, xac nhan co dung la co dau hieu mat dong bo giua co
    // g_everOpenedForbidden va ket qua kiem tra tai day hay khong (thay vi chi doan).
    LogLine(L"StartDocW - kiem tra: hasForbiddenOpen=%d forbiddenPath=\"%s\" ten tai lieu=\"%s\" pid=%lu\n",
             (int)hasForbiddenOpen, forbiddenPath, docName, GetCurrentProcessId());

    if (dlp::ContainsForbiddenKeyword(g_cfg, docName)) {
        LogLine(L"BLOCKED StartDocW - ten tai lieu chua tu khoa cam: \"%s\" pid=%lu\n",
                 docName, GetCurrentProcessId());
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

    // Dieu kien thu 3, chay SONG SONG voi 2 dieu kien tren (dlp_config.txt) - dua theo
    // NHAN NOI DUNG agent da gan san (dlp_label), KHONG phai do hook tu quet. Bat ky
    // dieu kien nao trong 3 dung deu chan.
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

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitProcessName();
        InitPaths(hModule);
        InitDbgHelp();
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
        LogLine(L"=== attached, pid=%lu === cau hinh: %zu keyword, %zu file, %zu thu muc\n",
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
        DetourTransactionCommit();
        DeleteCriticalSection(&g_trackCs);
        DeleteCriticalSection(&g_blockCs);
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
