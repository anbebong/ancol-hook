// Doc file cau hinh "dlp_config.txt" (dat cung thu muc voi hookdll.dll) de biet
// keyword/file/thu muc nao can bao ve, THAY VI hardcode ngay trong source nhu cac ban
// dau cua cac vi du 01/02/05/06/08. Header-only (khong build thanh .lib rieng) de giu
// dung quy uoc moi vi du tu build doc lap - chi #include header nay vao hookdll.cpp.
//
// DINH DANG FILE (text, UTF-8, moi dong 1 rule, dong trong/dong bat dau bang '#' bi bo qua):
//   KEYWORD:anpt
//   FILE:E:\duong\dan\day\du\anpt.txt
//   DIR:E:\duong\dan\thu_muc_bao_ve
//   FILENAME:anpt.txt
//
// Y NGHIA TUNG LOAI RULE:
//   KEYWORD:<text>   - so khop TU KHOA trong 1 chuoi (ten file, ten job in...), khong
//                      phan biet hoa/thuong, so khop con (substring).
//   FILE:<duong dan> - chan DUNG file tai duong dan tuyet doi nay (sau khi chuan hoa).
//   DIR:<duong dan>  - chan MOI file nam trong thu muc nay (va thu muc con).
//   FILENAME:<ten>   - chan file co DUNG TEN nay (bo qua duong dan, so khop ca cum ten,
//                      khong phai substring) - dung cho truong hop khong biet truoc vi
//                      tri file se nam o dau (vd file bi keo tha tu bat ky thu muc nao).
//
// Neu khong tim thay file cau hinh (hoac file rong/khong co rule nao hop le), ham
// LoadConfig tra ve false - code goi PHAI tu dien gia tri mac dinh (xem vi du o
// 05-printing/08-drag-drop) de van chay duoc ngay ca khi chua tao file cau hinh.
#pragma once
#include <windows.h>
#include <cstdio>
#include <cwctype>
#include <vector>
#include <string>

namespace dlp {

struct Config {
    std::vector<std::wstring> keywords;  // tu KEYWORD:
    std::vector<std::wstring> files;     // tu FILE: - da chuan hoa tuyet doi
    std::vector<std::wstring> dirs;      // tu DIR: - da chuan hoa tuyet doi, co \ cuoi
    std::vector<std::wstring> filenames; // tu FILENAME: - chi ten, khong duong dan
};

inline bool ContainsCaseInsensitive(const wchar_t* haystack, const wchar_t* needle)
{
    if (!haystack || !needle) return false;
    size_t hLen = wcslen(haystack), nLen = wcslen(needle);
    if (nLen == 0 || nLen > hLen) return false;
    for (size_t i = 0; i <= hLen - nLen; i++) {
        size_t j = 0;
        for (; j < nLen; j++) if (towlower(haystack[i + j]) != towlower(needle[j])) break;
        if (j == nLen) return true;
    }
    return false;
}

// Lay phan ten file (bo duong dan).
inline const wchar_t* FileNameOnly(const wchar_t* path)
{
    const wchar_t* slash1 = wcsrchr(path, L'\\');
    const wchar_t* slash2 = wcsrchr(path, L'/');
    const wchar_t* last = slash1 > slash2 ? slash1 : slash2;
    return last ? last + 1 : path;
}

// Chuan hoa duong dan ve dang tuyet doi de so sanh - xu ly ca duong dan NT kieu
// "\??\C:\..." (tu ObjectAttributes->ObjectName cua NtCreateFile). Xem bai hoc o
// hooks/MEMORY.md: KHONG dung cho ten tuong doi so voi 1 RootDirectory handle khac
// (vd mo device noi bo) - truong hop do nen dung GetFinalPathNameByHandleW tren handle
// da mo thanh cong, khong goi ham nay.
inline bool NormalizeAbsolutePath(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    if (!rawPath || !rawPath[0]) return false;
    const wchar_t* p = rawPath;
    if (wcsncmp(p, L"\\??\\", 4) == 0) p += 4;
    else if (wcsncmp(p, L"\\\\?\\", 4) == 0) p += 4;

    wchar_t full[MAX_PATH];
    DWORD n = GetFullPathNameW(p, MAX_PATH, full, nullptr);
    if (n == 0 || n >= MAX_PATH) return false;
    wcsncpy_s(outNormalized, outCch, full, outCch - 1);
    return true;
}

// Doc "dlp_config.txt" trong thu muc dllDir (phai co dau \ cuoi). Tra ve false neu
// khong doc duoc hoac khong co rule hop le nao - goi phai tu fallback ve mac dinh.
inline bool LoadConfig(const wchar_t* dllDir, Config& out)
{
    wchar_t path[MAX_PATH];
    if (swprintf_s(path, L"%sdlp_config.txt", dllDir) <= 0) return false;

    FILE* f = _wfopen(path, L"r, ccs=UTF-8");
    if (!f) return false;

    wchar_t line[1024];
    bool any = false;
    while (fgetws(line, _countof(line), f)) {
        size_t len = wcslen(line);
        while (len > 0 && (line[len - 1] == L'\n' || line[len - 1] == L'\r')) line[--len] = L'\0';
        if (len == 0 || line[0] == L'#') continue;

        wchar_t* colon = wcschr(line, L':');
        if (!colon) continue;
        *colon = L'\0';
        const wchar_t* type = line;
        const wchar_t* value = colon + 1;
        if (!*value) continue;

        if (_wcsicmp(type, L"KEYWORD") == 0) {
            out.keywords.push_back(value);
            any = true;
        } else if (_wcsicmp(type, L"FILENAME") == 0) {
            out.filenames.push_back(value);
            any = true;
        } else if (_wcsicmp(type, L"FILE") == 0) {
            wchar_t norm[MAX_PATH];
            if (NormalizeAbsolutePath(value, norm, _countof(norm))) {
                out.files.push_back(norm);
                any = true;
            }
        } else if (_wcsicmp(type, L"DIR") == 0) {
            wchar_t norm[MAX_PATH];
            if (NormalizeAbsolutePath(value, norm, _countof(norm))) {
                std::wstring d = norm;
                if (!d.empty() && d.back() != L'\\') d += L'\\';
                out.dirs.push_back(d);
                any = true;
            }
        }
        // Loai rule khong nhan dien duoc bi bo qua lang le (vd go sai chinh ta type) -
        // chap nhan danh doi nay de file cau hinh don gian, khong can bao loi cu phap.
    }
    fclose(f);
    return any;
}

// So khop tu khoa (KEYWORD:) trong 1 chuoi bat ky (ten file, ten job in...).
inline bool ContainsForbiddenKeyword(const Config& cfg, const wchar_t* text)
{
    if (!text) return false;
    for (auto& kw : cfg.keywords) if (ContainsCaseInsensitive(text, kw.c_str())) return true;
    return false;
}

// So khop ten file dung (FILENAME:), khong tinh duong dan.
inline bool MatchesForbiddenFileName(const Config& cfg, const wchar_t* fileNameOnly)
{
    if (!fileNameOnly) return false;
    for (auto& fn : cfg.filenames) if (_wcsicmp(fileNameOnly, fn.c_str()) == 0) return true;
    return false;
}

// So khop duong dan tuyet doi (FILE:/DIR:) - rawPath se duoc tu chuan hoa truoc khi so
// sanh, ket qua chuan hoa duoc ghi ra outNormalized (de dung tiep cho log).
inline bool IsForbiddenPath(const Config& cfg, const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch)
{
    if (!NormalizeAbsolutePath(rawPath, outNormalized, outCch)) return false;
    for (auto& fp : cfg.files) if (_wcsicmp(outNormalized, fp.c_str()) == 0) return true;
    for (auto& d : cfg.dirs) if (_wcsnicmp(outNormalized, d.c_str(), d.size()) == 0) return true;
    return false;
}

} // namespace dlp
