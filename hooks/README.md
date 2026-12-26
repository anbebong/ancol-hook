# hooks/ — quy ước chung các ví dụ

Mỗi ví dụ là một DLL (`hookdll.dll`) dùng Detours để patch vài hàm WinAPI ngay trong bộ nhớ
của **một process cụ thể** — chỉ ảnh hưởng process đã bị inject DLL, không ảnh hưởng process khác
và không sửa file hệ thống trên đĩa.

## Cách inject

Dùng `withdll.exe` (có sẵn trong `Detours/bin.X64/`) để khởi động một process mới với DLL được
load trước khi `main`/entry point của app đó chạy:

```powershell
withdll.exe /d:hookdll.dll <app.exe> [args...]
```

Giới hạn: `withdll.exe` chỉ inject vào process nó **tự khởi động**. Nếu app đó tự spawn thêm
process con (ví dụ Chrome sinh nhiều process GPU/renderer/utility), các process con đó **không**
tự động có DLL, trừ khi ta tự inject tiếp vào từng process con.

## Cấu trúc mỗi ví dụ

- `README.md` — mô tả hook cái gì, chặn/log cái gì, cách test
- `src/*.cpp` — mã nguồn
- `build.ps1` — build ra `bin/` (không commit `bin/`)
- `bin/hook_log.txt` — log runtime, sinh ra khi chạy, không commit

## Mẫu code chung giữa các ví dụ

- `LogLine()` — ghi log có timestamp, thread-safe, có cờ `t_inLog` chống đệ quy (hook tự gọi log,
  log lại gọi WriteFile — không hook WriteFile nên an toàn, nhưng vẫn giữ cờ cho chắc).
- `DetourAttach`/`DetourDetach` trong `DllMain` (`DLL_PROCESS_ATTACH`/`DLL_PROCESS_DETACH`).
- Lưu con trỏ hàm gốc (`True<TenHam>`) trước khi patch, để gọi lại hành vi thật khi không cần chặn.

## Lưu ý khi hook các hàm mà hệ điều hành tự gọi lại đệ quy

Một số hàm Windows (ví dụ `EndDoc` trên GDI khi in qua printer dùng EMF spool) tự gọi lại chính
mình từ bên trong implementation thật (`gdi32full.dll!GdiResetDCEMF` gọi lại `EndDoc`). Vì hook
patch tại entry point công khai, lệnh gọi nội bộ đó cũng bị bắt lại — log/hành vi hook có thể chạy
2 lần cho 1 lần gọi logic. Đây là hành vi thật của Windows, không phải bug của Detours hay code hook.
Nếu cần log/hành động đúng 1 lần, dùng một flag theo `hdc`/context để chỉ xử lý ở lệnh gọi ngoài
cùng (tương tự `t_inLog` chống đệ quy log).

## Đừng giả định hàm "tương đương" sẽ tự forward cho nhau

Lúc đầu làm `02-copy-saveas` chỉ hook `CopyFileExW` (giả định `CopyFileW` nội bộ gọi qua nó, như
nhiều API Win32 khác vẫn làm). Thực nghiệm cho thấy **không đúng**: hook không bắt được gì khi
app gọi `CopyFileW` trực tiếp. Phải hook thêm `CopyFileW` riêng mới bắt được. Kết luận: luôn build
+ test thực tế để xác nhận, không suy luận hành vi nội bộ Windows từ tên hàm hay tài liệu suông.

## Tìm điểm hợp lưu (choke point) thật, đừng chỉ hook API đầu tiên nghĩ ra

Nhiều API Win32 "tương đương" (vd `CreateFileW`/`CreateFileA`) không forward cho nhau ở tầng
cao, nhưng cùng forward xuống một hàm `Nt*` chung trong `ntdll.dll` ở tầng thấp hơn (vd cả hai
đều gọi `NtCreateFile`). Xác nhận bằng thực nghiệm (hook quan sát + log, không chặn) trước khi
quyết định hook ở tầng nào — xem `01-file-open` để biết cách kiểm chứng.

Tuy nhiên, hook ở điểm hợp lưu thấp nhất **không phải luôn là lựa chọn đúng**:

- Nếu tầng thấp hơn làm mất ngữ cảnh ngữ nghĩa cần để áp logic chặn (vd ở `02-copy-saveas`,
  hook `NtCreateFile` sẽ thấy 2 lệnh mở file độc lập — mở nguồn và tạo đích — nhưng mất thông
  tin "đây là 1 lệnh copy", dễ chặn nhầm việc mở file bình thường khác), nên giữ hook ở tầng
  API cao hơn còn giữ được ngữ cảnh đó.
- Nếu hành động không đi qua filesystem mà rời sang process khác qua RPC (vd in ấn ở
  `05-printing` rời sang `spoolsv.exe`), điểm hợp lưu khả dụng trong phạm vi 1 process bị
  inject chính là API cuối cùng còn chạy trong process đó (`StartDocW`) — không có "syscall
  thấp hơn cùng tầng" để tìm, vì bước tiếp theo đã là ranh giới process mà Detours (chỉ patch
  1 process) không chạm tới.

## Một hành động có thể không có 1 điểm hợp lưu duy nhất — phải rà đủ các đường độc lập

Khác với mở file (chỉ 1 điểm hợp lưu là `NtCreateFile`, xem mục trên), thực nghiệm ở
`06-delete-rename` cho thấy **xóa file có nhiều đường hoàn toàn độc lập**, không đi qua
chung 1 hàm: `DeleteFileW` (API cao), `NtSetInformationFile` (app tự set disposition thủ
công), và `NtCreateFile` với cờ `FILE_DELETE_ON_CLOSE` trong `CreateOptions` (mở file kèm
cờ tự xóa khi đóng handle — xóa được file mà **không hề gọi** 2 hàm kia). Hook quan sát xác
nhận: dùng cờ `FILE_DELETE_ON_CLOSE` không để lại dấu vết nào ở `NtSetInformationFile`.

Bài học: sau khi tìm được 1 điểm hợp lưu và xác nhận nó bắt được các API cao đã biết, vẫn
nên thử thêm các API/cờ "ít người để ý" khác có cùng hiệu ứng cuối (ở đây là "file biến
mất") trước khi coi là đã chặn triệt để — một hành động có thể có nhiều đường độc lập, không
phải lúc nào cũng quy về đúng 1 điểm.

Rà tiếp phần "đổi tên" trong `06-delete-rename` cho ra cùng bài học: `MoveFileExW` đi qua
đúng `NtSetInformationFile` class 10 (`FileRenameInformation`) như dự đoán, nhưng
`CreateHardLinkW` (tạo 1 tên mới trỏ tới cùng nội dung — cùng hiệu ứng cuối với rename nếu
kèm xóa tên cũ) lại đi qua **class 11** (`FileLinkInformation`) hoàn toàn khác, nên hook
rename không hề bắt được. Hai class này tình cờ có layout struct giống hệt nhau
(`ReplaceIfExists`/`RootDirectory`/`FileNameLength`/`FileName[]`), chỉ khác ý nghĩa —
dễ gây nhầm lẫn nếu không kiểm chứng số class thật bằng hook quan sát.

## Ví dụ hiện có

- [`01-file-open`](01-file-open/README.md) — hook `CreateFileW` + `NtCreateFile`, chặn mở file theo tên file
- [`02-copy-saveas`](02-copy-saveas/README.md) — hook `CopyFileW`/`CopyFileExW`, chặn copy/save-as theo tên file nguồn
- [`03-screenshot-protection`](03-screenshot-protection/README.md) — hook `CreateWindowExW`, tự loại window khỏi capture (chụp màn hình ra đen)
- [`04-clipboard`](04-clipboard/README.md) — chặn paste dữ liệu nhạy cảm sang process khác
- [`05-printing`](05-printing/README.md) — hook GDI printing (`StartDocW`/`EndPage`/`EndDoc`/`AbortDoc`) kết hợp `NtCreateFile`, chặn in theo file thật đang mở (đường dẫn trên đĩa) hoặc tên tài liệu
- [`06-delete-rename`](06-delete-rename/README.md) — hook `DeleteFileW`/`MoveFileExW`/`CreateHardLinkW`/`NtSetInformationFile`/`NtCreateFile`, chặn xóa/đổi tên/di chuyển/hardlink file theo tên
- [`07-network-monitor`](07-network-monitor/README.md) — hook `connect`/`send` (Winsock), giám sát (không chặn) IP:port đích và kích thước dữ liệu gửi đi
- [`08-drag-drop`](08-drag-drop/README.md) — hook `RegisterDragDrop`/`DragQueryFileW` (phía nhận) và `DoDragDrop` (phía nguồn), chặn kéo-thả file cấm cả 2 chiều
