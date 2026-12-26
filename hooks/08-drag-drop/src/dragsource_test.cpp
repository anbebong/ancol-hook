// App test doc lap, mo phong lai dung CO CHE cua so Explorer liet ke file (ListView) va
// keo-tha ra ngoai, de kiem chung hook DoDragDrop (xem DetourDoDragDrop trong hookdll.cpp)
// MA KHONG CAN dung toi explorer.exe that - an toan hon nhieu vi day la process rieng,
// crash cung khong anh huong gi den he thong.
//
// CO CHE Y HET EXPLORER THAT: ListView control voi style LVS_EX_DOUBLEBUFFER nhan thong
// bao LVN_BEGINDRAG khi nguoi dung nhan chuot trai keo 1 dong - day CHINH LA thoi diem
// explorer.exe that goi DoDragDrop() voi IDataObject chua CF_HDROP cua (cac) file dang
// duoc chon. App nay lam dung y het buoc do.
//
// CACH DUNG: cua so hien danh sach file trong thu muc chua exe nay (gom anpt.txt - file
// cam - va mot vai file thuong khac). Nhan chuot trai vao 1 dong roi keo:
//   - Neu la file thuong: DoDragDrop chay binh thuong, co the keo tha sang 1 cua so
//     Explorer that khac (vd Desktop) de xac nhan van copy/move duoc binh thuong.
//   - Neu la anpt.txt: neu hook DoDragDrop hoat dong dung, thao tac keo bi huy NGAY khi
//     vua nhac chuot (DRAGDROP_S_CANCEL) - con tro KHONG bien thanh bieu tuong "dang keo".
// Chay qua loader.exe voi hookdll.dll:
//   loader.exe /with:hookdll.dll /nowait dragsource_test.exe
// Xem hook_log.txt de thay dong "DoDragDrop CHAN".
#include <windows.h>
#include <commctrl.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>
#include <string>
#include <vector>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "comctl32.lib")

static HWND g_hList;
static HWND g_hEditPath; // thanh dia chi, giong Explorer - go duong dan bat ky vao day
static HWND g_hBtnGo;
static std::vector<std::wstring> g_files; // duong dan day du, 1-1 voi cac dong trong ListView

#define IDC_EDIT_PATH 101
#define IDC_BTN_GO    102

// ---- IDropSource toi thieu, can co de goi DoDragDrop ----
class SimpleDropSource : public IDropSource
{
public:
    SimpleDropSource() : m_ref(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == IID_IUnknown || riid == IID_IDropSource) {
            *ppv = static_cast<IDropSource*>(this);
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
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState) override
    {
        if (fEscapePressed) return DRAGDROP_S_CANCEL;
        if (!(grfKeyState & MK_LBUTTON)) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
private:
    LONG m_ref;
};

// ---- IDataObject toi thieu, chi tra duoc 1 dinh dang CF_HDROP chua 1 file ----
class SimpleFileDataObject : public IDataObject
{
public:
    explicit SimpleFileDataObject(const wchar_t* path) : m_ref(1), m_path(path) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == IID_IUnknown || riid == IID_IDataObject) {
            *ppv = static_cast<IDataObject*>(this);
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
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* pFmt, STGMEDIUM* pStg) override
    {
        if (pFmt->cfFormat != CF_HDROP) return DV_E_FORMATETC;

        size_t pathChars = m_path.size() + 1;
        size_t dropSize = sizeof(DROPFILES) + (pathChars + 1) * sizeof(wchar_t);
        HGLOBAL hGlobal = GlobalAlloc(GHND, dropSize);
        if (!hGlobal) return E_OUTOFMEMORY;

        DROPFILES* df = (DROPFILES*)GlobalLock(hGlobal);
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        wchar_t* dest = (wchar_t*)((BYTE*)df + sizeof(DROPFILES));
        wcscpy_s(dest, pathChars, m_path.c_str());
        dest[pathChars] = L'\0'; // ket thuc danh sach bang 2 null
        GlobalUnlock(hGlobal);

        pStg->tymed = TYMED_HGLOBAL;
        pStg->hGlobal = hGlobal;
        pStg->pUnkForRelease = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* pFmt) override
    {
        return pFmt->cfFormat == CF_HDROP ? S_OK : DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return E_NOTIMPL; }
private:
    LONG m_ref;
    std::wstring m_path;
};

static std::wstring GetExeDir()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(exePath, L'\\');
    return lastSlash ? std::wstring(exePath, lastSlash + 1) : L"";
}

// Dam bao co it nhat anpt.txt (file cam) va 1 file thuong de so sanh, giong 1 thu muc
// Explorer that co sach file cam lan file binh thuong.
static void EnsureSampleFiles(const std::wstring& dir)
{
    std::wstring normal = dir + L"tai_lieu_thuong.txt";
    HANDLE h = CreateFileW(normal.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        const char* content = "File thuong, khong bi cam - keo-tha binh thuong duoc.\r\n";
        DWORD written;
        WriteFile(h, content, (DWORD)strlen(content), &written, nullptr);
        CloseHandle(h);
    }
}

// Liet ke TAT CA file (khong loc duoi) trong thu muc dir - dir la duong dan bat ky nguoi
// dung go vao thanh dia chi, giong het Explorer mo duoc bat ky duong dan nao.
static bool PopulateList(HWND hList, std::wstring dir)
{
    if (!dir.empty() && dir.back() != L'\\') dir += L'\\';

    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return false;

    ListView_DeleteAllItems(hList);
    g_files.clear();

    WIN32_FIND_DATAW fd;
    std::wstring pattern = dir + L"*";
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return true; // thu muc rong - van la duong dan hop le

    int index = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;

        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = index;
        item.pszText = fd.cFileName;
        SendMessageW(hList, LVM_INSERTITEMW, 0, (LPARAM)&item); // xem comment o cot tren
        g_files.push_back(dir + fd.cFileName);
        index++;
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
    return true;
}

static void NavigateToPathInEditBox(HWND hwnd)
{
    wchar_t path[MAX_PATH];
    GetWindowTextW(g_hEditPath, path, MAX_PATH);
    if (!PopulateList(g_hList, path)) {
        MessageBoxW(hwnd, L"Duong dan khong hop le hoac khong phai thu muc.", L"Loi", MB_ICONWARNING);
    }
}

static WNDPROC g_origEditProc;
static HWND g_hMainWnd;

LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
        NavigateToPathInEditBox(g_hMainWnd);
        return 0;
    }
    return CallWindowProcW(g_origEditProc, hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE: {
        HINSTANCE hInst = (HINSTANCE)GetWindowLongPtr(hwnd, GWLP_HINSTANCE);

        g_hMainWnd = hwnd;
        g_hEditPath = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd, (HMENU)IDC_EDIT_PATH, hInst, nullptr);
        g_origEditProc = (WNDPROC)SetWindowLongPtrW(g_hEditPath, GWLP_WNDPROC, (LONG_PTR)EditSubclassProc);
        g_hBtnGo = CreateWindowExW(0, L"BUTTON", L"Mo thu muc",
            WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, hwnd, (HMENU)IDC_BTN_GO, hInst, nullptr);
        g_hList = CreateWindowExW(0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SINGLESEL,
            0, 0, 0, 0, hwnd, nullptr, hInst, nullptr);
        ListView_SetExtendedListViewStyle(g_hList, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
        LVCOLUMNW col = {};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.cx = 460;
        col.pszText = (LPWSTR)L"Ten file (keo dong nay ra ngoai de test)";
        // Dung thang message *W, KHONG dung macro ListView_InsertColumn: macro co the
        // gui LVM_INSERTCOLUMN (khong hau to) khien control doc pszText nhu chuoi ANSI,
        // chi thay dung 1 ky tu dau roi gap byte 0x00 cua wchar_t tuong la ket thuc chuoi.
        SendMessageW(g_hList, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);

        // Mac dinh mo thu muc chua exe nay (co san anpt.txt va 1 file thuong de so sanh),
        // nhung nguoi dung co the go duong dan BAT KY vao thanh dia chi roi nhan "Mo thu
        // muc" / Enter de chuyen qua thu muc do, giong het Explorer that.
        std::wstring dir = GetExeDir();
        EnsureSampleFiles(dir);
        SetWindowTextW(g_hEditPath, dir.c_str());
        PopulateList(g_hList, dir);
        return 0;
    }
    case WM_SIZE: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        const int barH = 28, gap = 4, btnW = 110;
        MoveWindow(g_hEditPath, gap, gap, rc.right - btnW - gap * 3, barH, TRUE);
        MoveWindow(g_hBtnGo, rc.right - btnW - gap, gap, btnW, barH, TRUE);
        MoveWindow(g_hList, 0, barH + gap * 2, rc.right, rc.bottom - barH - gap * 2, TRUE);
        return 0;
    }
    case WM_COMMAND: {
        if (LOWORD(wParam) == IDC_BTN_GO) {
            NavigateToPathInEditBox(hwnd);
            return 0;
        }
        break;
    }
    case WM_NOTIFY: {
        NMHDR* nmhdr = (NMHDR*)lParam;
        if (nmhdr->hwndFrom == g_hList && nmhdr->code == LVN_BEGINDRAG) {
            NMLISTVIEW* nmlv = (NMLISTVIEW*)lParam;
            int iItem = nmlv->iItem;
            if (iItem < 0 || (size_t)iItem >= g_files.size()) return 0;

            // DAY CHINH LA THOI DIEM EXPLORER.EXE THAT GOI DoDragDrop KHI BAT DAU KEO 1
            // FILE TRONG CUA SO CUA NO - mo phong dung buoc nay.
            SimpleFileDataObject* dataObj = new SimpleFileDataObject(g_files[iItem].c_str());
            SimpleDropSource* dropSource = new SimpleDropSource();
            DWORD effect = 0;
            HRESULT hr = DoDragDrop(dataObj, dropSource, DROPEFFECT_COPY | DROPEFFECT_MOVE, &effect);

            wchar_t buf[512];
            swprintf_s(buf, L"Mo phong Explorer - keo-tha file (%s) | DoDragDrop: hr=0x%08X effect=%lu %s",
                g_files[iItem].c_str(), hr, effect,
                hr == DRAGDROP_S_CANCEL ? L"(BI CHAN/HUY)" : (hr == S_OK ? L"(THANH CONG)" : L""));
            SetWindowTextW(hwnd, buf);

            dataObj->Release();
            dropSource->Release();
            return 0;
        }
        break;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"DragSourceTestWnd";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(0, L"DragSourceTestWnd",
        L"Mo phong Explorer - keo 1 dong ra ngoai de test (anpt.txt bi cam)",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 520, 360,
        nullptr, nullptr, hInst, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    OleUninitialize();
    return 0;
}
