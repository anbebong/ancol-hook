// App test: mo phong dung co che "Save As" cua Notepad - mo file nguon de DOC
// (CreateFileW GENERIC_READ/OPEN_EXISTING), doc noi dung vao buffer, dong handle,
// roi CreateFileW GENERIC_WRITE/CREATE_ALWAYS ra file dich va WriteFile noi dung -
// KHONG goi CopyFileW/CopyFileExW. Dung de kiem chung hook co chan duoc kieu Save As
// nay hay khong (hook chi bat CopyFile* thi se KHONG bat duoc kieu nay).
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 3) {
        wprintf(L"Dung: savetest.exe <src> <dest>\n");
        return 1;
    }
    const wchar_t* src = argv[1];
    const wchar_t* dest = argv[2];

    HANDLE hSrc = CreateFileW(src, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hSrc == INVALID_HANDLE_VALUE) {
        wprintf(L"Khong mo duoc nguon \"%s\", error=%lu\n", src, GetLastError());
        return 1;
    }
    char buf[4096];
    DWORD read = 0;
    ReadFile(hSrc, buf, sizeof(buf), &read, nullptr);
    CloseHandle(hSrc);

    HANDLE hDst = CreateFileW(dest, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hDst == INVALID_HANDLE_VALUE) {
        wprintf(L"Khong tao duoc dich \"%s\", error=%lu\n", dest, GetLastError());
        return 1;
    }
    DWORD written = 0;
    WriteFile(hDst, buf, read, &written, nullptr);
    CloseHandle(hDst);

    wprintf(L"Da 'save as' (CreateFileW, khong CopyFile) \"%s\" -> \"%s\" thanh cong.\n", src, dest);
    return 0;
}
