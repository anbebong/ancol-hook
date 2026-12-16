# 07-network-monitor

Hook `connect`/`WSAConnect` và `send`/`WSASend` (ws2_32.dll) — **giám sát** (không chặn)
xem một process đang kết nối/gửi dữ liệu ra ngoài tới đâu.

## Hành vi

- Log mọi lệnh `connect`/`WSAConnect`: địa chỉ IP:port đích (hỗ trợ cả IPv4 và IPv6),
  kết quả, pid — vào `bin\hook_log.txt`.
- Log mọi lệnh `send`/`WSASend`: số byte gửi đi trên socket đó, kết quả, pid.
- **Không chặn gì** — mục đích ví dụ này là trả lời câu hỏi "app gửi dữ liệu đi đâu",
  không phải ngăn chặn.

## Giới hạn quan trọng — đọc trước khi dùng để "xem file X có bị gửi đi không"

- **Không đọc được nội dung nếu dùng TLS/HTTPS**: app tự mã hóa dữ liệu *trước khi*
  gọi `send`, nên hook chỉ thấy byte đã mã hóa. Ví dụ này trả lời được **"gửi đi đâu"**
  (IP:port), **không trả lời được "gửi cái gì"** — muốn biết nội dung thật có khớp với
  một file cụ thể hay không cần một kỹ thuật khác (so khớp buffer đọc từ file với buffer
  gửi đi, ở tầng trước khi mã hóa — chưa làm trong ví dụ này).
- `send` không phải lúc nào cũng được gọi — nhiều app/runtime dùng `WSASend` thay vì
  `send` (ví dụ .NET, một số thư viện I/O bất đồng bộ). Hook cả 2 để không bỏ sót,
  nhưng vẫn có thể còn API khác (chưa kiểm chứng hết, xem phần "Việc chưa làm").
- Chỉ áp dụng cho process bị `withdll.exe` tiêm trực tiếp, không ảnh hưởng process con
  (xem quy ước chung ở `hooks/README.md`).

## Build

```powershell
.\build.ps1
```

Ra `bin\hookdll.dll` và `bin\nettest.exe`.

## Test

`nettest.exe <host> <port>` tự resolve DNS, kết nối TCP và gửi 1 đoạn text cố định.

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll nettest.exe example.com 80
```

Kết quả mẫu đã kiểm chứng trong `hook_log.txt`:

```
connect - socket=... -> 104.20.23.154:80 ret=0 pid=...
send - socket=... 72 bytes ret=72 pid=...
```

Cũng có thể inject vào app thật (ví dụ trình duyệt) để xem nó kết nối tới những đâu:

```powershell
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll "C:\Program Files\Google\Chrome\Application\chrome.exe" --user-data-dir="$env:TEMP\chrome-hook-test" https://example.com
```

## Tiêm tự động theo tên file bằng IFEO (bắt được cả app tự relaunch / sinh process con)

`withdll.exe` chỉ tiêm được vào đúng process nó trực tiếp khởi động — không bắt được
khi app tự relaunch thành process khác (ví dụ Telegram) hoặc sinh process con riêng để
xử lý mạng (ví dụ Chrome). Để bắt được những app này, dùng kỹ thuật IFEO (Image File
Execution Options): đăng ký 1 "debugger" cho đúng **tên file .exe**, Windows sẽ tự
redirect **mọi lần** file đó được `CreateProcess`, dù ai gọi.

Dùng tool có sẵn [`dantmnf/DllInjectLoader`](https://github.com/dantmnf/DllInjectLoader)
(dựa trên Detours, đã build sẵn `loader.exe`/`loaderw.exe` — bản `loaderw.exe` không
hiện console, phù hợp chạy nền qua IFEO). **Không tự viết launcher riêng cho việc này**
— đã thử và dính lỗi vòng lặp đệ quy tạo process vô hạn (xem mục "Bài học" bên dưới),
tool này đã xử lý đúng bằng cờ `DEBUG_ONLY_THIS_PROCESS`.

### Build `loader.exe`/`loaderw.exe` (không commit binary vào git)

```powershell
git clone https://github.com/dantmnf/DllInjectLoader.git
cd DllInjectLoader
git submodule update --init --recursive
cmake -G "NMake Makefiles" -B build -DCMAKE_BUILD_TYPE=Release   # chạy trong VS Developer Prompt
cd build
nmake
```

Ra `loader.exe` (console) và `loaderw.exe` (không console — dùng cái này cho IFEO).
Copy 2 file đó vào `bin\` của ví dụ này.

### Lệnh thêm (đăng ký IFEO) — cần PowerShell/cmd chạy quyền Administrator

```powershell
cd bin
.\loaderw.exe /setdebugger /with:"<đường dẫn đầy đủ tới hookdll.dll>" <TênFile.exe>
```

Ví dụ thực tế đã kiểm chứng với Telegram:

```powershell
.\loaderw.exe /setdebugger /with:"e:\git-hub\code-game\tools\hooks\07-network-monitor\bin\hookdll.dll" Telegram.exe
```

**Phải dùng full path cho DLL trong `/with:`**, không chỉ tên file — README gốc của
tool cảnh báo chỉ nên dùng basename (vì cơ chế tiêm là ghi thẳng vào import table,
Windows sẽ tìm DLL theo thứ tự chuẩn bắt đầu từ thư mục chứa app đích, không phải thư
mục chứa DLL), nhưng thực nghiệm cho thấy full path vẫn hoạt động đúng (đã test lại,
Detours ghi path đó làm entry import, loader hệ thống resolve được path tuyệt đối bình
thường). Nếu chỉ dùng tên file (`hookdll.dll`) mà DLL không nằm cùng thư mục app đích,
sẽ gặp lỗi Windows **"The code execution cannot proceed because hookdll.dll was not
found"** ngay khi app khởi động.

### Lệnh gỡ (bỏ IFEO) — cũng cần quyền Administrator

```powershell
.\loaderw.exe /unsetdebugger <TênFile.exe>
```

**Luôn gỡ trước khi xóa/di chuyển `loaderw.exe` hoặc `hookdll.dll`** — nếu registry còn
trỏ tới file không còn tồn tại, app đó sẽ không khởi động được nữa cho đến khi gỡ hoặc
sửa lại key thủ công tại
`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\<TênFile.exe>`.

### Kết quả thực tế đã kiểm chứng với Telegram

```
WSAConnect -> 91.108.56.168:443 ret=-1 pid=...
WSAConnect -> 91.108.56.168:80 ret=-1 pid=...
WSASend - 261..4524 bytes (nhieu lan) pid=...
```

Xác nhận: Telegram dùng `WSAConnect`/`WSASend` (không phải `connect`/`send` thường),
kết nối đồng thời tới nhiều cổng, dữ liệu là byte đã mã hóa MTProto (không đọc được
nội dung, đúng giới hạn đã nêu ở trên).

### Bài học — vì sao không tự viết launcher riêng cho IFEO

Lần đầu tự viết 1 launcher nhỏ gọi `DetourCreateProcessWithDllEx` để redirect, launcher
đó **thiếu cờ `DEBUG_ONLY_THIS_PROCESS`/`DEBUG_PROCESS`** khi tạo lại process đích —
hậu quả: process con được tạo ra vẫn mang đúng tên file đang bị IFEO theo dõi, nên lại
bị Windows redirect ngược về launcher, launcher lại tạo tiếp 1 process nữa — tạo vòng
lặp vô hạn (quan sát được hàng trăm dòng `attached` chỉ trong vài giây trong
`hook_log.txt`). `DllInjectLoader` tránh được lỗi này vì tạo process bằng cờ
`DEBUG_ONLY_THIS_PROCESS`, khiến Windows **bỏ qua** redirect IFEO cho đúng lần gọi đó.

## Việc chưa làm (hướng mở rộng)

- Chưa hook `WSASendTo`/`sendto` (UDP) — ví dụ này mới áp dụng cho TCP connect-based.
- Chưa hook `getaddrinfo`/`GetAddrInfoW` để log tên domain được tra cứu trước khi
  connect bằng IP — hữu ích khi muốn biết tên miền thay vì chỉ IP, nhưng không phải
  app nào cũng gọi DNS qua hàm này (một số tự cache hoặc dùng DNS-over-HTTPS riêng).
- Chưa làm được việc so khớp nội dung file cụ thể với dữ liệu gửi đi (xem mục giới hạn
  ở trên) — cần hook thêm `ReadFile`/`NtReadFile` để lưu lại buffer đã đọc từ file, rồi
  so khớp với buffer truyền vào `send`/`WSASend`, hoạt động được dù có TLS vì so khớp
  xảy ra ở bước đọc file (trước khi app tự mã hóa để gửi đi).
