// Chan mo/doc file trong vung cam (dlp_config) SAU KHI process (hoac ca nhom cha-con cung
// ten .exe, vd Chrome) da ket noi toi 1 DIA CHI LA (xem dlp_config.txt, IPMODE:WHITELIST/
// BLACKLIST) - gop tu hooks/07-network-monitor/src/hookdll.cpp, dua ve dung pattern tach
// file cua thu muc nay.
//
// KHONG tu hook NtCreateFile (de tranh hook TRUNG voi file_guard.cpp) - thay vao do export
// NetworkGuard_IsBlocked() de file_guard.cpp tu goi trong DetourNtCreateFile cua chinh no.
#pragma once
#include <windows.h>

void NetworkGuard_Init(HMODULE hModule);
void NetworkGuard_Attach();
void NetworkGuard_Detach();

// True neu process nay (hoac process khac CUNG NHOM cha-con, vd Chrome) da tung ket noi/gui
// du lieu toi 1 dia chi la - ghi dia chi do vao outAddr de log. Goi tu file_guard truoc khi
// cho phep doc file trong vung cam.
bool NetworkGuard_IsBlocked(wchar_t* outAddr, size_t outAddrCch);
