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
//     Up / Down                    select a window (wraps around)
//     Home / End, PgUp / PgDn      first / last, one page
//     Tab                          close the list and open traypop's list of
//                                  tray icons in its place, when traypop.exe is
//                                  running (without it: select the next window,
//                                  Shift+Tab the one before)
//     letters, digits              find a window by its title or program: the
//                                  selection goes to the best row, the others are
//                                  drawn darker, and Up / Down, Home / End and
//                                  PgUp / PgDn go from one found row to another.
//                                  Backspace takes a letter back (poplist.h)
//     Left / Right                 with more than one monitor: only the windows on
//                                  the left or the right one; the opposite key goes
//                                  back to all. Typing looks on this monitor first,
//                                  then on all. The small boxes at the end of a row
//                                  show on which monitor the window is
//     Ctrl+Enter                   switch to the window and bring it to the monitor
//                                  the list is on
//     Enter or Space               switch to the window (restores it if minimized);
//                                  Space in the middle of a typed text is a space
//     Delete                       close the window; the list stays open
//     Shift+Delete                 kill the window's program, with all its windows,
//                                  without asking the program: for one that hangs.
//                                  The bottom line asks first: Enter, or Esc
//     Esc                          take the typed text away; without one, close the
//                                  list, keyboard back to where it was
//     the hotkey again             close the list
//   A click on a row switches to that window. A minimized window has a grey
//   title. A blue mark shows the window that had the keyboard.
//   The title line drags the list; it opens in the middle again the next time. A
//   right-click on it opens a menu: key hints on or off, exit.
//   Under the list a line names these keys; [list] hints=0 in taskpop.ini
//   hides it. [list] monitor=active opens the list with only the windows on the
//   monitor it opens on, instead of all.
//
// Windows that want attention
//   A window that flashes (what made its taskbar button blink) is remembered
//   until it is activated or closed. Its row is orange, and the list
//   opens with that row selected. While the list is closed, a notice is shown
//   through notepop.exe, if that is running (see notepop.h); choosing the
//   notice switches to the window.
//
// Progress and overlay icons
//   What programs put on their taskbar button (a progress bar, a small icon on
//   top of the program's icon) is shown in the row: a bar under the title with
//   the percentage, and the small icon on the corner of the row's icon. This
//   comes from traycore.exe's records (traycore.h); without traycore running
//   the rows just do not have it.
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
#include "../common/poplist.h"
#include "../notepop/notepop.h"
#include "../traypop/traycore.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shcore.lib")
// Message boxes and other Windows controls with the current look (Common Controls version 6).
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' " \
                        "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const wchar_t kWindowClass[] = L"TaskPopWindow";
static const wchar_t kDefaultHotkey[] = L"Win+Shift+Q";
enum { kHotkeyId = 1 };
enum { kTimerRefresh = 1, kTimerAttention = 2 };
enum { kCmdHints = 1, kCmdExit = 2, kCmdUpdate = 3 };
enum : UINT { kMsgShow = WM_APP + 1, kMsgReloadHotkey = WM_APP + 2 };

struct Row { // one open window
    HWND hwnd = nullptr;
    std::wstring title; // never empty: "(no title)" stands in
    DWORD pid = 0;      // the process of its program (for a store app: the app, not the frame's host)
    std::wstring path;  // full path of that program's file, empty if it cannot be read
    std::wstring exe;   // file name part of path
    HICON icon = nullptr;
    bool ownIcon = false; // loaded from the program file: ours to destroy
    HMONITOR mon = nullptr;
    bool minimized = false;
    bool attention = false; // it flashed and has not been activated since
    UINT progressState = 0; // TRAYCORE_PROGRESS_*, 0 = no progress shown
    UINT progressValue = 0; // 0 .. TRAYCORE_PROGRESS_FULL
    HICON overlay = nullptr; // small icon the program put on its taskbar button; traycore's, only drawn here
};

struct Attention { // a window that wants the user
    HWND hwnd;
    bool noticed; // notepop has taken the notice for it
    ULONGLONG lastFlash; // tick count
};

static const ULONGLONG kFlashPauseMs = 5000; // a flash after such a pause is a new event

static HWND g_wnd;
static std::vector<Attention> g_attention;
static UINT g_msgShell;  // Windows' reports about top-level windows ("SHELLHOOK")
static UINT g_msgChosen; // notepop: the user chose one of our notices
static UINT g_msgOpen;     // another tool asks for the list ("TaskPop.Open"; traypop sends it on Tab)
static UINT g_msgOpenTray; // what opens traypop's list ("TrayPop.Open")
static bool g_hints = true; // setting [list] hints=0: no key hints under the list
static std::vector<Row> g_rows;
static int g_sel;     // selected row
static int g_top;     // first row drawn (the list scrolls when it is taller than the monitor allows)
static int g_visible; // rows drawn
static bool g_shown;
static bool g_moved;          // the user dragged the open list: it stays there until it closes
static bool g_opening;        // taking the keyboard: losing it for a moment does not close the list
static HWND g_prev;           // the window that had the keyboard when the list opened
static std::vector<HMONITOR> g_monitors; // from left to right
static HMONITOR g_listMon;    // the monitor the list is on
static HMONITOR g_only;       // only windows on this monitor are listed, null: all
static std::wstring g_clock;  // the date and time as last drawn
static RECT g_area;           // work area of the monitor the list is on
static UINT g_dpi = 96;
static PopListFonts g_fonts;  // made for g_dpi
static int g_titleWidth, g_exeWidth;
static PopListFind g_find;    // what was typed to find a window
static PopListKill g_kill;    // the question whether to kill a program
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
static int RowHeight() { return IconSize() + Scale(14); }
static int Margin() { return Scale(4); }
static int TitleHeight() { return PopListTitleHeight(g_fonts); } // Layout() has made the fonts
static int ListTop() { return TitleHeight() + Margin(); }        // where the first row starts
static int IconLeft() { return Scale(13); } // from the row's left edge; the mark sits in this space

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

// ---------------------------------------------------------------------------
// Progress and overlay icons, from traycore's records
// ---------------------------------------------------------------------------

static HANDLE g_tasksMap;
static const TrayCoreTasks* g_tasksShared; // traycore's shared memory, null until traycore has run once
static TrayCoreTasks g_tasks;              // our copy of it
static bool g_haveTasks;                   // g_tasks holds a good copy

// Takes a fresh copy of the records. traycore may start after this program,
// so its memory is looked for until it is there.
static void ReadTaskExtras() {
    g_haveTasks = false;
    if (!g_tasksShared) {
        g_tasksMap = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_TASKS_MAPPING_NAME);
        if (!g_tasksMap) return;
        g_tasksShared = (const TrayCoreTasks*)MapViewOfFile(g_tasksMap, FILE_MAP_READ, 0, 0, 0);
        if (!g_tasksShared) {
            CloseHandle(g_tasksMap);
            g_tasksMap = nullptr;
            return;
        }
    }
    g_haveTasks = TrayCoreReadTasks(g_tasksShared, &g_tasks);
}

// The record for a listed window. Programs name their main window, or a window
// inside it.
static const TrayCoreTask* TaskExtras(HWND h) {
    if (!g_haveTasks) return nullptr;
    for (const TrayCoreTask& task : g_tasks.tasks) {
        if (!task.used) continue;
        const HWND named = (HWND)(LONG_PTR)(LONG)task.hwnd;
        if (named == h || GetAncestor(named, GA_ROOT) == h) return &task;
    }
    return nullptr;
}

static bool ShowsPercent(UINT state) { return state != TRAYCORE_PROGRESS_NONE && state != TRAYCORE_PROGRESS_INDETERMINATE; }
static int Percent(UINT value) { return (int)MulDiv((int)std::min<UINT>(value, TRAYCORE_PROGRESS_FULL), 100, TRAYCORE_PROGRESS_FULL); }

// ---------------------------------------------------------------------------
// Windows that want attention
// ---------------------------------------------------------------------------

static Attention* FindAttention(HWND h) {
    for (Attention& a : g_attention)
        if (a.hwnd == h) return &a;
    return nullptr;
}

// How Windows reports flashing: while a window blinks, "flash on" (HSHELL_FLASH)
// and a plain redraw report (HSHELL_REDRAW) alternate, about twice a second. The
// same redraw report is sent when a window changes its title or icon, so it
// says nothing about the flashing having ended. A window therefore stays marked
// from its first flash until it is activated or closed, the way its taskbar
// button stayed lit. A program that stops its own flashing without being
// activated stays marked too.

// A window flashed. Remember it and put up a notice. Flashing repeats, so a
// notice that notepop did not take (it was not running) is offered again. So is
// one for a window that flashes again after a pause: notepop takes a notice away
// after a while, and this is something new.
static void AttentionOn(HWND h) {
    if (!IsTaskWindow(h) || h == GetForegroundWindow()) return;
    Attention* a = FindAttention(h);
    if (!a) {
        g_attention.push_back({h, false, 0});
        a = &g_attention.back();
        Log(L"attention on %p \"%s\"", h, WindowTitle(h).c_str());
        SetTimer(g_wnd, kTimerAttention, 1000, nullptr);
    }
    const ULONGLONG now = GetTickCount64();
    if (now - a->lastFlash >= kFlashPauseMs) a->noticed = false;
    a->lastFlash = now;
    if (!a->noticed) {
        const std::wstring exe = FileName(ProgramPath(AppProcess(h)));
        a->noticed = NotePopShow(g_wnd, (UINT64)(UINT_PTR)h, WindowTitle(h).c_str(), exe.c_str(), WindowIcon(h), 0);
        if (a->noticed) Log(L"notice shown for %p", h);
    }
}

static void AttentionOff(HWND h, const wchar_t* why) {
    for (size_t i = 0; i < g_attention.size(); ++i) {
        if (g_attention[i].hwnd != h) continue;
        Log(L"attention off %p (%s)", h, why);
        if (g_attention[i].noticed) NotePopRemove(g_wnd, (UINT64)(UINT_PTR)h);
        g_attention.erase(g_attention.begin() + i);
        if (g_attention.empty()) KillTimer(g_wnd, kTimerAttention);
        return;
    }
}

// Once a second while windows want attention: drop those that went away without
// a report (hidden by their program, or gone).
static void CheckAttention() {
    for (int i = (int)g_attention.size() - 1; i >= 0; --i) {
        const HWND h = g_attention[i].hwnd;
        if (!IsWindow(h) || !IsWindowVisible(h)) AttentionOff(h, L"it is gone");
    }
}

// The monitors from left to right (from top to bottom when one is above another).
static std::vector<HMONITOR> Monitors() {
    struct Found {
        HMONITOR mon;
        RECT rc;
    };
    std::vector<Found> found;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR mon, HDC, LPRECT rc, LPARAM lp) -> BOOL {
            ((std::vector<Found>*)lp)->push_back({mon, *rc});
            return TRUE;
        },
        (LPARAM)&found);
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.rc.left != b.rc.left ? a.rc.left < b.rc.left : a.rc.top < b.rc.top;
    });
    std::vector<HMONITOR> monitors;
    for (const Found& f : found) monitors.push_back(f.mon);
    return monitors;
}

// Reads the open windows again. A window that was already listed keeps its
// icon and program name; the selection stays on its window. Returns true when
// anything the list shows has changed.
static bool Refresh() {
    std::vector<HWND> found;
    EnumWindows(CollectProc, (LPARAM)&found);
    g_monitors = Monitors();
    if (std::find(g_monitors.begin(), g_monitors.end(), g_only) == g_monitors.end()) g_only = nullptr; // it was unplugged
    if (g_only)
        found.erase(std::remove_if(found.begin(), found.end(),
                                   [](HWND h) { return MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) != g_only; }),
                    found.end());
    ReadTaskExtras();
    const HWND selected = g_sel >= 0 && g_sel < (int)g_rows.size() ? g_rows[g_sel].hwnd : nullptr;

    bool changed = found.size() != g_rows.size();
    std::vector<Row> rows;
    rows.reserve(found.size());
    for (size_t i = 0; i < found.size(); ++i) {
        Row row;
        row.hwnd = found[i];
        row.title = WindowTitle(found[i]);
        row.mon = MonitorFromWindow(found[i], MONITOR_DEFAULTTONEAREST); // minimized: where it was before
        row.minimized = IsIconic(found[i]) != FALSE;
        row.attention = FindAttention(found[i]) != nullptr;
        if (const TrayCoreTask* extras = TaskExtras(found[i])) {
            row.progressState = extras->progressState;
            row.progressValue = extras->progressValue;
            row.overlay = (HICON)(LONG_PTR)(LONG)extras->overlay;
        }
        if (i >= g_rows.size() || g_rows[i].hwnd != row.hwnd || g_rows[i].title != row.title ||
            g_rows[i].mon != row.mon || g_rows[i].minimized != row.minimized || g_rows[i].attention != row.attention ||
            g_rows[i].progressState != row.progressState || g_rows[i].progressValue != row.progressValue ||
            g_rows[i].overlay != row.overlay)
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

// The little boxes at the end of a row, one for each monitor. None with one monitor.
static int BoxWidth() { return Scale(9); }
static int BoxGap() { return Scale(3); }
static int MonitorMarkWidth() {
    const int count = (int)g_monitors.size();
    return count > 1 ? count * BoxWidth() + (count - 1) * BoxGap() : 0;
}

static void MeasureColumns(int width) {
    PopListEnsureFonts(&g_fonts, g_dpi);
    HDC dc = GetDC(g_wnd);
    HGDIOBJ old = SelectObject(dc, g_fonts.rows);
    int exe = 0;
    for (const Row& row : g_rows) exe = std::max(exe, PopListTextWidth(dc, row.exe.c_str(), row.exe.size()));
    SelectObject(dc, old);
    ReleaseDC(g_wnd, dc);
    g_exeWidth = std::min(exe + Scale(2), width / 4);
    // The title has the rest; a longer one is cut with "...".
    g_titleWidth = std::max(1, width - 2 * Margin() - IconLeft() - IconSize() - 2 * Scale(8) - Scale(14) - g_exeWidth -
                                   (MonitorMarkWidth() ? MonitorMarkWidth() + Scale(14) : 0));
}

static int g_hintsTop; // y of the line of key hints

// traypop's window, when traypop.exe is running: Tab goes to its list.
static HWND TrayList() { return FindWindowW(L"TrayPopWindow", nullptr); }

static void KeepSelectionVisible() {
    const int count = (int)g_rows.size();
    g_sel = count ? std::min(std::max(g_sel, 0), count - 1) : 0;
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + g_visible) g_top = g_sel - g_visible + 1;
    g_top = std::min(std::max(g_top, 0), std::max(0, count - g_visible));
}

// Sizes the window for the current rows and centres it on the monitor.
static void Layout() {
    const int rowHeight = RowHeight();
    const int areaWidth = g_area.right - g_area.left, areaHeight = g_area.bottom - g_area.top;
    const int width = PopListWidth(areaWidth, g_dpi);
    MeasureColumns(width);
    const int hintsHeight = g_hints || g_kill.active() ? PopListHintsHeight(g_fonts) : 0;
    const int maxRows = std::max(1, (areaHeight * 8 / 10 - ListTop() - Margin() - hintsHeight) / rowHeight);
    g_visible = std::min((int)g_rows.size(), maxRows);
    KeepSelectionVisible();

    g_hintsTop = ListTop() + Margin() + std::max(1, g_visible) * rowHeight;
    const int height = g_hintsTop + hintsHeight;
    POINT at = {g_area.left + (areaWidth - width) / 2, g_area.top + (areaHeight - height) / 2};
    RECT now;
    if (g_moved && GetWindowRect(g_wnd, &now)) at = {now.left, now.top};
    SetWindowPos(g_wnd, HWND_TOPMOST, at.x, at.y, width, height, SWP_NOACTIVATE | (g_shown ? SWP_SHOWWINDOW : 0));
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static RECT RowRect(int index) {
    RECT client;
    GetClientRect(g_wnd, &client);
    RECT rc = {Margin(), ListTop() + (index - g_top) * RowHeight(), client.right - Margin(), 0};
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

// Makes a window the foreground window, also when this process was not the
// one the user last worked in.
static bool BringForward(HWND target) {
    if (GetForegroundWindow() == target) return true;
    if (SetForegroundWindow(target) || GetForegroundWindow() == target) return true;

    // We were asked from a process without foreground rights. Borrow them from
    // the thread that owns the foreground window.
    const HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    if (fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE)) {
        SetForegroundWindow(target);
        AttachThreadInput(me, fgThread, FALSE);
    }
    if (GetForegroundWindow() == target) return true;

    // Last resort: input injected by this process counts as the user's own.
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetForegroundWindow(target);
    return GetForegroundWindow() == target;
}

// Makes the list the foreground window so it receives key presses.
static bool TakeKeyboard() { return BringForward(g_wnd); }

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
    g_find.clear();
    g_kill.clear();
    Log(L"closed, keyboard %s", giveBack ? L"given back" : L"left where it is");
}

// Where the list starts. The first row is normally the window in use; the one used
// before it is where a switch most often goes. A window that wants attention comes
// before that.
static void SelectDefault() {
    g_sel = g_rows.size() > 1 && g_rows[0].hwnd == g_prev ? 1 : 0;
    for (size_t i = 0; i < g_rows.size(); ++i) {
        if (!g_rows[i].attention) continue;
        g_sel = (int)i;
        break;
    }
    g_top = 0;
}

static void ShowList() {
    if (g_shown) {
        TakeKeyboard();
        return;
    }
    const HWND fg = GetForegroundWindow();
    g_prev = fg;
    g_hints = GetPrivateProfileIntW(L"list", L"hints", 1, g_iniPath.c_str()) != 0;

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
    g_listMon = mon;
    UINT dpiX = 96, dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) g_dpi = dpiX;

    FreeRows();
    g_find.clear();
    wchar_t which[16];
    GetPrivateProfileStringW(L"list", L"monitor", L"all", which, ARRAYSIZE(which), g_iniPath.c_str());
    g_only = nullptr;
    if (_wcsicmp(which, L"active") == 0) {
        g_only = mon;
        for (const Attention& a : g_attention) // it must not go unseen on another monitor
            if (IsWindow(a.hwnd) && MonitorFromWindow(a.hwnd, MONITOR_DEFAULTTONEAREST) != mon) g_only = nullptr;
    }
    Refresh();
    if (g_only && g_rows.empty()) { // nothing here: an empty list is of no use
        g_only = nullptr;
        Refresh();
    }
    SelectDefault();

    g_moved = false;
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
    Log(L"opened with %u windows%s, row %d selected, on monitor %ld,%ld-%ld,%ld, dpi %u, previous window %p",
        (UINT)g_rows.size(), g_only ? L" of this monitor" : L"", g_sel, g_area.left, g_area.top, g_area.right, g_area.bottom, g_dpi, g_prev);
    for (size_t i = 0; i < g_rows.size(); ++i)
        Log(L"  row %u %p pid %lu %s%s%s%s%s \"%s\"", (UINT)i, g_rows[i].hwnd, g_rows[i].pid, g_rows[i].path.c_str(),
            g_rows[i].minimized ? L" (minimized)" : L"", g_rows[i].attention ? L" (attention)" : L"",
            g_rows[i].progressState ? L" (progress)" : L"", g_rows[i].overlay ? L" (overlay icon)" : L"",
            g_rows[i].title.c_str());
    LogSelection();
}

// Moves a window to the monitor the list is on: the same place and size there, in
// proportion, and maximized or minimized-from-maximized as it was. Everything is
// only posted, so a program that hangs cannot hold up the list.
static void BringHere(HWND target) {
    const HMONITOR from = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    MONITORINFO a = {sizeof(a)}, b = {sizeof(b)};
    WINDOWPLACEMENT wp = {sizeof(wp)};
    if (from == g_listMon || !GetMonitorInfoW(from, &a) || !GetMonitorInfoW(g_listMon, &b) || !GetWindowPlacement(target, &wp)) return;
    const bool maximized = IsZoomed(target) || (IsIconic(target) && (wp.flags & WPF_RESTORETOMAXIMIZED));
    const int fromW = std::max<int>(1, a.rcWork.right - a.rcWork.left), fromH = std::max<int>(1, a.rcWork.bottom - a.rcWork.top);
    const int toW = b.rcWork.right - b.rcWork.left, toH = b.rcWork.bottom - b.rcWork.top;
    RECT& rc = wp.rcNormalPosition;
    const int width = std::min(MulDiv(rc.right - rc.left, toW, fromW), toW), height = std::min(MulDiv(rc.bottom - rc.top, toH, fromH), toH);
    // A maximized window can have its ordinary place on another monitor than the one it is
    // on: keep the result inside.
    const int x = std::min(std::max(MulDiv(rc.left - a.rcWork.left, toW, fromW), 0), toW - width);
    const int y = std::min(std::max(MulDiv(rc.top - a.rcWork.top, toH, fromH), 0), toH - height);
    rc = {b.rcWork.left + x, b.rcWork.top + y, b.rcWork.left + x + width, b.rcWork.top + y + height};
    wp.showCmd = SW_SHOWNOACTIVATE;
    wp.flags = WPF_ASYNCWINDOWPLACEMENT;
    const BOOL moved = SetWindowPlacement(target, &wp);
    if (moved && maximized) ShowWindowAsync(target, SW_MAXIMIZE);
    Log(L"bring %p to this monitor%s%s", target, maximized ? L", maximized" : L"",
        moved ? L"" : L" - refused (the program probably runs as administrator)");
    if (!moved) MessageBeep(MB_ICONWARNING);
}

static void SwitchTo(int index, bool bringHere = false) {
    if (index < 0 || index >= (int)g_rows.size()) return;
    const HWND target = g_rows[index].hwnd; // the rows are freed as soon as the list loses the keyboard
    Log(L"switch to %p \"%s\"", target, g_rows[index].title.c_str());
    if (bringHere && MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST) != g_listMon) BringHere(target);
    else if (IsIconic(target)) ShowWindowAsync(target, SW_RESTORE);
    const BOOL ok = SetForegroundWindow(target);
    if (!ok) Log(L"the window did not take the keyboard");
    HideList(false);
}

// The user chose our notice in notepop: go to the window it is about.
static void GoToWindow(HWND target) {
    if (!IsWindow(target)) {
        AttentionOff(target, L"window is gone");
        return;
    }
    if (g_shown) HideList(false);
    if (IsIconic(target)) ShowWindowAsync(target, SW_RESTORE);
    const bool ok = BringForward(target);
    Log(L"notice chosen: switch to %p \"%s\"%s", target, WindowTitle(target).c_str(), ok ? L"" : L" - it did not take the keyboard");
}

// Asks the window to close, the way its own close button does. A program that
// has something to ask first ("Save changes?") shows its question and the list
// closes, because that question gets the keyboard.
static void CloseWindowOf(int index) {
    if (index < 0 || index >= (int)g_rows.size()) return;
    // A window of a program that runs as administrator does not take messages from us.
    const BOOL sent = PostMessageW(g_rows[index].hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
    Log(L"close %p \"%s\"%s", g_rows[index].hwnd, g_rows[index].title.c_str(),
        sent ? L"" : L" - refused (the program probably runs as administrator)");
    if (!sent) MessageBeep(MB_ICONWARNING);
}

static int RankOf(const Row& row) { return PopListRank(g_find, row.title, row.exe); }

// With a text typed: selects the next found row in the direction of "delta", or
// the last one that way when the step is longer than one row. False: none is
// left (its window was closed), so that the selection moves as without a text.
static bool MoveToFound(int delta, bool wrap) {
    const int count = (int)g_rows.size(), dir = delta > 0 ? 1 : -1;
    bool any = false;
    for (const Row& row : g_rows) any = any || RankOf(row) >= 0;
    if (!any) return false;
    int target = g_sel;
    if (delta == 1 || delta == -1) {
        for (int step = 1; step <= count; ++step) {
            const int i = g_sel + dir * step;
            if (!wrap && (i < 0 || i >= count)) break;
            target = ((i % count) + count) % count;
            if (RankOf(g_rows[target]) >= 0) break;
            target = g_sel;
        }
    } else {
        for (target = dir > 0 ? count - 1 : 0; RankOf(g_rows[target]) < 0; target -= dir) {
        }
    }
    g_sel = target;
    KeepSelectionVisible();
    InvalidateRect(g_wnd, nullptr, FALSE);
    LogSelection();
    return true;
}

static void MoveSelection(int delta, bool wrap) {
    if (g_kill.active()) return; // the question is about the selected row
    const int count = (int)g_rows.size();
    if (!count) return;
    if (g_find.active() && MoveToFound(delta, wrap)) return;
    int sel = g_sel + delta;
    if (wrap) sel = (sel % count + count) % count;
    g_sel = std::min(std::max(sel, 0), count - 1);
    KeepSelectionVisible();
    InvalidateRect(g_wnd, nullptr, FALSE);
    LogSelection();
}

// Selects the row the typed text fits best. Among equals the window in use comes
// last (the user is there already), and a selected row stays selected. False: no
// row has the text.
static bool SelectFound() {
    int best = -1, bestRank = INT_MAX;
    for (int i = 0; i < (int)g_rows.size(); ++i) {
        const int fits = RankOf(g_rows[i]);
        if (fits < 0) continue;
        const int rank = fits * 4 + (g_rows[i].hwnd == g_prev ? 2 : 0) + (i == g_sel ? 0 : 1);
        if (rank < bestRank) {
            best = i;
            bestRank = rank;
        }
    }
    if (best < 0) return false;
    g_sel = best;
    KeepSelectionVisible();
    return true;
}

// Left and Right: the monitors from left to right, with "all" in the middle. So with
// two of them Left shows the left one, Right the right one, and the opposite key all.
static void StepMonitor(int dir) {
    if (g_kill.active() || g_monitors.size() < 2) return;
    std::vector<HMONITOR> steps = g_monitors;
    steps.insert(steps.begin() + steps.size() / 2, nullptr);
    const auto at = std::find(steps.begin(), steps.end(), g_only);
    const int next = (int)(at - steps.begin()) + dir;
    if (at == steps.end() || next < 0 || next >= (int)steps.size()) return;
    const HWND selected = g_sel < (int)g_rows.size() ? g_rows[g_sel].hwnd : nullptr;
    g_only = steps[next];
    Refresh();
    const bool kept = std::any_of(g_rows.begin(), g_rows.end(), [&](const Row& r) { return r.hwnd == selected; });
    if (!kept) SelectDefault();
    if (!kept && g_find.active()) SelectFound();
    Log(L"list: %s, %u windows", g_only ? L"one monitor" : L"all monitors", (UINT)g_rows.size());
    Layout();
    LogSelection();
}

// A typed character: find a window. One that would leave no row is not taken.
static void OnChar(wchar_t ch, LPARAM lp) {
    if (!g_shown || g_kill.active()) return;
    PopListFind before = g_find;
    if (!PopListTyped(&g_find, ch, lp)) return;
    bool found = SelectFound();
    if (!found && g_only) { // not on this monitor: look on all
        const HMONITOR only = g_only;
        g_only = nullptr;
        Refresh();
        found = SelectFound();
        if (!found) {
            g_only = only;
            Refresh();
        }
        Layout();
    }
    if (!found) {
        Log(L"find: nothing has \"%s\"", g_find.readings[0].text.c_str());
        g_find = std::move(before);
        return;
    }
    Log(L"find \"%s\"", g_find.readings[0].text.c_str());
    InvalidateRect(g_wnd, nullptr, FALSE);
    LogSelection();
}

// Tab: closes this list and opens traypop's list of tray icons in its place.
static void SwitchToTrayList() {
    const HWND tray = TrayList();
    if (!tray) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(tray, &pid);
    AllowSetForegroundWindow(pid); // it has to take the keyboard, and we are the one who has it
    Log(L"Tab: over to the tray list (%p)", tray);
    HideList(true);
    PostMessageW(tray, g_msgOpenTray, 0, 0);
}

// Shift+Delete: asks whether to kill the row's program.
static void AskKill(int index) {
    if (index < 0 || index >= (int)g_rows.size()) return;
    const DWORD pid = g_rows[index].pid;
    const int windows = (int)std::count_if(g_rows.begin(), g_rows.end(), [pid](const Row& r) { return r.pid == pid; });
    PopListAskKill(&g_kill, pid, g_rows[index].exe, windows);
    Log(L"kill, process %lu: %s", pid, g_kill.text.c_str());
    Layout(); // the question needs the bottom line, also with hints=0
}

// A key while the question is on show: only Enter and Esc count.
static void OnKillKey(WPARAM vk, bool repeat) {
    if (repeat) return;
    if (vk == VK_RETURN && g_kill.process) {
        const DWORD pid = g_kill.pid;
        const std::wstring exe = g_kill.exe;
        const bool ok = PopListDoKill(&g_kill);
        Log(L"killed %s, process %lu: %s", exe.c_str(), pid, ok ? L"yes" : L"refused");
        Layout(); // the list re-reads the windows by itself
    } else if (vk == VK_ESCAPE || (vk == VK_RETURN && !g_kill.process)) {
        Log(L"kill: no");
        g_kill.clear();
        Layout();
    }
}

static void OnKeyDown(WPARAM vk, LPARAM lp) {
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    const bool repeat = (lp & 0x40000000) != 0;
    if (g_kill.active()) {
        OnKillKey(vk, repeat);
        return;
    }
    switch (vk) {
    case VK_UP: MoveSelection(-1, true); break;
    case VK_DOWN: MoveSelection(1, true); break;
    case VK_TAB:
        // With traypop running Tab goes to its list. A Tab that is still held down
        // from there does nothing, or the two lists would take turns.
        if (!TrayList()) MoveSelection(shift ? -1 : 1, true);
        else if (!repeat) SwitchToTrayList();
        break;
    case VK_LEFT: if (!repeat) StepMonitor(-1); break;
    case VK_RIGHT: if (!repeat) StepMonitor(1); break;
    case VK_PRIOR: MoveSelection(-std::max(1, g_visible - 1), false); break;
    case VK_NEXT: MoveSelection(std::max(1, g_visible - 1), false); break;
    case VK_HOME: MoveSelection(-(int)g_rows.size(), false); break;
    case VK_END: MoveSelection((int)g_rows.size(), false); break;
    case VK_SPACE:
        if (g_find.active()) break; // part of the typed text (OnChar)
        SwitchTo(g_sel);
        break;
    case VK_RETURN: SwitchTo(g_sel, GetKeyState(VK_CONTROL) < 0); break;
    case VK_BACK:
        PopListBackspace(&g_find);
        InvalidateRect(g_wnd, nullptr, FALSE);
        break;
    case VK_DELETE:
        if (shift && !repeat) AskKill(g_sel);
        else if (!shift) CloseWindowOf(g_sel);
        break;
    case VK_ESCAPE:
        if (!g_find.active()) {
            HideList(true);
            break;
        }
        g_find.clear();
        InvalidateRect(g_wnd, nullptr, FALSE);
        break;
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

// What the title line says after the name.
static std::wstring ListName() {
    if (!g_only) return L"windows";
    const size_t at = std::find(g_monitors.begin(), g_monitors.end(), g_only) - g_monitors.begin();
    MONITORINFO a = {sizeof(a)}, b = {sizeof(b)};
    if (g_monitors.size() == 2 && GetMonitorInfoW(g_monitors[0], &a) && GetMonitorInfoW(g_monitors[1], &b) &&
        a.rcMonitor.right <= b.rcMonitor.left)
        return at ? L"windows on the right monitor" : L"windows on the left monitor";
    return L"windows on monitor " + std::to_wstring(at + 1);
}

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
    HBRUSH attention = CreateSolidBrush(RGB(240, 150, 40));
    HBRUSH track = CreateSolidBrush(RGB(74, 74, 74));
    HBRUSH full = CreateSolidBrush(RGB(170, 170, 170));
    FillRect(mem, &rc, back);
    FrameRect(mem, &rc, border);

    PopListEnsureFonts(&g_fonts, g_dpi);
    HGDIOBJ oldFont = SelectObject(mem, g_fonts.rows);
    SetBkMode(mem, TRANSPARENT);
    PopListDrawTitle(mem, g_fonts, {1, 1, rc.right - 1, TitleHeight()}, L"taskpop", ListName().c_str(),
                     PopListCount(g_rows.empty() ? -1 : g_sel, (int)g_rows.size()), g_clock = PopListClock());
    const UINT textFlags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    const int size = IconSize();
    for (int i = g_top; i < (int)g_rows.size() && i < g_top + g_visible; ++i) {
        const Row& row = g_rows[i];
        const RECT r = RowRect(i);
        if (i == g_sel) {
            FillRect(mem, &r, selected);
            FrameRect(mem, &r, accent);
        }
        if (row.attention || row.hwnd == g_prev) { // wants attention (orange), or had the keyboard (blue)
            const RECT mark = {r.left + Scale(4), r.top + Scale(5), r.left + Scale(7), r.bottom - Scale(5)};
            FillRect(mem, &mark, row.attention ? attention : accent);
        }
        const int iconX = r.left + IconLeft(), iconY = r.top + (r.bottom - r.top - size) / 2;
        DrawIconEx(mem, iconX, iconY, row.icon ? row.icon : LoadIconW(nullptr, IDI_APPLICATION), size, size, 0, nullptr,
                   DI_NORMAL);
        if (row.overlay) { // the program's small icon, on the lower right corner of its icon
            const int little = Scale(10);
            DrawIconEx(mem, iconX + size - little + Scale(4), iconY + size - little + Scale(4), row.overlay, little, little, 0,
                       nullptr, DI_NORMAL);
        }

        RECT text = {iconX + size + Scale(8), r.top, 0, r.bottom};
        text.right = text.left + g_titleWidth;
        if (row.progressState) {
            // A bar under the title: green while it runs, yellow paused, red on an
            // error; blue and full when the program is busy without a percentage.
            const COLORREF colour = row.progressState & TRAYCORE_PROGRESS_ERROR    ? RGB(232, 82, 82)
                                    : row.progressState & TRAYCORE_PROGRESS_PAUSED ? RGB(230, 190, 60)
                                    : ShowsPercent(row.progressState)              ? RGB(76, 194, 107)
                                                                                   : RGB(96, 165, 250);
            RECT bar = {text.left, r.bottom - Scale(4), text.right, r.bottom - Scale(2)};
            FillRect(mem, &bar, track);
            if (ShowsPercent(row.progressState))
                bar.right = bar.left + MulDiv(bar.right - bar.left, (int)std::min<UINT>(row.progressValue, TRAYCORE_PROGRESS_FULL),
                                              TRAYCORE_PROGRESS_FULL);
            HBRUSH fill = CreateSolidBrush(colour);
            FillRect(mem, &bar, fill);
            DeleteObject(fill);
            if (ShowsPercent(row.progressState)) { // the percentage, at the right end of the title's column
                wchar_t percent[8];
                swprintf_s(percent, L"%d%%", Percent(row.progressValue));
                SIZE widest = {};
                GetTextExtentPoint32W(mem, L"100%", 4, &widest);
                RECT at = {text.right - widest.cx, r.top, text.right, r.bottom};
                SetTextColor(mem, colour);
                DrawTextW(mem, percent, -1, &at, textFlags | DT_RIGHT);
                text.right = at.left - Scale(8);
            }
        }
        const bool dark = g_find.active() && RankOf(row) < 0; // a text is typed and this row does not have it
        SetTextColor(mem, dark            ? RGB(96, 96, 96)
                          : row.attention ? RGB(240, 150, 40)
                          : row.minimized ? RGB(150, 150, 150)
                                          : RGB(236, 236, 236));
        PopListDrawCell(mem, g_fonts, g_find, row.title, text);
        text.right = text.left + g_titleWidth;
        if (g_exeWidth && !row.exe.empty()) {
            text.left = text.right + Scale(14);
            text.right = text.left + g_exeWidth;
            SetTextColor(mem, dark ? RGB(80, 80, 80) : RGB(150, 150, 150));
            PopListDrawCell(mem, g_fonts, g_find, row.exe, text);
        }
        if (const int markWidth = MonitorMarkWidth()) { // which monitor it is on: the full box
            const int height = Scale(7), top = (r.top + r.bottom - height) / 2;
            int x = r.right - Scale(8) - markWidth;
            for (HMONITOR mon : g_monitors) {
                const RECT box = {x, top, x + BoxWidth(), top + height};
                if (mon == row.mon) FillRect(mem, &box, full);
                else FrameRect(mem, &box, border);
                x += BoxWidth() + BoxGap();
            }
        }
    }
    if (g_rows.empty()) {
        RECT text = {Margin(), ListTop(), rc.right - Margin(), ListTop() + RowHeight()};
        SetTextColor(mem, RGB(150, 150, 150));
        DrawTextW(mem, L"No windows", -1, &text, textFlags | DT_CENTER);
    }
    if (g_hints || g_kill.active()) {
        const bool typed = g_find.active();
        std::vector<PopListHint> hints = {{L"\u2191\u2193", typed ? L"next found" : L"select"}, {L"Enter", L"switch"}};
        if (g_monitors.size() > 1) {
            hints.push_back({L"Ctrl+Enter", L"bring here"});
            hints.push_back({L"\u2190\u2192", L"monitor"});
        }
        hints.push_back({L"Del", L"close window"});
        hints.push_back({L"Shift+Del", L"kill"});
        if (!typed) hints.push_back({L"a-z", L"find"});
        if (!typed && TrayList()) hints.push_back({L"Tab", L"tray"});
        hints.push_back({L"Esc", typed ? L"clear" : L"close"});
        const bool valid = g_sel >= 0 && g_sel < (int)g_rows.size();
        PopListDrawHints(mem, g_fonts, {1, g_hintsTop, rc.right - 1, rc.bottom - 1}, std::move(hints),
                         valid ? PopListFoundText(g_find, g_rows[g_sel].title, g_rows[g_sel].exe) : L"", g_kill);
    }
    SelectObject(mem, oldFont);

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    DeleteObject(back);
    DeleteObject(border);
    DeleteObject(selected);
    DeleteObject(accent);
    DeleteObject(attention);
    DeleteObject(track);
    DeleteObject(full);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

// The menu of the title line.
static void ShowTitleMenu() {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (g_hints ? MF_CHECKED : 0), kCmdHints, L"Key hints under the list");
    const bool notepop = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr) != nullptr; // it looks for all of us
    AppendMenuW(menu, MF_STRING | (notepop ? 0 : MF_GRAYED), kCmdUpdate,
                notepop ? L"Check for updates" : L"Check for updates  (notepop.exe is not running)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_wnd, nullptr);
    DestroyMenu(menu);
    if (cmd == kCmdHints) {
        g_hints = !g_hints;
        WritePrivateProfileStringW(L"list", L"hints", g_hints ? L"1" : L"0", g_iniPath.c_str());
        if (g_shown) Layout();
    }
    if (cmd == kCmdUpdate) NotePopCheckUpdates();
    if (cmd == kCmdExit) PostMessageW(g_wnd, WM_CLOSE, 0, 0);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_msgShell && msg == g_msgShell) { // Windows reports what happens to top-level windows
        const HWND about = (HWND)lp;
        switch (wp) {
        case HSHELL_FLASH: AttentionOn(about); break;
        case HSHELL_WINDOWACTIVATED:
        case HSHELL_RUDEAPPACTIVATED: AttentionOff(about, L"it was activated"); break;
        case HSHELL_WINDOWDESTROYED: AttentionOff(about, L"it was closed"); break;
        }
        return 0;
    }
    if (g_msgChosen && msg == g_msgChosen) {
        GoToWindow((HWND)wp);
        return 0;
    }
    if (g_msgOpen && msg == g_msgOpen) { // traypop, on Tab: open the list in its place
        ShowList();
        return 0;
    }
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
        if (wp == kTimerRefresh && g_shown) {
            if (Refresh()) Layout();
            else if (PopListClock() != g_clock) InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (wp == kTimerAttention) CheckAttention();
        return 0;
    case WM_KEYDOWN:
        OnKeyDown(wp, lp);
        return 0;
    case WM_CHAR:
        OnChar((wchar_t)wp, lp);
        return 0;
    case WM_LBUTTONDOWN: {
        const POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        if (pt.y < TitleHeight()) {
            // Windows does the dragging. The title is not made a caption (HTCAPTION): tools
            // that act on clicks on any window's caption would take the right-click.
            ReleaseCapture();
            SendMessageW(hwnd, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
            return 0;
        }
        const int row = HitTest(pt);
        if (row >= 0) SwitchTo(row);
        return 0;
    }
    case WM_RBUTTONUP:
        if ((short)HIWORD(lp) < TitleHeight()) ShowTitleMenu();
        return 0;
    case WM_ENTERSIZEMOVE:
        g_moved = true;
        return 0;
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
        DeregisterShellHookWindow(hwnd);
        NotePopClear(hwnd);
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
// window handle, open/minimized, process id, program path, window class, title,
// progress ("-", or state and percentage), overlay icon ("-", or "overlay" and its text).
static int WriteList(const std::wstring& path) {
    FILE* out = nullptr;
    if (_wfopen_s(&out, path.c_str(), L"w, ccs=UTF-8") != 0 || !out) return 1;
    std::vector<HWND> found;
    EnumWindows(CollectProc, (LPARAM)&found);
    ReadTaskExtras();
    for (HWND h : found) {
        wchar_t cls[128] = L"";
        GetClassNameW(h, cls, ARRAYSIZE(cls));
        const DWORD pid = AppProcess(h);
        wchar_t progress[48] = L"-", overlay[96] = L"-";
        if (const TrayCoreTask* extras = TaskExtras(h)) {
            const UINT state = extras->progressState;
            if (state)
                swprintf_s(progress, L"%s %d%%",
                           state & TRAYCORE_PROGRESS_ERROR ? L"error" : state & TRAYCORE_PROGRESS_PAUSED ? L"paused"
                           : state & TRAYCORE_PROGRESS_NORMAL ? L"normal" : L"busy",
                           ShowsPercent(state) ? Percent(extras->progressValue) : 0);
            if (extras->overlay) swprintf_s(overlay, L"overlay %.63s", extras->overlayText);
        }
        fwprintf(out, L"%p\t%s\t%lu\t%s\t%s\t%s\t%s\t%s\n", h, IsIconic(h) ? L"minimized" : L"open", pid,
                 ProgramPath(pid).c_str(), cls, WindowTitle(h).c_str(), progress, overlay);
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
        PopListFreeFonts(&g_fonts);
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

    g_msgChosen = RegisterWindowMessageW(NOTEPOP_CHOSEN_MSG);
    g_msgOpen = RegisterWindowMessageW(L"TaskPop.Open");
    g_msgOpenTray = RegisterWindowMessageW(L"TrayPop.Open");
    g_msgShell = RegisterWindowMessageW(L"SHELLHOOK");
    const BOOL hooked = RegisterShellHookWindow(g_wnd); // to hear about flashing windows
    ApplyHotkey(ReadHotkeySetting());
    Log(L"started window=%p, window reports %s", g_wnd, hooked ? L"on" : L"not available");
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
