# 08-drag-drop

> Danh sách tên file bị cấm giờ đọc được từ file cấu hình (`bin\dlp_config.txt`, rule
> `FILENAME:`) thay vì hardcode — xem `hooks/common/README.md`. Không tạo file này thì
> dùng mặc định cũ (`anpt.txt`, `confidential.docx`).

Chặn thao tác kéo-thả (drag & drop) file cấm, ở **cả 2 chiều**:

- **Phía nhận** — ngăn 1 app (vd Notepad++) nhận/mở file cấm khi bị kéo-thả **vào** cửa sổ
  của nó. Hook `RegisterDragDrop` (OLE) + `DragQueryFileW` (đường cũ `WM_DROPFILES`).
- **Phía nguồn** — ngăn người dùng kéo file cấm **ra khỏi** một cửa sổ (vd Explorer) để đưa
  sang nơi khác. Hook `DoDragDrop` (OLE). Đây là hướng đáp ứng đúng yêu cầu gốc: "chặn di
  chuyển/sao chép file bảo vệ ra chỗ khác".

## Hành vi

### Phía nhận (`RegisterDragDrop` + `DragQueryFileW`)

Khi app gọi `RegisterDragDrop(hwnd, pDropTarget)` để đăng ký nhận file kéo-thả, hook thay
`pDropTarget` thật bằng 1 **wrapper `IDropTarget`** do mình viết, lưu lại con trỏ thật:

- `DragEnter`/`DragOver`: đọc danh sách file từ `IDataObject` (`CF_HDROP`), nếu trùng tên
  cấm thì trả `DROPEFFECT_NONE` và **không forward** cho app thật — người dùng thấy ngay
  con trỏ "cấm", không tha được.
- `Drop`: nếu trước đó đã đánh dấu là file cấm, **không forward** — app không bao giờ nhận
  được dữ liệu file.
- Song song, hook `DragQueryFileW` để chặn luôn đường `WM_DROPFILES` kiểu cũ (xem mục dưới).

### Phía nguồn (`DoDragDrop`)

Khi 1 cửa sổ (vd Explorer) gọi `DoDragDrop(pDataObj, ...)` để **bắt đầu** 1 thao tác kéo,
hook đọc `pDataObj` (`CF_HDROP`), nếu có file cấm thì trả `DRAGDROP_S_CANCEL` ngay, **không
gọi hàm thật** — thao tác kéo chưa bao giờ thật sự bắt đầu, con tro chuột không hề đổi thành
biểu tượng "đang kéo".

Danh sách file cấm: `anpt.txt`, `confidential.docx` (so khớp theo tên file, không phân biệt
hoa/thường).

## Vì sao hook cả `DragQueryFileW` — `RegisterDragDrop` không đủ

Bản đầu chỉ hook `RegisterDragDrop`/`IDropTarget` (đường OLE). Test thực tế với Notepad++:
log cho thấy `DragEnter` bị chặn đúng, nhưng **file vẫn mở được** — vì Notepad++ nhận file
kéo-thả vào cửa sổ chính qua cơ chế cũ **`WM_DROPFILES`** (gọi `DragQueryFileW` để lấy tên
file), chạy **song song** với `IDropTarget`, không đi qua wrapper đã hook. Chặn được
`DragEnter` không có nghĩa app không nhận được file, vì nó có đường riêng. Phải hook thêm
`DragQueryFileW`, trả chuỗi rỗng khi tên file nằm trong danh sách cấm, để chặn luôn đường
này.

## Vì sao chặn ở `DoDragDrop`, không hạ xuống tầng thấp hơn

Giống bài học ở `02-copy-saveas`/`06-delete-rename` (xem `hooks/README.md`): `DoDragDrop`
là API công khai của OLE32, nơi còn giữ nguyên `IDataObject` với ngữ cảnh đầy đủ (file nào
đang được kéo). Đây là lựa chọn đúng, không cần/không nên tìm điểm hợp lưu thấp hơn.

## Bug thực nghiệm đã gặp khi ghép `DoDragDrop` với `DragQueryFileW` trong cùng 1 DLL

Hàm nội bộ `DataObjectHasForbiddenFile()` (dùng chung cho cả `DragEnter` và `DoDragDrop`)
tự nó gọi `DragQueryFileW` để đọc tên file từ `HDROP`. Vì `DragQueryFileW` cũng bị hook
**trong cùng process**, lệnh gọi nội bộ này tự bắt vào hook của chính mình (bị chặn, trả về
rỗng) — khiến hàm kiểm tra "có file cấm không" luôn thấy rỗng, tưởng là **không có** file
cấm, nên `DoDragDrop` không bị chặn đúng cách. Thể hiện rõ nhất khi test với
`dragsource_test.exe` (cả 2 hook cùng chạy trong 1 process): logic chặn `DoDragDrop`
luôn thất bại dù log có nhiều dòng `DragQueryFileW CHAN`. Sửa: hàm nội bộ phải gọi qua
con trỏ gốc (`TrueDragQueryFileW`, cái Detours cập nhật thành trampoline sau khi attach),
không gọi thẳng tên hàm `DragQueryFileW` (cái đã bị patch).

**Bài học chung:** khi 1 DLL hook nhiều hàm, mã nội bộ của chính DLL đó dùng lại 1 hàm đã bị
hook thì phải gọi qua con trỏ gốc đã lưu, không gọi thẳng tên hàm — nếu không sẽ tự đệ quy
vào hook của chính mình.

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\dragsource_test.exe`.

## Test phía nhận (`RegisterDragDrop`/`DragQueryFileW`) — dùng Notepad++ thật

`loader.exe`/`loaderw.exe` trong `bin\` là bản tùy chỉnh của dự án (khác `withdll.exe` gốc
của Detours) — cú pháp là `/with:dllname`, không phải `/d:dllname`.

```powershell
cd bin
.\loader.exe /with:hookdll.dll /nowait "C:\Program Files\Notepad++\notepad++.exe"
```

Kéo thả `anpt.txt` (nằm cùng thư mục `08-drag-drop\`) vào cửa sổ Notepad++ vừa mở — phải bị
chặn hoàn toàn (không mở được). Kéo 1 file thường khác vào — vẫn mở bình thường. Xem
`bin\hook_log.txt` để thấy dòng `DragEnter CHAN` và `DragQueryFileW CHAN`.

## Test phía nguồn (`DoDragDrop`) — dùng app giả lập, AN TOÀN, không đụng explorer.exe thật

`dragsource_test.exe` mô phỏng đúng cơ chế Explorer: 1 cửa sổ có **thanh địa chỉ** (gõ được
đường dẫn bất kỳ, Enter hoặc nút "Mở thư mục" để liệt kê file trong đó) và 1 `ListView` hiện
danh sách file — kéo 1 dòng ra khỏi `ListView` sẽ kích hoạt `LVN_BEGINDRAG`, đúng thời điểm
Explorer thật gọi `DoDragDrop`.

```powershell
cd bin
.\loader.exe /with:hookdll.dll /nowait dragsource_test.exe
```

Mặc định mở sẵn thư mục chứa exe (có `anpt.txt` và `tai_lieu_thuong.txt` để so sánh). Kéo
dòng `tai_lieu_thuong.txt` ra ngoài — `DoDragDrop` chạy bình thường, tiêu đề cửa sổ đổi
thành kết quả có chữ `(THANH CONG)`. Kéo dòng `anpt.txt` — thao tác kéo bị hủy **ngay khi
vừa nhấc chuột**, con trỏ không hề đổi thành biểu tượng "đang kéo", tiêu đề cửa sổ đổi thành
kết quả có chữ `(BI CHAN/HUY)` (mã trả về `DRAGDROP_S_CANCEL`). Xem `bin\hook_log.txt` để
thấy dòng `DoDragDrop CHAN`.

## Vì sao KHÔNG test `DoDragDrop` trực tiếp trên `explorer.exe` thật

`explorer.exe` là process **duy nhất** chạy toàn bộ shell (taskbar, Start Menu, mọi cửa sổ
Explorer) cho cả phiên đăng nhập — không giống các process con mới spawn ở các ví dụ khác.
Để inject phải `taskkill explorer.exe` rồi chạy lại qua `loader.exe` (explorer đã chạy sẵn
từ lúc đăng nhập, không "spawn mới" được). Nếu hook lỗi/crash lúc tiêm, toàn bộ shell có thể
sập, mất taskbar, phải đăng xuất/khởi động lại máy mới phục hồi.

Vì vậy logic chặn `DoDragDrop` được kiểm chứng an toàn qua `dragsource_test.exe` (mô phỏng
đúng cơ chế, chạy trong process riêng) trước. Nếu thật sự cần áp dụng lên `explorer.exe`,
chỉ làm trong máy ảo/snapshot có thể rollback, không làm trên máy thật đang dùng:

```powershell
# CHI chay trong may ao/snapshot co the rollback - xem canh bao o tren
taskkill /f /im explorer.exe
.\loader.exe /with:hookdll.dll /nowait explorer.exe
```
