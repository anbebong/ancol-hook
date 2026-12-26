// App test: mo DC cua may in "Microsoft Print to PDF" (co san tren Windows),
// goi StartDocW/StartPage/EndPage/EndDoc de gia lap 1 lan in thuc su.
//
// Tham so thu 2 (tuy chon) - duong dan 1 file de MO va GIU HANDLE trong luc in, mo
// phong dung tinh huong "app dang co file cam mo" (vd nguoi dung dang xem file do trong
// app, roi bam in) DE KIEM CHUNG hook tracking file mo trong hookdll.cpp - test duoc
// ca truong hop ten job KHONG chua tu khoa cam nhung van bi chan vi file dang mo la
// file cam.
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t* argv[])
{
    const wchar_t* printerName = L"Microsoft Print to PDF";
    const wchar_t* docName = (argc > 1) ? argv[1] : L"TaiLieuTest";
    const wchar_t* fileToOpen = (argc > 2) ? argv[2] : nullptr;

    HANDLE hOpenFile = INVALID_HANDLE_VALUE;
    if (fileToOpen) {
        hOpenFile = CreateFileW(fileToOpen, GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        wprintf(L"Da mo file \"%s\" (giu mo trong luc in) handle=%p error=%lu\n",
                fileToOpen, hOpenFile, GetLastError());
    }

    HDC hdc = CreateDCW(NULL, printerName, NULL, NULL);
    if (!hdc) {
        wprintf(L"Khong mo duoc DC cho may in \"%s\", error=%lu\n", printerName, GetLastError());
        return 1;
    }

    wchar_t outputPath[MAX_PATH];
    GetModuleFileNameW(NULL, outputPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(outputPath, L'\\');
    if (lastSlash) *(lastSlash + 1) = L'\0';
    wcscat_s(outputPath, MAX_PATH, L"output.pdf");

    DOCINFOW di = { sizeof(DOCINFOW) };
    di.lpszDocName = docName;
    di.lpszOutput = outputPath; // chi dinh san duong dan, tranh Microsoft Print to PDF bat dialog hoi

    int jobId = StartDocW(hdc, &di);
    wprintf(L"StartDocW(\"%s\") jobId=%d error=%lu\n", docName, jobId, GetLastError());

    if (jobId > 0) {
        StartPage(hdc);
        TextOutW(hdc, 100, 100, L"Noi dung trang in test", 22);
        EndPage(hdc);
        EndDoc(hdc);
        wprintf(L"Da in xong 1 trang.\n");
    } else {
        wprintf(L"Job in bi tu choi/huy ngay tu StartDocW.\n");
    }

    DeleteDC(hdc);
    if (hOpenFile != INVALID_HANDLE_VALUE) CloseHandle(hOpenFile);
    return 0;
}
