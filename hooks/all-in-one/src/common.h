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
#include <windows.h>
#include "../../common/dlp_config.h"

extern dlp::Config g_cfg;
extern wchar_t g_logPath[MAX_PATH];
extern wchar_t g_processName[MAX_PATH];

void LogLine(const wchar_t* fmt, ...);

// Goi 1 lan luc DLL_PROCESS_ATTACH / DLL_PROCESS_DETACH.
void Common_Init(HMODULE hModule);
void Common_Shutdown();

// Chi coi la "mo that" (co kha nang doc noi dung) khi DesiredAccess co FILE_READ_DATA/
// GENERIC_READ - xem giai thich chi tiet (Word tu cham Recent Files) trong
// hooks/05-printing/src/hookdll.cpp.
bool HasRealContentReadAccess(ACCESS_MASK desiredAccess);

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
