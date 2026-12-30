// Chan CLIPBOARD (OpenClipboard/CloseClipboard/SetClipboardData/GetClipboardData/
// EmptyClipboard) - dung IsProcessRestricted() (common.h) + shared memory lien-process
// de 1 process khac doc lai clipboard cung bi chan neu process COPY dang restricted.
#pragma once

void ClipboardGuard_Init();
void ClipboardGuard_Attach();
void ClipboardGuard_Detach();
void ClipboardGuard_Shutdown();
