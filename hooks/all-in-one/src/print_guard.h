// Chan IN (StartDocW/EndPage/EndDoc/AbortDoc) - 3 dieu kien song song: tu khoa cam trong
// ten job, file cam (dlp_config), nhan muc cao (dlp_label, qua IsProcessRestricted).
#pragma once

void PrintGuard_Init();
void PrintGuard_Attach();
void PrintGuard_Detach();
void PrintGuard_Shutdown();
