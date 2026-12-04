# tools

Tập hợp các ví dụ Windows API hooking dùng [Microsoft Detours](https://github.com/microsoft/Detours),
phục vụ mục đích học/nghiên cứu bảo mật trên máy của chính mình (DLL injection, GDI hook, v.v).

## Cấu trúc

```
tools/
├── Detours/          thư viện Detours (submodule/clone của Microsoft), build sẵn cho x64
├── scripts/
│   └── common.ps1    hàm chung cho các build.ps1: tìm vcvars64.bat, đường dẫn Detours
└── hooks/
    ├── 04-clipboard/  ví dụ: chặn paste dữ liệu nhạy cảm sang process khác
    └── 05-printing/   ví dụ: chặn/log lệnh in theo tên tài liệu
```

Mỗi ví dụ trong `hooks/` có cấu trúc giống nhau:

```
<ví dụ>/
├── README.md     mô tả ví dụ, cách test
├── build.ps1     build ra bin/
├── src/          mã nguồn (.cpp)
└── bin/          sinh ra khi build (dll/exe/log/pdf) — KHÔNG commit
```

## Lấy source (bao gồm Detours submodule)

```powershell
git clone --recurse-submodules <url-repo-nay>
# hoặc, nếu đã clone roi:
git submodule update --init --recursive
```

Sau đó build Detours theo hướng dẫn trong `Detours/README.md` (cần `nmake`) để có
`Detours/lib.X64/detours.lib` và `Detours/bin.X64/withdll.exe` — các `build.ps1` trong `hooks/`
cần 2 file này.

## Yêu cầu

- Windows x64
- Visual Studio (2019 hoặc 2022) có component "Desktop development with C++" (cần `cl.exe`, `vcvars64.bat`)
- Detours đã build sẵn tại `Detours/lib.X64/detours.lib` và `Detours/bin.X64/withdll.exe`
  (nếu chưa có, build theo hướng dẫn trong `Detours/README.md`)

## Build nhanh

Mỗi ví dụ build độc lập:

```powershell
cd hooks\05-printing
.\build.ps1
```

Script tự tìm `vcvars64.bat` qua `vswhere`, copy source vào `bin/`, build `hookdll.dll`
(và `printtest.exe` nếu ví dụ có app test riêng) vào đó.

## Chạy thử (inject DLL bằng withdll)

```powershell
cd hooks\05-printing\bin
..\..\..\Detours\bin.X64\withdll.exe /d:hookdll.dll printtest.exe "TenTaiLieu"
```

Xem kết quả trong `bin\hook_log.txt`. Chi tiết từng ví dụ xem README riêng trong thư mục đó.

## Quy ước chung

Xem `hooks/README.md`.
