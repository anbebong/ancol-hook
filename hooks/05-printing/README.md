# 05-printing

Hook 4 hàm GDI in ấn (`StartDocW`, `EndPage`, `EndDoc`, `AbortDoc`) — điểm vào chuẩn mọi app
dùng khi gọi lệnh in, bất kể in ra máy in thật hay máy in ảo (PDF/XPS).

## Hành vi

- Log mọi lệnh in (tên tài liệu, jobId, pid) vào `bin\hook_log.txt`.
- **Chặn in** nếu tên tài liệu (`DOCINFOW.lpszDocName`) chứa từ khóa cấm (hiện là `"anpt"`,
  so khớp không phân biệt hoa/thường) — chặn ngay tại `StartDocW`, job chưa từng tới spooler
  thật, chưa in trang nào. Các lệnh `EndPage`/`EndDoc`/`AbortDoc` gọi sau đó trên job đã bị
  chặn sẽ không gọi hàm GDI thật (tra theo `HDC` trong `g_blockedHdc`).

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\printtest.exe`.

## Test với app demo (`printtest.exe`)

`printtest.exe` tự mở DC tới "Microsoft Print to PDF" và giả lập 1 lần in thật.

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "BaoCaoThang"      # in bình thường
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "Du_lieu_anpt_mat"  # bị chặn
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

Call stack xác nhận (capture bằng `CaptureStackBackTrace` + `SymFromAddr`):

```
EndDoc - GOI VAO (lan 1, tu app/chrome.dll)
    #1 chrome.dll+...
EndDoc - GOI VAO (lan 2, tu ben trong GDI)
    #1 gdi32full.dll!GdiResetDCEMF+0x12a
    #2 gdi32full.dll!GditPushCallerInfo+0x10c96
    #3 hookdll.dll!DetourEndDoc+0x63   <- day la lenh goi TrueEndDoc() cua chinh minh
```
