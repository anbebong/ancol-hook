# 09-print-clipboard - Ban gop 05-printing + 04-clipboard

Buoc dau tien huong toi muc tieu dai han: 1 DLL duy nhat lam tat ca (xem
`hooks/MEMORY.md`). `05-printing` va `04-clipboard` **van giu nguyen**, khong dong cham -
thu muc nay la ban moi, doc lap, de doi chieu khi can.

## Thay doi so voi 2 ban goc

- Logic theo doi "file cam dang mo" (hook `NtCreateFile`, doc `dlp_config.txt` +
  `dlp_label` ADS, loc theo `DesiredAccess` de tranh Word tu "cham" file trong Recent
  Files gay chan nham) **lay nguyen tu `05-printing`** - robust hon nhieu so voi cach cu
  cua `04-clipboard` (hardcode ten file `"text.txt"`, chi hook `CreateFileW`).
- Ca 2 nhom hook (in + clipboard) **dung chung 1 cap co sticky**
  (`g_everOpenedForbidden` / `g_everOpenedHighLabel`) qua ham `IsProcessRestricted()` -
  mot process da "nhiem" vi mo file cam thi vua bi chan in, vua bi chan copy/paste, thay
  vi 2 co che theo doi rieng biet nhu truoc.
- Co che **shared memory lien-process** cua `04-clipboard`
  (`CreateFileMappingW("ClipGuardSharedState_v1")`) **duoc giu lai nguyen** - day la tinh
  nang `05-printing` khong co (in chi can biet trong CHINH process dang in, nhung paste
  can biet "clipboard dang bi process KHAC gioi han hay khong" vi copy/paste la 2 process
  khac nhau).
- Co che cu cua clipboard tu "go gioi han" khi mo 1 tai lieu khac (doan qua duoi file)
  **KHONG con** - gio dung chung sticky-mai-mai cua 05-printing (don gian hoa, danh doi
  lay tinh nhat quan giua in va clipboard).

## Cau hinh

Giong 05-printing: doc `dlp_config.txt` + nhan ADS (`dlp_label`), xem
`hooks/common/dlp_config.h` / `hooks/common/dlp_label.h`.

## Build

```
.\build.ps1       # 64-bit -> bin\hookdll.dll, bin\printtest.exe
.\build-x86.ps1   # 32-bit -> bin.X86\hookdll.dll, bin.X86\printtest.exe, bin.X86\withdll.exe
```

## Test

- In: dung `printtest.exe` giong 05-printing (xem `05-printing/README.md`), hoac inject
  vao app that (Word...) qua `withdll.exe`.
- Clipboard: mo 2 Notepad (hoac Notepad + Word), inject DLL vao ca 2 qua `withdll.exe`,
  mo file nam trong `dlp_config.txt`/co nhan muc cao o 1 trong 2 process, thu copy/paste
  giua chung - process "sach" phai bi chan paste tu process "nhiem".
