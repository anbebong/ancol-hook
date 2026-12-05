# 06-file-open

Hook `CreateFileW` (KERNEL32) — chặn mở file theo tên file, bất kể app nào mở, đọc hay ghi.

## Hành vi

- Log mọi lệnh mở file (đường dẫn đầy đủ, handle, pid) vào `bin\hook_log.txt`.
- **Chặn mở file** nếu tên file (phần sau dấu `\` hoặc `/` cuối cùng, không tính đường dẫn)
  chứa từ khóa cấm (hiện là `"anpt"`, không phân biệt hoa/thường) — trả `INVALID_HANDLE_VALUE`
  và `ERROR_ACCESS_DENIED`, không gọi `CreateFileW` thật.

So khớp theo **tên file**, không theo cả đường dẫn, để tránh chặn nhầm file nằm trong thư mục
có tên trùng từ khóa (ví dụ thư mục `anpt_backup\report.txt` không bị chặn, chỉ file có
"anpt" trong chính tên file mới bị chặn).

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\opentest.exe`.

## Test

Có sẵn file mẫu trong `testdata/`: `normal.txt` (không bị chặn) và `anpt.txt` (bị chặn).

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll opentest.exe ..\testdata\normal.txt   # mo binh thuong
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll opentest.exe ..\testdata\anpt.txt      # bi chan
```

Xem `bin\hook_log.txt` để kiểm tra.

Cũng có thể inject vào app khác (Notepad, v.v.) để chặn mở file thật — mở thử
`testdata\normal.txt` và `testdata\anpt.txt` bằng hộp thoại Open:

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll notepad.exe
```

Lưu ý: hook patch ở `CreateFileW` — hàm Windows dùng cho **mọi** loại truy cập file, không
riêng gì "mở file" theo thao tác người dùng. Vì vậy `hook_log.txt` sẽ có rất nhiều dòng từ các
lệnh gọi hệ thống (đọc `desktop.ini`, icon cache, theme DLL...) khi hộp thoại Open/Save hiển thị
— đây là nhiễu bình thường, không phải lỗi. Tìm dòng `BLOCKED` để thấy kết quả thật.
