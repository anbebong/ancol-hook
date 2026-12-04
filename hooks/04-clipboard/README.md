# 04-clipboard

Hook clipboard bằng Detours, chạy trong process bị inject DLL.

## Hành vi

- Copy/paste **bình thường trong cùng 1 process**: không bị chặn.
- **Chặn paste sang process khác** nếu process đó đang mở một file nhạy cảm
  (ví dụ `text.txt`) — biết file nào đang mở bằng cách hook `CreateFileW`/`CloseHandle`
  để theo dõi đúng handle thực tế, **không** đoán qua title bar cửa sổ (cách cũ sai,
  vì title bar chỉ là chữ hiển thị, không phải dữ liệu hệ thống, dễ sai/trùng tên).

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll`.

## Test

Inject vào app muốn theo dõi, ví dụ Notepad:

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll notepad.exe
```

Mở một file nhạy cảm trong process đó, thử copy sang process khác đang mở file đó,
xem `bin\hook_log.txt` để biết hook có chặn đúng không.
