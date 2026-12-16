# 06-delete-rename

Hook 5 hàm (`DeleteFileW`, `MoveFileExW`, `CreateHardLinkW` ở KERNEL32; `NtSetInformationFile`,
`NtCreateFile` ở ntdll.dll) — chặn xóa, đổi tên, di chuyển hoặc tạo hardlink file theo tên file.

## Hành vi

- Log mọi lệnh xóa/đổi tên/di chuyển/hardlink (đường dẫn, kết quả, pid) vào `bin\hook_log.txt`.
- **Chặn xóa** nếu tên file (phần sau dấu `\`/`/` cuối cùng, không tính đường dẫn) chứa
  từ khóa cấm (hiện là `"anpt"`, không phân biệt hoa/thường) — trả lỗi tương ứng
  (`ERROR_ACCESS_DENIED` hoặc `STATUS_ACCESS_DENIED`), không gọi hàm thật.
- **Chặn đổi tên/di chuyển/hardlink** nếu **tên nguồn hoặc tên đích** chứa từ khóa cấm —
  chặn cả việc "dọn" file có tên cấm, và chặn việc tạo ra một tên mới (qua rename hoặc
  hardlink) **thành** tên chứa từ khóa cấm dù file gốc tên gì.

## Vì sao hook 5 hàm — "xóa/đổi tên file" không có 1 điểm hợp lưu duy nhất

Khác với mở file (`01-file-open`, chỉ cần hook `NtCreateFile` là đủ), thực nghiệm cho
thấy xóa/đổi tên file trên Windows có **nhiều đường độc lập**, không đi qua chung 1 điểm:

1. **`DeleteFileW`** — app gọi xóa trực tiếp.
2. **`MoveFileExW`** — rename/move (`MoveFileW` không có `Ex` đã kiểm chứng forward nội
   bộ qua đúng `MoveFileExW`, nên không cần hook riêng). Kiểm chứng: đi qua đúng
   `NtSetInformationFile` class 10 (`FileRenameInformation`), không phải class `Ex` mới hơn.
3. **`NtCreateFile`** với cờ `FILE_DELETE_ON_CLOSE` trong `CreateOptions` — đường lách đã
   kiểm chứng thực tế hoạt động: mở file bằng `CreateFileW(..., FILE_FLAG_DELETE_ON_CLOSE)`
   rồi `CloseHandle`, Windows tự xóa file khi đóng handle cuối, **hoàn toàn không gọi**
   `DeleteFileW` lẫn `NtSetInformationFile`. Hook quan sát (log, không chặn) xác nhận:
   không có dòng log nào ở `NtSetInformationFile` khi dùng đường này — phải hook riêng
   `NtCreateFile` và kiểm tra bit `FILE_DELETE_ON_CLOSE` mới bắt được.
4. **`CreateHardLinkW`** — đường lách khác cho "đổi tên": tạo 1 tên mới trỏ tới cùng
   nội dung file, không đụng tới `MoveFileExW` chút nào. Kiểm chứng: đi qua
   `NtSetInformationFile` class **11** (`FileLinkInformation`) — khác hẳn class 10/65
   dùng cho rename, nên hook rename ban đầu hoàn toàn không bắt được. Phải hook riêng
   cả `CreateHardLinkW` (chặn sớm) lẫn class 11 ở `NtSetInformationFile` (bắt cả
   trường hợp app tự gọi thủ công).
5. **`NtSetInformationFile`** (class `FileDispositionInformation(Ex)`/`FileRenameInformation(Ex)`/
   `FileLinkInformation`) — app tự mở handle rồi tự gọi set-info thủ công, không qua
   các API cao ở trên.

Nếu chỉ hook `DeleteFileW`/`MoveFileExW` (bản đầu tiên của ví dụ này), app có thể né hoàn
toàn bằng trick #3 (`FILE_DELETE_ON_CLOSE`) hoặc trick #4 (`CreateHardLinkW`) — cả hai đã
kiểm chứng hoạt động thật bằng `deletetest.exe bypass`/`hardlink` trước khi vá.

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
Copy-Item ..\testdata\anpt.txt .\anpt_hardlink.txt

..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe delete .\normal_copy.txt           # xoa duoc
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe delete .\anpt_copy.txt              # bi chan

..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe rename .\normal_copy.txt .\renamed.txt   # doi ten duoc (neu chua bi xoa o buoc tren)
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe rename .\renamed.txt .\anpt_x.txt        # bi chan (ten dich chua "anpt")

# Mode "bypass": mo file bang FILE_FLAG_DELETE_ON_CLOSE roi dong handle - duong xoa
# KHONG qua DeleteFileW. Phai bi chan o hook NtCreateFile (xem phan tren).
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe bypass .\anpt_bypass.txt

# Mode "hardlink": tao ten moi tro cung noi dung - duong "doi ten" KHONG qua MoveFileExW.
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe hardlink .\anpt_hardlink.txt .\anpt_hardlink_x.txt   # bi chan (nguon la anpt)
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll deletetest.exe hardlink .\normal_copy.txt .\anpt_hardlink_y.txt     # bi chan (dich chua "anpt")
```

Xem `bin\hook_log.txt` để kiểm tra. Trường hợp bị chặn: file nguồn vẫn còn nguyên, không bị
xóa/đổi tên.

Cũng có thể inject vào Explorer để chặn xóa/đổi tên file thật qua giao diện:

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll explorer.exe
```
