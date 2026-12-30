// Tool test RIENG cho reload config: goi CopyFileW(argv[1] -> argv[2]) lap lai dinh ky -
// dung de kiem chung reload cua FILE:/DIR: (IsForbiddenPathSafe trong file_guard.cpp's
// DetourCopyFileW), vi day la kieu "ngay file hien tai" (khong sticky), phan anh TRUC TIEP
// gia tri cau hinh dang dung moi lan goi - khac voi mo file don thuan (duoc phep, chi
// TrackIfForbidden() sticky ngam, khong the quan sat qua exit code/OK-BLOCKED don gian).
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 3) {
        wprintf(L"Dung: copytest.exe <src> <dst> [giay/lan=1] [so lan=30]\n");
        return 1;
    }
    const wchar_t* src = argv[1];
    const wchar_t* dst = argv[2];
    int intervalSec = (argc > 3) ? _wtoi(argv[3]) : 1;
    int loops = (argc > 4) ? _wtoi(argv[4]) : 30;
    if (intervalSec < 1) intervalSec = 1;
    if (loops < 1) loops = 30;

    wprintf(L"Bat dau copy \"%s\" -> \"%s\" moi %ds, %d lan...\n", src, dst, intervalSec, loops);
    for (int i = 1; i <= loops; i++) {
        BOOL ok = CopyFileW(src, dst, FALSE);
        DWORD err = GetLastError();
        wprintf(L"[%d/%d] %s (error=%lu)\n", i, loops, ok ? L"OK" : L"DENIED", ok ? 0 : err);
        Sleep(intervalSec * 1000);
    }
    wprintf(L"Xong.\n");
    return 0;
}
