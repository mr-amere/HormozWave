#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <string>
#include <functional>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")

namespace lr {

struct SettingsDialogData {
    std::wstring radioFolder;
    std::wstring albumFolder;
    std::wstring defaultCover;
    bool saved = false;
};

inline bool PickFolderDialog(HWND owner, const wchar_t* title, const std::wstring& initial, std::wstring& outPath) {
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg));
    bool ok = false;
    if (SUCCEEDED(hr) && dlg) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(title);
        if (!initial.empty()) {
            IShellItem* initItem = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&initItem))) && initItem) {
                dlg->SetFolder(initItem);
                initItem->Release();
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* res = nullptr;
            if (SUCCEEDED(dlg->GetResult(&res)) && res) {
                PWSTR p = nullptr;
                if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                    outPath = p;
                    CoTaskMemFree(p);
                    ok = true;
                }
                res->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();
    return ok;
}

namespace detail {
    constexpr int IDC_EDIT_RADIO  = 101;
    constexpr int IDC_BTN_RADIO   = 102;
    constexpr int IDC_EDIT_ALBUM  = 103;
    constexpr int IDC_BTN_ALBUM   = 104;
    constexpr int IDC_BTN_SAVE    = 105;
    constexpr int IDC_BTN_CANCEL  = 106;

    static HBRUSH g_bgBrush   = nullptr;
    static HBRUSH g_editBrush = nullptr;
    static HFONT  g_font      = nullptr;
    static HFONT  g_titleFont = nullptr;

    inline LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        SettingsDialogData* data = reinterpret_cast<SettingsDialogData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            data = reinterpret_cast<SettingsDialogData*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));

            g_bgBrush = CreateSolidBrush(RGB(22, 24, 32));
            g_editBrush = CreateSolidBrush(RGB(34, 38, 50));
            g_titleFont = CreateFontW(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            g_font = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

            auto mkCtrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id, HFONT f) {
                HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                         hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
                return c;
            };

            mkCtrl(L"STATIC", L"Hormoz Wave  —  Settings (Ctrl+M)", 0, 20, 16, 480, 26, 0, g_titleFont);
            mkCtrl(L"STATIC", L"Radio Folder (Subfolders = Radio Channels):", 0, 20, 56, 480, 20, 0, g_font);
            mkCtrl(L"EDIT", data->radioFolder.c_str(), ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 20, 78, 390, 26, IDC_EDIT_RADIO, g_font);
            mkCtrl(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 420, 77, 90, 28, IDC_BTN_RADIO, g_font);

            mkCtrl(L"STATIC", L"Albums Folder (Subfolders = Albums in On-Demand):", 0, 20, 118, 480, 20, 0, g_font);
            mkCtrl(L"EDIT", data->albumFolder.c_str(), ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 20, 140, 390, 26, IDC_EDIT_ALBUM, g_font);
            mkCtrl(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 420, 139, 90, 28, IDC_BTN_ALBUM, g_font);

            std::wstring tip = L"Default Cover: " + data->defaultCover + L"  |  Channel/Album Cover: cover.png / cover.jpg";
            mkCtrl(L"STATIC", tip.c_str(), 0, 20, 180, 490, 20, 0, g_font);

            mkCtrl(L"BUTTON", L"Save & Reload", BS_DEFPUSHBUTTON | WS_TABSTOP, 280, 214, 130, 32, IDC_BTN_SAVE, g_font);
            mkCtrl(L"BUTTON", L"Cancel (Esc)", BS_PUSHBUTTON | WS_TABSTOP, 420, 214, 90, 32, IDC_BTN_CANCEL, g_font);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(232, 236, 245));
            SetBkColor(hdc, RGB(22, 24, 32));
            return reinterpret_cast<LRESULT>(g_bgBrush);
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(245, 247, 252));
            SetBkColor(hdc, RGB(34, 38, 50));
            return reinterpret_cast<LRESULT>(g_editBrush);
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDC_BTN_RADIO && data) {
                wchar_t cur[1024] = {};
                GetDlgItemTextW(hwnd, IDC_EDIT_RADIO, cur, 1024);
                std::wstring chosen;
                if (PickFolderDialog(hwnd, L"Select RADIO Music Folder", cur, chosen)) {
                    SetDlgItemTextW(hwnd, IDC_EDIT_RADIO, chosen.c_str());
                }
            } else if (id == IDC_BTN_ALBUM && data) {
                wchar_t cur[1024] = {};
                GetDlgItemTextW(hwnd, IDC_EDIT_ALBUM, cur, 1024);
                std::wstring chosen;
                if (PickFolderDialog(hwnd, L"Select ALBUMS Root Folder", cur, chosen)) {
                    SetDlgItemTextW(hwnd, IDC_EDIT_ALBUM, chosen.c_str());
                }
            } else if (id == IDC_BTN_SAVE && data) {
                wchar_t r[1024] = {}, a[1024] = {};
                GetDlgItemTextW(hwnd, IDC_EDIT_RADIO, r, 1024);
                GetDlgItemTextW(hwnd, IDC_EDIT_ALBUM, a, 1024);
                if (r[0]) data->radioFolder = r;
                if (a[0]) data->albumFolder = a;
                data->saved = true;
                DestroyWindow(hwnd);
            } else if (id == IDC_BTN_CANCEL) {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
            break;
        case WM_DESTROY:
            if (g_bgBrush) { DeleteObject(g_bgBrush); g_bgBrush = nullptr; }
            if (g_editBrush) { DeleteObject(g_editBrush); g_editBrush = nullptr; }
            if (g_font) { DeleteObject(g_font); g_font = nullptr; }
            if (g_titleFont) { DeleteObject(g_titleFont); g_titleFont = nullptr; }
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
} // namespace detail

inline bool ShowSettingsCard(SettingsDialogData& data) {
    const wchar_t* clsName = L"LocalRadioSettingsCardWnd";
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = detail::SettingsWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(22, 24, 32));
    wc.lpszClassName = clsName;
    RegisterClassExW(&wc);

    int w = 536, h = 268;
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);
    int x = (sx - w) / 2;
    int y = (sy - h) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        clsName, L"LocalRadio Settings",
        WS_POPUP | WS_BORDER | WS_VISIBLE,
        x, y, w, h, nullptr, nullptr, wc.hInstance, &data);

    if (!hwnd) return false;
    SetForegroundWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (wc.hbrBackground) DeleteObject(wc.hbrBackground);
    return data.saved;
}

} // namespace lr
