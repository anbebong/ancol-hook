// Chan "Save As"/tao file moi ra ngoai vung cam (NtCreateFile) + chan copy/save-as qua
// CopyFileW/CopyFileExW. Dung chung IsProcessRestricted() (common.h) de quyet dinh chan.
#pragma once

void FileGuard_Attach();
void FileGuard_Detach();
