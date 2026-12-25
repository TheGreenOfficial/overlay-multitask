#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>

#define WM_TRAY (WM_APP + 1)
#define AWARE DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE

typedef struct {
    HWND list, src, mirror, slider, lockButton;
    BOOL unlocked;
    HTHUMBNAIL thumb;
    RECT crop;        /* inside the app's client area */
    SIZE size;        /* app size when the overlay started */
    BOOL full;
} Slot;

static Slot slots[2];
static int drawing;   /* which slot is being drawn */
static HWND mainWnd;
static NOTIFYICONDATAW tray;
static UINT taskbarCreated;
static RECT box;
static POINT anchor;
static BOOL dragging;

/* App's client area in real screen pixels. */
static RECT clientArea(HWND w) {
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(AWARE);
    RECT r;
    GetClientRect(w, &r);
    MapWindowPoints(w, NULL, (POINT *)&r, 2);
    SetThreadDpiAwarenessContext(old);
    return r;
}

static BYTE alpha(Slot *s) { return (BYTE)(SendMessageW(s->slider, SBM_GETPOS, 0, 0) * 255 / 100); }

static void stop(Slot *s) {
    if (!s->mirror) return;
    DwmUnregisterThumbnail(s->thumb);
    DestroyWindow(s->mirror);
    s->mirror = s->src = NULL;
    s->unlocked = FALSE;
    SetWindowTextW(s->lockButton, L"Unlock");
}

static void showPart(Slot *s) {
    DWM_THUMBNAIL_PROPERTIES p = {0};
    RECT r;
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(AWARE);
    GetClientRect(s->mirror, &r);
    p.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    p.rcSource = s->crop;
    int cw = s->crop.right - s->crop.left, ch = s->crop.bottom - s->crop.top;
    if (cw > 0 && ch > 0 && r.right > 0 && r.bottom > 0) {
        int w = r.right, h = MulDiv(w, ch, cw);
        if (h > r.bottom) { h = r.bottom; w = MulDiv(h, cw, ch); }
        SetRect(&p.rcDestination, (r.right - w) / 2, (r.bottom - h) / 2, (r.right + w) / 2, (r.bottom + h) / 2);
    }
    p.fVisible = TRUE;
    p.fSourceClientAreaOnly = TRUE;
    DwmUpdateThumbnailProperties(s->thumb, &p);
    SetThreadDpiAwarenessContext(old);
}

/* Unlocked: has a title bar and borders, so it can be moved and resized.
   Locked: bare and click-through. The picture stays in the same place. */
static void setLock(Slot *s, BOOL unlocked) {
    if (!s->mirror) return;
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(AWARE);
    RECT r = clientArea(s->mirror);
    LONG_PTR style = WS_POPUP | WS_VISIBLE | (unlocked ? WS_CAPTION | WS_THICKFRAME | WS_SYSMENU : 0);
    LONG_PTR ex = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | (unlocked ? 0 : WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    AdjustWindowRectExForDpi(&r, (DWORD)style, FALSE, (DWORD)ex, GetDpiForWindow(s->mirror));
    s->unlocked = unlocked;
    SetWindowLongPtrW(s->mirror, GWL_STYLE, style);
    SetWindowLongPtrW(s->mirror, GWL_EXSTYLE, ex);
    SetWindowPos(s->mirror, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
    SetThreadDpiAwarenessContext(old);
    showPart(s);
    SetWindowTextW(s->lockButton, unlocked ? L"Lock" : L"Unlock");
}

/* While dragging an edge or corner, keep the shape of the drawn part. */
static void keepShape(Slot *s, HWND h, WPARAM edge, RECT *r) {
    RECT win, client;
    GetWindowRect(h, &win);
    GetClientRect(h, &client);
    int fw = win.right - win.left - client.right, fh = win.bottom - win.top - client.bottom;
    int cw = s->crop.right - s->crop.left, ch = s->crop.bottom - s->crop.top;
    if (cw <= 0 || ch <= 0) return;
    int w = r->right - r->left - fw, ht = r->bottom - r->top - fh;
    if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM) w = MulDiv(ht, cw, ch);
    if (w < 160) w = 160;
    ht = MulDiv(w, ch, cw);
    if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT) r->left = r->right - w - fw;
    else r->right = r->left + w + fw;
    if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) r->top = r->bottom - ht - fh;
    else r->bottom = r->top + ht + fh;
}

static LRESULT CALLBACK mirrorProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    for (int n = 0; n < 2; n++) {
        if (slots[n].mirror != h) continue;
        if (m == WM_SIZING) { keepShape(&slots[n], h, wp, (RECT *)lp); return TRUE; }
        if (m == WM_SIZE && slots[n].thumb) showPart(&slots[n]);
        if (m == WM_CLOSE) { setLock(&slots[n], FALSE); return 0; }
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* at = where the overlay floats, part = piece of the app to copy */
static void start(Slot *s, HWND src, RECT at, RECT part, BOOL full) {
    stop(s);
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(AWARE);
    s->mirror = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"OMMirror", L"Move / resize me", WS_POPUP, at.left, at.top, at.right - at.left, at.bottom - at.top,
        NULL, NULL, GetModuleHandleW(NULL), NULL);
    SetThreadDpiAwarenessContext(old);
    if (!s->mirror || FAILED(DwmRegisterThumbnail(s->mirror, src, &s->thumb))) {
        if (s->mirror) DestroyWindow(s->mirror);
        s->mirror = NULL;
        MessageBoxW(mainWnd, L"Could not copy that app.", L"Overlay Multitask", MB_OK);
        return;
    }
    RECT c = clientArea(src);
    s->src = src;
    s->crop = part;
    s->full = full;
    s->size.cx = c.right - c.left;
    s->size.cy = c.bottom - c.top;
    SetLayeredWindowAttributes(s->mirror, 0, alpha(s), LWA_ALPHA);
    showPart(s);
    ShowWindow(s->mirror, SW_SHOWNOACTIVATE);
}

/* Runs 5 times a second: follow minimize, close and resize. */
static void watch(void) {
    for (int i = 0; i < 2; i++) {
        Slot *s = &slots[i];
        if (!s->mirror) continue;
        if (!IsWindow(s->src)) { stop(s); continue; }
        if (IsIconic(s->src) || !IsWindowVisible(s->src)) { ShowWindow(s->mirror, SW_HIDE); continue; }
        RECT c = clientArea(s->src);
        int w = c.right - c.left, h = c.bottom - c.top;
        if (w > 0 && h > 0 && (w != s->size.cx || h != s->size.cy)) {
            BOOL wasPart = !s->full;
            s->full = TRUE;
            s->size.cx = w;
            s->size.cy = h;
            SetRect(&s->crop, 0, 0, w, h);
            showPart(s);
            if (wasPart) {
                tray.uFlags = NIF_INFO;
                lstrcpyW(tray.szInfoTitle, L"App size changed");
                lstrcpyW(tray.szInfo, L"Switched to full app. Draw again to crop.");
                Shell_NotifyIconW(NIM_MODIFY, &tray);
                tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            }
        }
        if (!IsWindowVisible(s->mirror)) ShowWindow(s->mirror, SW_SHOWNOACTIVATE);
    }
}

static HWND picked(Slot *s) {
    int i = (int)SendMessageW(s->list, CB_GETCURSEL, 0, 0);
    HWND w = i < 0 ? NULL : (HWND)SendMessageW(s->list, CB_GETITEMDATA, i, 0);
    if (!w || !IsWindow(w)) {
        MessageBoxW(mainWnd, L"Pick an app from the list first.", L"Overlay Multitask", MB_OK);
        return NULL;
    }
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    return w;
}

static BOOL CALLBACK addWindow(HWND w, LPARAM unused) {
    wchar_t t[256], cls[64];
    if (w == mainWnd || !IsWindowVisible(w) || !GetWindowTextW(w, t, 256)) return TRUE;
    GetClassNameW(w, cls, 64);
    if (!lstrcmpW(cls, L"Progman")) return TRUE;
    for (int n = 0; n < 2; n++) {
        int i = (int)SendMessageW(slots[n].list, CB_ADDSTRING, 0, (LPARAM)t);
        SendMessageW(slots[n].list, CB_SETITEMDATA, i, (LPARAM)w);
    }
    return TRUE;
}

static void refresh(void) {
    HWND keep[2] = {0};
    for (int n = 0; n < 2; n++) {
        int i = (int)SendMessageW(slots[n].list, CB_GETCURSEL, 0, 0);
        if (i >= 0) keep[n] = (HWND)SendMessageW(slots[n].list, CB_GETITEMDATA, i, 0);
        SendMessageW(slots[n].list, CB_RESETCONTENT, 0, 0);
    }
    EnumWindows(addWindow, 0);
    for (int n = 0; n < 2; n++) {
        int count = (int)SendMessageW(slots[n].list, CB_GETCOUNT, 0, 0);
        for (int i = 0; keep[n] && i < count; i++)
            if ((HWND)SendMessageW(slots[n].list, CB_GETITEMDATA, i, 0) == keep[n])
                SendMessageW(slots[n].list, CB_SETCURSEL, i, 0);
    }
}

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
        RECT r = box, hit;
        MapWindowPoints(h, NULL, (POINT *)&r, 2);
        DestroyWindow(h);
        HWND src = picked(&slots[drawing]);
        if (!src) return 0;
        RECT c = clientArea(src);
        if (IntersectRect(&hit, &r, &c) && hit.right - hit.left > 30 && hit.bottom - hit.top > 30) {
            RECT part = hit;
            OffsetRect(&part, -c.left, -c.top);
            start(&slots[drawing], src, hit, part, FALSE);
        }
        ShowWindow(mainWnd, SW_SHOW);
        SetForegroundWindow(mainWnd);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { dragging = FALSE; DestroyWindow(h); ShowWindow(mainWnd, SW_SHOW); }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FrameRect(dc, &box, GetStockObject(WHITE_BRUSH));
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void draw(int n) {
    HWND src = picked(&slots[n]);
    if (!src) return;
    drawing = n;
    stop(&slots[n]);
    SetRectEmpty(&box);
    ShowWindow(mainWnd, SW_HIDE);
    SetForegroundWindow(src);
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(AWARE);
    HWND sel = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"OMSelect", L"", WS_POPUP | WS_VISIBLE,
        GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), NULL, NULL, GetModuleHandleW(NULL), NULL);
    SetLayeredWindowAttributes(sel, 0, 110, LWA_ALPHA);
    SetForegroundWindow(sel);
    SetThreadDpiAwarenessContext(old);
}

static void showMain(void) {
    refresh();
    ShowWindow(mainWnd, SW_SHOW);
    ShowWindow(mainWnd, SW_RESTORE);
    SetForegroundWindow(mainWnd);
}

static HWND make(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id) {
    return CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, mainWnd, (HMENU)(INT_PTR)id, NULL, NULL);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == taskbarCreated) { Shell_NotifyIconW(NIM_ADD, &tray); return 0; }
    switch (m) {
    case WM_CREATE:
        mainWnd = h;
        for (int n = 0; n < 2; n++) {
            int y = 8 + n * 120;
            make(L"STATIC", n ? L"App 2" : L"App 1", 0, 10, y, 100, 18, 0);
            slots[n].list = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 10, y + 18, 360, 300, 0);
            make(L"BUTTON", L"Full app", 0, 10, y + 48, 85, 30, 100 + n * 10);
            make(L"BUTTON", L"Draw part", 0, 101, y + 48, 85, 30, 101 + n * 10);
            make(L"BUTTON", L"Stop", 0, 192, y + 48, 85, 30, 102 + n * 10);
            slots[n].lockButton = make(L"BUTTON", L"Unlock", 0, 283, y + 48, 87, 30, 103 + n * 10);
            make(L"STATIC", L"Opacity", 0, 10, y + 86, 60, 20, 0);
            slots[n].slider = make(L"SCROLLBAR", L"", SBS_HORZ, 75, y + 86, 295, 20, 0);
            SendMessageW(slots[n].slider, SBM_SETRANGE, 20, 100);
            SendMessageW(slots[n].slider, SBM_SETPOS, 70, TRUE);
        }
        make(L"BUTTON", L"Refresh list", 0, 10, 250, 360, 30, 1);
        refresh();
        tray.cbSize = sizeof tray;
        tray.hWnd = h;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        tray.uCallbackMessage = WM_TRAY;
        tray.hIcon = LoadIcon(NULL, IDI_APPLICATION);
        lstrcpyW(tray.szTip, L"Overlay Multitask");
        Shell_NotifyIconW(NIM_ADD, &tray);
        SetTimer(h, 1, 200, NULL);
        return 0;
    case WM_TIMER:
        watch();
        return 0;
    case WM_TRAY:
        if (lp == WM_LBUTTONUP) showMain();
        if (lp == WM_RBUTTONUP) {
            POINT pt;
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 2, L"Open");
            AppendMenuW(menu, MF_STRING, 3, L"Stop all overlays");
            AppendMenuW(menu, MF_STRING, 4, L"Exit");
            GetCursorPos(&pt);
            SetForegroundWindow(h);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL);
            DestroyMenu(menu);
        }
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == 1) refresh();
        if (id == 2) showMain();
        if (id == 3) { stop(&slots[0]); stop(&slots[1]); }
        if (id == 4) DestroyWindow(h);
        if (id >= 100) {
            int n = (id - 100) / 10, action = id % 10;
            if (action == 0) {
                HWND src = picked(&slots[n]);
                if (src) {
                    RECT c = clientArea(src), part = {0, 0, c.right - c.left, c.bottom - c.top};
                    start(&slots[n], src, c, part, TRUE);
                }
            }
            if (action == 1) draw(n);
            if (action == 2) stop(&slots[n]);
            if (action == 3) setLock(&slots[n], !slots[n].unlocked);
        }
        return 0;
    }
    case WM_HSCROLL: {
        HWND slider = (HWND)lp;
        int p = (int)SendMessageW(slider, SBM_GETPOS, 0, 0), c = LOWORD(wp);
        if (c == SB_LINELEFT) p--;
        if (c == SB_LINERIGHT) p++;
        if (c == SB_PAGELEFT) p -= 10;
        if (c == SB_PAGERIGHT) p += 10;
        if (c == SB_THUMBTRACK || c == SB_THUMBPOSITION) p = HIWORD(wp);
        p = p < 20 ? 20 : p > 100 ? 100 : p;
        SendMessageW(slider, SBM_SETPOS, p, TRUE);
        for (int n = 0; n < 2; n++)
            if (slots[n].slider == slider && slots[n].mirror)
                SetLayeredWindowAttributes(slots[n].mirror, 0, alpha(&slots[n]), LWA_ALPHA);
        return 0;
    }
    case WM_ENDSESSION:
        if (wp) {
            stop(&slots[0]);
            stop(&slots[1]);
        }
        return 0;
    case WM_CLOSE:
        ShowWindow(h, SW_HIDE);
        return 0;
    case WM_DESTROY:
        stop(&slots[0]);
        stop(&slots[1]);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show) {
    HWND running = FindWindowW(L"OverlayMultitask", NULL);
    if (running) { ShowWindow(running, SW_SHOW); SetForegroundWindow(running); return 0; }
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"OverlayMultitask";
    RegisterClassW(&wc);
    wc.lpfnWndProc = mirrorProc;
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"OMMirror";
    RegisterClassW(&wc);
    wc.lpfnWndProc = selectProc;
    wc.hCursor = LoadCursor(NULL, IDC_CROSS);
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"OMSelect";
    RegisterClassW(&wc);
    CreateWindowW(L"OverlayMultitask", L"Overlay Multitask", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                  CW_USEDEFAULT, CW_USEDEFAULT, 396, 328, NULL, NULL, hi, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
