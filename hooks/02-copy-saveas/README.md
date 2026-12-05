# 02-copy-saveas

Hook `CopyFileW` và `CopyFileExW` (KERNEL32) — chặn copy/save-as file theo tên file nguồn.

## Hành vi

- Log mọi lệnh copy (đường dẫn nguồn, đích, kết quả, pid) vào `bin\hook_log.txt`.
- **Chặn copy** nếu tên file nguồn (phần sau dấu `\`/`/` cuối cùng, không tính đường dẫn)
  chứa từ khóa cấm (hiện là `"anpt"`, không phân biệt hoa/thường) — trả `FALSE` và
  `ERROR_ACCESS_DENIED`, **không tạo** file đích, không gọi hàm copy thật.

Hook cả 2 hàm vì `CopyFileW` **không** luôn forward nội bộ qua `CopyFileExW` (đã kiểm chứng
bằng thực nghiệm: hook chỉ `CopyFileExW` không bắt được lệnh `CopyFileW` trực tiếp) — nhiều
app, kể cả cách "Save As" đơn giản bằng cách sao chép file, gọi trực tiếp `CopyFileW`.

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\copytest.exe`.

## Test

Có sẵn file mẫu trong `testdata/`: `normal.txt` (copy được) và `anpt.txt` (bị chặn).

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll copytest.exe ..\testdata\normal.txt .\normal_copy.txt   # copy duoc
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll copytest.exe ..\testdata\anpt.txt .\anpt_copy.txt        # bi chan
```

Xem `bin\hook_log.txt`. Trường hợp bị chặn: `anpt_copy.txt` sẽ **không** được tạo ra.

Cũng có thể inject vào Explorer để chặn copy file thật qua giao diện (Ctrl+C/Ctrl+V):

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll explorer.exe
```
