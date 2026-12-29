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
