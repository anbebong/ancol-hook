# Thiet ke: tu dong nap lai (reload) dlp_config.txt khi dang chay, khong can restart process

Ghi lai THIET KE da thong nhat qua trao doi (BAN RUT GON, thay the ban 2-lan-check truoc
do). Implement o src/hookdll.cpp + src/filetest.cpp trong cung thu muc nay, test rieng o
day TRUOC khi ap dung vao all-in-one.

## Bai toan

Hien tai moi hook (01../all-in-one) chi doc `dlp_config.txt`/`trusted_ips.txt` DUNG 1 LAN
luc `DLL_PROCESS_ATTACH`. Sua file cau hinh xong, process dang chay (da inject DLL roi)
KHONG biet gi - phai restart moi ap dung. Muc tieu: cho phep ap dung cau hinh moi ma KHONG
restart process, KHONG can realtime (cham vai chuc giay la chap nhan duoc).

## Cac rang buoc da thong nhat (quan trong, dung quen)

1. **KHONG tao thread moi trong DLL** - moi viec kiem tra/nap lai chay LUOI (lazy) tren
   chinh thread cua cac hook co san (vd NtCreateFile), khong tao thread nen rieng.
2. **KHONG duoc `Sleep()`/block ben trong 1 lan goi hook** - hook co the dang chay tren
   thread chinh/UI thread cua app that.
3. **Viec sua file cau hinh gio da duoc gioi han, KHONG con ai cung sua tuy y duoc nua**
   (quyet dinh moi, thay the cho ban truoc) - nho vay KHONG can "cho on dinh 2 lan check"
   de phong doc trung file dang ghi do nua: tin tuong vao buoc kiem tra NOI DUNG sau khi
   doc (xem phan "Kiem tra sau khi parse") thay vi dua vao thoi gian cho.
4. **KHONG dung checksum/so sanh % thay doi hay bat ky heuristic phuc tap nao khac** - qua
   nang, khong can thiet. Kiem tra duy nhat: `LoadConfig()` co tra ve it nhat 1 rule hop le
   hay khong (dung lai ham co san trong dlp_config.h, khong tu che them).
5. Moi bien global lien quan (con tro cau hinh, lock, timestamp) la **rieng cho TUNG
   process** bi inject - khong chia se giua cac process (khac voi co che shared-memory
   "ghep nhom cha-con" cua network_guard, cai do BAT BUOC phai chia se qua nhieu process).

## Doi tuong du lieu

```cpp
static Config* volatile g_cfgPtr;   // config DANG DUNG
static SRWLOCK g_cfgLock;           // bao ve g_cfgPtr luc doc/doi

static volatile LONG64 g_lastCheckTick; // GetTickCount64() cua lan check GAN NHAT (gate CAS)
static FILETIME g_lastKnownWriteTime;   // thoi diem sua cua file UNG VOI g_cfgPtr dang dung
```

`N` (nguong toi thieu giua 2 lan check, KHONG phai dong ho tu chay - xem giai thich o
duoi) - o ban test nay dat NGAN (5 giay) de test nhanh, se chinh lai khi ap dung vao
all-in-one (vd 30-60s).

## Luong xu ly (BAN RUT GON - 1 lan check, khong cho xac nhan on dinh lan 2)

Chay o DAU moi lan hook duoc goi (vd NtCreateFile), TRUOC khi kiem tra hanh dong that:

```
1. GATE (CAS) - chi 1 thread duoc "thang" moi N giay:
   now = GetTickCount64()
   last = g_lastCheckTick
   neu (now - last < N*1000): BO QUA, dung g_cfgPtr hien tai cho hanh dong dang xu ly.
   neu (now - last >= N*1000):
       thang = InterlockedCompareExchange64(&g_lastCheckTick, now, last) == last
       neu KHONG thang -> BO QUA (thread khac vua thang truoc)
       neu THANG -> sang buoc 2 (chi thread nay lam tiep trong N giay nay)

2. ftNow = GetFileAttributesExW(dlp_config.txt).ftLastWriteTime
   That bai (vd file bi xoa) -> giu nguyen g_cfgPtr cu, log canh bao, dung lai.

3. So ftNow voi g_lastKnownWriteTime:
   giong het -> khong co gi doi, dung lai, dung g_cfgPtr hien tai.
   khac -> CO THAY DOI -> doc + LoadConfig() NGAY (khong cho them lan check nao nua).

4. KIEM TRA SAU KHI PARSE (day la diem tua an toan duy nhat, thay cho "cho on dinh"):
   fresh = Config moi (cap phat heap, doc lap, chua dung g_cfgPtr)
   ok = dlp::LoadConfig(..., *fresh)   // tra ve false neu khong mo duoc file HOAC 0 rule
   neu ok == false VA g_cfgPtr hien tai dang co >=1 rule:
       -> HUY lan reload nay, giu nguyen g_cfgPtr cu, log canh bao "config moi khong hop
          le/rong - giu cau hinh cu"
       -> VAN cap nhat g_lastKnownWriteTime = ftNow (de KHONG lap lai canh bao nay moi lan
          check tiep theo neu khong ai sua file them - chi canh bao LAI khi file DOI tiep)
       -> delete fresh, dung lai.
   nguoc lai (ok == true, co it nhat 1 rule - hoac dung la rong nhung chap nhan duoc, xem
   "gioi han" o duoi) -> sang buoc 5.

5. AP DUNG (SRWLock Exclusive - lan DUY NHAT ghi g_cfgPtr tu sau DllMain):
   AcquireSRWLockExclusive(&g_cfgLock)
   old = g_cfgPtr
   g_cfgPtr = fresh
   g_lastKnownWriteTime = ftNow
   ReleaseSRWLockExclusive(&g_cfgLock)
   delete old   // AN TOAN xoa NGAY - Exclusive lock dam bao khong con ai dang doc old
   log "DA AP DUNG cau hinh moi: N file, N dir..."

6. (Hanh dong hook that su, vd DetourNtCreateFile kiem tra duong dan co bi cam khong):
   AcquireSRWLockShared(&g_cfgLock)
   cfg = g_cfgPtr   // doc DUNG 1 LAN, dung bien cuc bo nay cho het ham
   ... dlp::IsForbiddenPath(*cfg, ...) ...
   ReleaseSRWLockShared(&g_cfgLock)
```

## Vi sao bo duoc "cho on dinh 2 lan" ma van an toan

- Rui ro goc ("doc trung luc file dang ghi do, duoc 1 phan noi dung") chi dang ke khi BAT
  KY AI cung sua file tuy y, bang bat ky cach ghi nao. Vi viec sua gio da bi gioi han (rang
  buoc 3), rui ro nay giam han - CHAP NHAN con lai 1 xac suat nho, khong con can thiet ke
  rieng de triet tieu hoan toan.
- Buoc 4 (kiem tra sau parse) bat duoc dung 1 loai loi: file khong doc duoc / parse ra
  HOAN TOAN RONG trong khi truoc do co rule - day la dau hieu ro nhat cua "doc hong".
  KHONG bat duoc truong hop "doc duoc 1 PHAN rule dung" (vd mat 1-2 dong giua file do ghi
  do) - day la GIOI HAN DA CHAP NHAN (xem duoi), doi lay thiet ke don gian, do tre chi con
  ~N giay thay vi ~2N giay.
- `LoadConfig()` ban than parser nay ("dlp_config.h") da duoc thiet ke "bo qua lang le dong
  khong nhan dien duoc" (khong coi la loi cu phap) - nen "kiem tra cu phap" theo nghia chat
  khong ap dung duoc cho format nay; kiem tra kha thi DUY NHAT la ket qua tra ve cua
  `LoadConfig()` (co/khong co rule hop le), dung dung cai co san, khong tu them logic moi.

## Gioi han/danh doi da chap nhan (ban rut gon)

- Do tre toi da **~N giay** (1 chu ky, khong phai 2) tu luc sua xong file toi luc ap dung.
- Neu cong cu sua file ghi KHONG nguyen tu (ghi de truc tiep, khong qua file tam + rename)
  thi VAN CON (hiem) kha nang doc trung luc ghi do, nhan duoc 1 TAP CON rule dung (khong
  rong hoan toan) -> se bi ap dung nham nhu la cau hinh that, du thieu mot vai dong. Neu
  muon loai bo hoan toan rui ro nay: bat cong cu sua file ghi theo kieu "ghi ra file tam +
  `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` doi ten de vao" (thao tac nguyen tu o tang
  filesystem) - KHONG bat buoc phai lam ngay, chi ghi lai o day de nho neu sau nay thay can.
- Khong phan biet duoc "config moi RONG vi loi" voi "admin CO Y xoa het rule that" trong
  truong hop file DANG RONG tu truoc (0 rule ca truoc va sau) - nhung day la truong hop vo
  hai (khong co gi de mat).
- Neu process HOAN TOAN dung im (khong hook nao duoc goi) thi khong reload - nhung luc do
  cung khong co hanh dong nao can quyet dinh chan/khong chan, nen khong gay hau qua thuc te.

## Y nghia cua N (vd 5s/30s/60s) - nhac lai de khong hieu nham

N KHONG PHAI dong ho tu dem lap lai, KHONG co thread/timer nao dung rieng cho no. No chi
la 1 **nguong so sanh**: moi lan hook duoc goi, code tinh "da troi qua bao lau ke tu lan
check gan nhat", neu CHUA DU N giay thi bo qua (cuc re, 1 phep tru + so sanh), neu DA DU
thi lan goi hook DO (bat ky cai nao tinh co la lan dau tien sau khi du N giay) moi duoc di
lam viec kiem tra that (buoc 2-5 o tren). N lon hon -> it goi `GetFileAttributesExW` hon
theo thoi gian (do tre ap dung cung tang theo, nhung voi ban rut gon chi con ~N chu khong
con ~2N). N nho hon -> nguoc lai.

## Ke hoach test (TRUOC khi ap dung vao all-in-one)

1. Tao `dlp_config.txt` voi `FILE:secret.txt`, tao `secret.txt`.
2. Chay `filetest.exe` lap lai mo `secret.txt` moi vai giay (dong vai "nhip tim" kich hoat
   hook) - ky vong BLOCKED ngay tu dau.
3. Giua luc dang chay, sua `dlp_config.txt` - doi sang bao ve file KHAC (khong con
   `secret.txt`), luu lai - KHONG duoc de rong hoan toan (se bi buoc 4 tu choi, dung y).
4. Quan sat `hook_log.txt`: ky vong sau khoang **~N giay** (khong con ~2N nhu ban truoc) se
   thay "DA AP DUNG cau hinh moi", va cac lan mo `secret.txt` sau do phai THANH CONG.
5. Test them: sua config ve RONG HOAN TOAN trong khi dang co rule -> ky vong log "config
   moi khong hop le/rong - giu cau hinh cu", file van tiep tuc bi chan nhu cu (khong ap
   dung ban rong).
6. (Khong bat buoc) stress test nhieu process/thread dong thoi.

## Cap nhat: gop dlp_config.txt + trusted_ips.txt thanh 1 dinh dang DUY NHAT

Quyet dinh moi (thay vi giu 2 file/2 co che reload rieng): gop ca rule file-bao-ve VA
rule ip-tin-cay vao CUNG 1 file `dlp_config.txt`, dinh dang moi trong
`src/unified_config.h` (file MOI, RIENG cho 11-reload-config/all-in-one, KHONG sua
`common/dlp_config.h` dung chung voi 01-10):

```
FILE:C:\secret\abc.txt
DIR:C:\secret\
KEYWORD:mat khau
FILENAME:bimat

IPMODE:WHITELIST      (hoac BLACKLIST, mac dinh WHITELIST neu khong ghi)
IP:8.8.8.8
IP:192.168.1.0/24
```

`UnifiedConfig` = `{ dlp::Config file; bool ipBlacklist; vector<string> ips; vector<CidrEntry> cidrs; }`
- Tai su dung NGUYEN VEN `dlp::Config` + `dlp::IsForbiddenPath`/`NormalizeAbsolutePath` cho
  phan file (khong viet lai logic da test).
- Phan ip MOI, don gian hoa so voi `trusted_ips.txt` goc: CHUA ho tro ten mien (resolve
  DNS) - chi IP/CIDR truc tiep, de giu pham vi test gon.
- `LoadUnified()` doc 1 lan, dispatch tung dong vao 1 trong 2 phan, tra ve true neu co
  >=1 rule hop le O BAT KY PHAN NAO (giong dung quy uoc `any` cua `LoadConfig` goc).
- Co che reload (gate CAS, so timestamp, parse, kiem tra rong, SRWLock swap) GIU NGUYEN
  100% nhu ban rut gon o tren - chi doi kieu du lieu tu `dlp::Config` sang `UnifiedConfig`.

Da test lai toan bo (file `bin/dlp_config.txt` co ca FILE: va IPMODE:/IP:):
- Parse dung dong thoi ca 2 phan (vd "1 file, 1 ip, 1 cidr (mode=WHITELIST)").
- Sua DONG THOI ca file-rule lan ip-rule -> 1 lan reload DUY NHAT ap dung ca 2 thay doi
  cung luc, dung ~N giay, khong crash.
- Sua ve RONG HOAN TOAN (ca 2 phan) trong khi dang co rule -> van bi tu choi dung nhu cu.

## Cac buoc tiep theo

1. Da hoan tat: `src/hookdll.cpp` dung `ucfg::UnifiedConfig` (1-lan-check, gop file+ip).
2. Da test lai toan bo, dung ky vong (xem phan tren).
3. Khi can ap dung vao `hooks/all-in-one`: thay `dlp::Config g_cfg` + `network_guard`'s
   rieng `g_listIps/g_listCidrs/g_mode` bang 1 `UnifiedConfig` DUY NHAT + co che reload
   nay; `network_guard.cpp` doc ip-rule tu do thay vi tu doc `trusted_ips.txt` rieng.
