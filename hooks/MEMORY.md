# MEMORY.md — tri thức dùng chung khi làm việc trong `hooks/`

File này ghi lại những điều rút ra được trong quá trình làm (bug gặp phải, cách inject,
công cụ...) mà **không gắn riêng với 1 ví dụ cụ thể** nên dễ bị quên giữa các phiên làm
việc khác nhau. Bug/bài học gắn với 1 ví dụ cụ thể thì nằm trong `README.md` của ví dụ đó
(xem `05-printing/README.md`, `08-drag-drop/README.md`...).

## Công cụ inject: `loader.exe`/`loaderw.exe` có cú pháp RIÊNG, khác `withdll.exe` gốc

Một số thư mục `bin/` (vd `08-drag-drop`) có sẵn `loader.exe`/`loaderw.exe` — đây là bản
**tùy chỉnh của dự án**, không phải `withdll.exe` gốc của Detours, cú pháp khác hẳn:

```
loader.exe [options] target
  /with:dllname     launch target voi DLL duoc inject (co the lap lai nhieu lan)
  /noconf           tat doc withdll.conf trong thu muc target
  /wait | /nowait   co doi target thoat va tra ve exit code cua no khong
  /setdebugger      dat loader lam debugger cua target trong Image File Execution Options
  /unsetdebugger    bo debugger da dat
```

`withdll.exe` **gốc** (`Detours/bin.X64/withdll.exe`, dùng trong README của `01-file-open`,
`05-printing`, `06-delete-rename`) vẫn dùng cú pháp `/d:dllname`. Hai tool khác nhau — chạy
`loader.exe /?` nếu không chắc đang cầm bản nào.

## `/setdebugger` để lại (quên `/unsetdebugger`) gây nhiễu test sau, có thể làm app "tự dưng" bị hook

`/setdebugger` ghi vào registry `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image
File Execution Options\<ten_exe>.exe` một key `Debugger` — khiến **MỌI** lần chạy exe đó
sau này (kể cả double-click bình thường, kể cả gọi qua `loader.exe` với DLL khác) đều bị
Windows tự redirect qua loader đã đặt. Hệ quả thực tế đã gặp: gọi `loader.exe /with:...`
bình thường nhưng `hook_log.txt` lại ghi nhận **pid khác** với pid của process đang chạy
thật (vì có 1 lớp redirect ẩn chen vào) — rất khó hiểu nếu không biết key này còn sót.

**Luôn `/unsetdebugger` ngay sau khi test xong** việc dùng `/setdebugger`. Xóa key cần
quyền Admin (`Remove-Item HKLM:\...\Image File Execution Options\<exe>.exe -Force` trong
PowerShell chạy as Administrator) — `loader.exe /unsetdebugger` tự chạy cũng cần quyền này,
sẽ báo "Access is denied" nếu không có.

## File `.exe.Manifest` rớt lại gây lỗi "side-by-side configuration is incorrect" dai dẳng

Nếu từng dùng `#pragma comment(linker, "/manifestdependency:...")` trong source rồi bỏ đi,
file `<ten_exe>.exe.Manifest` sinh ra từ lần build trước **vẫn còn** trong `bin/` và Windows
tự nhận ra, dùng lại nó cho exe mới (dù exe mới build lại không còn pragma đó) → lỗi
`The application has failed to start because its side-by-side configuration is incorrect`.
`build.ps1` không tự dọn file loại này. Phải tự `Remove-Item *.exe.Manifest` khi gặp lỗi
này sau khi đổi/bỏ manifest trong code. Xem Application Event Log
(`Get-WinEvent -LogName Application`, provider liên quan tới "SideBySide") để xác nhận
đúng nguyên nhân trước khi đoán mò.

## ListView (comctl32) chỉ hiện 1 ký tự nếu dùng macro `ListView_InsertItem`/`InsertColumn`

Macro `ListView_InsertItem`/`ListView_InsertColumn` trong `commctrl.h` có thể gửi message
không có hậu tố `W` (`LVM_INSERTITEM`/`LVM_INSERTCOLUMN` thay vì `...W`), khiến control đọc
`pszText` (một con trỏ `wchar_t*`) theo kiểu chuỗi ANSI — chỉ đọc đúng byte đầu (trùng ký tự
ASCII đầu tiên) rồi gặp byte `0x00` của UTF-16LE tưởng là hết chuỗi. Kết quả: tên file chỉ
hiện đúng 1 ký tự đầu. Luôn gọi thẳng `SendMessageW(hwnd, LVM_INSERTITEMW, ...)` /
`SendMessageW(hwnd, LVM_INSERTCOLUMNW, ...)` khi dùng `LVITEMW`/`LVCOLUMNW`, đừng tin macro
không hậu tố rõ ràng.

## Lấy đường dẫn file thật từ `NtCreateFile`: dùng `GetFinalPathNameByHandleW`, đừng tự parse `ObjectName`

`ObjectAttributes->ObjectName` của `NtCreateFile` có thể là:
- đường dẫn NT đầy đủ (`"\??\C:\..."`), **hoặc**
- tên **tương đối** so với `ObjectAttributes->RootDirectory` (một handle khác, KHÔNG PHẢI
  thư mục làm việc của process) — ví dụ gặp thực tế khi mở các object nội bộ hệ thống như
  `"MountPointManager"`.

Tự nối chuỗi/suy luận đường dẫn tuyệt đối từ `ObjectName` (vd đưa thẳng vào
`GetFullPathNameW`) rất dễ sai khi gặp trường hợp thứ 2 — đã gây **false positive** thực tế
(tưởng `"MountPointManager"` là file nằm trong thư mục đang theo dõi, trùng ngẫu nhiên với
thư mục làm việc hiện tại). Cách đúng: sau khi `NtCreateFile` **thành công**, gọi
`GetFinalPathNameByHandleW` trên **handle kết quả** (`*FileHandle`) — OS tự trả về đường
dẫn chuẩn tuyệt đối nếu đây là file thật trên hệ thống tập tin, và tự thất bại (bỏ qua) với
object không phải file (device, pipe...) mà không cần tự đoán định dạng chuỗi.

## 1 DLL hook nhiều hàm: code nội bộ dùng lại hàm đã bị hook phải gọi qua con trỏ `True*`

Nếu code nội bộ của chính DLL (vd 1 hàm helper dùng chung giữa nhiều hook) gọi lại **thẳng
tên** một hàm mà chính DLL đó cũng đang hook (vd gọi thẳng `DragQueryFileW` trong khi DLL
có `DetourAttach` cho `DragQueryFileW`), lệnh gọi đó sẽ **tự đệ quy vào hook của chính
mình** — vì Detours patch tại địa chỉ hàm thật trong bộ nhớ, không phân biệt ai gọi. Gặp
thực tế ở `08-drag-drop`: hàm `DataObjectHasForbiddenFile()` dùng chung cho `DragEnter` và
`DoDragDrop` tự gọi `DragQueryFileW`, bị chính hook `DragQueryFileW` chặn (trả rỗng) khi cả
2 hook chạy chung 1 process — khiến hàm luôn "tưởng" không có file cấm.

**Luôn gọi qua con trỏ `TrueXxx`** (biến Detours tự cập nhật thành trampoline sau
`DetourAttach`) trong code nội bộ, không gọi thẳng tên hàm công khai — kể cả khi gọi từ
chính file `hookdll.cpp` đó.

## Cấu hình (từ khóa/file/thư mục cấm) giờ đọc được từ file, không bắt buộc hardcode nữa

`hooks/common/dlp_config.h` (header-only, `#include` thẳng vào `hookdll.cpp`) đọc file
`dlp_config.txt` cạnh `hookdll.dll` để biết danh sách bảo vệ, thay vì hardcode
`kBlockedKeyword`/`kForbidden[]` trong source. Đã wire vào `05-printing` và
`08-drag-drop`; nếu không có file cấu hình thì tự fallback về giá trị mặc định cũ (vẫn
chạy được ngay, không bắt buộc phải tạo file). Xem `hooks/common/README.md`.

`01-file-open`, `02-copy-saveas`, `06-delete-rename` **chưa chuyển sang dùng module
này** — vẫn hardcode `kBlockedKeyword = L"anpt"` trực tiếp trong source, còn để làm sau.

## "Đang mở file cấm NGAY LÚC làm hành động X" là phép kiểm tra sai với app thật

Test trên VM với WordPad thật (05-printing) cho thấy: WordPad mở file, đọc hết nội dung
vào bộ nhớ riêng, rồi **đóng handle chỉ vài ms sau** — không giữ mở trong lúc người dùng
bấm in về sau. Nếu hook chỉ kiểm tra "process có đang giữ handle mở file cấm NGAY lúc
này" thì hầu như không bao giờ bắt được app thật (chỉ đúng với tool demo tự giữ handle
mở xuyên suốt). Bài học: khi muốn biết "process này có từng tiếp xúc nội dung cấm
không", phải nhớ **theo process, không theo handle còn sống hay không** — một khi đã mở
qua 1 lần, coi process đó "có nhiễm" cho tới khi thoát, không gỡ trạng thái khi
`CloseHandle`.

Hệ quả cần để ý khi làm theo cách này: nếu hook ghi log vào 1 file nằm **trong chính khu
vực đang bảo vệ**, DLL sẽ tự "nhiễm" chính nó ngay từ dòng log đầu tiên, chặn nhầm mọi
thứ sau đó. Phải loại trừ tường minh đường dẫn file log của chính DLL khỏi mọi phép so
khớp "file cấm".

## Khi test rồi muốn build lại: nhớ đóng process đang giữ DLL

`build.ps1` sẽ báo `LINK : fatal error LNK1104: cannot open file 'hookdll.dll'` nếu còn
process nào đang load DLL đó (từ lần test trước chưa đóng). Luôn `Stop-Process` process
test cũ (hoặc đóng app thủ công) trước khi build lại.
