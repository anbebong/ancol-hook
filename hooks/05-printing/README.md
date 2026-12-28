# 05-printing

> Danh sách file/thư mục/từ khóa bảo vệ giờ đọc được từ file cấu hình
> (`bin\dlp_config.txt`) thay vì hardcode — xem `hooks/common/README.md`. Không tạo file
> này thì dùng mặc định cũ (từ khóa `"anpt"`, file `anpt.txt` + thư mục chứa nó).

Hook 4 hàm GDI in ấn (`StartDocW`, `EndPage`, `EndDoc`, `AbortDoc`) — điểm vào chuẩn mọi app
dùng khi gọi lệnh in, bất kể in ra máy in thật hay máy in ảo (PDF/XPS). Kết hợp thêm hook mở
file (`CreateFileW`/`NtCreateFile`, giống `01-file-open`) để biết **đúng file thật đang mở**
thay vì chỉ tin tên job in.

## Hành vi

- Log mọi lệnh in (tên tài liệu, jobId, pid) vào `bin\hook_log.txt`.
- **Chặn in** tại `StartDocW` nếu **một trong hai** điều kiện đúng:
  1. Tên tài liệu (`DOCINFOW.lpszDocName`) chứa từ khóa cấm (hiện là `"anpt"`, không phân
     biệt hoa/thường) — giữ lại để tương thích ngược.
  2. **Process này ĐÃ TỪNG mở 1 file nằm trong khu vực bảo vệ** (bất kỳ lúc nào từ khi
     process khởi chạy, **không nhất thiết đang mở ngay lúc in** — xem phần "bug thực
     nghiệm" số 3 dưới) — khu vực bảo vệ là đúng file `anpt.txt` nằm cùng thư mục với
     `hookdll.dll`, **hoặc bất kỳ file nào khác nằm trong cùng thư mục đó**. Đây là cách
     xác định đáng tin cậy hơn nhiều vì dựa theo **đường dẫn thật trên đĩa** (qua
     `GetFinalPathNameByHandleW` trên handle vừa mở thành công), không phải chuỗi tên job
     app tự khai báo.
- Job bị chặn chưa từng tới spooler thật, chưa in trang nào. Các lệnh `EndPage`/`EndDoc`/
  `AbortDoc` gọi sau đó trên job đã bị chặn sẽ không gọi hàm GDI thật (tra theo `HDC` trong
  `g_blockedHdc`).

## Vì sao kết hợp thêm hook mở file — tên job in không đáng tin

Bản đầu tiên của ví dụ này chỉ chặn dựa vào `DOCINFOW.lpszDocName`. Đây là **thông tin
không đáng tin**: nó không phải đường dẫn file thật, chỉ là chuỗi hiển thị app tự đặt (tên
tài liệu/tên cửa sổ với Word, `document.title` với Chrome...) — **đổi tên file** hoặc **mở
bằng app khác** là né được ngay, dù nội dung file cấm không hề thay đổi.

Hook ở tầng GDI (`StartDocW`) vẫn **đúng chỗ, phải giữ nguyên** — không chuyển xuống
`spoolsv.exe` (điểm hợp lưu chung thấp hơn), vì làm vậy sẽ **mất ngữ cảnh "đây là file nào"**
(dữ liệu lúc đó đã bị đóng gói thành job in, không còn biết file nguồn thật sự là gì) — đúng
bài học đã ghi ở `hooks/README.md` phần "tìm điểm hợp lưu thật". Việc cần sửa là **nguồn
thông tin xác định file**, không phải tầng hook.

Giải pháp: hook thêm `NtCreateFile` **ngay trong cùng process đang bị inject** để tự theo
dõi "process này hiện đang có file nào (nằm trong khu vực bảo vệ) đang mở" — dựa theo đường
dẫn thật trên đĩa. Khi `StartDocW` được gọi, tra danh sách này thay vì chỉ tin tên job.

## Hai bug thực nghiệm đã gặp và cách sửa (khi vừa ghép 2 hook với nhau)

1. **Theo dõi trùng 2 lần cho cùng 1 handle.** `CreateFileW` nội bộ luôn gọi qua
   `NtCreateFile` (đã xác nhận ở `01-file-open`). Hook cả hai và tự ghi nhận "file đang mở"
   ở **cả hai nơi** cho cùng 1 lần mở file → bị ghi nhận trùng 2 bản ghi cho 1 handle, trong
   khi `CloseHandle` chỉ gỡ 1 bản ghi → còn sót 1 bản ghi "ma" vĩnh viễn, gây **chặn nhầm**
   các lần in sau dù file đã đóng thật. Sửa: chỉ theo dõi tại `NtCreateFile` (điểm hợp lưu
   chung), bỏ theo dõi trùng ở `CreateFileW`.
2. **Tự suy luận đường dẫn tuyệt đối từ `ObjectAttributes->ObjectName` bị sai.** Lần đầu
   tự ghép `ObjectName` (chuỗi NT, có thể là đường dẫn đầy đủ `"\??\C:\..."` hoặc tên
   **tương đối** so với một `RootDirectory` handle khác) rồi đưa thẳng vào
   `GetFullPathNameW`. Hook quan sát bắt được: mở các object nội bộ hệ thống như
   `"MountPointManager"` (tên tương đối so với một thư mục object khác, không phải thư mục
   làm việc của process) bị hiểu **nhầm** thành file nằm ngay trong thư mục bảo vệ (trùng
   với thư mục làm việc hiện tại) → gây chặn nhầm. Sửa: bỏ hẳn việc tự suy luận từ
   `ObjectName`, thay bằng gọi `GetFinalPathNameByHandleW` trên **chính handle vừa mở
   thành công** — OS tự trả về đường dẫn chuẩn tuyệt đối nếu đây là file thật trên hệ thống
   tập tin, và tự thất bại (bỏ qua) với các object không phải file (device, pipe...) mà
   không cần tự đoán định dạng.
3. **Chỉ kiểm tra "đang mở NGAY LÚC in" không bắt được app thật (WordPad/Word).** Phát
   hiện khi test thật trên máy ảo với WordPad: file cấm được mở, nằm trong log là "đang
   theo dõi", nhưng **chỉ vài ms sau đã bị "ngừng theo dõi" (đóng handle)** — WordPad đọc
   hết nội dung file vào bộ nhớ riêng của nó rồi đóng handle ngay, **không giữ mở trong
   lúc in** (người dùng có thể bấm in rất lâu sau đó, từ bản sao trong bộ nhớ, không đụng
   gì tới file trên đĩa nữa). Cách cũ (chỉ xét "đang mở NGAY lúc gọi `StartDocW`") coi đây
   là "không có file cấm nào mở" → **không chặn được** dù file cấm rõ ràng đã được app
   load vào bộ nhớ. Đây không phải lỗi vặt mà là sai tầng kiểm tra: `printtest.exe` demo
   (giữ handle mở xuyên suốt khi in) không phản ánh đúng hành vi app thật. Sửa: đổi "đang
   mở NGAY lúc in" thành "**đã từng mở QUA** bất kỳ lúc nào kể từ khi process khởi chạy"
   (`g_everOpenedForbidden`, không bao giờ reset cho tới khi process thoát) — một khi đã
   mở file cấm 1 lần, mọi lần in sau trong cùng process đều bị chặn, bất kể handle còn mở
   hay đã đóng từ lâu.
4. **Tác dụng phụ của bug #3: tự "nhiễm" vĩnh viễn vì chính file log của DLL.** Sau khi
   sửa #3 thành "nhớ mãi mãi", phát hiện ngay lỗi mới: `hook_log.txt` (file log của chính
   `hookdll.dll`) nằm **ngay trong** thư mục đang được bảo vệ (`DIR:`) — chỉ cần DLL tự
   ghi log 1 dòng (qua `_wfopen` → `CreateFileW` → `NtCreateFile`, đi qua đúng hook này)
   là process đã bị đánh dấu "từng mở file cấm" **mãi mãi**, chặn nhầm **mọi** lần in sau
   dù không hề đụng tới file người dùng nào. Sửa: loại trừ thẳng đường dẫn file log của
   chính nó (`g_logPath`) khỏi việc theo dõi.
5. **Link tĩnh `dbghelp.lib` nạp nhầm bản của Office khi inject vào Word.** Inject vào
   `WINWORD.EXE` báo lỗi `Entry Point Not Found` trong
   `...\Office16\dbghelp.dll` — Word mang theo 1 bản `dbghelp.dll` **riêng** trong thư
   mục cài Office (thiếu hàm cần dùng), và vì link tĩnh (import table) nên Windows loader
   tìm theo thứ tự chuẩn: **thư mục tiến trình chính được ưu tiên trước System32** — nạp
   nhầm bản Office ngay từ lúc nạp DLL, trước cả khi `DllMain` chạy, khiến Word không khởi
   động được. Sửa: bỏ hẳn link tĩnh, tự `LoadLibraryW` đúng
   `%SystemRoot%\System32\dbghelp.dll` theo đường dẫn tuyệt đối rồi `GetProcAddress` 2 hàm
   cần dùng (`SymInitialize`, `SymFromAddr`) — không còn phụ thuộc thứ tự tìm kiếm DLL mặc
   định của tiến trình đích.

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\printtest.exe` (bản **64-bit**).

### Bản 32-bit (x86) — cần khi inject vào app 32-bit (vd Word)

Office — kể cả trên Windows 64-bit — **mặc định cài bản 32-bit** (kiểm tra: mở Word →
File → Account → About Word, dòng đầu ghi `(32-bit)`/`(64-bit)`; hoặc Task Manager → tab
Details, thấy `WINWORD.EXE *32` là bản 32-bit). **Không thể inject DLL 64-bit vào process
32-bit** (và ngược lại) — kiến trúc phải khớp, cố làm vậy process đích sẽ lỗi/không khởi
động được.

```powershell
.\build-x86.ps1
```

Ra `bin.X86\hookdll.dll`, `bin.X86\printtest.exe`, và copy sẵn `bin.X86\withdll.exe` (bản
x86 — **khác** với `Detours\bin.X64\withdll.exe` dùng cho build 64-bit). Lần chạy đầu tiên
sẽ tự build luôn Detours bản x86 (`detours.lib`, `withdll.exe`) bằng `nmake` nếu chưa có —
Detours chỉ có sẵn bản x64 prebuilt trong submodule, không có bản x86.

```powershell
cd bin.X86
.\withdll.exe /d:hookdll.dll "C:\Program Files (x86)\Microsoft Office\root\Office16\WINWORD.EXE"
```

## Test với app demo (`printtest.exe`)

`printtest.exe [tenJob] [fileCanMo] [closebefore]` tự mở DC tới "Microsoft Print to PDF" và
giả lập 1 lần in thật. Tham số thứ 2 (tùy chọn) là đường dẫn 1 file sẽ được mở. Mặc định
file này được **giữ handle mở trong lúc in** (mô phỏng tình huống "app đang có file này mở
rồi mới bấm in"). Thêm tham số thứ 3 `closebefore` để **đóng handle NGAY sau khi mở** (trước
khi in) — mô phỏng đúng hành vi WordPad/Word thật (đọc nội dung vào bộ nhớ rồi đóng file,
in sau đó từ bộ nhớ) — cả 2 cách đều phải bị chặn nếu file là file cấm (xem bug thực nghiệm
#3 ở trên).

```powershell
cd bin

# Tên job chứa tu khoa cam (hanh vi cu, van giu)
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "BaoCaoThang"       # in binh thuong
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "Du_lieu_anpt_mat"  # bi chan (ten job)

# Chan theo FILE THAT dang mo, du ten job khong lien quan gi den tu khoa cam
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "BaoCaoThang_KhongLienQuan" anpt.txt         # bi chan (dung file bao ve)
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "BaoCaoThang_KhongLienQuan" mot_file_khac.txt # bi chan neu file nam CUNG thu muc voi anpt.txt

# File ten co "anpt" nhung nam NGOAI thu muc bao ve -> khong bi chan (khong con so khop theo ten/tu khoa nua)
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "BaoCaoThang" "C:\mot\noi\khac\anpt_backup.txt"
```

Kiểm tra `bin\hook_log.txt` và `bin\output.pdf` (chỉ sinh ra ở trường hợp không bị chặn).

## Test với Chrome thật

Đã xác nhận hook bắt được lệnh in thật từ Chrome (xem log mẫu dưới) — Chrome gọi GDI
`StartDocW`/`EndPage`/`EndDoc` ngay trong process `chrome.exe` chính khi in ra
"Microsoft Print to PDF", không cần hook process con nào khác.

```powershell
$profile = "$env:TEMP\chrome-hook-test"
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll "C:\Program Files\Google\Chrome\Application\chrome.exe" --user-data-dir="$profile" https://example.com
```

Dùng `--user-data-dir` riêng để Chrome khởi động process mới thật (tránh bị gộp vào instance
Chrome đang chạy sẵn do cơ chế singleton). Sau đó Ctrl+P → chọn "Microsoft Print to PDF" → lưu,
rồi xem `bin\hook_log.txt`.

## Ghi chú: `EndDoc` bị log 2 lần cho 1 lần in

Đây là hành vi thật của GDI khi in qua printer dùng EMF spool (như "Microsoft Print to PDF"),
không phải bug: app chỉ gọi `EndDoc` 1 lần, nhưng `TrueEndDoc` thật (bên trong `gdi32full.dll`)
tự gọi lại `EndDoc` lần 2 trên cùng `HDC` qua `GdiResetDCEMF` (để reset trạng thái ghi EMF).
Vì hook patch tại entry point công khai của `EndDoc`, lệnh gọi nội bộ đó cũng bị bắt lại. Xem
`hooks/README.md` phần "Lưu ý khi hook các hàm mà hệ điều hành tự gọi lại đệ quy".

## Ghi chú: `output.pdf` cũng bị "theo dõi" trong log

Vì file PDF kết quả được ghi ngay trong `bin\` — cùng thư mục bảo vệ với `anpt.txt` trong ví
dụ này — nó cũng khớp luật "mọi file trong thư mục bảo vệ". Không ảnh hưởng gì (việc theo
dõi xảy ra sau khi `StartDocW` đã cho job đi qua), chỉ là log thừa cần biết để không nhầm là
lỗi khi đọc `hook_log.txt`.
