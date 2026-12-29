# 02-copy-saveas

Hook `CopyFileW`, `CopyFileExW` và `CreateFileW` (KERNEL32) — chặn copy/save-as file **ra
khỏi một thư mục bảo vệ**, bằng cả 2 đường app có thể dùng.

## Hành vi

- Log mọi lệnh copy (đường dẫn nguồn, đích, kết quả, pid) vào `bin\hook_log.txt`.
- **Đường 1 - copy file thật (`CopyFileW`/`CopyFileExW`)**: chặn nếu file nguồn nằm trong 1
  **thư mục bảo vệ** mà file đích **không** nằm trong thư mục bảo vệ đó (hoặc thư mục con
  của nó) — trả `FALSE` và `ERROR_ACCESS_DENIED`, không tạo file đích, không gọi hàm copy
  thật. Dùng cho Explorer Ctrl+C/Ctrl+V, lệnh `copy`, hoặc app gọi thẳng `CopyFile*`.
- **Đường 2 - "Save As" kiểu ghi nội dung mới (`CreateFileW`)**: nhiều app (vd Notepad)
  **không** gọi `CopyFile*` khi Save As — chúng mở file nguồn để đọc (`CreateFileW
  GENERIC_READ`), giữ nội dung trong buffer riêng, đóng handle, rồi `CreateFileW
  GENERIC_WRITE/CREATE_ALWAYS` ra file đích và `WriteFile` thẳng nội dung đó, không có bước
  "copy file có sẵn" nào. Để chặn được kiểu này, hook đặt 1 **cờ nhớ bền vững** (y hệt cách
  làm ở `04-clipboard`): khi process từng mở 1 file trong thư mục bảo vệ để đọc, cờ này bật
  lên và **không bao giờ tự tắt** trong suốt vòng đời process (vì nhiều app chỉ đọc 1 lần rồi
  đóng handle ngay, theo dõi theo "handle còn mở hay không" là sai). Khi cờ đang bật, mọi
  `CreateFileW` tạo file MỚI (`CREATE_ALWAYS`/`CREATE_NEW`) để ghi ở **ngoài** thư mục bảo vệ
  đều bị chặn — trả `INVALID_HANDLE_VALUE` + `ERROR_ACCESS_DENIED`.
- Copy/save-as **trong nội bộ** thư mục bảo vệ (giữa nó và các thư mục con) vẫn được phép
  bình thường ở cả 2 đường. File nguồn nằm ngoài thư mục bảo vệ thì không bị chặn.

Danh sách thư mục bảo vệ đọc từ `bin\dlp_config.txt` (rule `DIR:`, xem
`hooks/common/README.md`). Nếu không có file cấu hình (hoặc không có rule `DIR:` nào), mặc
định dùng `bin\protected\` (thư mục con cùng chỗ với `hookdll.dll`).

Hook cả `CopyFileW` lẫn `CopyFileExW` vì `CopyFileW` **không** luôn forward nội bộ qua
`CopyFileExW` (đã kiểm chứng bằng thực nghiệm: hook chỉ `CopyFileExW` không bắt được lệnh
`CopyFileW` trực tiếp).

## Đã kiểm chứng thực nghiệm: chỉ hook `CopyFile*` KHÔNG đủ

Test với Notepad thật: mở file trong thư mục bảo vệ, Save As ra thư mục khác — **vẫn lưu
được**, dù `CopyFileW`/`CopyFileExW` đã bị hook đúng. Lý do: Notepad Save As không đi qua
`CopyFile*` (xem giải thích "Đường 2" ở trên). Sau khi thêm hook `CreateFileW` với cờ nhớ bền
vững, test lại với Notepad thật — Save As ra 2 thư mục khác nhau đều bị chặn đúng
(`hook_log.txt` có dòng `BLOCKED CreateFileW`).

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll`, `bin\copytest.exe` (test đường `CopyFile*`) và `bin\savetest.exe`
(test đường `CreateFileW`, mô phỏng đúng cơ chế Save As của Notepad - đọc nguồn vào buffer
rồi ghi file mới, không gọi `CopyFile*`).

## Test - đường `CopyFile*`

Mặc định (không tạo `dlp_config.txt`), thư mục bảo vệ là `bin\protected\`.

```powershell
cd bin
mkdir protected -Force
"noi dung bi mat" | Out-File protected\secret.txt

..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll copytest.exe protected\secret.txt .\ngoai.txt          # bi chan - dich ngoai thu muc bao ve
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll copytest.exe protected\secret.txt protected\secret2.txt # copy duoc - van trong thu muc bao ve
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll copytest.exe ..\testdata\normal.txt .\normal_copy.txt   # copy duoc - nguon khong thuoc thu muc bao ve
```

Xem `bin\hook_log.txt`. Trường hợp bị chặn: `ngoai.txt` sẽ **không** được tạo ra.

## Test - đường `CreateFileW` (kiểu Save As của Notepad)

```powershell
cd bin
mkdir protected -Force
"noi dung bi mat" | Out-File protected\secret.txt

..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll savetest.exe protected\secret.txt .\ngoai_save.txt          # bi chan
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll savetest.exe protected\secret.txt protected\secret2.txt     # luu duoc - van trong thu muc bao ve
```

Hoặc test thật với Notepad: inject hook, mở 1 file trong `bin\protected\`, rồi File > Save
As ra thư mục khác — bị chặn ngay, xem `hook_log.txt` có dòng `BLOCKED CreateFileW`.

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll notepad.exe protected\secret.txt
```

Muốn đổi thư mục bảo vệ: tạo `bin\dlp_config.txt` với dòng `DIR:D:\bao-ve` (xem
`hooks/common/dlp_config.sample.txt`).

Cũng có thể inject vào Explorer để chặn copy file thật qua giao diện (Ctrl+C/Ctrl+V):

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll explorer.exe
```
