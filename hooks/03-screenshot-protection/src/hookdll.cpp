// Hook CreateWindowExW - sau khi window thuc duoc tao xong, tu dong goi
// SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE) de loai window do
// khoi cac API chup/ghi man hinh chuan (PrintWindow, Snipping Tool, OBS
// display-capture, ...). Day la API chinh thuc cua Windows (10 2004+),
// khong phai "lam trong suot" theo nghia do hoa - window van hien thi binh
// thuong cho nguoi dung, chi bi an/den khi bi CAPTURE qua cac API do.
#include <windows.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>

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

// WDA_EXCLUDEFROMCAPTURE can SDK moi; dinh nghia lai cho chac neu SDK cu.
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

static HWND (WINAPI *TrueCreateWindowExW)(
    DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID) = CreateWindowExW;

HWND WINAPI DetourCreateWindowExW(
    DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
    HINSTANCE hInstance, LPVOID lpParam)
{
    HWND hwnd = TrueCreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle,
                                     X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);

    // Chi ap dung cho top-level window (khong co parent) co ten - tranh spam
    // len cac control con (button, edit, ...) ma app tao rat nhieu.
    if (hwnd && hWndParent == NULL) {
        // Uu tien WDA_EXCLUDEFROMCAPTURE (Windows 10 2004+): an khoi capture
        // nhung van hien thi binh thuong o remote desktop/may chieu. Neu may
        // chay ban Windows cu hon (API nay chua co, SetWindowDisplayAffinity
        // tra loi ERROR_INVALID_PARAMETER), fallback ve WDA_MONITOR (co tu
        // Windows 7) - danh doi: an duoc khoi capture nhung cung an luon khoi
        // remote desktop/may chieu.
        BOOL ok = SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
        DWORD affinityUsed = WDA_EXCLUDEFROMCAPTURE;
        if (!ok) {
            ok = SetWindowDisplayAffinity(hwnd, WDA_MONITOR);
            affinityUsed = WDA_MONITOR;
        }
        LogLine(L"CreateWindowExW - class=\"%s\" title=\"%s\" hwnd=%p "
                 L"SetWindowDisplayAffinity(affinity=0x%X)=%d (err=%lu) pid=%lu\n",
                 lpClassName ? lpClassName : L"", lpWindowName ? lpWindowName : L"",
                 hwnd, affinityUsed, ok, ok ? 0 : GetLastError(), GetCurrentProcessId());
    }

    return hwnd;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitLogPath(hModule);
        InitializeCriticalSection(&g_cs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueCreateWindowExW, DetourCreateWindowExW);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueCreateWindowExW, DetourCreateWindowExW);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
