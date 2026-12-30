#include "screenshot_guard.h"
#include "common.h"
#include <detours.h>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

// True neu process CHINH (module .exe) duoc build voi /SUBSYSTEM:WINDOWS (GUI) - doc
// truc tiep tu PE header (IMAGE_OPTIONAL_HEADER.Subsystem), KHONG goi API Win32 nao, an
// toan de goi trong DllMain (khong dung toi loader lock). Process console (/SUBSYSTEM:
// CONSOLE, vd cmd-line tool, service) hau nhu khong bao gio tao top-level window that su
// can bao ve - bo qua hoan toan hook CreateWindowExW/EnumWindows cho nhom nay de do ton
// tai nguyen va rac log, thay vi kiem tra tung window mot.
static bool IsGuiSubsystem()
{
    HMODULE hExe = GetModuleHandleW(nullptr);
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hExe;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((BYTE*)hExe + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    return nt->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI;
}

static HWND g_windows[64];
static int g_windowCount = 0;
static CRITICAL_SECTION g_windowCs;
// Quyet dinh 1 lan luc attach, dung lai luc detach de dam bao attach/detach doi xung.
static bool g_screenshotHookActive = false;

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

static bool g_windowsSeeded = false;

// EnumWindows callback - nap san cac window DA TON TAI TU TRUOC khi DLL duoc inject (vd
// inject vao Notepad dang chay san) - nhung window nay khong bao gio di qua
// DetourCreateWindowExW.
static BOOL CALLBACK EnumWindowsCallback(HWND hwnd, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) RememberWindow(hwnd);
    return TRUE;
}

// Goi NGAY KHI phat hien file cam/nhan cao LAN DAU (qua RegisterRestrictionDetectedCallback)
// - quet lai toan bo window da tung thay (ke ca window tao TRUOC khi file cam duoc mo) va
// ap chan chup cho tat ca.
//
// QUAN TRONG: KHONG duoc goi EnumWindows trong DllMain/DLL_PROCESS_ATTACH - luc do loader
// lock cua process dang bi khoa, EnumWindows phai lien lac cheo voi window manager, dung
// vao loader lock gay treo/hong bo nho (da gap thuc te: WordPad bi EXCEPTION_ACCESS_
// VIOLATION lap lai lien tuc tu hookdll.dll ngay luc khoi dong, khong bao gio hien cua so,
// xac nhan qua Windows Event Log VA x64dbg tren VM). Vi vay viec "nap san window co tu
// truoc" (EnumWindows) duoc DOI TOI DAY - diem nay chi chay khi callback duoc goi (tu
// common.cpp, sau khi DllMain da ket thuc tu lau, luc app da chay binh thuong), an toan.
static void ApplyCaptureBlockToAllTrackedWindows(const wchar_t* reason)
{
    EnterCriticalSection(&g_windowCs);
    if (!g_windowsSeeded) {
        g_windowsSeeded = true;
        LeaveCriticalSection(&g_windowCs);
        EnumWindows(EnumWindowsCallback, 0);
        EnterCriticalSection(&g_windowCs);
    }
    HWND copy[64];
    int count = g_windowCount;
    for (int i = 0; i < count; i++) copy[i] = g_windows[i];
    LeaveCriticalSection(&g_windowCs);

    for (int i = 0; i < count; i++) ApplyCaptureBlock(copy[i], reason);
}

static HWND (WINAPI *TrueCreateWindowExW)(
    DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID) = CreateWindowExW;

// lpClassName (va ve ly thuyet ca lpWindowName) co the la 1 ATOM (so nguyen nho, ket qua
// tu RegisterClass truoc do) ep kieu thanh LPCWSTR, KHONG phai con tro chuoi that -
// Windows cho phep ca 2 cach. Thuc nghiem: UIRibbon (Office Ribbon toolbar, vd WordPad)
// goi CreateWindowExW LONG NHAU (de quy, tu ben trong 1 lan goi CreateWindowExW khac) voi
// lpClassName la ATOM dang nay - neu doc no nhu chuoi (%s) se doc nham dia chi nho (vd
// 0xC3A1), chua bao gio duoc map, gay EXCEPTION_ACCESS_VIOLATION lap lai lien tuc, cuoi
// cung WordPad chet truoc khi kip hien cua so (da xac nhan qua Windows Event Log + cdb
// tren may that). Dung macro IS_INTRESOURCE co san cua Windows (dung cho chinh tinh
// huong nay) de phan biet truoc khi log.
static const wchar_t* SafeStringOrAtom(LPCWSTR s, wchar_t* buf, size_t bufCch)
{
    if (!s) return L"";
    if (IS_INTRESOURCE(s)) {
        swprintf_s(buf, bufCch, L"#%u (atom)", (unsigned)(ULONG_PTR)s);
        return buf;
    }
    return s;
}

static HWND WINAPI DetourCreateWindowExW(
    DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
    HINSTANCE hInstance, LPVOID lpParam)
{
    HWND hwnd = TrueCreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle,
                                     X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);

    // Chi ap dung cho top-level window (khong co parent) - tranh spam len cac control con
    // (button, edit, ...) ma app tao rat nhieu.
    //
    // CHI chan chup khi process DANG/DA tung mo file cam (dlp_config) hoac file co nhan
    // muc do >= nguong (dlp_label) - dung CHUNG IsProcessRestricted() voi chan in/
    // clipboard/Save-As. Neu process "sach" (chua tung mo file nhay cam), window tao ra
    // van chup duoc binh thuong, khong bi an - nhung van duoc GHI NHO (RememberWindow) de
    // sau nay, neu process do moi mo file cam, co the ap lai hoi to.
    if (hwnd && hWndParent == NULL) {
        RememberWindow(hwnd);
        wchar_t classBuf[32], titleBuf[32];
        const wchar_t* classStr = SafeStringOrAtom(lpClassName, classBuf, _countof(classBuf));
        const wchar_t* titleStr = SafeStringOrAtom(lpWindowName, titleBuf, _countof(titleBuf));
        bool restricted = IsProcessRestricted();
        if (restricted) {
            ApplyCaptureBlock(hwnd, L"tao window luc da restricted");
            LogLine(L"CreateWindowExW - class=\"%s\" title=\"%s\" hwnd=%p - process dang/da mo "
                     L"file cam hoac nhan muc cao, pid=%lu\n",
                     classStr, titleStr, hwnd, GetCurrentProcessId());
        } else {
            LogLine(L"CreateWindowExW - class=\"%s\" title=\"%s\" hwnd=%p - process con \"sach\", "
                     L"KHONG chan chup, pid=%lu\n",
                     classStr, titleStr, hwnd, GetCurrentProcessId());
        }
    }

    return hwnd;
}

void ScreenshotGuard_Init()
{
    InitializeCriticalSection(&g_windowCs);
    g_screenshotHookActive = IsGuiSubsystem();
    RegisterRestrictionDetectedCallback(ApplyCaptureBlockToAllTrackedWindows);
}

void ScreenshotGuard_Attach()
{
    // Chi hook CreateWindowExW (chan chup man hinh) voi process GUI - process console/
    // service hau nhu khong tao top-level window that su can bao ve, bo qua de do ton
    // tai nguyen va rac log.
    if (!g_screenshotHookActive) return;
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&)TrueCreateWindowExW, DetourCreateWindowExW);
    DetourTransactionCommit();
}

void ScreenshotGuard_Detach()
{
    if (!g_screenshotHookActive) return;
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&(PVOID&)TrueCreateWindowExW, DetourCreateWindowExW);
    DetourTransactionCommit();
}

void ScreenshotGuard_Shutdown()
{
    DeleteCriticalSection(&g_windowCs);
}

bool ScreenshotGuard_IsActive()
{
    return g_screenshotHookActive;
}
