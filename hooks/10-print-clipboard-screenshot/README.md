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

**Luu y gioi han**: quyet dinh chan chup duoc tinh **tai thoi diem window duoc tao**. Neu
process mo file cam/nhan cao **SAU KHI** window da ton tai roi, window do **khong duoc chan
chup hoi to** (vi `SetWindowDisplayAffinity` chi duoc goi 1 lan luc `CreateWindowExW`, khong
co co che theo doi lai sau nay). Trong thuc te vi du cua `09`/`05`, file nhay cam thuong
duoc mo trong luc app da chay (vua mo cua so chinh, vua mo file) nen van hoat dung voi cac
test da lam; neu can chan hoi to that chat, se can them 1 danh sach window top-level dang
mo de goi lai `SetWindowDisplayAffinity` ngay khi phat hien file cam - chua lam trong ban
nay.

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
