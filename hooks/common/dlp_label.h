// Doc nhan noi dung ("level") ma agent lsdlp (repo rieng agent-dlp-gan-nhan) da gan cho
// 1 file, de hook quyet dinh chan/cho qua DUA TREN KET QUA PHAN LOAI CO SAN - hook KHONG
// tu doc/quet noi dung file nao ca, chi doc nhan da duoc ky san. Header-only, giong quy
// uoc cua dlp_config.h, #include truc tiep vao hookdll.cpp.
//
// NGUON NHAN: Alternate Data Stream ":lsdlp.label" ngay tren chinh file do (vd
// "C:\a.docx:lsdlp.label"), noi dung la 1 doan JSON nho da duoc agent ky bang HMAC-SHA256,
// dinh dang va thu tu truong GIONG HET agent-rust/src/label.rs (struct AdsLabel):
//   {"v":1,"level":3,"tenant":"lab","key_id":"lab-xxxx","sha256":"...","policy_ver":"...","hmac":"..."}
// Chuoi dua vao HMAC (mac_input trong label.rs):
//   "v=<v>|level=<level>|tenant=<tenant>|key_id=<key_id>|sha256=<sha256>|policy_ver=<policy_ver>"
//
// KHOA HMAC: agent sinh 32 byte ngau nhien 1 lan, boc bang DPAPI (scope LOCAL_MACHINE) va
// luu tai "<ProgramData>\LsDlpAgent\Content\hmac.key" (JSON {"key_id":...,"dpapi_hex":...}).
// Vi la scope LOCAL_MACHINE (khong theo user), tien trinh nao tren cung may cung
// CryptUnprotectData duoc de lay lai khoa goc - khong can hoi agent, khong IPC.
//
// CHINH SACH KHI CHUA CO NHAN (file moi, hoac agent chua kip quet xong - xem MEMORY.md):
// GetLabel() tra ve found=false - noi goi PHAI tu coi la "an toan, cho qua, chi log lai",
// KHONG duoc tu suy ra la nguy hiem. Day la quyet dinh chinh sach da thong nhat, khong
// phai gioi han ky thuat.
#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <string>
#include <vector>
#include <cstdio>

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace dlp_label {

struct Label {
    bool found = false;    // true neu doc duoc ADS va JSON hop le (chua chac chu ky dung)
    bool verified = false; // true neu chu ky HMAC khop - CHI tin level khi verified=true
    unsigned char level = 0;
};

// Agent (extract.rs) CHI quet noi dung cho cac duoi file nay (.txt/.csv doc truc tiep,
// .docx/.xlsx/.pptx giai nen XML) - cac duoi khac (.pdf, .exe, .zip thuong...) KHONG BAO
// GIO duoc gan nhan, GetLabel() se mai mai tra ve found=false. Goi noi dung nay TRUOC khi
// goi GetLabel() de bo qua nhung lan mo file chac chan khong co nhan - do mot lan mo
// ":lsdlp.label" chac chan that bai (CreateFileW) va 1 dong log "chua co nhan" vo ich cho
// moi file khong thuoc danh sach nay.
inline bool HasScannableExtension(const wchar_t* path)
{
    if (!path) return false;
    const wchar_t* dot = wcsrchr(path, L'.');
    if (!dot) return false;
    static const wchar_t* kExts[] = { L".txt", L".csv", L".docx", L".xlsx", L".pptx" };
    for (auto ext : kExts) if (_wcsicmp(dot, ext) == 0) return true;
    return false;
}

// ---- Tien ich hex ----

inline bool HexDecode(const std::string& hex, std::vector<BYTE>& out)
{
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < hex.size(); i += 2) {
        int hi = val(hex[i]), lo = val(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back((BYTE)((hi << 4) | lo));
    }
    return true;
}

inline std::string HexEncode(const BYTE* data, size_t len)
{
    static const char* digits = "0123456789abcdef";
    std::string s;
    s.reserve(len * 2);
    for (size_t i = 0; i < len; i++) {
        s += digits[data[i] >> 4];
        s += digits[data[i] & 0xF];
    }
    return s;
}

// ---- JSON toi gian - chi du de doc field biet truoc ten, khong phai parser day du ----
// Du lieu nguon la serde_json tu phia Rust, luon 1 dong, khong escape dac biet trong cac
// gia tri (hex string, ten tenant/key_id/policy_ver khong chua dau nhay kep) - du dung cho
// muc dich nay, KHONG dung lam JSON parser tong quat.

inline bool JsonGetString(const std::string& json, const char* key, std::string& out)
{
    std::string pat = std::string("\"") + key + "\":\"";
    size_t p = json.find(pat);
    if (p == std::string::npos) return false;
    p += pat.size();
    size_t end = json.find('"', p);
    if (end == std::string::npos) return false;
    out = json.substr(p, end - p);
    return true;
}

inline bool JsonGetUInt(const std::string& json, const char* key, unsigned long& out)
{
    std::string pat = std::string("\"") + key + "\":";
    size_t p = json.find(pat);
    if (p == std::string::npos) return false;
    p += pat.size();
    size_t end = p;
    while (end < json.size() && json[end] >= '0' && json[end] <= '9') end++;
    if (end == p) return false;
    out = strtoul(json.substr(p, end - p).c_str(), nullptr, 10);
    return true;
}

// ---- Doc + giai ma khoa HMAC tu "<ProgramData>\LsDlpAgent\Content\hmac.key" ----

inline bool LoadHmacKey(std::vector<BYTE>& outKey)
{
    wchar_t programData[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", programData, _countof(programData));
    if (n == 0 || n >= _countof(programData)) wcscpy_s(programData, L"C:\\ProgramData");

    wchar_t keyPath[MAX_PATH];
    swprintf_s(keyPath, L"%s\\LsDlpAgent\\Content\\hmac.key", programData);

    FILE* f = _wfopen(keyPath, L"rb");
    if (!f) return false;
    std::string buf;
    char chunk[512];
    size_t r;
    while ((r = fread(chunk, 1, sizeof(chunk), f)) > 0) buf.append(chunk, r);
    fclose(f);

    std::string dpapiHex;
    if (!JsonGetString(buf, "dpapi_hex", dpapiHex)) return false;

    std::vector<BYTE> blob;
    if (!HexDecode(dpapiHex, blob)) return false;

    DATA_BLOB in{};
    in.cbData = (DWORD)blob.size();
    in.pbData = blob.data();
    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }
    outKey.assign(outBlob.pbData, outBlob.pbData + outBlob.cbData);
    LocalFree(outBlob.pbData);
    return true;
}

// ---- Doc ADS ":lsdlp.label" tren 1 duong dan tuyet doi ----

inline bool ReadAdsLabelRaw(const wchar_t* absolutePath, std::string& outJson)
{
    std::wstring adsPath = std::wstring(absolutePath) + L":lsdlp.label";
    HANDLE h = CreateFileW(adsPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > 4096) {
        CloseHandle(h);
        return false;
    }
    std::vector<char> buf((size_t)size.QuadPart);
    DWORD read = 0;
    BOOL ok = ReadFile(h, buf.data(), (DWORD)buf.size(), &read, nullptr);
    CloseHandle(h);
    if (!ok || read != buf.size()) return false;

    outJson.assign(buf.data(), buf.size());
    return true;
}

// ---- Tinh HMAC-SHA256 bang Windows CNG (bcrypt.dll) ----

inline bool HmacSha256(const std::vector<BYTE>& key, const std::string& msg, std::vector<BYTE>& outMac)
{
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return false;
    }
    BCRYPT_HASH_HANDLE hHash = nullptr;
    bool okAll = false;
    if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0) == 0) {
        if (BCryptHashData(hHash, (PUCHAR)msg.data(), (ULONG)msg.size(), 0) == 0) {
            outMac.resize(32); // SHA-256 = 32 byte
            if (BCryptFinishHash(hHash, outMac.data(), (ULONG)outMac.size(), 0) == 0) okAll = true;
        }
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return okAll;
}

// ---- Ham chinh: doc + verify nhan cho 1 file ----
// absolutePath PHAI la duong dan tuyet doi da chuan hoa (vd tu dlp::NormalizeAbsolutePath).
// Tra ve Label voi found=false neu khong co ADS/khong parse duoc/khong doc duoc khoa -
// noi goi coi day la "chua co nhan", ap dung chinh sach cho qua + log (xem dau file).
inline Label GetLabel(const wchar_t* absolutePath)
{
    Label result;

    std::string json;
    if (!ReadAdsLabelRaw(absolutePath, json)) return result; // found=false: khong co ADS
    result.found = true;

    unsigned long v = 0, level = 0;
    std::string tenant, keyId, sha256, policyVer, hmacHex;
    if (!JsonGetUInt(json, "v", v) || v != 1) return result;
    if (!JsonGetUInt(json, "level", level) || level > 3) return result;
    if (!JsonGetString(json, "tenant", tenant)) return result;
    if (!JsonGetString(json, "key_id", keyId)) return result;
    if (!JsonGetString(json, "sha256", sha256)) return result;
    if (!JsonGetString(json, "policy_ver", policyVer)) return result;
    if (!JsonGetString(json, "hmac", hmacHex)) return result;

    std::vector<BYTE> key;
    if (!LoadHmacKey(key)) return result; // doc duoc ADS nhung khong lay duoc khoa - van found=true, verified=false

    char vBuf[16];
    sprintf_s(vBuf, "%lu", v);
    char levelBuf[8];
    sprintf_s(levelBuf, "%lu", level);
    std::string macInput = std::string("v=") + vBuf + "|level=" + levelBuf + "|tenant=" + tenant +
                            "|key_id=" + keyId + "|sha256=" + sha256 + "|policy_ver=" + policyVer;

    std::vector<BYTE> mac;
    if (!HmacSha256(key, macInput, mac)) return result;
    std::string computedHex = HexEncode(mac.data(), mac.size());

    if (_stricmp(computedHex.c_str(), hmacHex.c_str()) != 0) return result; // chu ky sai - khong tin level

    result.verified = true;
    result.level = (unsigned char)level;
    return result;
}

} // namespace dlp_label
