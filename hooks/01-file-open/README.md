# 01-file-open

Hook `CreateFileW` (KERNEL32) **và** `NtCreateFile` (ntdll.dll) — chặn mở file theo tên file,
bất kể app nào mở, đọc hay ghi, và bất kể gọi qua API cao (`CreateFileW`/`CreateFileA`) nào.

## Hành vi

- Log mọi lệnh mở file (đường dẫn đầy đủ, handle, pid) vào `bin\hook_log.txt`.
- **Chặn mở file** nếu tên file (phần sau dấu `\` hoặc `/` cuối cùng, không tính đường dẫn)
  chứa từ khóa cấm (hiện là `"anpt"`, không phân biệt hoa/thường) — trả `INVALID_HANDLE_VALUE`
  (nếu chặn ở `CreateFileW`) hoặc `STATUS_ACCESS_DENIED` (nếu chặn ở `NtCreateFile`), không
  gọi hàm thật.

So khớp theo **tên file**, không theo cả đường dẫn, để tránh chặn nhầm file nằm trong thư mục
có tên trùng từ khóa (ví dụ thư mục `anpt_backup\report.txt` không bị chặn, chỉ file có
"anpt" trong chính tên file mới bị chặn).

## Vì sao hook cả `NtCreateFile`, không chỉ `CreateFileW`

Ban đầu chỉ hook `CreateFileW`. Thực nghiệm (xem `hooks/README.md`) cho thấy **`CreateFileA`
(bản ANSI) không đi qua `CreateFileW`** — app dùng `CreateFileA` sẽ mở được file bị chặn mà
không hề bị log/chặn. Log quan sát xác nhận: cả `CreateFileW` và `CreateFileA` đều forward
xuống đúng `ntdll.dll!NtCreateFile` — đây là điểm hợp lưu thật sự ở tầng user-mode cho API mở
file. Hook thêm `NtCreateFile` để chặn chắc cả hai đường, đồng thời giữ hook `CreateFileW`
(chặn sớm hơn, tránh app tốn công chuẩn bị request khi chắc chắn sẽ bị từ chối).

Giới hạn còn lại (không phải bug, là biên của kỹ thuật Detours ở user-mode):

- App tự gọi `syscall` trực tiếp, bỏ qua `ntdll.dll`, sẽ né được hook này hoàn toàn.
- Process con không được `withdll.exe` tiêm DLL thì không bị ảnh hưởng (xem quy ước chung).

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
