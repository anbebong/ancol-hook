// Phan DUNG CHUNG cho moi tinh nang (in/clipboard/chup man hinh/Save-As) - log, cau hinh
// dlp_config.txt, theo doi "file cam dang mo" + nhan noi dung (dlp_label), va
// IsProcessRestricted() dung chung cho moi quyet dinh chan.
//
// KHONG phu thuoc truc tiep vao bat ky tinh nang nao (file_guard/print_guard/
// clipboard_guard/screenshot_guard) - khi can BAO 1 tinh nang khac ve su kien "vua phat
// hien restricted lan dau" (vd screenshot_guard can ap lai chan chup hoi to), dung
// RegisterRestrictionDetectedCallback thay vi include thang header cua tinh nang do, de
// sua/xoa 1 tinh nang khong lam hong file nay.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include "../../common/unified_config.h"

extern wchar_t g_logPath[MAX_PATH];
extern wchar_t g_processName[MAX_PATH];

void LogLine(const wchar_t* fmt, ...);

// Goi 1 lan luc DLL_PROCESS_ATTACH / DLL_PROCESS_DETACH.
void Common_Init(HMODULE hModule);
void Common_Shutdown();

// ============================================================================
// Cau hinh (dlp_config.txt, dinh dang GOP ca file-rule lan ip-rule - unified_config.h) -
// gio co co che TU DONG NAP LAI khi dang chay, KHONG can restart process. Xem thiet ke
// day du (ly do, rang buoc, luong xu ly, test rieng TRUOC khi ap dung vao day) trong
// hooks/11-reload-config/DESIGN.md.
// ============================================================================

// Goi tu hot-path hook (file_guard's DetourNtCreateFile - hook duoc goi lien tuc nhat,
// dong vai "nhip tim" kich hoat check) - cuc re khi chua toi han check (1 phep so sanh
// GetTickCount64), chi "tra gia" (doc file, parse) dung 1 lan moi khi phat hien timestamp
// file config doi.
void Config_MaybeReload();

// Thay the truy cap truc tiep bien cau hinh (truoc day la bien tinh dlp::Config g_cfg,
// gio da duoc quan ly boi co che reload, bao ve boi SRWLock) - tu dong khoa/mo khoa AN
// TOAN voi reload dang chay o thread khac.
bool IsForbiddenPathSafe(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch);

// Cho maindll.cpp ghi log luc attach - CHI de hien thi, KHONG dung cho logic chan (dung
// IsFileSensitive/IsForbiddenPathSafe).
void Config_GetCounts(size_t* outFiles, size_t* outDirs, size_t* outFilenames,
                       size_t* outKeywords, size_t* outIps, size_t* outCidrs, size_t* outDomains);

// network_guard dang ky de nhan cau hinh IP MOI NHAT (IPMODE:/IP: trong dlp_config.txt)
// moi khi nap thanh cong - KE CA lan dau luc Common_Init (goi callback NGAY neu da co san
// config). Giu dung nguyen tac: common.cpp KHONG include/goi thang ham cua network_guard,
// chi phat callback - giong RegisterRestrictionDetectedCallback o duoi.
typedef void (*IpConfigChangedCallback)(const ucfg::UnifiedConfig& cfg);
void Config_SubscribeIpChanges(IpConfigChangedCallback cb);

// Chi coi la "mo that" (co kha nang doc noi dung) khi DesiredAccess co FILE_READ_DATA/
// GENERIC_READ - xem giai thich chi tiet (Word tu cham Recent Files) trong
// hooks/05-printing/src/hookdll.cpp.
bool HasRealContentReadAccess(ACCESS_MASK desiredAccess);

// DINH NGHIA DUY NHAT cho "file nay co nhay cam hay khong" - dung CHUNG cho MOI noi can
// xac dinh doi tuong (ca kieu ap dung "ngay file hien tai" nhu CopyFileW/chan doc sau khi
// ket noi mang la, LAN kieu "sticky ca process" qua TrackIfForbidden/TrackLabelIfHigh o
// duoi). Mot file la nhay cam neu THOA 1 TRONG 2: nam trong vung cam (FILE:/DIR: trong
// dlp_config.txt - khong can xet nhan) HOAC co nhan (dlp_label) muc do >= nguong chan.
// outNormalized luon duoc dien (chuan hoa duong dan), ke ca khi tra ve false, de dung tiep
// cho log/so sanh.
bool IsFileSensitive(const wchar_t* rawPath, wchar_t* outNormalized, size_t outCch);

// Goi tu file_guard (DetourNtCreateFile) khi 1 file duoc mo thanh cong - tu kiem tra co
// phai file cam (dlp_config)/nhan muc cao (dlp_label) hay khong, tu ghi nho neu co.
void TrackIfForbidden(HANDLE h, const wchar_t* fullPath, ACCESS_MASK desiredAccess);
void TrackLabelIfHigh(const wchar_t* normalizedPath, ACCESS_MASK desiredAccess);
void UntrackHandle(HANDLE h);

bool ProcessHasForbiddenFileOpen(wchar_t* outPath, size_t outPathCch);
bool ProcessHasHighLabelOpen(wchar_t* outPath, size_t outPathCch, unsigned char* outLevel);

// True neu process nay dang (hoac da tung) co file cam/nhan muc cao mo - dung CHUNG cho
// ca quyet dinh chan in/clipboard/chup man hinh/Save-As.
bool IsProcessRestricted();

// Goi 1 LAN DUY NHAT, ngay khi IsProcessRestricted() CHUYEN tu false sang true (phat hien
// file cam/nhan cao LAN DAU) - dung cho screenshot_guard de ap lai chan chup HOI TO cho
// window da tao TU TRUOC do, ma KHONG can common.cpp biet gi ve screenshot_guard.
typedef void (*RestrictionDetectedCallback)(const wchar_t* reason);
void RegisterRestrictionDetectedCallback(RestrictionDetectedCallback cb);
