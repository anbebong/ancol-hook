// Ban TACH FILE cua 10-print-clipboard-screenshot (xem hooks/MEMORY.md) - CUNG 1 hanh vi,
// chi khac cach to chuc code: moi tinh nang (file_guard/print_guard/clipboard_guard/
// screenshot_guard) nam o 1 cap file .h/.cpp rieng, de sua 1 tinh nang khong phai doc/
// dung cham toi code cua tinh nang khac. common.h/common.cpp la phan DUNG CHUNG (log, cau
// hinh dlp_config, theo doi file cam/nhan noi dung, IsProcessRestricted).
//
// File nay (maindll.cpp) CHI con dung 1 viec: DllMain goi Init/Attach/Detach/Shutdown cua
// tung module theo dung thu tu, khong chua logic hook nao ca.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <locale.h>
#include "common.h"
#include "file_guard.h"
#include "network_guard.h"
#include "print_guard.h"
#include "clipboard_guard.h"
#include "screenshot_guard.h"

extern "C" __declspec(dllexport) void DummyExport() {}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        Common_Init(hModule);
        NetworkGuard_Init(hModule);
        PrintGuard_Init();
        ClipboardGuard_Init();
        ScreenshotGuard_Init();
        setlocale(LC_ALL, ".UTF8");
        // KHONG goi EnumWindows o day - xem giai thich chi tiet (loader lock, crash that
        // tren WordPad) trong screenshot_guard.cpp (ApplyCaptureBlockToAllTrackedWindows).

        NetworkGuard_Attach();
        FileGuard_Attach();
        PrintGuard_Attach();
        ClipboardGuard_Attach();
        ScreenshotGuard_Attach();

        size_t nFiles, nDirs, nFilenames, nKeywords, nIps, nCidrs, nDomains;
        Config_GetCounts(&nFiles, &nDirs, &nFilenames, &nKeywords, &nIps, &nCidrs, &nDomains);
        LogLine(L"=== attached (print+clipboard+network%s), pid=%lu === cau hinh: %zu keyword, %zu file, %zu thu muc, %zu ip, %zu cidr, %zu domain\n",
                 ScreenshotGuard_IsActive() ? L"+screenshot" : L", KHONG GUI nen bo qua screenshot",
                 GetCurrentProcessId(), nKeywords, nFiles, nDirs, nIps, nCidrs, nDomains);
    } else if (reason == DLL_PROCESS_DETACH) {
        NetworkGuard_Detach();
        FileGuard_Detach();
        PrintGuard_Detach();
        ClipboardGuard_Detach();
        ScreenshotGuard_Detach();

        ClipboardGuard_Shutdown();
        PrintGuard_Shutdown();
        ScreenshotGuard_Shutdown();
        Common_Shutdown();
    }
    return TRUE;
}
