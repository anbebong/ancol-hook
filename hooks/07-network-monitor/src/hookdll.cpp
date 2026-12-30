// Hook connect/WSAConnect va send/WSASend (ws2_32.dll) - log IP:port dich khi process
// mo ket noi ra ngoai, va kich thuoc du lieu gui di tren tung socket.
//
// CHAN mo/doc file TRONG VUNG BAO VE (dlp_config.txt - KEYWORD:/FILE:/DIR:/FILENAME:, xem
// hooks/common/dlp_config.h) neu process DA TUNG ket noi toi 1 DIA CHI LA (khong phai
// loopback/LAN rieng, tuy whitelist/blacklist trong "trusted_ips.txt") - dung CHUNG 1 co nho
// BEN VUNG suot doi process (giong het pattern o 02-copy-saveas/04-clipboard/
// 10-print-clipboard-screenshot): 1 lan ket noi toi dia chi la la ĐỦ, khong can giu ket noi
// do mai mai van bi gioi han - mo hinh "app da lo ket noi ra ngoai thi khong con tin duoc,
// khoa luon viec doc file NHAY CAM tu do tro di" (chan ro ri du lieu kieu "connect ra C2
// server roi moi doc file nhay cam de gui di sau"). CHI chan file trong dlp_config.txt,
// KHONG chan moi file - neu khong co dlp_config.txt thi KHONG chan gi (an toan mac dinh,
// giong cach cac vi du khac fallback khi thieu config).
//
// GIOI HAN QUAN TRONG (khong phai bug):
// - Neu app dung TLS/HTTPS, du lieu da duoc ma hoa TRUOC KHI goi send() - hook nay chi
//   thay byte da ma hoa, KHONG doc duoc noi dung that (vd khong biet "co file X trong
//   request nay khong"). Chi tra loi duoc "gui di dau" (IP:port), khong tra loi duoc
//   "gui cai gi".
// - send() khong luon duoc goi - nhieu app/runtime dung WSASend thay vi send (vd .NET,
//   mot so thu vien async I/O). Hook ca 2 de khong bo sot.
// - Chi ap dung cho process bi withdll.exe tiem truc tiep, khong anh huong process con.
//
// UDP (sendto/WSASendTo): da them hook - UDP KHONG can connect() truoc, moi lan gui deu
// tu kem dia chi dich ngay trong tham so, nen phai kiem tra dia chi la o DAY thay vi o
// connect(). Phan lon traffic UDP thuc te (DNS, QUIC/HTTP3, game online, VoIP) di duong
// nay, khong qua connect() - truoc khi them hook nay, toan bo UDP khong-connect lot qua.
//
// Mo/doc file: hook o tang NtCreateFile (ntdll), KHONG phai CreateFileW (kernel32) - giong
// bai hoc da rut ra o 10-print-clipboard-screenshot: CreateFileW chi la 1 trong nhieu "cua
// vao", con NtCreateFile la diem hop luu DUY NHAT ma moi cach mo file deu phai di qua truoc
// khi cham kernel that (ke ca CreateFileW tu no cung goi xuong day). Hook o CreateFileW co
// the bi lach boi app/thu vien goi thang NtCreateFile, hoac mo file kieu "ten tuong doi
// theo 1 RootDirectory handle" (da gap thuc te voi hop thoai Save As hien dai cua Notepad).
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winternl.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <locale.h>
#include <vector>
#include <string>
#include "../../common/dlp_config.h"
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "ntdll.lib")

#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#endif

// NtCreateFile khong co day du trong winternl.h - tu khai bao prototype (giong
// 10-print-clipboard-screenshot/src/hookdll.cpp).
extern "C" NTSTATUS NTAPI NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength);

extern "C" __declspec(dllexport) void DummyExport() {}

static CRITICAL_SECTION g_cs;
static __declspec(thread) bool t_inLog = false;
static wchar_t g_logPath[MAX_PATH] = {0};
static wchar_t g_procName[MAX_PATH] = L"?";

// ============================================================================
// Ghep nhom process cha-con (vd Chrome: 1 process goc + hang chuc process con
// --type=renderer/utility/...) de cung chia se 1 trang thai "da ket noi toi dia chi la" -
// khong thi process A ket noi, process B (anh em cung goc) mo file se KHONG bi chan vi co
// nho g_connectedToUnknownAddress chi song trong TUNG process rieng (vung nho rieng biet).
//
// Lay PID GOC: di nguoc len cay cha-con qua NtQueryInformationProcess(InheritedFromUnique
// ProcessId), dung lai khi gap process cha KHAC TEN file .exe - tat ca process con cung
// goc se tu tinh ra CUNG 1 PID goc ma KHONG CAN truyen gi cho nhau (PID goc dung lam ten
// vung nho chung, xem SharedMarkState ben duoi).
//
// CANH BAO BAO MAT (da trao doi ro voi nguoi dung): vung nho chung nay dung ten co the doan
// duoc (chua PID, vd "Local\NetMonitor07_Shared_2068") va KHONG gioi han quyen truy cap -
// bat ky process nao CUNG phien dang nhap (khong rieng gi Chrome) deu co the mo duoc ten
// nay va doc/ghi de len. Day la gioi han THAT cua Windows (ranh gioi an ninh la theo USER,
// khong phai theo PROCESS) - CHI dung de minh hoa co che ghep nhom, KHONG phai giai phap
// chong duoc ke tan cong co chu dich.
// ============================================================================

// winternl.h trong Windows SDK chi khai bao PROCESS_BASIC_INFORMATION dang "rut gon" (field
// InheritedFromUniqueProcessId bi an duoi ten Reserved3) - tu khai bao lai day du de lay dung
// PID cha.
struct FullProcessBasicInformation {
    PVOID Reserved1;
    PVOID PebBaseAddress;
    PVOID Reserved2[2];
    ULONG_PTR UniqueProcessId;
    ULONG_PTR InheritedFromUniqueProcessId;
};

static DWORD GetParentPid(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    FullProcessBasicInformation pbi = {0};
    ULONG retLen = 0;
    NTSTATUS st = NtQueryInformationProcess(h, ProcessBasicInformation, &pbi, sizeof(pbi), &retLen);
    CloseHandle(h);
    if (st != 0) return 0;
    return (DWORD)pbi.InheritedFromUniqueProcessId;
}

static bool GetProcessImageBaseName(DWORD pid, wchar_t* outName, size_t outCch)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(h, 0, path, &size);
    CloseHandle(h);
    if (!ok) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    wcsncpy_s(outName, outCch, slash ? slash + 1 : path, outCch - 1);
    return true;
}

// Tra ve PID GOC cua process hien tai - di nguoc len toi khi het gap process cha CUNG TEN
// file .exe (toi da 16 lan, tranh vong lap neu du lieu PID bi tai su dung/loi).
static DWORD GetRootAncestorPid()
{
    DWORD current = GetCurrentProcessId();
    for (int i = 0; i < 16; i++) {
        DWORD parent = GetParentPid(current);
        if (parent == 0) break;
        wchar_t parentName[MAX_PATH];
        if (!GetProcessImageBaseName(parent, parentName, _countof(parentName))) break;
        if (_wcsicmp(parentName, g_procName) != 0) break;
        current = parent;
    }
    return current;
}

struct SharedMarkState {
    volatile LONG marked;
    wchar_t address[64];
};

// CHI mo/tao DUNG 1 LAN cho ca doi process (lazy-init, thread-safe bang g_cs da co san) -
// KHONG duoc tao moi handle o moi lan goi TryMarkSharedState/IsSharedStateMarked, vi ham
// IsSharedStateMarked bi goi o MOI LAN NtCreateFile (moi file/handle app mo, khong chi file
// trong vung bao ve) - neu moi lan goi lai CreateFileMappingW mot handle MOI roi khong dong,
// 1 process song lau mo hang nghin file (vd Chrome) se RO RI hang nghin handle lien tuc, cuoi
// cung can kiet handle table va crash. Ca process CHI giu DUNG 1 handle map + 1 handle mutex
// duy nhat, mo 1 lan, dung lai mai ve sau, Windows tu dong dong khi process thoat.
static HANDLE g_hSharedMap = nullptr;
static HANDLE g_hSharedMutex = nullptr;
static volatile LONG g_sharedHandlesReady = 0;

static void EnsureSharedHandles(DWORD rootPid)
{
    if (g_sharedHandlesReady) return;
    EnterCriticalSection(&g_cs);
    if (!g_sharedHandlesReady) {
        wchar_t mutexName[64], mapName[64];
        swprintf_s(mutexName, L"Local\\NetMonitor07_Mutex_%lu", rootPid);
        swprintf_s(mapName, L"Local\\NetMonitor07_Shared_%lu", rootPid);
        g_hSharedMutex = CreateMutexW(nullptr, FALSE, mutexName);
        // KHONG CloseHandle: neu dong het moi handle toi vung nho nay, Windows HUY NGAY (no
        // chi backing bang pagefile, khong phai file that) du dang dat ten - process khac
        // spawn SAU se mo khong thay gi. Giu dung 1 handle nay toi khi CHINH process nay
        // thoat la DU de gop phan giu vung nho song (mien con 1 process nao do trong nhom
        // con song la du, khong can moi process deu phai song cung luc).
        g_hSharedMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedMarkState), mapName);
        InterlockedExchange(&g_sharedHandlesReady, 1);
    }
    LeaveCriticalSection(&g_cs);
}

// Ghi "da ket noi toi dia chi la" vao vung nho CHUNG cho ca nhom (ten gan voi rootPid) -
// goi khi BAT KY process nao trong nhom ket noi/gui du lieu toi dia chi la.
static void TryMarkSharedState(DWORD rootPid, const wchar_t* address)
{
    EnsureSharedHandles(rootPid);
    if (!g_hSharedMutex || !g_hSharedMap) return;
    WaitForSingleObject(g_hSharedMutex, INFINITE);
    SharedMarkState* p = (SharedMarkState*)MapViewOfFile(g_hSharedMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedMarkState));
    if (p) {
        if (InterlockedExchange(&p->marked, 1) == 0) {
            wcsncpy_s(p->address, _countof(p->address), address, _countof(p->address) - 1);
        }
        UnmapViewOfFile(p);
    }
    ReleaseMutex(g_hSharedMutex);
}

// Doc vung nho CHUNG cho nhom (rootPid) xem co process nao trong nhom DA danh dau chua -
// goi tu BAT KY process nao trong nhom khi can kiem tra co bi chan mo file hay khong (moi
// lan NtCreateFile) - dung lai DUNG 1 handle da mo san (xem EnsureSharedHandles), KHONG tao
// handle moi moi lan goi.
static bool IsSharedStateMarked(DWORD rootPid, wchar_t* outAddress, size_t outCch)
{
    EnsureSharedHandles(rootPid);
    if (!g_hSharedMap) return false;
    SharedMarkState* p = (SharedMarkState*)MapViewOfFile(g_hSharedMap, FILE_MAP_READ, 0, 0, sizeof(SharedMarkState));
    bool marked = false;
    if (p) {
        marked = (p->marked != 0);
        if (marked && outAddress) wcsncpy_s(outAddress, outCch, p->address, outCch - 1);
        UnmapViewOfFile(p);
    }
    return marked;
}

// CHE DO loc dia chi, doc tu dong dau tien "MODE:..." trong trusted_ips.txt (khong phan
// biet hoa/thuong, bo qua neu khong co dong nay - mac dinh WHITELIST de giu nguyen hanh vi
// cu, khong pha vi du da co):
// - WHITELIST (mac dinh): danh sach la cac dia chi DUOC TIN TUONG THEM (ngoai loopback/LAN
//   rieng). Bat ky dia chi nao KHONG trong danh sach va KHONG phai loopback/LAN rieng se bi
//   coi la "la" -> bi chan doc file. Phu hop khi muon "chi cho phep vai dia chi nhat dinh,
//   con lai chan het".
// - BLACKLIST: danh sach la cac dia chi BI COI LA "LA" (vd Facebook/Google/Telegram/Zalo).
//   Chi dia chi TRONG danh sach moi bi chan doc file sau khi ket noi/gui du lieu toi do; moi
//   dia chi khac (ke ca public khac) deu duoc coi la an toan. Phu hop khi muon "chi chan vai
//   dia chi cu the, con lai cho phep het".
enum class FilterMode { Whitelist, Blacklist };
static FilterMode g_mode = FilterMode::Whitelist;

// Danh sach dia chi doc tu trusted_ips.txt (1 dia chi/dong, # la comment), dat cung thu muc
// hookdll.dll. Y nghia cua danh sach nay PHU THUOC g_mode (xem giai thich o tren). Khong co
// file nay van chay duoc - mac dinh WHITELIST, chi tin loopback/LAN rieng.
static std::vector<std::string> g_listIps;

// Danh sach TEN MIEN (chu thuong) duoc cau hinh trong trusted_ips.txt, giu rieng de hook
// getaddrinfo/GetAddrInfoW so khop RUNTIME (xem CheckAndMarkDomainResolve o duoi) - bu lai
// han che cua ResolveDomainIntoList (chi resolve 1 lan luc load, co the lech so voi domain
// dung CDN/nhieu IP xoay vong nhu Google/Facebook). g_listIpsLock bao ve g_listIps vi co the
// bi ghi THEM tu nhieu thread/nhieu lan goi getaddrinfo sau khi DllMain da chay xong.
static std::vector<std::string> g_listDomains;
static CRITICAL_SECTION g_listIpsLock;

// Vung bao ve (KEYWORD:/FILE:/DIR:/FILENAME: trong dlp_config.txt) - CHI file trong vung
// nay moi bi chan doc sau khi process ket noi toi dia chi la. Khong co dlp_config.txt thi
// fallback mac dinh (giong 10-print-clipboard-screenshot): tu khoa "anpt", 1 file mac dinh
// va chinh thu muc chua hookdll.dll la vung bao ve.
static dlp::Config g_cfg;

// Dai IP dang CIDR (vd "142.250.0.0/15") - dung cho cac dich vu cong bo chinh thuc dai IP
// cua ho (Google: gstatic.com/ipranges/goog.json, Telegram: core.telegram.org/resources/
// cidr.txt...), vi 1 domain/IP le khong theo kip dich vu dung rat nhieu IP/CDN.
struct CidrEntry {
    int family;           // AF_INET hoac AF_INET6
    unsigned char addr[16];
    int prefixLen;
};
static std::vector<CidrEntry> g_listCidrs;

static void LogLine(const wchar_t* fmt, ...);
static bool ParseCidr(const char* s, CidrEntry& out);

// Dong trong trusted_ips.txt la IP (IPv4/IPv6) hay la ten mien? Dung inet_pton - IP hop le
// thi parse duoc, ten mien thi khong.
static bool IsIpLiteral(const char* s)
{
    unsigned char buf[16];
    if (inet_pton(AF_INET, s, buf) == 1) return true;
    if (inet_pton(AF_INET6, s, buf) == 1) return true;
    return false;
}

// Resolve 1 ten mien thanh danh sach IP (ca IPv4 va IPv6), them tat ca vao g_listIps. Chi
// goi 1 LAN DUY NHAT luc load config (DllMain), KHONG goi lai sau do - nen voi domain dung
// CDN/nhieu IP xoay vong, danh sach co the khong day du hoac lech so voi IP thuc te app se
// ket noi toi SAU NAY (xem ghi chu trong trusted_ips.sample.txt).
static void ResolveDomainIntoList(const char* domain)
{
    // Dang ky domain vao g_listDomains TRUOC, bat ke resolve tinh duoi day co thanh cong
    // hay khong - de hook getaddrinfo/GetAddrInfoW runtime (CheckAndMarkDomainResolve) van
    // nhan dien duoc domain nay sau do, ke ca khi lan resolve luc load DLL nay that bai (vd
    // mang chua san sang, hoac app chua khoi dong Winsock day du tai thoi diem DLL_PROCESS_
    // ATTACH).
    std::string lowerEarly = domain;
    for (auto& c : lowerEarly) c = (char)tolower((unsigned char)c);
    g_listDomains.push_back(lowerEarly);

    addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    addrinfo* result = nullptr;
    if (getaddrinfo(domain, nullptr, &hints, &result) != 0) {
        LogLine(L"Khong resolve duoc ten mien \"%hs\" trong trusted_ips.txt luc load - se cho "
                 L"hook getaddrinfo/GetAddrInfoW bat IP that luc app tu resolve sau nay\n", domain);
        return;
    }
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
        g_listIps.push_back(ip);
        count++;
    }
    freeaddrinfo(result);
    LogLine(L"Resolve ten mien \"%hs\" trong trusted_ips.txt ra %zu IP\n", domain, count);
}

static bool IsConfiguredDomain(const char* host)
{
    if (!host) return false;
    std::string lower = host;
    for (auto& c : lower) c = (char)tolower((unsigned char)c);
    for (auto& d : g_listDomains) if (d == lower) return true;
    return false;
}

// Goi SAU KHI mot lenh goi getaddrinfo/GetAddrInfoW THUC SU cua app thanh cong, voi
// hostname va danh sach addrinfo ket qua - neu hostname trung 1 ten mien da cau hinh trong
// trusted_ips.txt, THEM TUC THOI moi IP vua resolve duoc vao g_listIps. Khac voi
// ResolveDomainIntoList (chi 1 lan tinh luc load DLL), ham nay chay MOI LAN app tu resolve
// domain do - bat dung IP THAT app sap dung, kha thi voi domain dung CDN/nhieu IP xoay vong
// (Google, Facebook...) ma resolve-1-lan-luc-load khong theo kip.
static void CheckAndMarkDomainResolve(const char* host, const addrinfo* result)
{
    if (g_listDomains.empty() || !IsConfiguredDomain(host)) return;

    EnterCriticalSection(&g_listIpsLock);
    size_t added = 0;
    for (const addrinfo* p = result; p; p = p->ai_next) {
        char ip[INET6_ADDRSTRLEN] = {0};
        if (p->ai_family == AF_INET) {
            inet_ntop(AF_INET, &((sockaddr_in*)p->ai_addr)->sin_addr, ip, sizeof(ip));
        } else if (p->ai_family == AF_INET6) {
            inet_ntop(AF_INET6, &((sockaddr_in6*)p->ai_addr)->sin6_addr, ip, sizeof(ip));
        } else {
            continue;
        }
        bool exists = false;
        for (auto& e : g_listIps) if (_stricmp(e.c_str(), ip) == 0) { exists = true; break; }
        if (!exists) { g_listIps.push_back(ip); added++; }
    }
    LeaveCriticalSection(&g_listIpsLock);

    if (added > 0) {
        LogLine(L"App tu resolve \"%hs\" (trong trusted_ips.txt) - them %zu IP MOI vao danh sach (bat dung IP that app sap dung)\n",
                 host, added);
    }
}

static void InitPaths(HMODULE hModule)
{
    // Ten file .exe cua CHINH process dang bi tiem (KHONG phai ten hookdll.dll) - de moi
    // dong log biet ro dang la process nao, khong chi doan qua pid.
    wchar_t exePath[MAX_PATH];
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH)) {
        wchar_t* exeSlash = wcsrchr(exePath, L'\\');
        wcscpy_s(g_procName, MAX_PATH, exeSlash ? exeSlash + 1 : exePath);
    }

    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (!lastSlash) {
        wcscpy_s(g_logPath, MAX_PATH, L"hook_log.txt");
        return;
    }
    wchar_t dllDir[MAX_PATH];
    size_t dirLen = lastSlash - dllPath + 1;
    wcsncpy_s(dllDir, MAX_PATH, dllPath, dirLen);
    wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");

    wchar_t cfgPath[MAX_PATH];
    swprintf_s(cfgPath, L"%strusted_ips.txt", dllDir);
    FILE* f = _wfopen(cfgPath, L"r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
            if (len == 0 || line[0] == '#') continue;
            if (_strnicmp(line, "MODE:", 5) == 0) {
                const char* val = line + 5;
                if (_stricmp(val, "BLACKLIST") == 0) g_mode = FilterMode::Blacklist;
                else g_mode = FilterMode::Whitelist;
                continue;
            }
            CidrEntry cidr;
            if (strchr(line, '/') && ParseCidr(line, cidr)) {
                g_listCidrs.push_back(cidr);
            } else if (IsIpLiteral(line)) {
                g_listIps.push_back(line);
            } else {
                // Ten mien - can WSAStartup truoc khi goi getaddrinfo (co the app chu chua
                // tung goi WSAStartup tai thoi diem DLL_PROCESS_ATTACH nay).
                WSADATA wsa;
                bool startedHere = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
                ResolveDomainIntoList(line);
                if (startedHere) WSACleanup();
            }
        }
        fclose(f);
        LogLine(L"Doc duoc trusted_ips.txt - che do %s - %zu dia chi + %zu dai CIDR trong danh sach\n",
                 g_mode == FilterMode::Blacklist ? L"BLACKLIST" : L"WHITELIST", g_listIps.size(), g_listCidrs.size());
    } else {
        LogLine(L"Khong co trusted_ips.txt - mac dinh che do WHITELIST, chi tin loopback/LAN rieng\n");
    }

    if (!dlp::LoadConfig(dllDir, g_cfg)) {
        g_cfg.keywords.push_back(L"anpt");
        wchar_t defaultFile[MAX_PATH];
        swprintf_s(defaultFile, L"%ssecret.txt", dllDir);
        g_cfg.files.push_back(defaultFile);
        g_cfg.dirs.push_back(dllDir);
        LogLine(L"Khong co dlp_config.txt - dung vung bao ve mac dinh: %s\n", dllDir);
    } else {
        LogLine(L"Doc duoc dlp_config.txt - %zu tu khoa, %zu file, %zu thu muc bao ve\n",
                 g_cfg.keywords.size(), g_cfg.files.size(), g_cfg.dirs.size());
    }
}

static void LogLine(const wchar_t* fmt, ...)
{
    if (t_inLog) return;
    t_inLog = true;
    EnterCriticalSection(&g_cs);
    FILE* f = _wfopen(g_logPath, L"a");
    if (f) {
        SYSTEMTIME st; GetLocalTime(&st);
        fwprintf(f, L"[%02d:%02d:%02d.%03d] [%s] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, g_procName);
        va_list args;
        va_start(args, fmt);
        vfwprintf(f, fmt, args);
        va_end(args);
        fclose(f);
    }
    LeaveCriticalSection(&g_cs);
    t_inLog = false;
}

// Dien dia chi/port tu sockaddr thanh chuoi doc duoc, ho tro ca IPv4 va IPv6.
static void FormatSockAddr(const sockaddr* sa, wchar_t* outBuf, size_t outBufChars)
{
    outBuf[0] = L'\0';
    if (!sa) return;

    char ipStr[INET6_ADDRSTRLEN] = {0};
    int port = 0;

    if (sa->sa_family == AF_INET) {
        const sockaddr_in* sin = (const sockaddr_in*)sa;
        inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr));
        port = ntohs(sin->sin_port);
    } else if (sa->sa_family == AF_INET6) {
        const sockaddr_in6* sin6 = (const sockaddr_in6*)sa;
        inet_ntop(AF_INET6, &sin6->sin6_addr, ipStr, sizeof(ipStr));
        port = ntohs(sin6->sin6_port);
    } else {
        swprintf_s(outBuf, outBufChars, L"(khong phai IPv4/IPv6, family=%d)", sa->sa_family);
        return;
    }

    swprintf_s(outBuf, outBufChars, L"%hs:%d", ipStr, port);
}

// Lay CHI dia chi IP (khong co port) tu sockaddr, dang ASCII - dung de so sanh voi danh
// sach tin tuong. Tra ve false neu khong phai IPv4/IPv6.
static bool GetIpOnly(const sockaddr* sa, char* outIp, size_t outIpCch)
{
    if (!sa) return false;
    if (sa->sa_family == AF_INET) {
        const sockaddr_in* sin = (const sockaddr_in*)sa;
        return inet_ntop(AF_INET, &sin->sin_addr, outIp, outIpCch) != nullptr;
    }
    if (sa->sa_family == AF_INET6) {
        const sockaddr_in6* sin6 = (const sockaddr_in6*)sa;
        return inet_ntop(AF_INET6, &sin6->sin6_addr, outIp, outIpCch) != nullptr;
    }
    return false;
}

// Loopback va cac dai IP RIENG TU (LAN noi bo, khong di ra Internet that) - mac dinh LUON
// duoc tin tuong, khong can liet ke trong trusted_ips.txt. Dung dai chuan RFC1918 (IPv4) +
// link-local/ULA (IPv6).
static bool IsPrivateOrLoopback(const char* ip)
{
    if (!ip || !ip[0]) return false;
    if (strncmp(ip, "127.", 4) == 0) return true;             // loopback IPv4
    if (strcmp(ip, "::1") == 0) return true;                  // loopback IPv6
    if (strncmp(ip, "10.", 3) == 0) return true;               // 10.0.0.0/8
    if (strncmp(ip, "192.168.", 8) == 0) return true;          // 192.168.0.0/16
    if (strncmp(ip, "169.254.", 8) == 0) return true;          // link-local IPv4
    if (_strnicmp(ip, "fe80:", 5) == 0) return true;           // link-local IPv6
    if ((ip[0] == 'f' || ip[0] == 'F') && (ip[1] == 'c' || ip[1] == 'C' || ip[1] == 'd' || ip[1] == 'D'))
        return true; // ULA IPv6 fc00::/7
    if (strncmp(ip, "172.", 4) == 0) {                          // 172.16.0.0/12
        int second = atoi(ip + 4);
        if (second >= 16 && second <= 31) return true;
    }
    return false;
}

// Parse "x.x.x.x/nn" hoac "xxxx:.../nn" thanh CidrEntry. Tra ve false neu sai dinh dang.
static bool ParseCidr(const char* s, CidrEntry& out)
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

// Dia chi "ip" (chuoi ASCII) co nam trong dai CIDR "e" khong - so sanh tung bit theo
// prefixLen, chi so sanh khi cung family (IPv4 CIDR khong khop IPv6 va nguoc lai).
static bool CidrContains(const CidrEntry& e, const char* ip)
{
    unsigned char addr[16];
    if (inet_pton(e.family, ip, addr) != 1) return false;

    int fullBytes = e.prefixLen / 8;
    int remBits = e.prefixLen % 8;
    if (fullBytes > 0 && memcmp(addr, e.addr, fullBytes) != 0) return false;
    if (remBits > 0) {
        unsigned char mask = (unsigned char)(0xFF << (8 - remBits));
        if ((addr[fullBytes] & mask) != (e.addr[fullBytes] & mask)) return false;
    }
    return true;
}

static bool IsInList(const char* ip)
{
    EnterCriticalSection(&g_listIpsLock);
    bool found = false;
    for (auto& t : g_listIps) if (_stricmp(t.c_str(), ip) == 0) { found = true; break; }
    if (!found) for (auto& c : g_listCidrs) if (CidrContains(c, ip)) { found = true; break; }
    LeaveCriticalSection(&g_listIpsLock);
    return found;
}

// Quyet dinh dia chi "ip" co bi coi la LA (can chan) hay khong, tuy theo g_mode:
// - WHITELIST: la neu KHONG phai loopback/LAN rieng VA KHONG trong danh sach.
// - BLACKLIST: la neu KHONG phai loopback/LAN rieng VA CO trong danh sach (loopback/LAN
//   rieng luon an toan du co lo liet ke trong blacklist).
static bool IsUnknownAddress(const char* ip)
{
    if (IsPrivateOrLoopback(ip)) return false;
    if (g_mode == FilterMode::Blacklist) return IsInList(ip);
    return !IsInList(ip);
}

// Co nho BEN VUNG suot doi process: "da tung ket noi toi 1 dia chi LA" - KHONG bao gio tu
// tat (giong het ly do o 02/04/10: 1 lan ket noi ra ngoai vung tin tuong la DU de tu gio
// khong con tin duoc process nay nua, du sau do co dong ket noi hay khong).
static volatile LONG g_connectedToUnknownAddress = 0;
static wchar_t g_unknownAddress[64] = {0};

static void CheckAndMarkUnknownAddress(const sockaddr* sa, const wchar_t* apiName)
{
    char ip[INET6_ADDRSTRLEN] = {0};
    if (!GetIpOnly(sa, ip, sizeof(ip))) return;
    if (!IsUnknownAddress(ip)) return;

    if (InterlockedExchange(&g_connectedToUnknownAddress, 1) == 0) {
        wchar_t addrStr[64];
        FormatSockAddr(sa, addrStr, _countof(addrStr));
        wcsncpy_s(g_unknownAddress, addrStr, _countof(g_unknownAddress) - 1);
        LogLine(L"%s - ket noi toi DIA CHI LA %s - process nay tu gio bi gioi han (khong duoc mo/doc file), pid=%lu\n",
                 apiName, addrStr, GetCurrentProcessId());

        // LUON ghi vao vung nho chung (du chinh process nay la goc cua nhom hay khong) - cac
        // process con duoc spawn SAU se tu tinh ra dung PID goc nay va tra duoc trang thai.
        DWORD rootPid = GetRootAncestorPid();
        TryMarkSharedState(rootPid, addrStr);
        LogLine(L"%s - da ghi danh dau vao nhom chung (root pid=%lu) - moi process con/anh em cung nhom cung bi gioi han\n",
                 apiName, rootPid);
    }
}

static int (WSAAPI *TrueConnect)(SOCKET, const sockaddr*, int) = connect;
static int (WSAAPI *TrueWSAConnect)(
    SOCKET, const sockaddr*, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS) = WSAConnect;
static int (WSAAPI *Truesend)(SOCKET, const char*, int, int) = send;
static int (WSAAPI *TrueWSASend)(
    SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE) = WSASend;

int WSAAPI DetourConnect(SOCKET s, const sockaddr* name, int namelen)
{
    int ret = TrueConnect(s, name, namelen);
    int savedErr = WSAGetLastError();

    wchar_t addrStr[64];
    FormatSockAddr(name, addrStr, _countof(addrStr));
    LogLine(L"connect - socket=%p -> %s ret=%d pid=%lu\n", (void*)s, addrStr, ret, GetCurrentProcessId());
    if (ret == 0) CheckAndMarkUnknownAddress(name, L"connect");

    WSASetLastError(savedErr);
    return ret;
}

int WSAAPI DetourWSAConnect(
    SOCKET s, const sockaddr* name, int namelen, LPWSABUF lpCallerData, LPWSABUF lpCalleeData,
    LPQOS lpSQOS, LPQOS lpGQOS)
{
    int ret = TrueWSAConnect(s, name, namelen, lpCallerData, lpCalleeData, lpSQOS, lpGQOS);
    int savedErr = WSAGetLastError();

    wchar_t addrStr[64];
    FormatSockAddr(name, addrStr, _countof(addrStr));
    LogLine(L"WSAConnect - socket=%p -> %s ret=%d pid=%lu\n", (void*)s, addrStr, ret, GetCurrentProcessId());
    if (ret == 0) CheckAndMarkUnknownAddress(name, L"WSAConnect");

    WSASetLastError(savedErr);
    return ret;
}

// ============================================================================
// Chan mo/doc file - khi process DA TUNG ket noi toi dia chi la (xem CheckAndMarkUnknown
// Address o tren). Hook o tang NtCreateFile (ntdll), KHONG phai CreateFileW - xem giai
// thich o dau file. Chan bat ke CreateDisposition nao, mien co quyen doc (FILE_READ_DATA/
// GENERIC_WRITE... - LUU Y: o tang NtCreateFile, DesiredAccess CO THE con nguyen bit
// GENERIC_READ THO, CHUA duoc dich sang FILE_READ_DATA - da kiem chung thuc nghiem dung
// loai bug nay o 10-print-clipboard-screenshot, nen phai kiem tra CA HAI bit).
// ============================================================================

static NTSTATUS (NTAPI *TrueNtCreateFile)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
    ULONG, ULONG, ULONG, ULONG, PVOID, ULONG) = NtCreateFile;

// Lay ten file tu ObjectAttributes de LOG (khong dung de quyet dinh chan/khong chan - quyet
// dinh chi dua tren DesiredAccess, ap dung cho MOI duong dan). Xu ly ca truong hop ten file
// TUONG DOI theo 1 RootDirectory handle (resolve qua GetFinalPathNameByHandleW) - xem giai
// thich chi tiet trong 10-print-clipboard-screenshot/src/hookdll.cpp.
static void GetPathForLog(POBJECT_ATTRIBUTES objAttr, wchar_t* outPath, size_t outPathCch)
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

NTSTATUS NTAPI DetourNtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
    ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions,
    PVOID EaBuffer, ULONG EaLength)
{
    wchar_t sharedAddr[64] = {0};
    bool markedBySharedGroup = !g_connectedToUnknownAddress &&
        IsSharedStateMarked(GetRootAncestorPid(), sharedAddr, _countof(sharedAddr));

    if ((g_connectedToUnknownAddress || markedBySharedGroup) &&
        (DesiredAccess & (FILE_READ_DATA | GENERIC_READ))) {
        wchar_t path[MAX_PATH];
        GetPathForLog(ObjectAttributes, path, _countof(path));

        wchar_t norm[MAX_PATH];
        bool inProtectedZone = dlp::IsForbiddenPath(g_cfg, path, norm, _countof(norm)) ||
                                dlp::ContainsForbiddenKeyword(g_cfg, path) ||
                                dlp::MatchesForbiddenFileName(g_cfg, dlp::FileNameOnly(path));

        if (inProtectedZone) {
            const wchar_t* reportAddr = g_connectedToUnknownAddress ? g_unknownAddress : sharedAddr;
            LogLine(L"BLOCKED NtCreateFile (mo/doc file) - process %s da ket noi toi dia chi la %s, "
                     L"khong cho mo/doc file trong vung bao ve \"%s\" pid=%lu\n",
                     markedBySharedGroup ? L"(trong cung nhom)" : L"nay", reportAddr, path, GetCurrentProcessId());
            if (IoStatusBlock) { IoStatusBlock->Status = STATUS_ACCESS_DENIED; IoStatusBlock->Information = 0; }
            return STATUS_ACCESS_DENIED;
        }
    }

    return TrueNtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                             AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                             CreateOptions, EaBuffer, EaLength);
}

// LUU Y: send/WSASend/sendto/WSASendTo KHONG log tung goi (qua nhieu, chi lam ban log -
// 1 trang web thuong gui hang tram goi/giay). Chi dung de PHAT HIEN dia chi la (sendto/
// WSASendTo, xem CheckAndMarkUnknownAddress) - khong log chi tiet byte gui di.

int WSAAPI Detoursend(SOCKET s, const char* buf, int len, int flags)
{
    int ret = Truesend(s, buf, len, flags);
    int savedErr = WSAGetLastError();
    WSASetLastError(savedErr);
    return ret;
}

int WSAAPI DetourWSASend(
    SOCKET s, LPWSABUF lpBuffers, DWORD dwBufferCount, LPDWORD lpNumberOfBytesSent,
    DWORD dwFlags, LPWSAOVERLAPPED lpOverlapped, LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine)
{
    int ret = TrueWSASend(s, lpBuffers, dwBufferCount, lpNumberOfBytesSent, dwFlags, lpOverlapped, lpCompletionRoutine);
    int savedErr = WSAGetLastError();
    WSASetLastError(savedErr);
    return ret;
}

// ============================================================================
// Chan UDP (sendto/WSASendTo) - UDP KHONG connect() truoc, moi lan gui deu tu kem dia chi
// dich ngay trong tham so (to/lpTo) nen phai kiem tra dia chi la o DAY, khong the doi
// connect() nhu TCP (xem giai thich o dau file).
// ============================================================================

static int (WSAAPI *Truesendto)(SOCKET, const char*, int, int, const sockaddr*, int) = sendto;
static int (WSAAPI *TrueWSASendTo)(
    SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const sockaddr*, int, LPWSAOVERLAPPED,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE) = WSASendTo;

int WSAAPI Detoursendto(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen)
{
    int ret = Truesendto(s, buf, len, flags, to, tolen);
    int savedErr = WSAGetLastError();

    if (ret != SOCKET_ERROR) CheckAndMarkUnknownAddress(to, L"sendto");

    WSASetLastError(savedErr);
    return ret;
}

int WSAAPI DetourWSASendTo(
    SOCKET s, LPWSABUF lpBuffers, DWORD dwBufferCount, LPDWORD lpNumberOfBytesSent, DWORD dwFlags,
    const sockaddr* lpTo, int iTolen, LPWSAOVERLAPPED lpOverlapped,
    LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine)
{
    int ret = TrueWSASendTo(s, lpBuffers, dwBufferCount, lpNumberOfBytesSent, dwFlags, lpTo, iTolen,
                             lpOverlapped, lpCompletionRoutine);
    int savedErr = WSAGetLastError();

    if (ret == 0) CheckAndMarkUnknownAddress(lpTo, L"WSASendTo");

    WSASetLastError(savedErr);
    return ret;
}

// ============================================================================
// Hook getaddrinfo/GetAddrInfoW - bat dung IP THAT app tu resolve cho 1 domain da cau hinh
// trong trusted_ips.txt, thay vi chi dua vao ban resolve-1-lan-luc-load (xem
// CheckAndMarkDomainResolve). Quan trong voi domain dung CDN/nhieu IP xoay vong.
// ============================================================================

static int (WSAAPI *Truegetaddrinfo)(const char*, const char*, const addrinfo*, addrinfo**) = getaddrinfo;
static INT (WSAAPI *TrueGetAddrInfoW)(PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW*) = GetAddrInfoW;

int WSAAPI Detourgetaddrinfo(const char* pNodeName, const char* pServiceName, const addrinfo* pHints, addrinfo** ppResult)
{
    int ret = Truegetaddrinfo(pNodeName, pServiceName, pHints, ppResult);
    if (ret == 0 && ppResult && *ppResult) CheckAndMarkDomainResolve(pNodeName, *ppResult);
    return ret;
}

INT WSAAPI DetourGetAddrInfoW(PCWSTR pNodeName, PCWSTR pServiceName, const ADDRINFOW* pHints, PADDRINFOW* ppResult)
{
    INT ret = TrueGetAddrInfoW(pNodeName, pServiceName, pHints, ppResult);
    if (ret == 0 && ppResult && *ppResult && pNodeName) {
        char hostA[256];
        wcstombs(hostA, pNodeName, sizeof(hostA) - 1);
        hostA[sizeof(hostA) - 1] = '\0';
        // ADDRINFOW va addrinfo co cung layout bo nho (chi khac kieu con tro ai_canonname) -
        // ep kieu an toan de dung lai CheckAndMarkDomainResolve chung cho ca 2 ham.
        CheckAndMarkDomainResolve(hostA, (const addrinfo*)*ppResult);
    }
    return ret;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_cs);
        InitializeCriticalSection(&g_listIpsLock);
        InitPaths(hModule);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueConnect, DetourConnect);
        DetourAttach(&(PVOID&)TrueWSAConnect, DetourWSAConnect);
        DetourAttach(&(PVOID&)Truesend, Detoursend);
        DetourAttach(&(PVOID&)TrueWSASend, DetourWSASend);
        DetourAttach(&(PVOID&)Truesendto, Detoursendto);
        DetourAttach(&(PVOID&)TrueWSASendTo, DetourWSASendTo);
        DetourAttach(&(PVOID&)Truegetaddrinfo, Detourgetaddrinfo);
        DetourAttach(&(PVOID&)TrueGetAddrInfoW, DetourGetAddrInfoW);
        DetourAttach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        DWORD rootPid = GetRootAncestorPid();
        DWORD selfPid = GetCurrentProcessId();
        LogLine(L"=== attached, pid=%lu (nhom goc pid=%lu%s) === che do %s, %zu dia chi trong danh sach\n",
                 selfPid, rootPid, rootPid == selfPid ? L", chinh no la goc" : L", la process con",
                 g_mode == FilterMode::Blacklist ? L"BLACKLIST" : L"WHITELIST",
                 g_listIps.size());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueConnect, DetourConnect);
        DetourDetach(&(PVOID&)TrueWSAConnect, DetourWSAConnect);
        DetourDetach(&(PVOID&)Truesend, Detoursend);
        DetourDetach(&(PVOID&)TrueWSASend, DetourWSASend);
        DetourDetach(&(PVOID&)Truesendto, Detoursendto);
        DetourDetach(&(PVOID&)TrueWSASendTo, DetourWSASendTo);
        DetourDetach(&(PVOID&)Truegetaddrinfo, Detourgetaddrinfo);
        DetourDetach(&(PVOID&)TrueGetAddrInfoW, DetourGetAddrInfoW);
        DetourDetach(&(PVOID&)TrueNtCreateFile, DetourNtCreateFile);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
        DeleteCriticalSection(&g_listIpsLock);
    }
    return TRUE;
}
