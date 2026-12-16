// App test: nhan mode qua argv[1] ("delete", "rename", "bypass" hoac "hardlink"),
// thao tac file argv[2] (va argv[3] la ten moi, can cho "rename"/"hardlink").
// Mode "bypass": mo file bang CreateFileW + FILE_FLAG_DELETE_ON_CLOSE roi dong handle -
// duong xoa file KHONG di qua DeleteFileW.
// Mode "hardlink": tao ten moi (argv[3]) tro toi cung noi dung argv[2] bang
// CreateHardLinkW - duong lach "rename" KHONG di qua MoveFileExW/NtSetInformationFile.
#include <windows.h>
#include <cstdio>

int wmain(int argc, wchar_t* argv[])
{
    if (argc < 3) {
        wprintf(L"Dung: deletetest.exe delete|rename|bypass|hardlink <file> [ten_moi]\n");
        return 1;
    }

    const wchar_t* mode = argv[1];
    const wchar_t* path = argv[2];

    if (_wcsicmp(mode, L"delete") == 0) {
        BOOL ok = DeleteFileW(path);
        if (!ok) {
            wprintf(L"Khong xoa duoc \"%s\", error=%lu\n", path, GetLastError());
            return 1;
        }
        wprintf(L"Da xoa \"%s\" thanh cong\n", path);
        return 0;
    }

    if (_wcsicmp(mode, L"rename") == 0) {
        if (argc < 4) {
            wprintf(L"Thieu ten moi cho mode rename\n");
            return 1;
        }
        const wchar_t* newPath = argv[3];
        BOOL ok = MoveFileExW(path, newPath, MOVEFILE_REPLACE_EXISTING);
        if (!ok) {
            wprintf(L"Khong doi ten/di chuyen duoc \"%s\" -> \"%s\", error=%lu\n", path, newPath, GetLastError());
            return 1;
        }
        wprintf(L"Da doi ten/di chuyen \"%s\" -> \"%s\" thanh cong\n", path, newPath);
        return 0;
    }

    if (_wcsicmp(mode, L"bypass") == 0) {
        HANDLE h = CreateFileW(path, DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                                OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            wprintf(L"Khong mo duoc \"%s\" de xoa kieu bypass, error=%lu\n", path, GetLastError());
            return 1;
        }
        CloseHandle(h); // file bi xoa ngay luc nay, khong qua DeleteFileW
        wprintf(L"Da xoa \"%s\" bang DELETE_ON_CLOSE (bypass DeleteFileW)\n", path);
        return 0;
    }

    if (_wcsicmp(mode, L"hardlink") == 0) {
        if (argc < 4) {
            wprintf(L"Thieu ten moi cho mode hardlink\n");
            return 1;
        }
        const wchar_t* newPath = argv[3];
        BOOL ok = CreateHardLinkW(newPath, path, NULL);
        if (!ok) {
            wprintf(L"Khong tao hardlink \"%s\" -> \"%s\", error=%lu\n", newPath, path, GetLastError());
            return 1;
        }
        wprintf(L"Da tao hardlink \"%s\" tro toi noi dung cua \"%s\"\n", newPath, path);
        return 0;
    }

    wprintf(L"Mode khong hop le: \"%s\"\n", mode);
    return 1;
}
