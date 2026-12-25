#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <shellapi.h>
#include <dwmapi.h>

#define WM_TRAY (WM_APP + 1)
static NOTIFYICONDATAW tray;
static UINT taskbarCreated;

static HWND list, slider, button, target;
static LONG_PTR oldStyle;
static BOOL wasTop;
static HWND cropFor, mainWnd;
static RECT crop, box;
static POINT anchor;
static BOOL dragging;

static HWND mirror;
static HTHUMBNAIL thumb;
static RECT place;   /* where the box was drawn, in screen pixels */

/* Our own click-through window showing a live copy of the boxed area. */
static BOOL openMirror(HWND src) {
    int w = crop.right - crop.left, h = crop.bottom - crop.top;
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
    mirror = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"OverlayMirror", L"", WS_POPUP, place.left, place.top, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    SetThreadDpiAwarenessContext(old);
    if (!mirror) return FALSE;
    DWM_THUMBNAIL_PROPERTIES p = {0};
    p.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    p.rcSource = crop;
    SetRect(&p.rcDestination, 0, 0, w, h);
    p.fVisible = TRUE;
    p.fSourceClientAreaOnly = TRUE;
    if (FAILED(DwmRegisterThumbnail(mirror, src, &thumb)) || FAILED(DwmUpdateThumbnailProperties(thumb, &p))) {
        DestroyWindow(mirror);
        mirror = NULL;
        return FALSE;
    }
    ShowWindow(mirror, SW_SHOWNOACTIVATE);
    return TRUE;
}

static BOOL CALLBACK addWindow(HWND w, LPARAM self) {
    wchar_t t[256], cls[64];
    if (w == (HWND)self || !IsWindowVisible(w) || !GetWindowTextW(w, t, 256)) return TRUE;
    GetClassNameW(w, cls, 64);
    if (!lstrcmpW(cls, L"Progman")) return TRUE;
    int i = (int)SendMessageW(list, CB_ADDSTRING, 0, (LPARAM)t);
    SendMessageW(list, CB_SETITEMDATA, i, (LPARAM)w);
    return TRUE;
}

static void setAlpha(void) {
    int p = (int)SendMessageW(slider, SBM_GETPOS, 0, 0);
    if (target) SetLayeredWindowAttributes(mirror ? mirror : target, 0, (BYTE)(p * 255 / 100), LWA_ALPHA);
}

static void stop(void) {
    if (mirror) {
        DwmUnregisterThumbnail(thumb);
        DestroyWindow(mirror);
        mirror = NULL;
    } else if (target && IsWindow(target)) {
        SetLayeredWindowAttributes(target, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(target, GWL_EXSTYLE, oldStyle);
        if (!wasTop) SetWindowPos(target, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    target = NULL;
    SetWindowTextW(button, L"Start overlay");
}

static void start(HWND self) {
    int i = (int)SendMessageW(list, CB_GETCURSEL, 0, 0);
    HWND w = i < 0 ? NULL : (HWND)SendMessageW(list, CB_GETITEMDATA, i, 0);
    if (!w || !IsWindow(w)) {
        MessageBoxW(self, L"Pick your video window from the list first.", L"Overlay", MB_OK);
        return;
    }
    if (w == cropFor) {
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        if (!openMirror(w)) { MessageBoxW(self, L"Could not copy that window.", L"Overlay", MB_OK); return; }
        target = w;
        setAlpha();
        SetWindowTextW(button, L"Stop overlay");
        return;
    }
    oldStyle = GetWindowLongPtrW(w, GWL_EXSTYLE);
    wasTop = (oldStyle & WS_EX_TOPMOST) != 0;
    SetLastError(0);
    if (!SetWindowLongPtrW(w, GWL_EXSTYLE, oldStyle | WS_EX_LAYERED | WS_EX_TRANSPARENT) && GetLastError()) {
        MessageBoxW(self, L"Windows blocked it. Try running this as administrator.", L"Overlay", MB_OK);
        return;
    }
    target = w;
    setAlpha();
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowTextW(button, L"Stop overlay");
}

/* Dimmed full-screen layer where the user drags a box. */
static LRESULT CALLBACK selectProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    switch (m) {
    case WM_LBUTTONDOWN:
        anchor = p;
        SetRectEmpty(&box);
        dragging = TRUE;
        SetCapture(h);
        return 0;
    case WM_MOUSEMOVE:
        if (dragging) {
            SetRect(&box, min(anchor.x, p.x), min(anchor.y, p.y), max(anchor.x, p.x), max(anchor.y, p.y));
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    case WM_LBUTTONUP: {
        if (!dragging) return 0;
        dragging = FALSE;
        ReleaseCapture();
        RECT r = box, win, hit;
        MapWindowPoints(h, NULL, (POINT *)&r, 2);
        DestroyWindow(h);
        if (cropFor && GetWindowRect(cropFor, &win) && IntersectRect(&hit, &r, &win)
            && hit.right - hit.left > 30 && hit.bottom - hit.top > 30) {
            place = hit;
            POINT origin = {0, 0};
            ClientToScreen(cropFor, &origin);
            OffsetRect(&hit, -origin.x, -origin.y);
            crop = hit;
            start(mainWnd);
        } else {
            cropFor = NULL;
            ShowWindow(mainWnd, SW_SHOW);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { cropFor = NULL; dragging = FALSE; DestroyWindow(h); ShowWindow(mainWnd, SW_SHOW); }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FrameRect(dc, &box, GetStockObject(WHITE_BRUSH));
        RECT inner = box;
        InflateRect(&inner, -1, -1);
        FrameRect(dc, &inner, GetStockObject(WHITE_BRUSH));
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void drawArea(HWND self) {
    int i = (int)SendMessageW(list, CB_GETCURSEL, 0, 0);
    HWND w = i < 0 ? NULL : (HWND)SendMessageW(list, CB_GETITEMDATA, i, 0);
    if (!w || !IsWindow(w)) {
        MessageBoxW(self, L"Pick your video window from the list first.", L"Overlay", MB_OK);
        return;
    }
    stop();
    cropFor = w;
    SetRectEmpty(&box);
    ShowWindow(self, SW_HIDE);
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    SetForegroundWindow(w);
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
    HWND sel = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"OverlaySelect", L"", WS_POPUP | WS_VISIBLE,
        GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), NULL, NULL, GetModuleHandleW(NULL), NULL);
    SetLayeredWindowAttributes(sel, 0, 110, LWA_ALPHA);
    SetForegroundWindow(sel);
    SetThreadDpiAwarenessContext(old);
}

static void refresh(HWND self) {
    SendMessageW(list, CB_RESETCONTENT, 0, 0);
    EnumWindows(addWindow, (LPARAM)self);
}

static HWND make(HWND p, const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int wd, int ht, int id) {
    return CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x, y, wd, ht, p, (HMENU)(INT_PTR)id, NULL, NULL);
}

static void showWindow(HWND h) {
    ShowWindow(h, SW_SHOW);
    ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

static void trayMenu(HWND h) {
    POINT pt;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 10, L"Open");
    AppendMenuW(menu, target ? MF_STRING : MF_GRAYED, 11, L"Stop overlay");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, 12, L"Exit");
    GetCursorPos(&pt);
    SetForegroundWindow(h);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL);
    DestroyMenu(menu);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == taskbarCreated) { Shell_NotifyIconW(NIM_ADD, &tray); return 0; }
    switch (m) {
    case WM_CREATE:
        list = make(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 10, 10, 360, 300, 1);
        make(h, L"STATIC", L"Opacity: left = see-through, right = solid", 0, 10, 48, 360, 20, 0);
        slider = make(h, L"SCROLLBAR", L"", SBS_HORZ, 10, 70, 360, 20, 0);
        SendMessageW(slider, SBM_SETRANGE, 20, 100);
        SendMessageW(slider, SBM_SETPOS, 70, TRUE);
        button = make(h, L"BUTTON", L"Start overlay", 0, 10, 105, 230, 35, 2);
        make(h, L"BUTTON", L"Refresh list", 0, 250, 105, 120, 35, 3);
        mainWnd = h;
        make(h, L"BUTTON", L"Draw area (crop)", 0, 10, 148, 230, 35, 4);
        make(h, L"BUTTON", L"Whole window", 0, 250, 148, 120, 35, 5);
        refresh(h);
        tray.cbSize = sizeof tray;
        tray.hWnd = h;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        tray.uCallbackMessage = WM_TRAY;
        tray.hIcon = LoadIcon(NULL, IDI_APPLICATION);
        lstrcpyW(tray.szTip, L"Video Overlay");
        Shell_NotifyIconW(NIM_ADD, &tray);
        return 0;
    case WM_TRAY:
        if (lp == WM_LBUTTONUP) showWindow(h);
        if (lp == WM_RBUTTONUP) trayMenu(h);
        return 0;
    case WM_CLOSE:
        ShowWindow(h, SW_HIDE);
        return 0;
    case WM_ENDSESSION:
        if (wp) stop();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == 4) drawArea(h);
        if (LOWORD(wp) == 5) { stop(); cropFor = NULL; }
        if (LOWORD(wp) == 10) showWindow(h);
        if (LOWORD(wp) == 11) stop();
        if (LOWORD(wp) == 12) DestroyWindow(h);
        if (LOWORD(wp) == 2) { if (target) stop(); else start(h); }
        if (LOWORD(wp) == 3) { stop(); refresh(h); }
        return 0;
    case WM_HSCROLL: {
        int p = (int)SendMessageW(slider, SBM_GETPOS, 0, 0), c = LOWORD(wp);
        if (c == SB_LINELEFT) p--;
        if (c == SB_LINERIGHT) p++;
        if (c == SB_PAGELEFT) p -= 10;
        if (c == SB_PAGERIGHT) p += 10;
        if (c == SB_THUMBTRACK || c == SB_THUMBPOSITION) p = HIWORD(wp);
        p = p < 20 ? 20 : p > 100 ? 100 : p;
        SendMessageW(slider, SBM_SETPOS, p, TRUE);
        setAlpha();
        return 0;
    }
    case WM_DESTROY:
        stop();
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show) {
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    HWND running = FindWindowW(L"VideoOverlay", NULL);
    if (running) { ShowWindow(running, SW_SHOW); SetForegroundWindow(running); return 0; }
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"VideoOverlay";
    RegisterClassW(&wc);
    WNDCLASSW sc = {0};
    sc.lpfnWndProc = selectProc;
    sc.hInstance = hi;
    sc.hCursor = LoadCursor(NULL, IDC_CROSS);
    sc.hbrBackground = GetStockObject(BLACK_BRUSH);
    sc.lpszClassName = L"OverlaySelect";
    RegisterClassW(&sc);
    sc.lpfnWndProc = DefWindowProcW;
    sc.lpszClassName = L"OverlayMirror";
    RegisterClassW(&sc);
    CreateWindowW(L"VideoOverlay", L"Video Overlay v2", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                  CW_USEDEFAULT, CW_USEDEFAULT, 396, 233, NULL, NULL, hi, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
