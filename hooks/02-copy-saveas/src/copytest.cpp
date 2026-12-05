// App test: goi CopyFileW(src, dest) de gia lap copy/save-as 1 file.
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 3) {
        wprintf(L"Dung: copytest.exe <src> <dest>\n");
        return 1;
    }
    const wchar_t* src = argv[1];
    const wchar_t* dest = argv[2];

    BOOL ok = CopyFileW(src, dest, FALSE);
    if (!ok) {
        wprintf(L"Khong copy duoc \"%s\" -> \"%s\", error=%lu\n", src, dest, GetLastError());
        return 1;
    }
    wprintf(L"Da copy \"%s\" -> \"%s\" thanh cong.\n", src, dest);
    return 0;
}
