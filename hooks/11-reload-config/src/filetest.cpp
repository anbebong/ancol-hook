// Tool test cho 11-reload-config: mo lap lai 1 file (argv[1]) dinh ky (argv[2] giay/lan,
// mac dinh 1s) trong N lan (argv[3], mac dinh 60 lan) - dong vai "nhip tim" kich hoat hook
// NtCreateFile deu dan, de co che reload (gate theo GetTickCount64) co co hoi chay.
//
// In ra tung lan: BLOCKED hay OK - de nguoi test quan sat thoi diem chuyen tu BLOCKED sang
// OK (hoac nguoc lai) sau khi tu tay sua dlp_config.txt giua luc tool dang chay.
#include <windows.h>
#include <cstdio>
#include <cwchar>

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 2) {
        wprintf(L"Dung: filetest.exe <file can mo> [giay/lan=1] [so lan=60]\n");
        return 1;
    }
    const wchar_t* path = argv[1];
    int intervalSec = (argc > 2) ? _wtoi(argv[2]) : 1;
    int loops = (argc > 3) ? _wtoi(argv[3]) : 60;
    if (intervalSec < 1) intervalSec = 1;
    if (loops < 1) loops = 60;

    wprintf(L"Bat dau mo \"%s\" moi %ds, %d lan...\n", path, intervalSec, loops);

    for (int i = 1; i <= loops; i++) {
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD err = GetLastError();
        if (h == INVALID_HANDLE_VALUE) {
            wprintf(L"[%d/%d] BLOCKED (error=%lu)\n", i, loops, err);
        } else {
            wprintf(L"[%d/%d] OK (handle=%p)\n", i, loops, h);
            CloseHandle(h);
        }
        Sleep(intervalSec * 1000);
    }

    wprintf(L"Xong.\n");
    return 0;
}
