# 03-screenshot-protection

Hook `CreateWindowExW` (USER32) — mỗi khi process tạo một top-level window mới,
tự động gọi `SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)` lên window đó.

## Hành vi

- Window vẫn hiển thị **bình thường** với người dùng đang xem trực tiếp qua màn hình.
- Khi bị chụp/ghi qua các API chụp màn hình chuẩn của Windows (`PrintWindow`, Snipping
  Tool, Win+Shift+S, nhiều app ghi màn hình dùng display-capture như OBS ở mode cũ),
  vùng của window đó sẽ hiện **đen/trống** thay vì nội dung thật.
- Log mỗi lần có top-level window mới được tạo (class, title, hwnd, kết quả gọi
  `SetWindowDisplayAffinity`) vào `bin\hook_log.txt`.
- Chỉ áp dụng cho window không có `hWndParent` (top-level), để tránh áp lên từng control
  con (button, edit, static...) mà app tạo rất nhiều trong lúc dựng UI.

`WDA_EXCLUDEFROMCAPTURE` là API chính thức của Windows (từ Windows 10 version 2004),
cùng loại được các app như trình quản lý mật khẩu hay player DRM dùng để chặn chụp màn hình
nội dung nhạy cảm. Đây không phải "làm trong suốt" theo nghĩa đồ họa (alpha/opacity) —
window không bị mờ đi khi nhìn trực tiếp, chỉ bị loại khỏi kết quả capture.

**Giới hạn (quan trọng, không phải bug)**:
- Chỉ chặn được các con đường chụp **đi qua đúng API Windows chuẩn** nói trên. Không chặn
  được: chụp bằng điện thoại/máy ảnh khác chụp lại màn hình, một số phần mềm ghi hình dùng
  DXGI desktop duplication ở chế độ toàn màn hình (hành vi tùy phiên bản Windows/driver),
  hay các công cụ cấp thấp hơn.
- Yêu cầu Windows 10 2004 trở lên; chạy trên Windows cũ hơn thì `SetWindowDisplayAffinity`
  trả lỗi, hook vẫn hoạt động (window vẫn tạo được) nhưng không loại trừ khỏi capture.

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\protecttest.exe`.

## Test

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll protecttest.exe
```

Cửa sổ "ProtectTest - noi dung bi mat" hiện ra bình thường. Thử chụp bằng Win+Shift+S
hoặc Snipping Tool: vùng cửa sổ sẽ ra màu đen, trong khi phần nền desktop khác vẫn chụp
được như thường. Xem `bin\hook_log.txt` để thấy dòng log `SetWindowDisplayAffinity`.

Cũng có thể inject vào app khác để bảo vệ toàn bộ window của nó:

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll notepad.exe
```
