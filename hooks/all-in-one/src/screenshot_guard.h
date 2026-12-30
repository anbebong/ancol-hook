// Chong chup man hinh (hook CreateWindowExW) - chi chan khi process dang/da mo file cam
// hoac nhan muc cao (IsProcessRestricted, common.h). Tu dang ky callback voi common.cpp
// (RegisterRestrictionDetectedCallback) de ap lai chan chup HOI TO khi phat hien lan dau.
#pragma once

void ScreenshotGuard_Init();
void ScreenshotGuard_Attach();
void ScreenshotGuard_Detach();
void ScreenshotGuard_Shutdown();

// True neu process nay la GUI subsystem va co hook CreateWindowExW dang hoat dong - dung
// de in vao dong log luc attach (maindll.cpp).
bool ScreenshotGuard_IsActive();
