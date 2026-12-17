// taskpop.cpp - a list of the open windows that pops up on a hotkey, for Windows
// 10/11 with the taskbar hidden. It does what the row of window buttons on the
// taskbar did: shows what is open and switches to it.
//
// How it works
//   Nothing is recorded: the open windows can be listed at any moment, so the
//   list is made new each time it opens. A window is listed when the taskbar
//   would show a button for it: it is visible, not hidden by Windows (another
//   virtual desktop, a sleeping store app), and is not a tool window or a
//   window owned by another window, unless it asks for a button itself
//   (WS_EX_APPWINDOW).
//   The order is the window order: the window in use first, then the one used
//   before it, and so on. The list opens with the second row selected, so the
//   hotkey followed by Enter goes back to the previous window.
//
// Use
//   The hotkey opens the list in the middle of the monitor of the active
//   window, with the keyboard. It closes by itself when another window gets
//   the keyboard.
//     Up / Down, Tab / Shift+Tab   select a window (wraps around)
//     Home / End, PgUp / PgDn      first / last, one page
//     Enter or Space               switch to the window (restores it if minimized)
//     Delete                       close the window; the list stays open
//     Esc, or the hotkey again     close the list, keyboard back to where it was
//   A click on a row switches to that window. A minimized window has a grey
//   title. A blue mark shows the window that had the keyboard.
//
// Usage
//   taskpop.exe [--log FILE] [--hotkey COMBO]
//   taskpop.exe                 while it is running: open the list
//   taskpop.exe --exit          close the running instance
//   taskpop.exe --list FILE     write the windows the list would show to FILE,
//                               with the process id and program path of each
//
//   --hotkey sets the global hotkey and remembers it in taskpop.ini, for
//   example "Ctrl+Alt+W", "Win+F12" or "none". The default is Win+Shift+Q.
//   It also works while the program is running: the running one switches over.
//   Keys other than F1-F24 need Ctrl, Alt or Win.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <share.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shcore.lib")

static const wchar_t kWindowClass[] = L"TaskPopWindow";
static const wchar_t kDefaultHotkey[] = L"Win+Shift+Q";
enum { kHotkeyId = 1 };
enum { kTimerRefresh = 1 };
enum : UINT { kMsgShow = WM_APP + 1, kMsgReloadHotkey = WM_APP + 2 };

struct Row { // one open window
    HWND hwnd = nullptr;
    std::wstring title; // never empty: "(no title)" stands in
    DWORD pid = 0;      // the process of its program (for a store app: the app, not the frame's host)
    std::wstring path;  // full path of that program's file, empty if it cannot be read
    std::wstring exe;   // file name part of path
    HICON icon = nullptr;
    bool ownIcon = false; // loaded from the program file: ours to destroy
    bool minimized = false;
};

static HWND g_wnd;
static std::vector<Row> g_rows;
static int g_sel;     // selected row
static int g_top;     // first row drawn (the list scrolls when it is taller than the monitor allows)
static int g_visible; // rows drawn
static bool g_shown;
static bool g_opening;        // taking the keyboard: losing it for a moment does not close the list
static HWND g_prev;           // the window that had the keyboard when the list opened
static RECT g_area;           // work area of the monitor the list is on
static UINT g_dpi = 96;
static HFONT g_font;          // made for g_dpi
static int g_titleWidth, g_exeWidth;
static UINT g_hotMods, g_hotVk;
static bool g_hotRegistered;
static std::wstring g_hotText;
static std::wstring g_iniPath;
static FILE* g_log;

static void Log(const wchar_t* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(g_log, L"%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfwprintf(g_log, fmt, ap);
    va_end(ap);
    fputwc(L'\n', g_log);
    fflush(g_log);
}

static int Scale(int v) { return MulDiv(v, (int)g_dpi, 96); }
static int IconSize() { return GetSystemMetricsForDpi(SM_CXSMICON, g_dpi); }
static int RowHeight() { return IconSize() + Scale(10); }
static int Margin() { return Scale(4); }

// ---------------------------------------------------------------------------
// The open windows
// ---------------------------------------------------------------------------

// True for a window the taskbar would show a button for.
static bool IsTaskWindow(HWND h) {
    if (h == g_wnd || !IsWindowVisible(h)) return false;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (!(ex & WS_EX_APPWINDOW)) {
        if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
        if (GetWindow(h, GW_OWNER)) return false;
    }
    // Windows on another virtual desktop and sleeping store apps say they are visible.
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    return true;
}

static BOOL CALLBACK CollectProc(HWND h, LPARAM lp) {
    if (IsTaskWindow(h)) ((std::vector<HWND>*)lp)->push_back(h);
    return TRUE;
}

// The process a window belongs to. The frame of a store app belongs to
// ApplicationFrameHost.exe; the app itself is a child window of another process.
static DWORD AppProcess(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"ApplicationFrameWindow") != 0) return pid;
    struct Find {
        DWORD host, app;
    } find = {pid, 0};
    EnumChildWindows(
        h,
        [](HWND child, LPARAM lp) -> BOOL {
            Find* f = (Find*)lp;
            DWORD p = 0;
            GetWindowThreadProcessId(child, &p);
            if (!p || p == f->host) return TRUE;
            f->app = p;
            return FALSE;
        },
        (LPARAM)&find);
    return find.app ? find.app : pid;
}

static std::wstring ProgramPath(DWORD pid) {
    std::wstring path;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[MAX_PATH * 2];
        DWORD n = ARRAYSIZE(buf);
        if (QueryFullProcessImageNameW(process, 0, buf, &n)) path.assign(buf, n);
        CloseHandle(process);
    }
    return path;
}

static std::wstring FileName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

static std::wstring WindowTitle(HWND h) {
    wchar_t buf[512];
    const int n = GetWindowTextW(h, buf, ARRAYSIZE(buf)); // for another process this reads the stored caption, it cannot hang
    return n > 0 ? std::wstring(buf, n) : L"(no title)";
}

// The icon the window itself offers. A window that does not answer is not waited for twice.
static HICON WindowIcon(HWND h) {
    static const WPARAM kinds[] = {ICON_SMALL2, ICON_SMALL, ICON_BIG};
    for (WPARAM kind : kinds) {
        DWORD_PTR result = 0;
        if (!SendMessageTimeoutW(h, WM_GETICON, kind, g_dpi, SMTO_ABORTIFHUNG, 100, &result)) break;
        if (result) return (HICON)result;
    }
    if (HICON icon = (HICON)GetClassLongPtrW(h, GCLP_HICONSM)) return icon;
    return (HICON)GetClassLongPtrW(h, GCLP_HICON);
}

static void FillRow(Row* row) {
    row->pid = AppProcess(row->hwnd);
    row->path = ProgramPath(row->pid);
    row->exe = FileName(row->path);
    row->icon = WindowIcon(row->hwnd);
    if (!row->icon && !row->path.empty()) {
        HICON fromFile = nullptr;
        if (ExtractIconExW(row->path.c_str(), 0, nullptr, &fromFile, 1) > 0 && fromFile) {
            row->icon = fromFile;
            row->ownIcon = true;
        }
    }
}

static void FreeRow(Row* row) {
    if (row->ownIcon && row->icon) DestroyIcon(row->icon);
    row->icon = nullptr;
    row->ownIcon = false;
}

static void FreeRows() {
    for (Row& row : g_rows) FreeRow(&row);
    g_rows.clear();
}

// Reads the open windows again. A window that was already listed keeps its
// icon and program name; the selection stays on its window. Returns true when
// anything the list shows has changed.
static bool Refresh() {
    std::vector<HWND> found;
    EnumWindows(CollectProc, (LPARAM)&found);
    const HWND selected = g_sel >= 0 && g_sel < (int)g_rows.size() ? g_rows[g_sel].hwnd : nullptr;

    bool changed = found.size() != g_rows.size();
    std::vector<Row> rows;
    rows.reserve(found.size());
    for (size_t i = 0; i < found.size(); ++i) {
        Row row;
        row.hwnd = found[i];
        row.title = WindowTitle(found[i]);
        row.minimized = IsIconic(found[i]) != FALSE;
        if (i >= g_rows.size() || g_rows[i].hwnd != row.hwnd || g_rows[i].title != row.title ||
            g_rows[i].minimized != row.minimized)
            changed = true;
        auto old = std::find_if(g_rows.begin(), g_rows.end(), [&](const Row& r) { return r.hwnd == row.hwnd; });
        if (old != g_rows.end()) {
            row.pid = old->pid;
            row.path = std::move(old->path);
            row.exe = std::move(old->exe);
            row.icon = old->icon;
            row.ownIcon = old->ownIcon;
            old->hwnd = nullptr; // taken over: nothing left to free, and not found again
            old->icon = nullptr;
            old->ownIcon = false;
        } else {
            FillRow(&row);
        }
        rows.push_back(std::move(row));
    }
    FreeRows(); // what is left belongs to windows that are gone
    g_rows = std::move(rows);

    if (selected) {
        for (size_t i = 0; i < g_rows.size(); ++i)
            if (g_rows[i].hwnd == selected) g_sel = (int)i;
    }
    return changed;
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

static void EnsureFont() {
    static UINT fontDpi = 0;
    if (g_font && fontDpi == g_dpi) return;
    if (g_font) DeleteObject(g_font);
    NONCLIENTMETRICSW ncm = {sizeof(ncm)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g_dpi);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    fontDpi = g_dpi;
}

static void MeasureColumns() {
    EnsureFont();
    HDC dc = GetDC(g_wnd);
    HGDIOBJ old = SelectObject(dc, g_font);
    int title = 0, exe = 0;
    for (const Row& row : g_rows) {
        SIZE size;
        if (GetTextExtentPoint32W(dc, row.title.c_str(), (int)row.title.size(), &size)) title = std::max(title, (int)size.cx);
        if (!row.exe.empty() && GetTextExtentPoint32W(dc, row.exe.c_str(), (int)row.exe.size(), &size))
            exe = std::max(exe, (int)size.cx);
    }
    SelectObject(dc, old);
    ReleaseDC(g_wnd, dc);
    g_titleWidth = std::min(std::max(title + Scale(2), Scale(160)), Scale(520)); // long titles are cut with "..."
    g_exeWidth = std::min(exe + Scale(2), Scale(200));
}

static void KeepSelectionVisible() {
    const int count = (int)g_rows.size();
    g_sel = count ? std::min(std::max(g_sel, 0), count - 1) : 0;
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + g_visible) g_top = g_sel - g_visible + 1;
    g_top = std::min(std::max(g_top, 0), std::max(0, count - g_visible));
}

// Sizes the window for the current rows and centres it on the monitor.
static void Layout() {
    MeasureColumns();
    const int rowHeight = RowHeight();
    const int areaWidth = g_area.right - g_area.left, areaHeight = g_area.bottom - g_area.top;
    const int maxRows = std::max(1, (areaHeight * 8 / 10 - 2 * Margin()) / rowHeight);
    g_visible = std::min((int)g_rows.size(), maxRows);
    KeepSelectionVisible();

    const int width = Margin() + Scale(8) + IconSize() + Scale(8) + g_titleWidth +
                      (g_exeWidth ? Scale(14) + g_exeWidth : 0) + Scale(8) + Margin();
    const int height = 2 * Margin() + std::max(1, g_visible) * rowHeight;
    SetWindowPos(g_wnd, HWND_TOPMOST, g_area.left + (areaWidth - width) / 2, g_area.top + (areaHeight - height) / 2, width,
                 height, SWP_NOACTIVATE | (g_shown ? SWP_SHOWWINDOW : 0));
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static RECT RowRect(int index) {
    RECT client;
    GetClientRect(g_wnd, &client);
    RECT rc = {Margin(), Margin() + (index - g_top) * RowHeight(), client.right - Margin(), 0};
    rc.bottom = rc.top + RowHeight();
    return rc;
}

static int HitTest(POINT pt) {
    for (int i = g_top; i < (int)g_rows.size() && i < g_top + g_visible; ++i) {
        const RECT rc = RowRect(i);
        if (PtInRect(&rc, pt)) return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Opening, closing, switching
// ---------------------------------------------------------------------------

static void LogSelection() {
    if (g_sel >= 0 && g_sel < (int)g_rows.size())
        Log(L"selected row %d %p \"%s\"", g_sel, g_rows[g_sel].hwnd, g_rows[g_sel].title.c_str());
}

// Makes the list the foreground window so it receives key presses.
static bool TakeKeyboard() {
    if (GetForegroundWindow() == g_wnd) return true;
    if (SetForegroundWindow(g_wnd) || GetForegroundWindow() == g_wnd) return true;

    // We were asked from a process without foreground rights. Borrow them from
    // the thread that owns the foreground window.
    const HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    if (fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE)) {
        SetForegroundWindow(g_wnd);
        AttachThreadInput(me, fgThread, FALSE);
    }
    if (GetForegroundWindow() == g_wnd) return true;

    // Last resort: input injected by this process counts as the user's own.
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetForegroundWindow(g_wnd);
    return GetForegroundWindow() == g_wnd;
}

// Closes the list. With giveBack the keyboard returns to the window that had
// it; without, it stays where it is now (a window the user switched to).
static void HideList(bool giveBack) {
    if (!g_shown) return;
    g_shown = false; // first: hiding makes the list lose the keyboard, which comes back here
    KillTimer(g_wnd, kTimerRefresh);
    if (giveBack && GetForegroundWindow() == g_wnd && IsWindow(g_prev) && IsWindowVisible(g_prev) && !IsIconic(g_prev))
        SetForegroundWindow(g_prev);
    ShowWindow(g_wnd, SW_HIDE);
    FreeRows();
    Log(L"closed, keyboard %s", giveBack ? L"given back" : L"left where it is");
}

static void ShowList() {
    if (g_shown) {
        TakeKeyboard();
        return;
    }
    const HWND fg = GetForegroundWindow();
    g_prev = fg;

    // The monitor the user is working on is the one of the active window. The
    // desktop and the taskbar are active when nothing else is; they say nothing,
    // so then go by the mouse pointer.
    HMONITOR mon = nullptr;
    if (fg && IsWindowVisible(fg) && !IsIconic(fg)) {
        wchar_t cls[64] = L"";
        GetClassNameW(fg, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0 && wcscmp(cls, L"Shell_TrayWnd") != 0 &&
            wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0)
            mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    }
    if (!mon) {
        POINT pt;
        GetCursorPos(&pt);
        mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(mon, &mi)) g_area = mi.rcWork;
    UINT dpiX = 96, dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) g_dpi = dpiX;

    FreeRows();
    Refresh();
    // The first row is normally the window in use. Start on the one used before
    // it, which is where a switch most often goes.
    g_sel = g_rows.size() > 1 && g_rows[0].hwnd == g_prev ? 1 : 0;
    g_top = 0;

    g_shown = true;
    g_opening = true;
    Layout();
    const bool gotKeyboard = TakeKeyboard();
    g_opening = false;
    if (!gotKeyboard) { // a list nobody can type into is of no use
        Log(L"could not take the keyboard");
        HideList(false);
        return;
    }
    SetFocus(g_wnd);
    SetTimer(g_wnd, kTimerRefresh, 400, nullptr);
    Log(L"opened with %u windows, row %d selected, on monitor %ld,%ld-%ld,%ld, dpi %u, previous window %p",
        (UINT)g_rows.size(), g_sel, g_area.left, g_area.top, g_area.right, g_area.bottom, g_dpi, g_prev);
    for (size_t i = 0; i < g_rows.size(); ++i)
        Log(L"  row %u %p pid %lu %s%s \"%s\"", (UINT)i, g_rows[i].hwnd, g_rows[i].pid, g_rows[i].path.c_str(),
            g_rows[i].minimized ? L" (minimized)" : L"", g_rows[i].title.c_str());
    LogSelection();
}

static void SwitchTo(int index) {
    if (index < 0 || index >= (int)g_rows.size()) return;
    const HWND target = g_rows[index].hwnd; // the rows are freed as soon as the list loses the keyboard
    Log(L"switch to %p \"%s\"", target, g_rows[index].title.c_str());
    if (IsIconic(target)) ShowWindowAsync(target, SW_RESTORE);
    const BOOL ok = SetForegroundWindow(target);
    if (!ok) Log(L"the window did not take the keyboard");
    HideList(false);
}

// Asks the window to close, the way its own close button does. A program that
// has something to ask first ("Save changes?") shows its question and the list
// closes, because that question gets the keyboard.
static void CloseWindowOf(int index) {
    if (index < 0 || index >= (int)g_rows.size()) return;
    Log(L"close %p \"%s\"", g_rows[index].hwnd, g_rows[index].title.c_str());
    PostMessageW(g_rows[index].hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
}

static void MoveSelection(int delta, bool wrap) {
    const int count = (int)g_rows.size();
    if (!count) return;
    int sel = g_sel + delta;
    if (wrap) sel = (sel % count + count) % count;
    g_sel = std::min(std::max(sel, 0), count - 1);
    KeepSelectionVisible();
    InvalidateRect(g_wnd, nullptr, FALSE);
    LogSelection();
}

static void OnKeyDown(WPARAM vk) {
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    switch (vk) {
    case VK_UP: MoveSelection(-1, true); break;
    case VK_DOWN: MoveSelection(1, true); break;
    case VK_TAB: MoveSelection(shift ? -1 : 1, true); break;
    case VK_PRIOR: MoveSelection(-std::max(1, g_visible - 1), false); break;
    case VK_NEXT: MoveSelection(std::max(1, g_visible - 1), false); break;
    case VK_HOME: MoveSelection(-(int)g_rows.size(), false); break;
    case VK_END: MoveSelection((int)g_rows.size(), false); break;
    case VK_RETURN:
    case VK_SPACE: SwitchTo(g_sel); break;
    case VK_DELETE: CloseWindowOf(g_sel); break;
    case VK_ESCAPE: HideList(true); break;
    }
}

// ---------------------------------------------------------------------------
// Hotkey
// ---------------------------------------------------------------------------

// Parses "Ctrl+Alt+W", "Win+Shift+Q", "Win+F12"... Returns false for text it does
// not understand. "none" (or "off") is valid and yields *vk == 0: no hotkey.
static bool ParseHotkey(const std::wstring& text, UINT* mods, UINT* vk) {
    static const struct {
        const wchar_t* name;
        UINT vk;
    } named[] = {
        {L"space", VK_SPACE}, {L"tab", VK_TAB},     {L"enter", VK_RETURN}, {L"esc", VK_ESCAPE},  {L"home", VK_HOME},
        {L"end", VK_END},     {L"insert", VK_INSERT}, {L"delete", VK_DELETE}, {L"pgup", VK_PRIOR}, {L"pgdn", VK_NEXT},
        {L"left", VK_LEFT},   {L"right", VK_RIGHT}, {L"up", VK_UP},        {L"down", VK_DOWN},   {L"pause", VK_PAUSE},
    };
    *mods = 0;
    *vk = 0;
    bool functionKey = false;
    std::wstring lower;
    for (wchar_t c : text)
        if (c != L' ') lower += (wchar_t)towlower(c);
    if (lower == L"none" || lower == L"off") return true;

    size_t start = 0;
    while (start <= lower.size()) {
        size_t plus = lower.find(L'+', start);
        if (plus == std::wstring::npos) plus = lower.size();
        const std::wstring tok = lower.substr(start, plus - start);
        start = plus + 1;
        if (tok.empty() || *vk) return false; // empty part, or something after the key
        if (tok == L"ctrl" || tok == L"control") *mods |= MOD_CONTROL;
        else if (tok == L"alt") *mods |= MOD_ALT;
        else if (tok == L"shift") *mods |= MOD_SHIFT;
        else if (tok == L"win") *mods |= MOD_WIN;
        else if (tok.size() == 1 && ((tok[0] >= L'a' && tok[0] <= L'z') || (tok[0] >= L'0' && tok[0] <= L'9')))
            *vk = (UINT)towupper(tok[0]);
        else if (tok[0] == L'f' && tok.size() >= 2 && tok.size() <= 3 &&
                 tok.find_first_not_of(L"0123456789", 1) == std::wstring::npos && _wtoi(tok.c_str() + 1) >= 1 &&
                 _wtoi(tok.c_str() + 1) <= 24) {
            *vk = VK_F1 + _wtoi(tok.c_str() + 1) - 1;
            functionKey = true;
        } else {
            for (const auto& n : named)
                if (tok == n.name) *vk = n.vk;
            if (!*vk) return false;
        }
    }
    if (!*vk) return false;
    // A hotkey is taken away from every program. A letter, digit or key like Enter
    // on its own (or with only Shift) would make that key impossible to type.
    if (!functionKey && !(*mods & (MOD_CONTROL | MOD_ALT | MOD_WIN))) return false;
    return true;
}

static std::wstring ReadHotkeySetting() {
    wchar_t buf[64];
    GetPrivateProfileStringW(L"keys", L"hotkey", kDefaultHotkey, buf, ARRAYSIZE(buf), g_iniPath.c_str());
    return buf;
}

// Makes `text` the global hotkey, replacing the current one. Text that is not
// understood (a hand-edited ini can hold anything) falls back to the default.
static void ApplyHotkey(std::wstring text) {
    if (g_hotRegistered) UnregisterHotKey(g_wnd, kHotkeyId);
    g_hotRegistered = false;
    g_hotText.clear();
    if (!ParseHotkey(text, &g_hotMods, &g_hotVk)) {
        Log(L"hotkey \"%s\" not understood, using the default", text.c_str());
        text = kDefaultHotkey;
        ParseHotkey(text, &g_hotMods, &g_hotVk);
    }
    if (!g_hotVk) {
        Log(L"hotkey disabled");
        return;
    }
    g_hotText = text;
    g_hotRegistered = RegisterHotKey(g_wnd, kHotkeyId, g_hotMods | MOD_NOREPEAT, g_hotVk) != FALSE;
    Log(L"hotkey %s: %s", g_hotText.c_str(), g_hotRegistered ? L"registered" : L"in use by another program");
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

static void Paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH back = CreateSolidBrush(RGB(32, 32, 32));
    HBRUSH border = CreateSolidBrush(RGB(84, 84, 84));
    HBRUSH selected = CreateSolidBrush(RGB(68, 68, 68));
    HBRUSH accent = CreateSolidBrush(RGB(96, 165, 250));
    FillRect(mem, &rc, back);
    FrameRect(mem, &rc, border);

    EnsureFont();
    HGDIOBJ oldFont = SelectObject(mem, g_font);
    SetBkMode(mem, TRANSPARENT);
    const UINT textFlags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    const int size = IconSize();
    for (int i = g_top; i < (int)g_rows.size() && i < g_top + g_visible; ++i) {
        const Row& row = g_rows[i];
        const RECT r = RowRect(i);
        if (i == g_sel) {
            FillRect(mem, &r, selected);
            FrameRect(mem, &r, accent);
        }
        if (row.hwnd == g_prev) { // the window that had the keyboard
            const RECT mark = {r.left, r.top + Scale(5), r.left + Scale(3), r.bottom - Scale(5)};
            FillRect(mem, &mark, accent);
        }
        const int iconX = r.left + Scale(8);
        DrawIconEx(mem, iconX, r.top + (r.bottom - r.top - size) / 2, row.icon ? row.icon : LoadIconW(nullptr, IDI_APPLICATION),
                   size, size, 0, nullptr, DI_NORMAL);

        RECT text = {iconX + size + Scale(8), r.top, 0, r.bottom};
        text.right = text.left + g_titleWidth;
        SetTextColor(mem, row.minimized ? RGB(150, 150, 150) : RGB(236, 236, 236));
        DrawTextW(mem, row.title.c_str(), (int)row.title.size(), &text, textFlags);
        if (g_exeWidth && !row.exe.empty()) {
            text.left = text.right + Scale(14);
            text.right = text.left + g_exeWidth;
            SetTextColor(mem, RGB(150, 150, 150));
            DrawTextW(mem, row.exe.c_str(), (int)row.exe.size(), &text, textFlags);
        }
    }
    if (g_rows.empty()) {
        RECT text = {Margin(), Margin(), rc.right - Margin(), Margin() + RowHeight()};
        SetTextColor(mem, RGB(150, 150, 150));
        DrawTextW(mem, L"No windows", -1, &text, textFlags | DT_CENTER);
    }
    SelectObject(mem, oldFont);

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    DeleteObject(back);
    DeleteObject(border);
    DeleteObject(selected);
    DeleteObject(accent);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_HOTKEY:
        if (wp == kHotkeyId) {
            if (g_shown) HideList(true);
            else ShowList();
        }
        return 0;
    case kMsgShow:
        ShowList();
        return 0;
    case kMsgReloadHotkey:
        ApplyHotkey(ReadHotkeySetting());
        return 0;
    case WM_ACTIVATE:
        // Another window got the keyboard: the user is done with the list.
        if (LOWORD(wp) == WA_INACTIVE && g_shown && !g_opening) HideList(false);
        return 0;
    case WM_TIMER:
        if (wp == kTimerRefresh && g_shown && Refresh()) Layout();
        return 0;
    case WM_KEYDOWN:
        OnKeyDown(wp);
        return 0;
    case WM_LBUTTONDOWN: {
        const POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        const int row = HitTest(pt);
        if (row >= 0) SwitchTo(row);
        return 0;
    }
    case WM_MOUSEWHEEL:
        MoveSelection(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1, false);
        return 0;
    case WM_SYSCOMMAND:
        // Alt+F4 closes the list, not the program: that ends only through --exit.
        if ((wp & 0xFFF0) == SC_CLOSE) {
            HideList(true);
            return 0;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_hotRegistered) UnregisterHotKey(hwnd, kHotkeyId);
        g_hotRegistered = false;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Start
// ---------------------------------------------------------------------------

struct Options {
    bool exit = false;
    bool any = false;
    bool hasHotkey = false;
    std::wstring hotkey, logPath, listPath;
};

static Options ParseCommandLine() {
    Options opt;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return opt;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        opt.any = true;
        if (a == L"--exit") {
            opt.exit = true;
        } else if (a == L"--hotkey" && i + 1 < argc) {
            opt.hotkey = argv[++i];
            opt.hasHotkey = true;
        } else if (a == L"--log" && i + 1 < argc) {
            opt.logPath = argv[++i];
        } else if (a == L"--list" && i + 1 < argc) {
            opt.listPath = argv[++i];
        }
    }
    LocalFree(argv);
    return opt;
}

// --list: one line per window the list would show, first row first:
// window handle, open/minimized, process id, program path, window class, title.
static int WriteList(const std::wstring& path) {
    FILE* out = nullptr;
    if (_wfopen_s(&out, path.c_str(), L"w, ccs=UTF-8") != 0 || !out) return 1;
    std::vector<HWND> found;
    EnumWindows(CollectProc, (LPARAM)&found);
    for (HWND h : found) {
        wchar_t cls[128] = L"";
        GetClassNameW(h, cls, ARRAYSIZE(cls));
        const DWORD pid = AppProcess(h);
        fwprintf(out, L"%p\t%s\t%lu\t%s\t%s\t%s\n", h, IsIconic(h) ? L"minimized" : L"open", pid,
                 ProgramPath(pid).c_str(), cls, WindowTitle(h).c_str());
    }
    fclose(out);
    return 0;
}

// Creates the window and runs until it is closed. Everything acquired here is
// released again on every way out.
static int Run(HINSTANCE inst, const Options& opt) {
    auto cleanup = [&] {
        if (g_wnd && IsWindow(g_wnd)) DestroyWindow(g_wnd);
        g_wnd = nullptr;
        FreeRows();
        if (g_font) DeleteObject(g_font);
        g_font = nullptr;
        Log(L"exit");
        if (g_log) fclose(g_log);
        g_log = nullptr;
    };

    if (!opt.logPath.empty()) g_log = _wfsopen(opt.logPath.c_str(), L"w, ccs=UTF-8", _SH_DENYWR); // others may read it

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    g_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kWindowClass, L"Task pop", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            inst, nullptr);
    if (!g_wnd) {
        cleanup();
        return 2;
    }

    ApplyHotkey(ReadHotkeySetting());
    Log(L"started window=%p", g_wnd);
    if (g_hotVk && !g_hotRegistered) {
        const std::wstring text = L"The hotkey " + g_hotText +
                                  L" is in use by another program, so it does not open the window list.\n\n"
                                  L"Start taskpop.exe again to open the list, or choose another hotkey:\n"
                                  L"taskpop.exe --hotkey Ctrl+Alt+W";
        MessageBoxW(nullptr, text.c_str(), L"Task pop", MB_OK | MB_ICONWARNING);
    }

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    cleanup();
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    g_iniPath = exePath;
    const size_t dotPos = g_iniPath.find_last_of(L'.');
    if (dotPos != std::wstring::npos) g_iniPath.resize(dotPos);
    g_iniPath += L".ini";

    const Options opt = ParseCommandLine();

    if (opt.exit) {
        if (HWND running = FindWindowW(kWindowClass, nullptr)) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }
    if (!opt.listPath.empty()) return WriteList(opt.listPath);

    // --hotkey saves the setting; whichever instance is (or becomes) the running one reads it from the ini.
    if (opt.hasHotkey) {
        UINT mods, vk;
        if (ParseHotkey(opt.hotkey, &mods, &vk)) {
            WritePrivateProfileStringW(L"keys", L"hotkey", opt.hotkey.c_str(), g_iniPath.c_str());
        } else {
            const std::wstring text = L"The hotkey \"" + opt.hotkey +
                                      L"\" was not understood, so the hotkey was not changed.\n\n"
                                      L"Examples: Ctrl+Alt+W, Win+Shift+Q, Win+F12, none.\n"
                                      L"Keys other than F1-F24 need Ctrl, Alt or Win.";
            MessageBoxW(nullptr, text.c_str(), L"Task pop", MB_OK | MB_ICONWARNING);
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\TaskPop.SingleInstance");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running. With --hotkey, the running one switches to the new hotkey.
        // Started with no arguments, it opens the list. Other options only make
        // sense at the start and are ignored here.
        if (HWND running = FindWindowW(kWindowClass, nullptr)) {
            if (opt.hasHotkey) PostMessageW(running, kMsgReloadHotkey, 0, 0);
            if (!opt.any) {
                DWORD pid = 0;
                GetWindowThreadProcessId(running, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(running, kMsgShow, 0, 0);
            }
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    const int result = Run(inst, opt);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
