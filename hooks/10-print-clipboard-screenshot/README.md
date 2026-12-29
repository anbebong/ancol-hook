# 10-print-clipboard-screenshot - Gop 09-print-clipboard + 03-screenshot-protection

Tiep tuc huong toi muc tieu "1 DLL lam tat ca" (xem `hooks/MEMORY.md`). `09-print-clipboard`
va `03-screenshot-protection` **van giu nguyen**, khong dong cham - thu muc nay la ban moi,
doc lap, de doi chieu khi can.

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
that, truoc khi dua vao LogLine - xem ham `SafeStringOrAtom` trong `hookdll.cpp`. Da kiem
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

Giong 09/05: doc `dlp_config.txt` + nhan ADS (`dlp_label`), xem
`hooks/common/dlp_config.h` / `hooks/common/dlp_label.h`.

## Build

```powershell
.\build.ps1       # 64-bit -> bin\hookdll.dll, bin\printtest.exe
.\build-x86.ps1   # 32-bit -> bin.X86\hookdll.dll, bin.X86\printtest.exe, bin.X86\withdll.exe
```

## Test

- In / clipboard: xem `09-print-clipboard/README.md`, cach test giong het.
- Chup man hinh: mo 1 app (vd Notepad), inject DLL qua `withdll.exe`, roi mo 1 file nam
  trong `dlp_config.txt` (hoac co nhan muc cao) bang chinh app do - cac window **tao SAU
  do** (hop thoai moi, v.v.) se bi chan chup; window tao **truoc khi mo file cam** thi
  khong bi anh huong (xem gioi han o tren). Thu chup bang Win+Shift+S de kiem tra.
