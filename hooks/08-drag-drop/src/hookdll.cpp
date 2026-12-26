// Hook RegisterDragDrop (ole32.dll) de biet CHINH XAC file nao duoc KEO-THA (drag & drop)
// vao mot cua so, VA CHAN duoc neu ten file nam trong danh sach cam - truoc khi app
// kip nhan duoc du lieu file do.
//
// CO CHE: khi mot app mo cua so va muon nhan file keo-tha, no goi RegisterDragDrop(hwnd,
// pDropTarget) de dang ky mot doi tuong COM IDropTarget. Windows se goi nguoc vao
// pDropTarget->DragEnter/DragOver/Drop khi nguoi dung keo/tha file, va dua kem IDataObject
// chua danh sach duong dan file (dinh dang CF_HDROP).
//
// Minh "chen" vao buoc dang ky nay: hook RegisterDragDrop, khi app goi ham nay voi
// pDropTarget that cua no, minh tao mot IDropTarget WRAPPER cua minh, luu lai con tro
// that, roi dang ky WRAPPER thay the. Tu do moi loi goi DragEnter/DragOver/DragLeave/Drop
// deu di qua wrapper truoc:
//   - DragEnter/DragOver: doc duoc danh sach file tu IDataObject, neu trung ten cam thi
//     tra ve DROPEFFECT_NONE (con tro "cam") va KHONG forward cho app that -> nguoi dung
//     thay ngay la khong tha duoc, giao dien bao "khong cho phep".
//   - Drop: neu truoc do da danh dau la file cam, KHONG forward cho app that -> app
//     khong bao gio nhan duoc file.
//   - Neu khong phai file cam: forward binh thuong cho pDropTarget that, app hoat dong
//     nhu khong co gi xay ra.
//
// GIOI HAN:
// - Chi chan duoc keo-tha TU BEN NGOAI vao cua so cua process bi tiem hook (vd keo file
//   tu Explorer vao cua so Telegram). Khong lien quan toi "chon file" qua hop thoai Open
//   File (do la API khac, xem vi du 02-copy-saveas).
// - Da xac nhan bang thuc nghiem: mot so app (vd Notepad++) nhan file keo-tha vao cua so
//   chinh qua co che cu WM_DROPFILES (goi DragQueryFileW) SONG SONG voi IDropTarget (OLE)
//   da hook o tren - chan duoc DragEnter khong co nghia app khong nhan duoc file. Da hook
//   them DragQueryFileW (shellapi) ben duoi de chan ca duong nay.
//
// PHAN MO RONG - CHAN O PHIA NGUON (xem DetourDoDragDrop o duoi):
// Hai phan tren chi chan o PHIA NHAN (app bi inject nhan file keo-tha vao). Muon chan
// o PHIA NGUON - vd chan nguoi dung keo file cam TU Explorer RA cho tro di noi khac
// (sang app khac, sang o dia/thu muc khac) - phai hook DoDragDrop (ham explorer.exe
// goi de bat dau thao tac keo, kem IDataObject chua CF_HDROP).
//
// Da KIEM CHUNG THUC NGHIEM logic chan nay hoat dong dung (xem src/dragsource_test.cpp -
// app gia lap dung co che ListView/LVN_BEGINDRAG + DoDragDrop giong explorer.exe that,
// AN TOAN de test vi la process rieng). CHUA test tren explorer.exe that: day la process
// DUY NHAT chay toan bo shell (taskbar, Start Menu, moi cua so Explorer) cho ca phien
// dang nhap - neu hook loi/crash luc tiem (phai taskkill explorer.exe roi chay lai qua
// loader.exe de inject, vi explorer da chay san tu luc dang nhap, khong "spawn moi"
// duoc nhu cac vi du khac), toan bo shell co the sap, mat taskbar, phai dang xuat/khoi
// dong lai moi phuc hoi. CHI test tren explorer.exe that trong may ao/snapshot co the
// rollback, KHONG test tren may that dang dung (xem README.md).
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <detours.h>
#include <cstdio>
#include <cstdarg>
#include <locale.h>
#include <vector>
#include <string>
#include "../../common/dlp_config.h"
#pragma comment(lib, "ole32.lib")

extern "C" __declspec(dllexport) void DummyExport() {}

static CRITICAL_SECTION g_cs;
static __declspec(thread) bool t_inLog = false;
static wchar_t g_logPath[MAX_PATH] = {0};
static wchar_t g_processName[MAX_PATH] = {0}; // ten file .exe cua process bi inject, vd "explorer.exe"

static void InitProcessName()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const wchar_t* base = wcsrchr(exePath, L'\\');
    wcscpy_s(g_processName, base ? base + 1 : exePath);
}

// Cau hinh ten file can bao ve - doc tu "dlp_config.txt" (cung thu muc voi hookdll.dll,
// xem hooks/common/dlp_config.h, rule FILENAME:). Neu khong co file cau hinh, fallback
// ve danh sach mac dinh CU (giu hanh vi cu, van chay duoc ngay ca khi chua cau hinh gi).
static dlp::Config g_cfg;

static void InitLogPath(HMODULE hModule)
{
    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(dllPath, L'\\');
    if (!lastSlash) {
        wcscpy_s(g_logPath, MAX_PATH, L"hook_log.txt");
        return;
    }

    wchar_t dllDir[MAX_PATH];
    size_t dirLen = lastSlash - dllPath + 1;
    wcsncpy_s(dllDir, MAX_PATH, dllPath, dirLen);
    wcsncpy_s(g_logPath, MAX_PATH, dllPath, dirLen);
    wcscat_s(g_logPath, MAX_PATH, L"hook_log.txt");

    if (!dlp::LoadConfig(dllDir, g_cfg)) {
        g_cfg.filenames.push_back(L"anpt.txt");
        g_cfg.filenames.push_back(L"confidential.docx");
    }
}

static void LogLine(const wchar_t* fmt, ...)
{
    if (t_inLog) return;
    t_inLog = true;
    EnterCriticalSection(&g_cs);
    FILE* f = _wfopen(g_logPath, L"a");
    if (f) {
        SYSTEMTIME st; GetLocalTime(&st);
        // Ghi them ten process (vd "explorer.exe") truoc pid - chi co pid thi khong biet
        // dong log nay la cua app nao khi may dang chay nhieu process cung luc.
        fwprintf(f, L"[%02d:%02d:%02d.%03d] [%s] ", st.wHour, st.wMinute, st.wSecond,
                 st.wMilliseconds, g_processName[0] ? g_processName : L"?");
        va_list args;
        va_start(args, fmt);
        vfwprintf(f, fmt, args);
        va_end(args);
        fclose(f);
    }
    LeaveCriticalSection(&g_cs);
    t_inLog = false;
}

// Ten file (khong phan biet hoa/thuong, so sanh theo basename) bi cam KEO-THA vao app -
// doc tu g_cfg (xem InitLogPath), dung thang dlp::MatchesForbiddenFileName.
static bool IsForbiddenFileName(const wchar_t* fileName)
{
    return dlp::MatchesForbiddenFileName(g_cfg, fileName);
}

// Con tro ham goc cua DragQueryFileW (Detours cap nhat thanh trampoline sau khi attach o
// duoi). Khai bao som vi DataObjectHasForbiddenFile can dung ban GOC, KHONG dung thang
// ten ham DragQueryFileW: ham nay cung bi hook ben duoi, neu goi thang se tu bat vao hook
// cua chinh minh (vd khi ca 2 hook cung chay trong 1 process nhu dragsource_test.exe) -
// khien ham nay luon thay "khong co file cam" sai be bet.
static UINT (WINAPI *TrueDragQueryFileW)(HDROP, UINT, LPWSTR, UINT) = DragQueryFileW;

// Doc danh sach duong dan file tu IDataObject (dinh dang CF_HDROP), tra ve true neu
// trong do co it nhat 1 file nam trong danh sach cam.
static bool DataObjectHasForbiddenFile(IDataObject* pDataObj, std::vector<std::wstring>* outNames = nullptr)
{
    if (!pDataObj) return false;

    FORMATETC fmt = { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM stg;
    if (FAILED(pDataObj->GetData(&fmt, &stg))) return false;

    HDROP hDrop = (HDROP)stg.hGlobal;
    bool found = false;
    UINT count = TrueDragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; i++) {
        wchar_t path[MAX_PATH];
        if (TrueDragQueryFileW(hDrop, i, path, MAX_PATH)) {
            const wchar_t* base = wcsrchr(path, L'\\');
            base = base ? base + 1 : path;
            if (outNames) outNames->push_back(path);
            if (IsForbiddenFileName(base)) found = true;
        }
    }
    ReleaseStgMedium(&stg);
    return found;
}

// ---- IDropTarget wrapper: forward moi thu cho target that, tru khi phat hien file cam ----
class DropTargetProxy : public IDropTarget
{
public:
    DropTargetProxy(IDropTarget* pReal) : m_ref(1), m_real(pReal), m_blocking(false)
    {
        m_real->AddRef();
    }

    ~DropTargetProxy()
    {
        m_real->Release();
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return r;
    }

    // IDropTarget
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* pDataObj, DWORD grfKeyState,
        POINTL pt, DWORD* pdwEffect) override
    {
        std::vector<std::wstring> names;
        m_blocking = DataObjectHasForbiddenFile(pDataObj, &names);

        if (m_blocking) {
            for (auto& n : names) LogLine(L"DragEnter CHAN - file cam duoc keo toi: \"%s\" pid=%lu\n", n.c_str(), GetCurrentProcessId());
            *pdwEffect = DROPEFFECT_NONE;
            return S_OK; // KHONG forward cho target that - app khong biet gi ve thao tac nay
        }

        for (auto& n : names) LogLine(L"DragEnter OK - file: \"%s\" pid=%lu\n", n.c_str(), GetCurrentProcessId());
        return m_real->DragEnter(pDataObj, grfKeyState, pt, pdwEffect);
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override
    {
        if (m_blocking) {
            *pdwEffect = DROPEFFECT_NONE;
            return S_OK;
        }
        return m_real->DragOver(grfKeyState, pt, pdwEffect);
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        bool wasBlocking = m_blocking;
        m_blocking = false;
        if (wasBlocking) return S_OK;
        return m_real->DragLeave();
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override
    {
        if (m_blocking) {
            LogLine(L"Drop CHAN - khong forward du lieu file cam cho app pid=%lu\n", GetCurrentProcessId());
            m_blocking = false;
            *pdwEffect = DROPEFFECT_NONE;
            return S_OK; // app khong bao gio nhan duoc file nay
        }
        LogLine(L"Drop OK pid=%lu\n", GetCurrentProcessId());
        return m_real->Drop(pDataObj, grfKeyState, pt, pdwEffect);
    }

private:
    LONG m_ref;
    IDropTarget* m_real;
    bool m_blocking;
};

// --- Hook DragQueryFileW: chan duong WM_DROPFILES kieu cu. Da xac nhan bang thuc
// nghiem (hook quan sat) rang Notepad++ nhan file keo-tha vao cua so chinh qua
// WM_DROPFILES + DragQueryFileW, SONG SONG voi IDropTarget (OLE) da hook o tren -
// chan duoc DragEnter khong co nghia app khong nhan duoc file, vi no co duong rieng
// nay. Tra ve 0 (rong) cho ten file cam de app khong biet duong dan that, khong mo
// duoc file. (TrueDragQueryFileW da khai bao o tren, canh DataObjectHasForbiddenFile.)
UINT WINAPI DetourDragQueryFileW(HDROP hDrop, UINT iFile, LPWSTR lpszFile, UINT cch)
{
    UINT ret = TrueDragQueryFileW(hDrop, iFile, lpszFile, cch);
    if (lpszFile && iFile != 0xFFFFFFFF && ret > 0) {
        const wchar_t* base = wcsrchr(lpszFile, L'\\');
        base = base ? base + 1 : lpszFile;
        if (IsForbiddenFileName(base)) {
            LogLine(L"DragQueryFileW CHAN - file cam: \"%s\" pid=%lu\n", lpszFile, GetCurrentProcessId());
            lpszFile[0] = L'\0';
            return 0;
        }
        LogLine(L"DragQueryFileW goi - file: \"%s\" pid=%lu\n", lpszFile, GetCurrentProcessId());
    }
    return ret;
}

// --- Hook DoDragDrop (ole32.dll) - CHAN O PHIA NGUON, danh cho explorer.exe. ---
// CHUA KIEM CHUNG THUC NGHIEM - xem canh bao o dau file. Explorer goi ham nay (qua
// SHDoDragDrop, roi SHDoDragDrop goi thang DoDragDrop) de BAT DAU mot thao tac keo-tha,
// truyen vao pDataObj chua danh sach file dang duoc keo (dinh dang CF_HDROP, giong het
// IDataObject ben phia nhan o tren). Chan ngay tai day nghia la thao tac keo khong bao
// gio bat dau duoc - con tro chuot se khong bien thanh "dang keo" - nguoi dung khong the
// keo file cam ra khoi cua so Explorer di bat ky dau (app khac, o dia khac, thu muc khac).
static HRESULT (WINAPI *TrueDoDragDrop)(IDataObject*, IDropSource*, DWORD, DWORD*) = DoDragDrop;

HRESULT WINAPI DetourDoDragDrop(IDataObject* pDataObj, IDropSource* pDropSource,
    DWORD dwOKEffects, DWORD* pdwEffect)
{
    std::vector<std::wstring> names;
    if (DataObjectHasForbiddenFile(pDataObj, &names)) {
        for (auto& n : names) LogLine(L"DoDragDrop CHAN - khong cho keo file cam ra khoi nguon: \"%s\" pid=%lu\n", n.c_str(), GetCurrentProcessId());
        if (pdwEffect) *pdwEffect = DROPEFFECT_NONE;
        return DRAGDROP_S_CANCEL; // khong goi ham that - thao tac keo khong he bat dau
    }
    return TrueDoDragDrop(pDataObj, pDropSource, dwOKEffects, pdwEffect);
}

static HRESULT (WINAPI *TrueRegisterDragDrop)(HWND, IDropTarget*) = RegisterDragDrop;

HRESULT WINAPI DetourRegisterDragDrop(HWND hwnd, IDropTarget* pDropTarget)
{
    if (!pDropTarget) return TrueRegisterDragDrop(hwnd, pDropTarget);

    LogLine(L"RegisterDragDrop hwnd=0x%p - thay the bang proxy IDropTarget, pid=%lu\n",
             hwnd, GetCurrentProcessId());

    DropTargetProxy* proxy = new DropTargetProxy(pDropTarget);
    return TrueRegisterDragDrop(hwnd, proxy);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        InitProcessName();
        InitLogPath(hModule);
        InitializeCriticalSection(&g_cs);
        setlocale(LC_ALL, ".UTF8");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(&(PVOID&)TrueRegisterDragDrop, DetourRegisterDragDrop);
        DetourAttach(&(PVOID&)TrueDragQueryFileW, DetourDragQueryFileW);
        DetourAttach(&(PVOID&)TrueDoDragDrop, DetourDoDragDrop);
        DetourTransactionCommit();
        LogLine(L"=== attached, pid=%lu ===\n", GetCurrentProcessId());
    } else if (reason == DLL_PROCESS_DETACH) {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)TrueRegisterDragDrop, DetourRegisterDragDrop);
        DetourDetach(&(PVOID&)TrueDragQueryFileW, DetourDragQueryFileW);
        DetourDetach(&(PVOID&)TrueDoDragDrop, DetourDoDragDrop);
        DetourTransactionCommit();
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
