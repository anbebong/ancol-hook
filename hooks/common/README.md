# hooks/common

Code dùng chung giữa các ví dụ trong `hooks/`. Header-only (không build thành `.lib`
riêng) — mỗi ví dụ `#include` thẳng vào `hookdll.cpp` của nó, giữ đúng quy ước mỗi ví dụ
tự build độc lập (xem `hooks/README.md`).

## `dlp_config.h` — đọc cấu hình từ file thay vì hardcode

Thay cho việc hardcode từ khóa/tên file/đường dẫn cần bảo vệ ngay trong source (cách cũ
của `01-file-open`, `02-copy-saveas`, `06-delete-rename`), module này đọc 1 file cấu hình
text đơn giản (`dlp_config.txt`, đặt cùng thư mục với `hookdll.dll`), cho phép đổi danh
sách bảo vệ **mà không cần build lại DLL**.

Xem mẫu đầy đủ ở `dlp_config.sample.txt` — copy thành `dlp_config.txt` cùng thư mục
`bin\hookdll.dll` để dùng.

### Định dạng

```
# dòng trống và dòng bắt đầu bằng # bị bỏ qua
KEYWORD:anpt
FILE:E:\duong\dan\day\du\anpt.txt
DIR:E:\duong\dan\thu_muc_bao_ve
FILENAME:anpt.txt
```

| Rule | Ý nghĩa |
|---|---|
| `KEYWORD:<text>` | So khớp từ khóa **con** (substring) trong 1 chuỗi bất kỳ (tên file, tên job in...), không phân biệt hoa/thường. |
| `FILE:<đường dẫn>` | Chặn đúng file tại đường dẫn tuyệt đối này (sau khi chuẩn hóa). |
| `DIR:<đường dẫn>` | Chặn mọi file nằm trong thư mục này (và thư mục con). |
| `FILENAME:<tên>` | Chặn file có đúng tên này, bỏ qua đường dẫn — so khớp cả cụm, không phải substring. Dùng khi không biết trước file sẽ nằm ở đâu (vd file bị kéo-thả từ bất kỳ thư mục nào). |

Nếu không tìm thấy file cấu hình (hoặc file rỗng/không có rule hợp lệ nào),
`dlp::LoadConfig()` trả về `false` — code gọi **phải tự fallback** về giá trị mặc định
(xem ví dụ trong `05-printing/src/hookdll.cpp` và `08-drag-drop/src/hookdll.cpp`), để ví
dụ vẫn chạy được ngay cả khi chưa tạo file cấu hình.

### Áp dụng cho ví dụ nào

Đã wire vào `05-printing` (cả `KEYWORD:` cho tên job lẫn `FILE:`/`DIR:` cho file thật
đang mở) và `08-drag-drop` (`FILENAME:` cho file bị kéo-thả). `01-file-open`,
`02-copy-saveas`, `06-delete-rename` **chưa chuyển sang dùng module này**, vẫn hardcode
`kBlockedKeyword` — xem `hooks/MEMORY.md`.

### Hook MỚI (sau `all-in-one`): dùng `unified_config.h`, không dùng module này

`dlp_config.h` (module này) giữ nguyên **chỉ để các hook cũ đã wire sẵn** (`05-printing`,
`08-drag-drop`) tiếp tục chạy — không sửa thêm. Hook mới viết sau `all-in-one` **dùng
`unified_config.h`** (gộp `DIR:` + nhãn `dlp_label` + `IPMODE:`/`IP:` vào 1 file
`dlp_config.txt` duy nhất, có cơ chế tự nạp lại khi đang chạy — xem
`all-in-one/README.md` và `11-reload-config/DESIGN.md`), **không dùng** `KEYWORD:`/
`FILE:`/`FILENAME:` nữa - `all-in-one` đã bỏ hẳn 2 rule này (không còn call site nào gọi
`ContainsForbiddenKeyword`/`MatchesForbiddenFileName`), chỉ còn `DIR:` + nhãn.

### Vì sao chưa làm IPC (hỏi 1 Master-Controller qua named pipe) ngay

File cấu hình đơn giản, đọc 1 lần lúc `DLL_PROCESS_ATTACH`, không cần sửa code mỗi process
đang chạy. Bước tiếp theo (nếu cần cập nhật policy theo thời gian thực mà không cần restart
app, hoặc tập trung quản lý nhiều máy) là thêm 1 lớp IPC (named pipe) đẩy cập nhật — xây
trên cùng định dạng dòng lệnh này (gửi thẳng từng dòng `KEYWORD:`/`FILE:`/... qua pipe),
không đổi logic match ở trên. Chưa làm vì cần quyết định thêm: fail-open hay fail-closed
khi mất kết nối tới controller, và tránh gọi IPC đồng bộ trên hot path của hook (nên cache
cục bộ, controller chỉ đẩy cập nhật/nhận sự kiện, không chặn mỗi lệnh gọi hook chờ round-trip).
