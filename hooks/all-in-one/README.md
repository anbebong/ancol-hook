# all-in-one - Ban TACH FILE cua 10-print-clipboard-screenshot

`10-print-clipboard-screenshot` **van giu nguyen**, khong dong cham - thu muc nay la ban
moi, doc lap. **CUNG 1 hanh vi, chi khac cach to chuc code**: thay vi don tat ca vao 1 file
`hookdll.cpp` duy nhat (ban 10-, ~940 dong, kho sua 1 tinh nang ma khong doc/dung cham code tinh
nang khac), moi tinh nang duoc tach ra 1 cap file `.h`/`.cpp` rieng:

```
src/
  common.h / common.cpp       - log, cau hinh dlp_config, theo doi file cam/nhan noi
                                dung, IsProcessRestricted() - PHAN DUNG CHUNG cho moi
                                tinh nang ben duoi.
  file_guard.h / .cpp         - NtCreateFile (chan Save As/tao file moi ra ngoai vung
                                cam) + CopyFileW/CopyFileExW.
  print_guard.h / .cpp        - StartDocW/EndPage/EndDoc/AbortDoc (chan in).
  clipboard_guard.h / .cpp    - OpenClipboard/CloseClipboard/SetClipboardData/
                                GetClipboardData/EmptyClipboard + shared memory.
  screenshot_guard.h / .cpp   - CreateWindowExW (chong chup man hinh) + window tracking.
  network_guard.h / .cpp      - connect/WSAConnect/send/WSASend/sendto/WSASendTo/
                                getaddrinfo/GetAddrInfoW (gop tu 07-network-monitor) -
                                chan mo/doc file sau khi process (hoac ca nhom cha-con,
                                vd Chrome) ket noi toi dia chi la.
  maindll.cpp                 - CHI con DllMain, goi Init/Attach/Detach/Shutdown cua
                                tung module - khong chua logic hook nao.
test/
  printtest.cpp, netfiletest.cpp,
  copytest.cpp, saveastest.cpp   - cac file .exe dung de TEST (khong phai code cua DLL),
                                tach rieng khoi src/ de src/ chi con dung code bien dich
                                vao maindll.dll.
```

`hooks/common/unified_config.h` (MOI, dung chung voi `hooks/11-reload-config`, KHONG dung
chung voi cac hook 01-10 khac): gop `DIR:` (thu muc bao ve, tai su dung `dlp::Config`) voi
ip-rule moi (`IPMODE:`/`IP:`, ho tro IP/CIDR/ten mien) thanh **1 file `dlp_config.txt` duy
nhat** - **khong con `trusted_ips.txt` rieng nua**. **Doi tuong bao ve cua all-in-one chi
co 2 loai: thu muc bao ve (`DIR:`) va nhan (`dlp_label`)** - `FILE:`/`KEYWORD:`/`FILENAME:`
tuy van duoc `dlp_config.h` parse (dung chung kieu `dlp::Config` voi cac hook 01-10 cu)
nhung **khong co call site nao dung toi trong all-in-one**, ghi vao file cau hinh se khong
co tac dung gi. `common.cpp` quan ly 1 `UnifiedConfig*` DUY NHAT, **tu dong nap lai khi
dang chay** (khong can restart process) - xem thiet ke day du trong
`hooks/11-reload-config/DESIGN.md`.

Moi file `.cpp` trong `src/` bien dich chung vao **1 DLL duy nhat** (`maindll.dll`, xem
`build.ps1`/`build-x86.ps1` liet ke day du cac file), khong phai nhieu DLL rieng. Muon sua
1 tinh nang (vd chi doi logic chan in) chi can mo dung `print_guard.cpp`, khong can doc qua
code clipboard/screenshot/file/network.

`network_guard.cpp` **khong tu hook `NtCreateFile`** (tranh hook TRUNG voi `file_guard.cpp`,
ca hai cung nam trong 1 DLL) - thay vao do no export `NetworkGuard_IsBlocked()`, va
`file_guard.cpp` tu goi ham nay trong `DetourNtCreateFile` cua chinh no truoc khi cho phep
doc file trong vung cam.

`screenshot_guard.cpp` khong include thang `common.h`-phu-thuoc-nguoc - no tu dang ky 1
callback (`RegisterRestrictionDetectedCallback`) voi `common.cpp` de duoc goi lai dung
luc phat hien file cam/nhan cao LAN DAU (de ap lai chan chup HOI TO cho window cu) - nho
vay `common.cpp` khong can biet gi ve `screenshot_guard` co ton tai hay khong.

Da build lai (x64 + x86) va test that: chan in theo tu khoa trong ten job, chan in vi
dang mo file cam (`anpt.txt` mac dinh) - ca 2 deu cho ket qua **giong het** ban goc 10-.

## Thay doi so voi 2 ban goc

- Phan in + clipboard (StartDocW/EndPage/EndDoc/AbortDoc, OpenClipboard/CloseClipboard/
  SetClipboardData/GetClipboardData/EmptyClipboard, theo doi file cam qua `NtCreateFile`,
  dlp_config + dlp_label) **lay nguyen tu `09-print-clipboard`**, khong doi gi.
- Phan chong chup man hinh (hook `CreateWindowExW`, fallback `WDA_MONITOR` neu may cu hon
  Windows 10 2004) **lay tu `03-screenshot-protection`**, nhung **co dieu kien** - khac voi
  ban goc (ap dung cho MOI window khong dieu kien):
  - Neu process **dang/da tung mo file cam** (`dlp_config.txt`) **hoac** file co **nhan
    muc do >= nguong chan** (`dlp_label`, cung dieu kien dung de chan in/clipboard, qua
    `IsProcessRestricted()`) - window moi tao ra cua process do se bi **chan chup**
    (`SetWindowDisplayAffinity`).
  - Neu process con "sach" (chua tung mo file nhay cam) - window van **chup duoc binh
    thuong**, khong bi an gi ca.
  - Ca 3 hanh vi (in, clipboard, chup man hinh) gio deu dung chung 1 dieu kien "process co
    nhiem hay khong", thay vi chong chup ap dung vo dieu kien nhu ban goc 03.

**Ap lai hoi to cho window da ton tai tu truoc**: `HWND` la 1 con so hop le mai mai (chi
mat hieu luc khi window dong), nen `SetWindowDisplayAffinity` goi duoc bat ky luc nao, khong
bat buoc dung luc `CreateWindowExW`. DLL nho lai (`RememberWindow`) MOI top-level window da
tung thay - gom ca window tao truoc khi file cam duoc mo, LAN window co san tu truoc khi DLL
duoc inject (quet 1 lan qua `EnumWindows` luc `DLL_PROCESS_ATTACH`). Ngay khi phat hien file
cam/nhan cao LAN DAU (trong `TrackIfForbidden`/`TrackLabelIfHigh`), DLL quet lai toan bo danh
sach nay va goi `SetWindowDisplayAffinity` cho TAT CA, ke ca cua so chinh da mo tu truoc do
rat lau - khac phuc dung ca thuong gap nhat (mo app → mo file cam trong chinh cua so da co).

Gioi han con lai (khong khac phuc duoc bang ky thuat DLL hook): window **da bi chup** o
khoang thoi gian rat ngan giua luc file cam duoc mo va luc hook chay xong (vai chuc/tram ms)
thi khong "cuu lai" duoc anh chup da chup roi - chi chan duoc CAC LAN CHUP SAU do.

## Bug da gap va sua: WordPad khong khoi dong duoc (crash truoc khi hien cua so)

Trieu chung: inject DLL vao WordPad (64-bit) -> process khoi dong, hook attach binh
thuong (co dong log "=== attached ...") nhung **khong bao gio hien cua so**, roi tu thoat.
Xac nhan qua Windows Event Log va `cdb.exe` (Debugging Tools for Windows) - faulting
module la chinh `hookdll.dll`, exception `EXCEPTION_ACCESS_VIOLATION`.

**Nguyen nhan that** (xac nhan qua stack trace day du cua cdb): WordPad dung UIRibbon
(thanh cong cu Ribbon kieu Office) - luc khoi tao, `UIRibbon!CreateWindowRegExW` tu goi
**LONG NHAU (de quy)** mot lan `CreateWindowExW` khac tu ben trong chinh no, di qua dung
hook `DetourCreateWindowExW` lan thu 2. O lan goi long nay, tham so `lpClassName` **khong
phai con tro chuoi** - no la 1 **ATOM** (so nguyen nho, vd `0xC3A1`, ket qua tu
`RegisterClass` truoc do ep kieu thanh `LPCWSTR`) - day la cach hop le THU HAI ma Windows
cho phep truyen class name, ben canh con tro chuoi binh thuong. Code log cu coi
`lpClassName` luon la con tro chuoi that (`lpClassName ? lpClassName : L""` roi dua thang
vao `%s`), nen khi gap ATOM, `vfwprintf` co doc chuoi tai dia chi `0xC3A1` - vung nho chua
bao gio duoc map - gay access violation, lap lai lien tuc (UIRibbon goi kieu nay nhieu
lan luc khoi tao), cuoi cung WordPad chet truoc khi kip hien cua so chinh.

**Sua**: dung macro `IS_INTRESOURCE` co san cua Windows (dinh nghia dung cho chinh tinh
huong nay) de phat hien truoc khi `lpClassName`/`lpWindowName` la ATOM hay con tro chuoi
that, truoc khi dua vao LogLine - xem ham `SafeStringOrAtom` trong `screenshot_guard.cpp`. Da kiem
chung lai: WordPad khoi dong binh thuong, hien dung tieu de "Document - WordPad".

(Nhan tien cung doi `EnumWindows` seed danh sach window co san ra khoi `DllMain` sang goi
tre luc phat hien file cam/nhan cao lan dau - goi `EnumWindows` trong `DLL_PROCESS_ATTACH`
dung vao loader lock, la thuc hanh khong an toan theo khuyen cao cua Microsoft, du
KHONG PHAI nguyen nhan chinh cua bug nay - van giu thay doi nay vi dung la rui ro that).

## Bo qua hook chong chup voi process KHONG phai GUI

Hook `CreateWindowExW`/`EnumWindows` (chong chup man hinh) chi duoc gan khi process la app
GUI thuc su - xac dinh bang cach doc `IMAGE_OPTIONAL_HEADER.Subsystem` trong PE header cua
chinh file `.exe` (linker da danh dau san luc build: `/SUBSYSTEM:WINDOWS` hay `/SUBSYSTEM:
CONSOLE`), khong goi API Win32 nao nen an toan trong `DllMain`. Process console/service
(vd `printtest.exe`, cac tool dong lenh) hau nhu khong bao gio tao top-level window that su
can bao ve - bo qua hoan toan de do ton tai nguyen, do rac log, va tranh goi `EnumWindows`
khong can thiet. Phan chan in/clipboard KHONG bi anh huong - van hoat dong binh thuong voi
moi loai process.

## Cau hinh

**Dinh dang GOP, 1 file `dlp_config.txt` DUY NHAT** (khong con `trusted_ips.txt` rieng nua
- xem `hooks/common/unified_config.h`), cong voi nhan ADS (`dlp_label`) rieng tren tung
file (`hooks/common/dlp_label.h`):

```
DIR:C:\duong\dan\thu_muc_bao_ve

IPMODE:WHITELIST          (hoac BLACKLIST, mac dinh WHITELIST neu khong ghi)
IP:8.8.8.8
IP:192.168.1.0/24
IP:ten-mien-nao-do.com    (tu resolve DNS luc nap/nap lai)
```

**Chua co san `dlp_config.txt` that** (khong commit vao git, moi may tu cau hinh rieng) -
copy file mau trong thu muc nay thanh ten that roi dat CUNG THU MUC voi `maindll.dll`:
```powershell
Copy-Item dlp_config.sample.txt bin\dlp_config.txt
```
Khong co `dlp_config.txt` thi dung vung bao ve mac dinh hardcode trong code (chinh thu
muc chua DLL duoc coi la thu muc bao ve), phan IP mac dinh che do WHITELIST, chi tin
loopback/LAN rieng (moi dia chi cong khai khac deu bi coi la "la").

**Tu dong nap lai khi dang chay, KHONG can restart process**: sua `dlp_config.txt` xong,
process da inject DLL se tu phat hien va ap dung trong vong toi da **~30 giay**
(`kConfigCheckIntervalMs` trong `common.cpp`) - khong can lam gi them. Xem thiet ke day
du (ly do, rang buoc, gioi han da chap nhan) trong `hooks/11-reload-config/DESIGN.md` -
thu muc do la noi thiet ke + test RIENG co che nay truoc khi ap dung vao day.

## Build

```powershell
.\build.ps1       # 64-bit -> bin\maindll.dll, bin\printtest.exe, bin\netfiletest.exe,
                  #           bin\copytest.exe, bin\saveastest.exe
.\build-x86.ps1   # 32-bit -> bin.X86\maindll.dll, bin.X86\printtest.exe, bin.X86\netfiletest.exe, bin.X86\withdll.exe
                  #           (chua co copytest/saveastest ban x86 - chi dung de test reload o x64)
```

## Test

- In / clipboard: xem `09-print-clipboard/README.md`, cach test giong het.
- Chup man hinh: mo 1 app (vd Notepad), inject DLL qua `withdll.exe`, roi mo 1 file nam
  trong `dlp_config.txt` (hoac co nhan muc cao) bang chinh app do - cac window **tao SAU
  do** (hop thoai moi, v.v.) se bi chan chup; window tao **truoc khi mo file cam** thi
  khong bi anh huong (xem gioi han o tren). Thu chup bang Win+Shift+S de kiem tra.

- **Network (chan mo file khi ket noi dia chi la)**: dung `test\netfiletest.cpp` (build ra
  `bin\netfiletest.exe`), cung thu muc voi `maindll.dll` sau khi build. Can 1 thu muc con
  bao ve + 2 file trong `bin\` (dinh dang gop, xem `dlp_config.sample.txt` de biet cu phap
  day du):
  ```
  dlp_config.txt       ->  DIR:<duong dan tuyet doi toi bin\protected\>
                            IPMODE:WHITELIST   (co the bo qua dong nay - mac dinh da la WHITELIST)
  protected\secret.txt ->  (noi dung bat ky, vd "noi dung bi mat")
  ```
  Chay qua `cmd /c` (KHONG goi thang tu Git Bash - bash nuot mat co `/d:...` cua `withdll.exe`
  thanh duong dan, lam no bao sai cu phap):
  ```powershell
  cmd /c '..\..\..\Detours\bin.X64\withdll.exe /d:maindll.dll netfiletest.exe 8.8.8.8 53 protected\secret.txt'
  ```
  Ket qua mong doi: `netfiletest.exe` in ra `Khong mo/doc duoc file "protected\secret.txt", error=5`, va
  `hook_log.txt` co dong `BLOCKED NtCreateFile ... secret.txt`.

  **Test process con/chau (ghep nhom cha-con, mo phong Chrome)**: dung mode `spawnchain` -
  process GOC tu ket noi dia chi la, cac process con/chau SAU do (KHONG tu ket noi gi) van
  phai bi chan khi mo file, nho tu tinh ra chung 1 PID goc va doc duoc shared memory chung:
  ```powershell
  cmd /c '..\..\..\Detours\bin.X64\withdll.exe /d:maindll.dll netfiletest.exe spawnchain maindll.dll 8.8.8.8 53 protected\secret.txt 3'
  ```
  (tham so cuoi `3` = do sau chuoi process, co the doi). Ket qua mong doi: dong cuoi cung
  trong output la `[CON] Khong mo/doc duoc file "protected\secret.txt", error=5` - tuc
  process o cap SAU CUNG (khong he tu connect) van bi chan, va `hook_log.txt` co dong
  `BLOCKED NtCreateFile` voi `pid` cua DUNG process cap cuoi do (khac pid cua process goc
  da connect).

  Don file cau hinh/test (`dlp_config.txt`, `protected\`, `hook_log.txt`) trong `bin\` sau
  khi test xong - cac file nay KHONG duoc commit vao git.

- **Tu dong nap lai config (khong restart)**: dung `test\copytest.cpp` (build ra
  `bin\copytest.exe`) hoac `test\saveastest.cpp` (`bin\saveastest.exe`) - ca 2 deu lap lai
  thao tac nhieu lan, cho phep sua `dlp_config.txt` GIUA CHUNG de quan sat hanh vi tu doi
  ma khong can khoi dong lai process:
  ```powershell
  # vi du voi copytest: protected\secret.txt dang bi cam -> DENIED, sua dlp_config.txt
  # giua chung (xoa dong DIR:...\protected\, hoac doi sang thu muc khac) -> vai chuc giay
  # sau tu chuyen sang OK
  cmd /c '..\..\..\Detours\bin.X64\withdll.exe /d:maindll.dll copytest.exe protected\secret.txt dest.txt 1 15'
  ```
  `hook_log.txt` se co dong `RELOAD config - phat hien timestamp doi...` roi
  `RELOAD config - DA AP DUNG: ...` dung luc config duoc ap dung. Xem
  `hooks/11-reload-config/DESIGN.md` de biet chi tiet thiet ke/gioi han cua co che nay.
