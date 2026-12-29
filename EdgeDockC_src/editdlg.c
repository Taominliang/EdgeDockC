/* EdgeDock C 版 —— 就地文本编辑（重命名 / 便签编辑） */
#include "edock.h"
#include <stdio.h>
#include <string.h>

#define IDC_EDIT    1001
#define IDC_OK      1002
#define IDC_CANCEL  1003

#define WM_DLG_DONE (WM_APP + 21)

static wchar_t* g_buf;
static int      g_cap;
static int      g_ok;
static int      g_done;
static int      g_multi;
static HWND     g_wnd, g_edit;
static int      g_cw, g_ch;
static HFONT    g_font;
static WNDPROC  g_edit_old;

static void dlg_finish(int ok)
{
    if (g_done) return;
    if (ok && g_edit && g_buf) {
        GetWindowTextW(g_edit, g_buf, g_cap);
        g_ok = 1;
    }
    g_done = 1;
    DestroyWindow(g_wnd);
}

static LRESULT CALLBACK edit_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_KEYDOWN) {
        if (wp == VK_ESCAPE) { dlg_finish(0); return 0; }
        if (wp == VK_RETURN) {
            int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (!g_multi) { dlg_finish(1); return 0; }
            if (ctrl) { dlg_finish(1); return 0; }
        }
    }
    if (msg == WM_CHAR && wp == 27) return 0;
    return CallWindowProcW(g_edit_old, h, msg, wp, lp);
}

static LRESULT CALLBACK dlg_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        int bw = 84, bh = 27;
        int pad = 10;
        g_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL |
                                 (g_multi ? (ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL) : 0),
                                 pad, pad, g_cw - pad * 2, g_ch - pad * 2 - bh - 10,
                                 h, (HMENU)(INT_PTR)IDC_EDIT, NULL, NULL);
        if (!g_font) {
            g_font = CreateFontW(-(11 * 96 / 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        }
        if (g_font) SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_font, TRUE);
        if (g_buf) SetWindowTextW(g_edit, g_buf);
        SendMessageW(g_edit, EM_SETSEL, (WPARAM)0, (LPARAM)-1);

        HWND ok = CreateWindowExW(0, L"BUTTON", L"确定",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                  g_cw - pad - bw * 2 - 8, g_ch - pad - bh, bw, bh,
                                  h, (HMENU)(INT_PTR)IDC_OK, NULL, NULL);
        HWND cc = CreateWindowExW(0, L"BUTTON", L"取消",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                  g_cw - pad - bw, g_ch - pad - bh, bw, bh,
                                  h, (HMENU)(INT_PTR)IDC_CANCEL, NULL, NULL);
        if (g_font) {
            SendMessageW(ok, WM_SETFONT, (WPARAM)g_font, TRUE);
            SendMessageW(cc, WM_SETFONT, (WPARAM)g_font, TRUE);
        }
        g_edit_old = (WNDPROC)SetWindowLongPtrW(g_edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);
        SetFocus(g_edit);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_OK) { dlg_finish(1); return 0; }
        if (LOWORD(wp) == IDC_CANCEL) { dlg_finish(0); return 0; }
        break;
    case WM_CLOSE:
        dlg_finish(0);
        return 0;
    case WM_DESTROY:
        PostMessageW(h, WM_DLG_DONE, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* 返回 1 保存，0 取消 */
int inline_edit(HWND owner, const wchar_t* title, wchar_t* buf, int cap,
                int multiline, int x, int y, int w, int h)
{
    static int registered;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = dlg_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"EdgeDockEdit";
        RegisterClassExW(&wc);
        registered = 1;
    }

    g_buf = buf;
    g_cap = cap;
    g_ok = 0;
    g_done = 0;
    g_multi = multiline;
    g_cw = w;
    g_ch = h;

    RECT rc = { 0, 0, w, h };
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&rc, st, FALSE);
    int tw = rc.right - rc.left, th = rc.bottom - rc.top;

    /* 保证窗口在屏幕内 */
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (x + tw > sw) x = sw - tw - 4;
    if (y + th > sh) y = sh - th - 4;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    g_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"EdgeDockEdit",
                            title ? title : L"编辑", st,
                            x, y, tw, th, owner, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_wnd) return 0;

    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_edit);

    MSG msg;
    while (!g_done) {
        if (GetMessageW(&msg, NULL, 0, 0) <= 0) break;
        if (msg.message == WM_DLG_DONE) break;
        if (IsDialogMessageW(g_wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    /* 清掉残余的完成消息 */
    MSG peek;
    while (PeekMessageW(&peek, NULL, WM_DLG_DONE, WM_DLG_DONE, PM_REMOVE)) {}

    g_buf = NULL;
    g_edit = NULL;
    g_wnd = NULL;
    return g_ok;
}
