# 06-delete-rename

Hook 4 hàm (`DeleteFileW`, `MoveFileExW` ở KERNEL32; `NtSetInformationFile`, `NtCreateFile`
ở ntdll.dll) — chặn xóa, đổi tên hoặc di chuyển file theo tên file.

## Hành vi

- Log mọi lệnh xóa/đổi tên/di chuyển (đường dẫn, kết quả, pid) vào `bin\hook_log.txt`.
- **Chặn xóa** nếu tên file (phần sau dấu `\`/`/` cuối cùng, không tính đường dẫn) chứa
  từ khóa cấm (hiện là `"anpt"`, không phân biệt hoa/thường) — trả lỗi tương ứng
  (`ERROR_ACCESS_DENIED` hoặc `STATUS_ACCESS_DENIED`), không gọi hàm thật.
- **Chặn đổi tên/di chuyển** nếu **tên nguồn hoặc tên đích** chứa từ khóa cấm — chặn cả
  việc "dọn" file có tên cấm bằng cách đổi tên nó, và chặn việc đổi tên một file khác
  **thành** tên chứa từ khóa cấm.

## Vì sao hook 4 hàm — "xóa file" không có 1 điểm hợp lưu duy nhất

Khác với mở file (`01-file-open`, chỉ cần hook `NtCreateFile` là đủ), thực nghiệm cho
thấy xóa/đổi tên file trên Windows có **nhiều đường độc lập**, không đi qua chung 1 điểm:

1. **`DeleteFileW`** — app gọi xóa trực tiếp.
2. **`MoveFileExW`** — rename/move (`MoveFileW` không có `Ex` đã kiểm chứng forward nội
   bộ qua đúng `MoveFileExW`, nên không cần hook riêng).
3. **`NtSetInformationFile`** với `FileDispositionInformation(Ex)`/`FileRenameInformation`
   — app tự mở handle rồi tự gọi set-disposition/rename thủ công, không qua 2 hàm trên.
4. **`NtCreateFile`** với cờ `FILE_DELETE_ON_CLOSE` trong `CreateOptions` — đường lách đã
   kiểm chứng thực tế hoạt động: mở file bằng `CreateFileW(..., FILE_FLAG_DELETE_ON_CLOSE)`
   rồi `CloseHandle`, Windows tự xóa file khi đóng handle cuối, **hoàn toàn không gọi**
   `DeleteFileW` lẫn `NtSetInformationFile`. Hook quan sát (log, không chặn) xác nhận:
   không có dòng log nào ở `NtSetInformationFile` khi dùng đường này — phải hook riêng
   `NtCreateFile` và kiểm tra bit `FILE_DELETE_ON_CLOSE` mới bắt được.

Nếu chỉ hook `DeleteFileW`/`MoveFileExW` (bản đầu tiên của ví dụ này), app dùng trick #4
sẽ xóa được file có tên cấm hoàn toàn không bị chặn — đã kiểm chứng bằng `deletetest.exe
bypass <file>` trước khi vá.

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\deletetest.exe`.

## Test

Có sẵn file mẫu trong `testdata/`: `normal.txt` (xóa/đổi tên được) và `anpt.txt` (bị chặn).

```powershell
cd bin
Copy-Item ..\testdata\normal.txt .\normal_copy.txt
Copy-Item ..\testdata\anpt.txt .\anpt_copy.txt
Copy-Item ..\testdata\anpt.txt .\anpt_bypass.txt

..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe delete .\normal_copy.txt           # xoa duoc
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe delete .\anpt_copy.txt              # bi chan

..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe rename .\normal_copy.txt .\renamed.txt   # doi ten duoc (neu chua bi xoa o buoc tren)
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe rename .\renamed.txt .\anpt_x.txt        # bi chan (ten dich chua "anpt")

# Mode "bypass": mo file bang FILE_FLAG_DELETE_ON_CLOSE roi dong handle - duong xoa
# KHONG qua DeleteFileW. Phai bi chan o hook NtCreateFile (xem phan tren).
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe bypass .\anpt_bypass.txt
```

Xem `bin\hook_log.txt` để kiểm tra. Trường hợp bị chặn: file nguồn vẫn còn nguyên, không bị
xóa/đổi tên.

Cũng có thể inject vào Explorer để chặn xóa/đổi tên file thật qua giao diện:

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll explorer.exe
```
