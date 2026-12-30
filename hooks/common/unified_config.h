// Config GOP: 1 file DUY NHAT (van ten "dlp_config.txt") chua CA rule file/thu muc (dinh
// dang cu, tai su dung dlp::Config + cac ham co san trong common/dlp_config.h KHONG SUA
// GI vao file do) LAN rule IP tin cay (dinh dang moi, gop tu trusted_ips.txt cua
// network_guard). Day la file MOI, RIENG cho 11-reload-config/all-in-one - KHONG dung
// chung voi cac hook 01-10 khac (chung van dung common/dlp_config.h nguyen ban).
//
// Dong moi (them vao cung dinh dang KEYWORD:/FILE:/DIR:/FILENAME: cu):
//   IPMODE:WHITELIST   (hoac BLACKLIST) - mac dinh WHITELIST neu khong ghi
//   IP:8.8.8.8
//   IP:192.168.1.0/24
#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include "dlp_config.h"

#pragma comment(lib, "ws2_32.lib")

namespace ucfg {

struct CidrEntry {
    int family;
    unsigned char addr[16];
    int prefixLen;
};

struct UnifiedConfig {
    dlp::Config file;                 // tai su dung NGUYEN VEN - files/dirs/filenames/keywords
    bool ipBlacklist = false;         // false = WHITELIST (mac dinh), true = BLACKLIST
    std::vector<std::string> ips;     // IP:<dia chi> (bao gom ca IP resolve TU domain luc load)
    std::vector<CidrEntry> cidrs;     // IP:<dia chi>/<prefix>
    std::vector<std::string> domains; // IP:<ten mien> (luu rieng, lowercase) - de doi chieu
                                       // khi app TU resolve ten mien nay luc runtime (ngoai
                                       // pham vi file nay - noi goi LoadUnified tu quan ly
                                       // danh sach IP "hoc duoc" luc runtime rieng, KHONG
                                       // nam trong UnifiedConfig vi no KHONG den tu file).
};

// Resolve 1 ten mien ra danh sach IP (dung luc LoadUnified - "resolve 1 lan luc load/reload",
// KHAC voi viec tu dong hoc IP luc runtime khi chinh app hook resolve ten mien do, cai do
// network_guard tu quan ly rieng). Tra ve so IP them duoc.
inline size_t ResolveDomainInto(const char* domain, std::vector<std::string>& outIps)
{
    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    addrinfo* result = nullptr;
    if (getaddrinfo(domain, nullptr, &hints, &result) != 0) return 0;
    size_t count = 0;
    for (addrinfo* p = result; p; p = p->ai_next) {
        char ip[INET6_ADDRSTRLEN] = {0};
        if (p->ai_family == AF_INET) {
            inet_ntop(AF_INET, &((sockaddr_in*)p->ai_addr)->sin_addr, ip, sizeof(ip));
        } else if (p->ai_family == AF_INET6) {
            inet_ntop(AF_INET6, &((sockaddr_in6*)p->ai_addr)->sin6_addr, ip, sizeof(ip));
        } else {
            continue;
        }
        outIps.push_back(ip);
        count++;
    }
    freeaddrinfo(result);
    return count;
}

inline bool ParseCidr(const char* s, CidrEntry& out)
{
    const char* slash = strchr(s, '/');
    if (!slash) return false;
    char ipPart[64];
    size_t ipLen = slash - s;
    if (ipLen >= sizeof(ipPart)) return false;
    memcpy(ipPart, s, ipLen);
    ipPart[ipLen] = '\0';
    int prefixLen = atoi(slash + 1);

    if (inet_pton(AF_INET, ipPart, out.addr) == 1) {
        out.family = AF_INET;
        if (prefixLen < 0 || prefixLen > 32) return false;
    } else if (inet_pton(AF_INET6, ipPart, out.addr) == 1) {
        out.family = AF_INET6;
        if (prefixLen < 0 || prefixLen > 128) return false;
    } else {
        return false;
    }
    out.prefixLen = prefixLen;
    return true;
}

inline bool IsIpLiteral(const char* s)
{
    unsigned char buf[16];
    if (inet_pton(AF_INET, s, buf) == 1) return true;
    if (inet_pton(AF_INET6, s, buf) == 1) return true;
    return false;
}

inline size_t RuleCount(const UnifiedConfig& c)
{
    return c.file.files.size() + c.file.dirs.size() + c.file.filenames.size() +
           c.file.keywords.size() + c.ips.size() + c.cidrs.size();
}

// Doc 1 file duy nhat, dispatch tung dong vao dlp::Config (loai cu) hoac phan IP (loai
// moi). Tra ve true neu co >=1 rule hop le (file HOAC ip) - khop dung quy uoc cua
// dlp::LoadConfig goc.
inline bool LoadUnified(const wchar_t* dllDir, UnifiedConfig& out)
{
    wchar_t path[MAX_PATH];
    if (swprintf_s(path, L"%sdlp_config.txt", dllDir) <= 0) return false;

    FILE* f = _wfopen(path, L"r, ccs=UTF-8");
    if (!f) return false;

    // WSAStartup/WSACleanup co so dem tham chieu rieng cua winsock (an toan goi nhieu lan
    // tu nhieu noi trong cung process) - can cho getaddrinfo() o nhanh resolve domain ben
    // duoi hoat dong, du file khong co dong domain nao (chi phi khoi tao rat nho).
    WSADATA wsa;
    bool wsaStarted = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);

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
            out.file.keywords.push_back(value);
            any = true;
        } else if (_wcsicmp(type, L"FILENAME") == 0) {
            out.file.filenames.push_back(value);
            any = true;
        } else if (_wcsicmp(type, L"FILE") == 0) {
            wchar_t norm[MAX_PATH];
            if (dlp::NormalizeAbsolutePath(value, norm, _countof(norm))) {
                out.file.files.push_back(norm);
                any = true;
            }
        } else if (_wcsicmp(type, L"DIR") == 0) {
            wchar_t norm[MAX_PATH];
            if (dlp::NormalizeAbsolutePath(value, norm, _countof(norm))) {
                std::wstring d = norm;
                if (!d.empty() && d.back() != L'\\') d += L'\\';
                out.file.dirs.push_back(d);
                any = true;
            }
        } else if (_wcsicmp(type, L"IPMODE") == 0) {
            out.ipBlacklist = (_wcsicmp(value, L"BLACKLIST") == 0);
            // Chi la co, KHONG tinh la 1 "rule" (khong set any=true) - giong cach MODE:
            // trong trusted_ips.txt goc khong tinh vao so luong.
        } else if (_wcsicmp(type, L"IP") == 0) {
            char narrow[128];
            int n = WideCharToMultiByte(CP_UTF8, 0, value, -1, narrow, sizeof(narrow), nullptr, nullptr);
            if (n <= 0) continue;
            CidrEntry cidr;
            if (strchr(narrow, '/') && ParseCidr(narrow, cidr)) {
                out.cidrs.push_back(cidr);
                any = true;
            } else if (IsIpLiteral(narrow)) {
                out.ips.push_back(narrow);
                any = true;
            } else {
                // Khong phai IP/CIDR - coi la ten mien, resolve DNS NGAY luc load/reload
                // (giong dung cach trusted_ips.txt goc lam trong network_guard.cpp).
                std::string lower = narrow;
                for (auto& c : lower) c = (char)tolower((unsigned char)c);
                out.domains.push_back(lower);
                size_t added = ResolveDomainInto(narrow, out.ips);
                if (added > 0) any = true;
                // Khong resolve duoc cung KHONG coi la loi parse (giong code goc chi log
                // canh bao) - domain van duoc ghi nhan vao out.domains de doi chieu runtime.
            }
        }
        // Loai rule khong nhan dien duoc bi bo qua lang le, giong dlp::LoadConfig goc.
    }
    fclose(f);
    if (wsaStarted) WSACleanup();
    return any;
}

} // namespace ucfg
