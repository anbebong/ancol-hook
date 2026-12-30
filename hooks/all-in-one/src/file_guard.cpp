#include "file_guard.h"
#include "common.h"
#include "network_guard.h"
#include <winternl.h>
#include <detours.h>

#pragma comment(lib, "ntdll.lib")

// NtCreateFile khong co trong winternl.h day du - tu khai bao prototype.
extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#endif

static HANDLE (WINAPI *TrueCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = CreateFileW;

static HANDLE WINAPI DetourCreateFileW(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    // Pass-through - viec theo doi THUC SU xay ra o NtCreateFile ben duoi (xem giai
    // thich trong 05-printing/src/hookdll.cpp: goi them o day se theo doi TRUNG 2 lan).
    return TrueCreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
                            lpSecurityAttributes, dwCreationDisposition,
                            dwFlagsAndAttributes, hTemplateFile);
}

static NTSTATUS (NTAPI *TrueNtCreateFile)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
    ULONG, ULONG, ULONG, ULONG, PVOID, ULONG) = NtCreateFile;

// CreateDisposition cua NtCreateFile (khong co san trong winternl.h) - chi can 1 gia tri:
// FILE_OPEN(1)=OPEN_EXISTING la DUY NHAT khong bao gio tao file moi/ghi de (chi mo lai file
// co san). Moi gia tri KHAC (0 FILE_SUPERSEDE, 2 FILE_CREATE=CREATE_NEW, 3 FILE_OPEN_IF=
// OPEN_ALWAYS, 4 FILE_OVERWRITE=TRUNCATE_EXISTING, 5 FILE_OVERWRITE_IF=CREATE_ALWAYS) deu CO
// THE tao/ghi de file. Notepad that do dung disposition 2 VA 3 (xem IsCreatingNewFileOutsideForbidden).
static const ULONG NT_FILE_OPEN = 1;

// Chan "Save As" kieu CreateFileW+WriteFile (KHONG qua CopyFileW/CopyFileExW) ra NGOAI vung
// cam - gop tu 02-copy-saveas (xem README o do: Notepad va nhieu app khac Save As bang cach
// nay, khong goi CopyFile* nen hook CopyFile* khong bat duoc). Dung CHUNG dieu kien
// IsProcessRestricted() voi in/clipboard/chup man hinh - mien process DANG/DA tung mo file
// cam hoac nhan muc cao, moi lan tao file MOI de ghi (CreateDisposition la FILE_CREATE/
// FILE_OVERWRITE_IF) ma duong dan dich KHONG nam trong vung cam deu bi chan truoc khi goi
// NtCreateFile that - file dich se khong bao gio duoc tao ra.
static bool IsCreatingNewFileOutsideForbidden(
    ACCESS_MASK desiredAccess, POBJECT_ATTRIBUTES objAttr, ULONG createDisposition,
    wchar_t* outPath, size_t outPathCch)
{
    // disposition=1 (FILE_OPEN) la DUY NHAT khong bao gio tao/ghi de file - moi disposition
    // khac (FILE_SUPERSEDE/FILE_CREATE/FILE_OPEN_IF/FILE_OVERWRITE/FILE_OVERWRITE_IF) deu CO
    // THE tao file moi, nen coi tat ca deu la ung vien "dang Save As". Da kiem chung thuc
    // nghiem voi Notepad that: disposition thuc te dung la 2 (FILE_CREATE) VA 3 (FILE_OPEN_IF
    // = OPEN_ALWAYS), KHONG phai 5 (FILE_OVERWRITE_IF = CREATE_ALWAYS) nhu doan ban dau.
    if (createDisposition == NT_FILE_OPEN) return false;
    // DesiredAccess o tang NtCreateFile (ntdll) CHUA duoc RtlMapGenericMask dich tu quyen
    // CHUNG (GENERIC_*) sang quyen RIENG (FILE_*) - van con nguyen bit GENERIC_WRITE
    // (0x40000000), KHONG phai FILE_WRITE_DATA (0x2) nhu luc goi tu Win32 CreateFileW. Da
    // kiem chung thuc nghiem: Notepad that goi NtCreateFile voi access=0x40100080 (GENERIC_
    // WRITE|SYNCHRONIZE|FILE_READ_ATTRIBUTES) - kiem FILE_WRITE_DATA se BO LOT hoan toan.
    if (!(desiredAccess & (FILE_WRITE_DATA | GENERIC_WRITE))) return false;
    if (!objAttr || !objAttr->ObjectName || !objAttr->ObjectName->Buffer) return false;

    wchar_t nameBuf[512] = L"";
    USHORT len = objAttr->ObjectName->Length / sizeof(WCHAR);
    if (len >= _countof(nameBuf)) len = _countof(nameBuf) - 1;
    memcpy(nameBuf, objAttr->ObjectName->Buffer, len * sizeof(WCHAR));
    nameBuf[len] = L'\0';

    wchar_t fullPath[MAX_PATH] = L"";
    if (objAttr->RootDirectory != NULL) {
        // Ten file TUONG DOI so voi 1 handle thu muc da mo san - da KIEM CHUNG THUC NGHIEM
        // Notepad that (hop thoai Save As hien dai) di duong nay, KHONG phai duong dan tuyet
        // doi truc tiep nhu luc dau tuong (phan biet voi savetest.cpp tu viet goi CreateFileW
        // thang, luon ra ObjectName tuyet doi, RootDirectory=NULL). Phai resolve RootDirectory
        // ra duong dan that qua GetFinalPathNameByHandleW (handle nay dang mo hop le trong
        // luc goi) roi ghep voi ten file tuong doi - neu bo qua se LACH DUOC hoan toan qua
        // Save As that (da gap thuc te: chan NtCreateFile chi xet duong dan tuyet doi thi
        // Save As that van luu binh thuong, khong he bi chan).
        wchar_t dirPath[MAX_PATH];
        DWORD n = GetFinalPathNameByHandleW(objAttr->RootDirectory, dirPath, MAX_PATH, FILE_NAME_NORMALIZED);
        if (n == 0 || n >= MAX_PATH) return false; // khong resolve duoc - bo qua, khong chan, de an toan
        swprintf_s(fullPath, L"%s\\%s", dirPath, nameBuf);
    } else {
        wcsncpy_s(fullPath, nameBuf, _countof(fullPath) - 1);
    }

    if (IsForbiddenPathSafe(fullPath, outPath, outPathCch)) return false; // ghi NGAY TRONG vung cam - cho phep
    wcsncpy_s(outPath, outPathCch, fullPath, outPathCch - 1);
    return true;
}

// Lay duong dan tu ObjectAttributes de kiem tra vung cam, xu ly ca ten file TUONG DOI theo
// 1 RootDirectory handle (xem giai thich chi tiet trong 07-network-monitor/src/hookdll.cpp).
static void GetPathForCheck(POBJECT_ATTRIBUTES objAttr, wchar_t* outPath, size_t outPathCch)
{
    outPath[0] = L'\0';
    if (!objAttr || !objAttr->ObjectName || !objAttr->ObjectName->Buffer) return;

    wchar_t nameBuf[512] = L"";
    USHORT len = objAttr->ObjectName->Length / sizeof(WCHAR);
    if (len >= _countof(nameBuf)) len = _countof(nameBuf) - 1;
    memcpy(nameBuf, objAttr->ObjectName->Buffer, len * sizeof(WCHAR));
    nameBuf[len] = L'\0';

    if (objAttr->RootDirectory != NULL) {
        wchar_t dirPath[MAX_PATH];
        DWORD n = GetFinalPathNameByHandleW(objAttr->RootDirectory, dirPath, MAX_PATH, FILE_NAME_NORMALIZED);
        if (n > 0 && n < MAX_PATH) {
            swprintf_s(outPath, outPathCch, L"%s\\%s", dirPath, nameBuf);
            return;
        }
    }
    wcsncpy_s(outPath, outPathCch, nameBuf, outPathCch - 1);
}

static NTSTATUS NTAPI DetourNtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength)
{
    // Day la hook duoc goi lien tuc nhat trong moi process (dong vai "nhip tim" cho co che
    // tu dong nap lai dlp_config.txt - xem Config_MaybeReload trong common.h/DESIGN.md).
    Config_MaybeReload();

    // Chan mo/doc file trong vung cam SAU KHI process (hoac ca nhom cha-con, vd Chrome) da
    // ket noi toi 1 dia chi la - xem network_guard.h/.cpp. Dat TRUOC kiem tra Save-As vi day
    // la dieu kien doc rieng (FILE_READ_DATA/GENERIC_READ), khong lien quan viec tao file moi.
    if (HasRealContentReadAccess(DesiredAccess)) {
        wchar_t netAddr[64];
        if (NetworkGuard_IsBlocked(netAddr, _countof(netAddr))) {
            wchar_t path[MAX_PATH];
            GetPathForCheck(ObjectAttributes, path, _countof(path));
            wchar_t norm[MAX_PATH];
            if (IsFileSensitive(path, norm, _countof(norm))) {
                LogLine(L"BLOCKED NtCreateFile (mo/doc file) - process da ket noi toi dia chi la %s, "
                         L"khong cho mo/doc file trong vung bao ve \"%s\" pid=%lu\n",
                         netAddr, path, GetCurrentProcessId());
                if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
                return STATUS_ACCESS_DENIED;
            }
        }
    }

    wchar_t newFilePath[MAX_PATH];
    if (IsProcessRestricted() &&
        IsCreatingNewFileOutsideForbidden(DesiredAccess, ObjectAttributes, CreateDisposition,
                                           newFilePath, _countof(newFilePath))) {
        LogLine(L"BLOCKED NtCreateFile (Save As / tao file moi) - process dang/da mo file cam "
                 L"hoac nhan muc cao, khong duoc tao file moi \"%s\" o ngoai vung cam, pid=%lu\n",
                 newFilePath, GetCurrentProcessId());
        if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
        return STATUS_ACCESS_DENIED;
    }

    NTSTATUS st = TrueNtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                                    AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                                    CreateOptions, EaBuffer, EaLength);
    if (NT_SUCCESS(st) && FileHandle && *FileHandle) {
        wchar_t finalPath[MAX_PATH];
        DWORD n = GetFinalPathNameByHandleW(*FileHandle, finalPath, MAX_PATH, FILE_NAME_NORMALIZED);
        if (n > 0 && n < MAX_PATH) {
            TrackIfForbidden(*FileHandle, finalPath, DesiredAccess);
            TrackLabelIfHigh(finalPath, DesiredAccess);
        }
    }
    return st;
}

static BOOL (WINAPI *TrueCloseHandle)(HANDLE) = CloseHandle;

static BOOL WINAPI DetourCloseHandle(HANDLE h)
{
    UntrackHandle(h);
    return TrueCloseHandle(h);
}

// ============================================================================
// Chan copy/save-as file CAM ra ngoai - GOP TU 02-copy-saveas. Khac voi dieu kien
// IsProcessRestricted() (kieu "sticky" - ap dung cho ca process khi DA TUNG mo file nhay
// cam, dung cho in/clipboard/chup man hinh/Save As o NtCreateFile ben tren), o day la kieu
// "ngay file hien tai": chan NEU chinh file nguon cua lenh CopyFileW/CopyFileExW nam trong
// vung cam cau hinh (IsForbiddenPath - FILE:/DIR:, KHONG xet nhan - day la kiem soat theo
// VI TRI luu tru, khac voi nhan la phan loai NOI DUNG) MA dich khong phai - cho phep copy/
// save-as qua lai BINH THUONG giua cac file khong nam trong vung cam, ke ca khi process
// dang bi restricted vi ly do khac.
// ============================================================================

static BOOL (WINAPI *TrueCopyFileW)(LPCWSTR, LPCWSTR, BOOL) = CopyFileW;
static BOOL (WINAPI *TrueCopyFileExW)(LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, LPBOOL, DWORD) = CopyFileExW;

static BOOL WINAPI DetourCopyFileW(LPCWSTR lpExistingFileName, LPCWSTR lpNewFileName, BOOL bFailIfExists)
{
    Config_MaybeReload();
    wchar_t srcNorm[MAX_PATH], dstNorm[MAX_PATH];
    bool srcForbidden = lpExistingFileName && IsForbiddenPathSafe(lpExistingFileName, srcNorm, MAX_PATH);
    bool dstForbidden = lpNewFileName && IsForbiddenPathSafe(lpNewFileName, dstNorm, MAX_PATH);

    if (srcForbidden && !dstForbidden) {
        LogLine(L"BLOCKED CopyFileW - nguon la file cam, dich o ngoai vung cam: \"%s\" -> \"%s\" pid=%lu\n",
                 lpExistingFileName, lpNewFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    BOOL ret = TrueCopyFileW(lpExistingFileName, lpNewFileName, bFailIfExists);
    DWORD savedErr = GetLastError();
    LogLine(L"CopyFileW - copy \"%s\" -> \"%s\" ret=%d pid=%lu\n",
             lpExistingFileName, lpNewFileName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

static BOOL WINAPI DetourCopyFileExW(
    LPCWSTR lpExistingFileName, LPCWSTR lpNewFileName, LPPROGRESS_ROUTINE lpProgressRoutine,
    LPVOID lpData, LPBOOL pbCancel, DWORD dwCopyFlags)
{
    Config_MaybeReload();
    wchar_t srcNorm[MAX_PATH], dstNorm[MAX_PATH];
    bool srcForbidden = lpExistingFileName && IsForbiddenPathSafe(lpExistingFileName, srcNorm, MAX_PATH);
    bool dstForbidden = lpNewFileName && IsForbiddenPathSafe(lpNewFileName, dstNorm, MAX_PATH);

    if (srcForbidden && !dstForbidden) {
        LogLine(L"BLOCKED CopyFileExW - nguon la file cam, dich o ngoai vung cam: \"%s\" -> \"%s\" pid=%lu\n",
                 lpExistingFileName, lpNewFileName, GetCurrentProcessId());
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    BOOL ret = TrueCopyFileExW(lpExistingFileName, lpNewFileName, lpProgressRoutine, lpData, pbCancel, dwCopyFlags);
    DWORD savedErr = GetLastError();
    LogLine(L"CopyFileExW - copy \"%s\" -> \"%s\" ret=%d pid=%lu\n",
             lpExistingFileName, lpNewFileName, ret, GetCurrentProcessId());
    SetLastError(savedErr);
    return ret;
}

void FileGuard_Attach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
    DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
    DetourAttach(&(PVOID&)TrueCloseHandle, DetourCloseHandle);
    DetourAttach(&(PVOID&)TrueCopyFileW, DetourCopyFileW);
    DetourAttach(&(PVOID&)TrueCopyFileExW, DetourCopyFileExW);
    DetourTransactionCommit();
}

void FileGuard_Detach()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&(PVOID&)TrueCreateFileW, DetourCreateFileW);
    DetourDetach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
    DetourDetach(&(PVOID&)TrueCloseHandle, DetourCloseHandle);
    DetourDetach(&(PVOID&)TrueCopyFileW, DetourCopyFileW);
    DetourDetach(&(PVOID&)TrueCopyFileExW, DetourCopyFileExW);
    DetourTransactionCommit();
}
