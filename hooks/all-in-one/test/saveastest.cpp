// Tool test RIENG cho reload config + Save-As: (1) mo 1 LAN file cam (argv[1]) de kich
// hoat trang thai "process bi restricted" (sticky, qua TrackIfForbidden), (2) sau do lap
// lai tao file MOI (argv[2], CREATE_ALWAYS) o NGOAI vung cam dinh ky - dung de kiem chung
// reload cua dieu kien Save-As (IsCreatingNewFileOutsideForbidden trong file_guard.cpp).
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 3) {
        wprintf(L"Dung: saveastest.exe <file cam de mo 1 lan> <file moi de tao lap lai> [giay/lan=1] [so lan=30]\n");
        return 1;
    }
    const wchar_t* forbiddenFile = argv[1];
    const wchar_t* newFile = argv[2];
    int intervalSec = (argc > 3) ? _wtoi(argv[3]) : 1;
    int loops = (argc > 4) ? _wtoi(argv[4]) : 30;
    if (intervalSec < 1) intervalSec = 1;
    if (loops < 1) loops = 30;

    HANDLE h = CreateFileW(forbiddenFile, GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    wprintf(L"Da mo (hoac thu mo) file cam \"%s\" handle=%p (de kich hoat restricted)\n", forbiddenFile, h);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);

    wprintf(L"Bat dau tao moi \"%s\" moi %ds, %d lan...\n", newFile, intervalSec, loops);
    for (int i = 1; i <= loops; i++) {
        HANDLE hNew = CreateFileW(newFile, GENERIC_WRITE, 0, nullptr,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD err = GetLastError();
        if (hNew == INVALID_HANDLE_VALUE) {
            wprintf(L"[%d/%d] DENIED (error=%lu)\n", i, loops, err);
        } else {
            wprintf(L"[%d/%d] OK (handle=%p)\n", i, loops, hNew);
            CloseHandle(hNew);
        }
        Sleep(intervalSec * 1000);
    }
    wprintf(L"Xong.\n");
    return 0;
}
