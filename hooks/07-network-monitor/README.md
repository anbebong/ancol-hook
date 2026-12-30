# 07-network-monitor

Hook `connect`/`WSAConnect`, `send`/`WSASend`, `sendto`/`WSASendTo`, `getaddrinfo`/
`GetAddrInfoW` (ws2_32.dll, cả TCP lẫn UDP) và `NtCreateFile` (ntdll.dll) — giám sát kết
nối/gửi dữ liệu ra ngoài, và **chặn mở/đọc file trong vùng bảo vệ** (`dlp_config.txt` — xem
`hooks/common/dlp_config.h`) nếu process đã từng kết nối/gửi dữ liệu tới 1 địa chỉ lạ.

## Hành vi

- Log mọi lệnh `connect`/`WSAConnect` (TCP): địa chỉ IP:port đích (hỗ trợ cả IPv4 và IPv6),
  kết quả, pid — vào `bin\hook_log.txt`.
- Log mọi lệnh `send`/`WSASend`: số byte gửi đi trên socket đó, kết quả, pid.
- Log mọi lệnh `sendto`/`WSASendTo` (UDP): địa chỉ IP:port đích kèm trong từng lệnh gọi
  (UDP không cần `connect()` trước — xem lý do hook riêng ở mục dưới).
- **Chặn mở/đọc file trong vùng bảo vệ**: nếu process **kết nối/gửi dữ liệu thành công**
  tới 1 **địa chỉ lạ** (không phải loopback/LAN riêng, tùy whitelist/blacklist trong
  `trusted_ips.txt`) — qua `connect`, `WSAConnect`, `sendto` hoặc `WSASendTo` — hook đặt 1
  **cờ nhớ bền vững** cho process đó (giống hệt pattern ở `02-copy-saveas`/`04-clipboard`/
  `10-print-clipboard-screenshot`: 1 lần là đủ, cờ không bao giờ tự tắt dù sau đó đóng kết
  nối). Từ lúc đó, mọi `NtCreateFile` có quyền đọc (`FILE_READ_DATA`/`GENERIC_READ`) **tới
  file nằm trong vùng bảo vệ** (`KEYWORD:`/`FILE:`/`DIR:`/`FILENAME:` trong
  `dlp_config.txt`, đặt cùng thư mục `hookdll.dll`) đều bị chặn — trả `STATUS_ACCESS_DENIED`.
  Mở file **ngoài** vùng bảo vệ vẫn hoạt động bình thường, không bị ảnh hưởng.
  - Không có `dlp_config.txt`: fallback mặc định giống `10-print-clipboard-screenshot` —
    từ khóa `anpt`, file `secret.txt` và chính thư mục chứa `hookdll.dll` là vùng bảo vệ.
  - Mục tiêu: chặn kiểu rò rỉ "kết nối ra C2/server lạ trước, rồi mới đọc file nhạy cảm để
    gửi đi sau" — một khi process đã liên lạc với nơi không đáng tin, không còn tin được
    việc nó đọc file nhạy cảm nữa (nhưng vẫn cho đọc file bình thường khác để không phá vỡ
    hoạt động thông thường của app).
- **Vì sao chặn ở `NtCreateFile` chứ không phải `CreateFileW`**: `CreateFileW` chỉ là 1
  trong nhiều "cửa vào" — nhiều cách mở file (gọi thẳng `NtCreateFile`, hoặc mở file kiểu
  "tên tương đối theo 1 RootDirectory handle" như hộp thoại Save As hiện đại của Notepad)
  không đi qua `CreateFileW`, nhưng **mọi** cách đều phải đi qua `NtCreateFile` trước khi
  chạm kernel thật — bài học rút ra từ việc debug `10-print-clipboard-screenshot`.
- **Vì sao hook cả `sendto`/`WSASendTo` (UDP) ngoài `connect`/`WSAConnect`**: UDP không
  cần "mở kết nối" trước — mỗi lần gửi tự kèm địa chỉ đích ngay trong lệnh gọi. Phần lớn
  traffic UDP thực tế (DNS, QUIC/HTTP3, game online, VoIP) đi thẳng `sendto` không qua
  `connect()`, nên nếu chỉ hook `connect`/`WSAConnect` sẽ bỏ sót hoàn toàn UDP.
- **"Địa chỉ lạ" là gì**: loopback (`127.0.0.1`, `::1`) và các dải IP riêng tư
  (`10.0.0.0/8`, `172.16.0.0/12`, `192.168.0.0/16`, link-local) **luôn luôn an toàn**, dù ở
  chế độ nào. Ngoài ra còn 2 **chế độ lọc**, chọn bằng dòng `MODE:` trong
  `bin\trusted_ips.txt` (xem mẫu đầy đủ ở `trusted_ips.sample.txt`, copy thành
  `bin\trusted_ips.txt` để dùng — không có file này vẫn chạy được, mặc định WHITELIST):
  - **`MODE:WHITELIST`** (mặc định nếu không ghi dòng `MODE:`): danh sách là các địa chỉ
    **được tin cậy thêm**. Địa chỉ nào **không** trong danh sách bị coi là "lạ" → bị chặn.
    Dùng khi muốn "chỉ cho phép vài địa chỉ nhất định, còn lại chặn hết".
  - **`MODE:BLACKLIST`**: danh sách là các địa chỉ **bị coi là "lạ"** (ví dụ IP của
    Facebook/Google/Telegram/Zalo). Chỉ địa chỉ **trong** danh sách mới bị chặn, còn lại
    (kể cả public khác) đều được coi là an toàn. Dùng khi muốn "chỉ chặn vài địa chỉ cụ
    thể, còn lại cho phép hết".
  - Mỗi dòng có thể là **IP** (IPv4/IPv6) hoặc **tên miền** (vd `facebook.com`). Tên miền
    được resolve **2 lớp**:
    1. **Lúc load** (`hookdll.dll` được nạp): resolve tĩnh 1 lần để có ngay danh sách IP
       ban đầu.
    2. **Runtime** (hook `getaddrinfo`/`GetAddrInfoW`): mỗi lần **chính app** tự resolve
       domain đó (ví dụ Chrome tra cứu `google.com` trước khi mở tab), hook bắt được đúng
       **IP thật app sắp dùng** và tự thêm vào danh sách ngay lập tức — khắc phục việc bản
       resolve tĩnh lúc load dễ bị lệch với các dịch vụ dùng nhiều IP/CDN xoay vòng
       (Facebook, Google, Telegram...). Dù lớp 1 resolve thất bại (vd mạng chưa sẵn sàng
       lúc DLL attach), domain vẫn được ghi nhận để lớp 2 bắt đúng sau này.
  - **Không hỗ trợ CIDR/dải IP** — mọi so khớp đều theo IP chính xác (dù từ domain hay IP
    thủ công). Nhờ lớp 2 ở trên, với domain thì độ chính xác theo kịp đúng IP app thực sự
    dùng; chỉ khi app **tự có DNS resolver riêng không gọi `getaddrinfo`/`GetAddrInfoW`
    của hệ thống** (ví dụ chế độ "Async DNS" nội bộ của Chrome, hoặc DNS-over-HTTPS) mới có
    thể lọt. Xem ghi chú chi tiết trong `trusted_ips.sample.txt`.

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
.\build.ps1       # x64
.\build-x86.ps1    # x86 - can khi inject vao app 32-bit that
```

Ra `bin\hookdll.dll`, `bin\nettest.exe`, `bin\netfiletest.exe` (và tương ứng `bin.X86\...`).

## Test

`nettest.exe <host> <port>` tự resolve DNS, kết nối TCP và gửi 1 đoạn text cố định (test
phần giám sát, không liên quan chặn file).

```powershell
cd bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll nettest.exe example.com 80
```

Kết quả mẫu đã kiểm chứng trong `hook_log.txt`:

```
connect - socket=... -> 104.20.23.154:80 ret=0 pid=...
send - socket=... 72 bytes ret=72 pid=...
```

### Test chặn mở/đọc file sau khi kết nối/gửi dữ liệu tới địa chỉ lạ

`netfiletest.exe <host> <port> <file> [udp]` kết nối TCP (hoặc gửi UDP nếu thêm `udp`) rồi
**thử mở file đó để đọc**, trong cùng 1 process — mô phỏng đúng kịch bản "kết nối/gửi dữ
liệu ra ngoài trước, đọc file sau", không cần inject vào app thật hay dùng IFEO.

```powershell
cd bin
echo "noi dung test" > test.txt

# TCP toi dia chi LA (vd google.com) - mo file SAU DO phai BI CHAN:
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll netfiletest.exe google.com 80 test.txt
# Ket qua: "Khong mo/doc duoc file ... error=5", hook_log.txt co dong "BLOCKED NtCreateFile"

# UDP toi dia chi LA (vd 8.8.8.8:53, KHONG goi connect()) - cung phai BI CHAN:
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll netfiletest.exe 8.8.8.8 53 test.txt udp

# Ket noi/gui toi dia chi tin cay (loopback/LAN rieng, hoac co trong trusted_ips.txt) - mo
# file van OK binh thuong (TCP can co server dang lang nghe de connect thanh cong; UDP thi
# khong can, vi la connectionless).
```

Đã kiểm chứng thực nghiệm: TCP tới `google.com:80` và UDP tới `8.8.8.8:53` (cả 2 là địa
chỉ public, không trong whitelist) đều khiến `NtCreateFile` bị chặn ngay từ lần mở file đầu
tiên sau đó; TCP/UDP tới `127.0.0.1` (loopback, tin cậy) thì không bị chặn.

Muốn thêm địa chỉ public được tin cậy: copy `trusted_ips.sample.txt` thành
`bin\trusted_ips.txt`, mỗi dòng 1 IP (không hỗ trợ domain, vì hook chặn ở tầng IP sau khi
đã resolve DNS).

Log dòng đầu (`=== attached ===`) luôn cho biết đã đọc được `trusted_ips.txt` hay chưa và
đọc được bao nhiêu địa chỉ, vd:

```
Khong co trusted_ips.txt - chi tin loopback/LAN rieng mac dinh
=== attached, pid=... === 0 dia chi tin tuong them (ngoai loopback/LAN rieng)
```

hoặc

```
Doc duoc trusted_ips.txt - 1 dia chi tin tuong them (ngoai loopback/LAN rieng)
=== attached, pid=... === 1 dia chi tin tuong them (ngoai loopback/LAN rieng)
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

## Ghép nhóm process cha-con (Chrome và các app đa-tiến-trình khác)

App như Chrome không chạy 1 process duy nhất — nó tự nhân bản thành hàng chục process
con (`--type=renderer/utility/gpu/...`), mỗi process có vùng nhớ riêng. Nếu chỉ dùng cờ
`g_connectedToUnknownAddress` (sống trong 1 process), thì process A kết nối địa chỉ lạ
nhưng process B (anh em, cùng gốc Chrome) mở file lại KHÔNG bị chặn, vì B không biết gì
về việc A đã kết nối.

Cách giải quyết: mọi process tự tính ra "PID gốc" của nhóm (`GetRootAncestorPid` — đi
ngược lên cây cha-con qua `NtQueryInformationProcess`, dừng khi gặp process cha KHÁC tên
file .exe), rồi dùng PID gốc đó làm tên 1 vùng nhớ dùng chung giữa các process
(`CreateFileMappingW`/`OpenFileMappingW`, tên dạng `Local\NetMonitor07_Shared_<PID gốc>`,
đồng bộ bằng 1 Mutex cùng tên). Process nào kết nối địa chỉ lạ sẽ ghi cờ vào đó; process
nào muốn mở file sẽ tự tính PID gốc của mình rồi tra đúng vùng nhớ đó — nhờ vậy mọi
process cùng gốc đều dùng chung 1 trạng thái, bất kể process nào trong nhóm thực sự kết
nối.

**Cảnh báo bảo mật (đã biết, chấp nhận cho mục đích demo/test)**: vùng nhớ dùng chung này
đặt tên có thể đoán được (chứa PID, ai xem Task Manager cũng thấy) và KHÔNG giới hạn
quyền truy cập — bất kỳ process nào cùng phiên đăng nhập Windows (không chỉ Chrome) đều
mở được tên đó và đọc/ghi đè. Đây là giới hạn thật của Windows: ranh giới an ninh là theo
**user**, không phải theo **process** — không có cách IPC nào ở mức user-mode tránh được
hoàn toàn trừ khi dùng kernel driver (quá lớn so với phạm vi ví dụ này). Kẻ tấn công cùng
user hoàn toàn có thể tự xóa cờ đánh dấu của chính mình để qua mặt cơ chế chặn.

Test: `netfiletest.exe spawnchild <hookdll.dll> <host> <port> <file>` — tự kết nối tới
host:port rồi tự spawn 1 process con **cùng tên exe** (dùng
`DetourCreateProcessWithDllsW` để con cũng được tiêm DLL ngay từ đầu, giống cách Chrome
tự nhân bản chính nó), con chỉ thử mở file, không hề tự kết nối gì — xác nhận con vẫn bị
chặn nhờ cờ của cha. Log lúc attach có in rõ `(nhom goc pid=...)` để thấy process nào là
gốc, process nào là con, dễ debug khi xem `hook_log.txt`.

**Ai giữ cho vùng nhớ dùng chung sống?** Mỗi process trong nhóm (gốc hoặc con) chỉ mở
**ĐÚNG 1 handle map + 1 handle mutex duy nhất** (`EnsureSharedHandles`, lazy-init 1 lần,
cache lại dùng cho mọi lần gọi sau đó trong CHÍNH process đó), rồi **cố tình không đóng**
2 handle này cho tới khi process tự thoát. Miễn còn bất kỳ process nào trong nhóm (gốc
hoặc con, viết hoặc đọc) còn sống, vùng nhớ vẫn còn; process cuối cùng thoát thì Windows
tự giải phóng — không tồn đọng vĩnh viễn.

**Bug rò rỉ handle thật đã gặp và sửa (không phải lý thuyết)**: lúc đầu hàm đọc
(`IsSharedStateMarked`) tự `CreateFileMappingW` một handle MỚI ở **MỖI LẦN gọi** mà không
đóng — và hàm này chạy ở **MỌI LẦN `NtCreateFile`** (mọi file/handle process mở, không chỉ
file trong vùng bảo vệ). Với app mở hàng nghìn file trong vòng đời (Chrome là ví dụ điển
hình), số handle rò rỉ tăng **không giới hạn**, cuối cùng cạn handle table và crash. Đã sửa
bằng cách cache lại đúng 1 handle duy nhất, mở 1 lần, tái sử dụng cho mọi lần gọi sau —
kiểm chứng thật bằng `netfiletest.exe handleleaktest <host> <port> <file> <so lan>`: gọi
`NtCreateFile` 5000 lần liên tiếp, đo `GetProcessHandleCount` trước/sau — kết quả **tăng 0**
(không rò rỉ nữa).

**Đã kiểm chứng thật**:
- Cha-con 1 cấp (BLACKLIST và WHITELIST, cả 2 đều đúng) — địa chỉ trong danh sách bị
  chặn / ngoài danh sách không bị chặn.
- Chuỗi **4 cấp** (gốc → cháu → chắt → chít, dùng `netfiletest.exe spawnchain`) — mọi cấp
  tự tính ra ĐÚNG CÙNG 1 PID gốc (thấy rõ qua log `attached, pid=... (nhom goc pid=...)`),
  cấp cuối cùng (không hề tự kết nối gì, chỉ mở file) vẫn bị chặn đúng nhờ cờ của cấp gốc.
- Không rò rỉ handle sau 5000 lần `NtCreateFile` liên tiếp trong cùng 1 process.

**Chưa kiểm chứng thật** (hướng mở rộng nếu cần dùng nghiêm túc hơn mức demo):
- Race-condition hiếm: cha thoát CỰC NHANH ngay sau khi spawn con, trước khi con kịp tự
  mở handle lần đầu (cửa sổ thời gian rất hẹp, chỉ đáng lo với process sống rất ngắn —
  Chrome thực tế không gặp vì process gốc sống suốt phiên).
- Nhiều process con cùng lúc chạy song song (chỉ test tuần tự 1 nhánh, chưa test nhánh
  rẽ nhiều con cùng lúc).

## Việc chưa làm (hướng mở rộng)

- Chưa làm được việc so khớp nội dung file cụ thể với dữ liệu gửi đi (xem mục giới hạn
  ở trên) — cần hook thêm `ReadFile`/`NtReadFile` để lưu lại buffer đã đọc từ file, rồi
  so khớp với buffer truyền vào `send`/`WSASend`, hoạt động được dù có TLS vì so khớp
  xảy ra ở bước đọc file (trước khi app tự mã hóa để gửi đi).
