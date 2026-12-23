// notepop.cpp - shows small notices at the left end of the taskbar, or where it
// would be when it is hidden, for Windows 10/11. It stands in for what a
// flashing taskbar button did: telling the user that something wants attention
// while nothing else shows it.
// notepop.h says how other programs use it.
//
// How it works
//   Other programs send notices (notepop.h). A notice appears as a card (icon,
//   title, text) on an orange-brown background for a few seconds and then
//   shrinks to its icon. Nothing blinks: a new notice shows by its colour. The
//   icon goes away after 30 seconds ([notices] ttl), or earlier when the program
//   that sent the notice takes it away. This time begins with the first key press
//   or mouse move after the notice came, so nothing comes and goes while the user
//   is away. All notices sit in one strip at the left end of the taskbar, on the
//   monitor of the active window; the strip is hidden while there are none. It never
//   takes the keyboard.
//
//   The strip's window is owned by that monitor's taskbar. Windows then keeps it
//   in front of the taskbar, also when the Start menu lifts the taskbar above
//   all ordinary windows. Being always-on-top alone is not enough: the taskbar
//   is that too, and covers the strip each time it is used. Windows destroys an
//   owned window together with its owner, so the strips (one for each taskbar)
//   are windows of their own that are made again when Explorer restarts; the
//   notices stay with the hidden main window. Without a taskbar the strip is an
//   ordinary always-on-top window.
//
//   While a full screen window covers the taskbar the strip is hidden, and the
//   time of the notices begins anew when it is back. Windows does not do this by
//   itself: it takes the taskbar out of the always-on-top windows but leaves
//   the strip there, and afterwards puts the taskbar in front of the strip.
//
//   notepop does not know what a notice is about. Choosing a notice tells its
//   sender, which then does the right thing (switches to the window, opens its
//   list).
//
//   A program can also keep live items in the strip: icons that are not notices
//   and stay until the program takes them away (traypop does this for tray
//   icons that change often). They have no orange line and sit at the corner
//   end of the strip, so they do not move when notices come and go.
//
//   Lines: they show which monitor has the keyboard, so that it can be seen from
//   the corner of the eye. One at the bottom of the taskbar is always there on
//   the active window's monitor. Two at the left and right edge blink for a few
//   seconds when that becomes another monitor. Clicks go through all of them, and
//   a side line the mouse comes to is hidden meanwhile. The bottom one
//   is owned by the taskbar, like the strip. They have nothing to do with the
//   notices except the way the monitor and its taskbar are found.
//
//   New versions: notepop looks for them on GitHub, for all the programs in its
//   folder, once a day if the user said so (a notice asks) or when NP_UPDATE
//   asks for it. It says what it found with notices of its own. A message box
//   comes only after the user chose one or asked; nothing is installed without
//   its "Yes". third_party/ghupdate does the rest.
//
// Use
//     click on a notice         choose it (the sender acts on it)
//     the hotkey                choose the newest notice
//     right-click on a notice   remove it without doing anything
//     click or right-click on a live item   passed to the sender
//
// Usage
//   notepop.exe [--log FILE] [--hotkey COMBO]
//   notepop.exe --exit                  close the running instance
//   notepop.exe --update                make the running instance look for a new version
//   notepop.exe --show TITLE [TEXT]     show a notice in the running instance
//                                       (for scripts; it goes away when chosen)
//
//   --hotkey sets the global hotkey and remembers it in notepop.ini, for
//   example "Ctrl+Alt+G", "Win+F12" or "none". The default is Win+Shift+G.
//   It also works while the program is running: the running one switches over.
//   Keys other than F1-F24 need Ctrl, Alt or Win.
//
//   notepop.ini, next to the program:
//     [place]
//     corner=taskbar-left       on the taskbar; or a corner of the free area:
//                               bottom-left, bottom-right, top-left, top-right
//     monitor=window            the active window's; or mouse (the one the mouse is on), or primary
//     [lines]
//     width=3                   of the side lines, in pixels at 100% scaling; 0 = no lines at all
//     height=50                 the side lines, in percent of the monitor's height; 0 = none
//     seconds=3                 how long the side lines show when the monitor changes; 0 = always
//     blink=300                 they are on and off for this many milliseconds; 0 = they do not blink
//     bottom=100                the line on the taskbar, in percent of the monitor's width; 0 = none
//     bottom_width=2            how thick that one is, in pixels at 100% scaling
//     color=#00D26A             red, green, blue
//     [notices]
//     ttl=30                    seconds a notice stays; 0 = until its sender takes it away
//     [keys]
//     hotkey=Win+Shift+G
//     [update]
//     check=yes                 look for a new version once a day; no = do not; not there = ask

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
#include <memory>
#include <string>
#include <vector>
#include "notepop.h"
#include "version.h"
#include <ghupdate/update.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "dwmapi.lib")
// Message boxes and other Windows controls with the current look (Common Controls version 6).
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' " \
                        "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const wchar_t kDefaultHotkey[] = L"Win+Shift+G";
static const ULONGLONG kCardMs = 6000; // how long a new notice stays a card
static const int kDefaultTtlSec = 30;  // how long a notice stays at all
static const UINT kTickMs = 250;
static const UINT kFollowMs = 50; // how often it is looked which monitor the active window (or the mouse) is on
static const size_t kMaxItems = 12;    // older notices make room for new ones
enum { kHotkeyId = 1 };
enum { kTimerTick = 1, kTimerUpdate = 2, kTimerFollow = 3, kTimerLines = 4 };
enum : UINT { kMsgReloadHotkey = WM_APP + 20, kMsgUpdate = WM_APP + 21 };

struct Item { // one notice
    HWND sender = nullptr;
    UINT64 key = 0;
    std::wstring title, text;
    HICON icon = nullptr;    // our own copy, or null for the default icon
    bool quiet = false;      // never a card
    bool live = false;       // not a notice: an icon that stays (NOTEPOP_LIVE)
    int ttlSec = 0;          // how long it stays, 0 = for ever
    bool waiting = true;     // its time has not begun: the user has done nothing since "since"
    DWORD since = 0;         // GetTickCount(), like the time of the last input
    bool cardOver = false;   // it has had its time as a card
    ULONGLONG cardUntil = 0; // tick counts, once its time has begun
    ULONGLONG expires = 0;
    bool card = false;       // how it was laid out
    RECT rc = {};            // its place in the strip
};

static const wchar_t kStripClass[] = L"NotePopStrip";
static const wchar_t kLineClass[] = L"NotePopLine";
static const wchar_t kDefaultLineColor[] = L"#00D26A"; // green: the notices are orange
static const int kDefaultLineWidth = 3;
static const int kDefaultBottomWidth = 2;
static const int kDefaultSideSeconds = 3;
static const int kDefaultBlinkMs = 300;
static const int kDefaultLineHeight = 50;   // percent of the monitor's height
static const int kDefaultBottomLength = 100; // percent of its width
static const int kLineReach = 8;          // the mouse is "on" a line from this many pixels away (at 100% scaling)

static HWND g_wnd;   // the main window, never shown: gets the messages of other programs
struct Strip { // a window that can show the notices
    HWND wnd;
    HWND owner; // the taskbar it was made for, or null
    bool line;  // the line at the bottom of the taskbar, not a strip
};
static std::vector<Strip> g_strips; // one for each taskbar, so that none has to be made while the Start menu is open
static HWND g_strip;                // the one in use, null when there is none
static std::vector<HWND> g_taskbars; // the ones found so far
static HINSTANCE g_inst;
static std::vector<Item> g_items; // oldest first
static UINT g_dpi = 96;
static HFONT g_font;  // made for g_dpi
static HFONT g_glyph; // the same, for the default icon; null when Windows' icon font is missing
static HMONITOR g_monitor;  // the one the strip was placed on
enum class Follow { Window, Mouse, Primary };
static Follow g_follow;     // setting: which monitor the strip goes to
static bool g_covered;      // a full screen window covers that monitor's taskbar: the strip is hidden
static bool g_onTaskbar;    // setting: the strip lies on the taskbar
enum { kLineLeft, kLineRight, kLineBottom, kLineCount };
struct Line {
    HWND wnd = nullptr; // the bottom one is one of g_strips
    RECT rc = {};       // its place on the screen; empty: it is not wanted
};
static Line g_lines[kLineCount];
static int g_lineReach = kLineReach;
static ULONGLONG g_sideSince;       // when the lines came to this monitor
static int g_sideMs, g_sideBlinkMs; // settings: how long the side lines show (0: always), and stay on or off (0: no blinking)
static HMONITOR g_linesMonitor; // the one they are on, null: not placed yet
static COLORREF g_lineColor;
static UINT g_msgChosen, g_msgTaskbarCreated;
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
static int StripHeight() { return Scale(42); } // also the width of a notice shown as an icon
static HWND HandleFromWire(UINT32 h) { return (HWND)(LONG_PTR)(LONG)h; }

static std::wstring BoundedString(const WCHAR* s, size_t cap) {
    size_t n = 0;
    while (n < cap && s[n]) ++n;
    return std::wstring(s, n);
}

static bool IsCard(const Item& item) { return !item.quiet && !item.live && !item.cardOver; }

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

// Windows 11's icon font, or Windows 10's; both have the same characters.
static HFONT GlyphFont(int height) {
    HDC dc = GetDC(nullptr);
    HFONT font = nullptr;
    for (const wchar_t* face : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
        font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
        if (!font) continue;
        HGDIOBJ old = SelectObject(dc, font);
        wchar_t got[LF_FACESIZE] = L"";
        GetTextFaceW(dc, ARRAYSIZE(got), got);
        SelectObject(dc, old);
        if (_wcsicmp(got, face) == 0) break;
        DeleteObject(font); // Windows put another font in its place
        font = nullptr;
    }
    ReleaseDC(nullptr, dc);
    return font;
}

static void FreeFonts() {
    if (g_font) DeleteObject(g_font);
    if (g_glyph) DeleteObject(g_glyph);
    g_font = g_glyph = nullptr;
}

static void EnsureFont() {
    static UINT fontDpi = 0;
    if (g_font && fontDpi == g_dpi) return;
    FreeFonts();
    g_glyph = GlyphFont(IconSize());
    NONCLIENTMETRICSW ncm = {sizeof(ncm)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g_dpi);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    fontDpi = g_dpi;
}

static HMONITOR PrimaryMonitor() {
    const POINT origin = {0, 0};
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

// The monitor of the window the user works in, as traypop and taskpop choose it:
// the active window's. "stay" when that window says nothing about it: none, a
// minimized one, a panel (a tool window or an always-on-top popup, like the lists
// and the Start menu), or notepop's own. Null without "stay" when the desktop or
// the taskbar is active: then the mouse pointer says where the user is.
static HMONITOR ActiveWindowMonitor(bool* stay) {
    *stay = true;
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg) || !GetWindowThreadProcessId(fg, &pid) || pid == GetCurrentProcessId())
        return nullptr;
    wchar_t cls[64] = L"";
    GetClassNameW(fg, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0 ||
        wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        *stay = false;
        return nullptr;
    }
    const LONG ex = GetWindowLongW(fg, GWL_EXSTYLE), style = GetWindowLongW(fg, GWL_STYLE);
    if ((ex & WS_EX_TOOLWINDOW) || ((ex & WS_EX_TOPMOST) && (style & WS_POPUP))) return nullptr;
    const HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    *stay = mon == nullptr;
    return mon;
}

static HMONITOR PointerMonitor(HMONITOR here) {
    POINT pt;
    if (GetCursorPos(&pt)) return MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    return here ? here : PrimaryMonitor();
}

// The monitor the user works on, for something that is on "here" now (or null).
// Neither the active window nor the pointer can be read while the computer is
// locked: the answer is then "here".
static HMONITOR WorkMonitor(HMONITOR here) {
    bool stay = false;
    if (const HMONITOR mon = ActiveWindowMonitor(&stay)) return mon;
    return stay && here ? here : PointerMonitor(here);
}

// The monitor the strip belongs on now ([place] monitor=: window, mouse or primary).
static HMONITOR WantedMonitor() {
    if (g_follow == Follow::Primary) return PrimaryMonitor();
    return g_follow == Follow::Window ? WorkMonitor(g_monitor) : PointerMonitor(g_monitor);
}

// The taskbar on a monitor, or null. Explorer's only: traycore has a window of
// the same class, and Windows finds that one first. While the Start menu is open
// the taskbar is on a layer above the ordinary windows, where a search does not
// find it: the ones found before are remembered.
static HWND TaskbarOn(HMONITOR mon) {
    std::vector<HWND>& bars = g_taskbars;
    bars.erase(std::remove_if(bars.begin(), bars.end(), [](HWND h) { return !IsWindow(h); }), bars.end());
    auto onMonitor = [&]() -> HWND {
        for (HWND h : bars)
            if (MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) == mon) return h;
        return nullptr;
    };
    if (const HWND h = onMonitor()) return h;
    DWORD explorer = 0;
    GetWindowThreadProcessId(GetShellWindow(), &explorer);
    if (!explorer) return nullptr;
    for (const wchar_t* cls : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, cls, nullptr)) != nullptr;) {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid == explorer && std::find(bars.begin(), bars.end(), h) == bars.end()) bars.push_back(h);
        }
    }
    return onMonitor();
}

// Does a full screen window cover the taskbar of this monitor? Windows then takes
// the taskbar out of the always-on-top windows. That alone could have another
// reason, so there must be a window over the whole monitor too.
static bool IsCovered(HMONITOR mon) {
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;
    auto fills = [&](HWND h) {
        RECT rc, all;
        if (!IsWindowVisible(h) || IsIconic(h) || !GetWindowRect(h, &rc)) return false;
        if (!UnionRect(&all, &rc, &mi.rcMonitor) || !EqualRect(&all, &rc)) return false;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
        wchar_t cls[32] = L"";
        GetClassNameW(h, cls, ARRAYSIZE(cls));
        return wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0; // the desktop
    };
    const HWND bar = TaskbarOn(mon);
    if (!bar) {
        const HWND fg = GetForegroundWindow();
        return fg && fills(fg);
    }
    if (GetWindowLongPtrW(bar, GWL_EXSTYLE) & WS_EX_TOPMOST) return false;
    for (HWND h = GetWindow(bar, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV)) // those in front of it
        if (fills(h)) return true;
    return false;
}

// Is a window of ours (the strip, a line) behind the taskbar?
static bool IsBehind(HWND wnd, HWND bar) {
    if (!wnd || !bar) return false;
    for (HWND h = GetWindow(wnd, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV))
        if (h == bar) return true;
    return false;
}

static void DropStrip(HWND wnd) {
    g_strips.erase(std::remove_if(g_strips.begin(), g_strips.end(), [&](const Strip& s) { return s.wnd == wnd; }), g_strips.end());
}

// The strip (or the line) for a taskbar (null: for none), made when there is none yet. What
// Windows says about a window's owner is not asked: it is "none" while the Start
// menu is open.
static HWND StripFor(HWND owner, bool line = false) {
    for (size_t i = g_strips.size(); i-- > 0;) // strips whose taskbar, or who themselves, are gone
        if (!IsWindow(g_strips[i].wnd)) g_strips.erase(g_strips.begin() + i);
        else if (g_strips[i].owner && !IsWindow(g_strips[i].owner)) DestroyWindow(g_strips[i].wnd); // WM_DESTROY drops it
    for (const Strip& strip : g_strips)
        if (strip.owner == owner && strip.line == line) return strip.wnd;
    // Clicks go through a line: layered and transparent.
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (line ? WS_EX_LAYERED | WS_EX_TRANSPARENT : 0);
    const wchar_t* cls = line ? kLineClass : kStripClass;
    HWND wnd = CreateWindowExW(exStyle, cls, L"Note pop", WS_POPUP, 0, 0, 0, 0, owner, nullptr, g_inst, nullptr);
    const DWORD error = wnd ? 0 : GetLastError();
    if (!wnd && owner) // better one that the taskbar can cover than none
        wnd = CreateWindowExW(exStyle, cls, L"Note pop", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_inst, nullptr);
    if (wnd && line) SetLayeredWindowAttributes(wnd, 0, 255, LWA_ALPHA);
    Log(L"%s %p for taskbar %p, error %lu", line ? L"line" : L"strip", wnd, owner, error);
    if (wnd) g_strips.push_back({wnd, owner, line});
    return wnd;
}

// Chooses the strip that belongs on a monitor. Returns false when there is none.
static bool ChooseStrip(HMONITOR mon) {
    const HWND wnd = StripFor(g_onTaskbar ? TaskbarOn(mon) : nullptr);
    if (g_onTaskbar) {
        const std::vector<HWND> bars = g_taskbars;
        for (HWND bar : bars) StripFor(bar); // the other taskbars get theirs now too
    }
    if (g_strip && g_strip != wnd) ShowWindow(g_strip, SW_HIDE);
    g_strip = wnd;
    return wnd != nullptr;
}

// Places every notice in the strip and the strip in its place on the monitor.
// Hides the strip when there is nothing to show.
static void Layout() {
    if (g_items.empty()) {
        KillTimer(g_wnd, kTimerTick);
        KillTimer(g_wnd, kTimerFollow);
        if (g_strip) ShowWindow(g_strip, SW_HIDE);
        return;
    }
    wchar_t corner[32], monitor[32];
    GetPrivateProfileStringW(L"place", L"corner", L"taskbar-left", corner, ARRAYSIZE(corner), g_iniPath.c_str());
    GetPrivateProfileStringW(L"place", L"monitor", L"window", monitor, ARRAYSIZE(monitor), g_iniPath.c_str());
    g_onTaskbar = _wcsicmp(corner, L"taskbar-left") == 0;
    g_follow = _wcsicmp(monitor, L"primary") == 0 ? Follow::Primary
               : _wcsicmp(monitor, L"mouse") == 0 ? Follow::Mouse
                                                  : Follow::Window;
    const bool top = _wcsnicmp(corner, L"top", 3) == 0;
    const bool left = g_onTaskbar || wcsstr(corner, L"left") != nullptr;

    HMONITOR mon = WantedMonitor();
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) { // the monitor was just unplugged
        mon = PrimaryMonitor();
        GetMonitorInfoW(mon, &mi);
    }
    if (mon != g_monitor) Log(L"strip on monitor %ld,%ld-%ld,%ld", mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom);
    g_monitor = mon;
    SetTimer(g_wnd, kTimerTick, kTickMs, nullptr); // also tries again when the strip could not be made
    if (g_follow != Follow::Primary) SetTimer(g_wnd, kTimerFollow, kFollowMs, nullptr);
    else KillTimer(g_wnd, kTimerFollow);
    if (!ChooseStrip(mon)) return;
    UINT dpiX = 96, dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) g_dpi = dpiX;

    // Live items take the end of the strip that is in the corner, notices the
    // other end: the live ones then stay where they are when notices come and go.
    std::vector<size_t> order;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < g_items.size(); ++i)
            if (g_items[i].live == (left ? pass == 0 : pass == 1)) order.push_back(i);

    EnsureFont();
    HDC dc = GetDC(g_strip);
    HGDIOBJ oldFont = SelectObject(dc, g_font);
    const int height = StripHeight();
    int x = 0;
    for (size_t index : order) {
        Item& item = g_items[index];
        item.card = IsCard(item);
        int width = height;
        if (item.card) {
            SIZE title = {}, text = {};
            GetTextExtentPoint32W(dc, item.title.c_str(), (int)item.title.size(), &title);
            GetTextExtentPoint32W(dc, item.text.c_str(), (int)item.text.size(), &text);
            width += std::min(std::max((int)std::max(title.cx, text.cx), Scale(60)), Scale(280)) + Scale(12);
        }
        item.rc = {x, 0, x + width, height};
        x += width;
    }
    SelectObject(dc, oldFont);
    ReleaseDC(g_strip, dc);

    const int gap = Scale(12);
    const int px = left ? mi.rcWork.left + gap : mi.rcWork.right - gap - x;
    int py = top ? mi.rcWork.top + gap : mi.rcWork.bottom - gap - height;
    if (g_onTaskbar) { // in the middle of the taskbar's height; a hidden taskbar takes no space
        const int bar = mi.rcMonitor.bottom - mi.rcWork.bottom;
        py = mi.rcMonitor.bottom - height - (bar > 0 ? std::max((bar - height) / 2, 0) : Scale(3));
    }
    g_covered = IsCovered(mon);
    if (g_covered) ShowWindow(g_strip, SW_HIDE);
    SetWindowPos(g_strip, HWND_TOPMOST, px, py, x, height, SWP_NOACTIVATE | (g_covered ? 0 : SWP_SHOWWINDOW));
    InvalidateRect(g_strip, nullptr, FALSE);
}

static int HitTest(POINT pt) {
    for (size_t i = 0; i < g_items.size(); ++i)
        if (PtInRect(&g_items[i].rc, pt)) return (int)i;
    return -1;
}

// ---------------------------------------------------------------------------
// Lines
// ---------------------------------------------------------------------------

static LRESULT CALLBACK LineProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        const HDC dc = BeginPaint(hwnd, &ps);
        SetDCBrushColor(dc, g_lineColor);
        FillRect(dc, &ps.rcPaint, (HBRUSH)GetStockObject(DC_BRUSH));
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_DESTROY) { // the bottom one goes with its taskbar: FollowLines() makes a new one
        for (Line& line : g_lines)
            if (line.wnd == hwnd) line.wnd = nullptr;
        DropStrip(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void HideLines() {
    for (const Line& line : g_lines)
        if (line.wnd) ShowWindow(line.wnd, SW_HIDE);
}

// Is it the time for the side lines? For a while after the monitor changed, on and off in turn.
static bool SideLinesOn() {
    const ULONGLONG age = GetTickCount64() - g_sideSince;
    if (g_sideMs && age >= (ULONGLONG)g_sideMs) return false;
    return !g_sideMs || !g_sideBlinkMs || age / g_sideBlinkMs % 2 == 0;
}

// Shows the bottom line, and the side lines when it is their time, except one the mouse is on.
static void ShowLines() {
    const bool side = SideLinesOn();
    POINT pt;
    const bool known = GetCursorPos(&pt) != FALSE;
    for (int i = 0; i < kLineCount; ++i) {
        const Line& line = g_lines[i];
        if (!line.wnd) continue;
        RECT reach = line.rc;
        InflateRect(&reach, g_lineReach, g_lineReach);
        const bool show = !IsRectEmpty(&line.rc) && (i == kLineBottom || (side && !(known && PtInRect(&reach, pt))));
        if (show != (IsWindowVisible(line.wnd) != FALSE)) ShowWindow(line.wnd, show ? SW_SHOWNA : SW_HIDE);
    }
}

// The line for the taskbar of a monitor. The other taskbars get theirs too: it
// is better not to make one while the Start menu is open.
static HWND BottomLine(HMONITOR mon) {
    const HWND wnd = StripFor(TaskbarOn(mon), true);
    const std::vector<HWND> bars = g_taskbars;
    for (HWND bar : bars) StripFor(bar, true);
    return wnd;
}

// Puts the lines at the edges of the monitor. Reads the settings again, so a
// change shows when the lines move. Without lines (width=0) it stops the timer.
static void PlaceLines(HMONITOR mon) {
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) { // just unplugged: the next look finds another one
        g_linesMonitor = nullptr;
        HideLines();
        return;
    }
    const int setting = std::min((int)GetPrivateProfileIntW(L"lines", L"width", kDefaultLineWidth, g_iniPath.c_str()), 100);
    if (setting <= 0) {
        KillTimer(g_wnd, kTimerLines);
        HideLines();
        return;
    }
    const int percent = std::clamp((int)GetPrivateProfileIntW(L"lines", L"height", kDefaultLineHeight, g_iniPath.c_str()), 0, 100);
    const int bottom = std::clamp((int)GetPrivateProfileIntW(L"lines", L"bottom", kDefaultBottomLength, g_iniPath.c_str()), 0, 100);
    const int bottomSetting =
        std::clamp((int)GetPrivateProfileIntW(L"lines", L"bottom_width", kDefaultBottomWidth, g_iniPath.c_str()), 1, 100);
    wchar_t color[32];
    GetPrivateProfileStringW(L"lines", L"color", kDefaultLineColor, color, ARRAYSIZE(color), g_iniPath.c_str());
    const unsigned long rgb = wcstoul(color[0] == L'#' ? color + 1 : color, nullptr, 16);
    g_lineColor = RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);

    g_sideMs = std::clamp((int)GetPrivateProfileIntW(L"lines", L"seconds", kDefaultSideSeconds, g_iniPath.c_str()), 0, 3600) * 1000;
    g_sideBlinkMs = std::max((int)GetPrivateProfileIntW(L"lines", L"blink", kDefaultBlinkMs, g_iniPath.c_str()), 0);
    if (mon != g_linesMonitor) {
        g_sideSince = GetTickCount64();
        Log(L"lines on monitor %ld,%ld-%ld,%ld", mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom);
    }
    g_linesMonitor = mon;
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
    const int width = std::max(MulDiv(setting, (int)dpiX, 96), 1);
    const int thick = std::max(MulDiv(bottomSetting, (int)dpiX, 96), 1);
    g_lineReach = MulDiv(kLineReach, (int)dpiX, 96);
    const RECT& m = mi.rcMonitor;
    const int height = MulDiv(m.bottom - m.top, percent, 100), length = MulDiv(m.right - m.left, bottom, 100);
    const int y = m.top + (m.bottom - m.top - height) / 2, x = m.left + (m.right - m.left - length) / 2;
    const HWND line = BottomLine(mon);
    if (g_lines[kLineBottom].wnd && g_lines[kLineBottom].wnd != line) ShowWindow(g_lines[kLineBottom].wnd, SW_HIDE); // the other taskbar's
    g_lines[kLineBottom].wnd = line;
    g_lines[kLineLeft].rc = {m.left, y, m.left + width, y + height};
    g_lines[kLineRight].rc = {m.right - width, y, m.right, y + height};
    g_lines[kLineBottom].rc = {x, m.bottom - thick, x + length, m.bottom};
    for (const Line& l : g_lines) {
        if (!l.wnd) continue;
        SetWindowPos(l.wnd, HWND_TOPMOST, l.rc.left, l.rc.top, l.rc.right - l.rc.left, l.rc.bottom - l.rc.top,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER); // the taskbar stays where it is
        InvalidateRect(l.wnd, nullptr, FALSE);
    }
    ShowLines();
}

// Many times a second, with or without notices: the lines go to the monitor the
// user works on. A full screen window there (a film, a game) hides them. Each
// time another window becomes active they are put in front again, because it, or
// the taskbar, may be always-on-top too.
static void FollowLines() {
    static HWND lastActive = nullptr;
    static bool hidden = false;
    const HMONITOR mon = WorkMonitor(g_linesMonitor);
    if (IsCovered(mon)) {
        if (!hidden || mon != g_linesMonitor) HideLines();
        hidden = true;
        g_linesMonitor = mon;
        return;
    }
    const HWND active = GetForegroundWindow();
    if (hidden || mon != g_linesMonitor || active != lastActive || !g_lines[kLineBottom].wnd ||
        g_lines[kLineBottom].wnd != StripFor(TaskbarOn(mon), true) || IsBehind(g_lines[kLineBottom].wnd, TaskbarOn(mon)))
        PlaceLines(mon);
    else ShowLines(); // they blink, and the mouse may have come to one or left it
    hidden = false;
    lastActive = active;
}

static void StartLines() {
    for (int i : {kLineLeft, kLineRight}) {
        // Clicks go through: layered and transparent.
        HWND& line = g_lines[i].wnd;
        line = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, kLineClass,
                               L"Note pop line", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_inst, nullptr);
        if (line) SetLayeredWindowAttributes(line, 0, 255, LWA_ALPHA);
    }
    SetTimer(g_wnd, kTimerLines, kFollowMs, nullptr);
    FollowLines();
}

// ---------------------------------------------------------------------------
// Notices
// ---------------------------------------------------------------------------

static void FreeItem(Item* item) {
    if (item->icon) DestroyIcon(item->icon);
    item->icon = nullptr;
}

static int FindItem(HWND sender, UINT64 key) {
    for (size_t i = 0; i < g_items.size(); ++i)
        if (g_items[i].sender == sender && g_items[i].key == key) return (int)i;
    return -1;
}

static void RemoveAt(int index, const wchar_t* why) {
    if (index < 0 || index >= (int)g_items.size()) return;
    Log(L"remove (%s) sender=%p key=%llX \"%s\"", why, g_items[index].sender, g_items[index].key, g_items[index].title.c_str());
    FreeItem(&g_items[index]);
    g_items.erase(g_items.begin() + index);
}

static void ShowNotice(const NotePopNotice& notice) {
    const HWND sender = HandleFromWire(notice.sender);
    const HICON theirs = (HICON)(LONG_PTR)(LONG)notice.icon;
    const HICON copy = theirs ? CopyIcon(theirs) : nullptr; // the sender may destroy its icon after this call
    const bool lost = theirs && !copy; // the icon was gone before we could copy it: keep the picture we have
    if (lost) Log(L"the icon of sender=%p key=%llX could not be copied", sender, notice.key);
    int index = FindItem(sender, notice.key);
    if (index < 0) {
        if (g_items.size() >= kMaxItems) { // the oldest notice makes room; a live item only when there is nothing else
            int oldest = 0;
            for (int i = (int)g_items.size() - 1; i >= 0; --i)
                if (!g_items[i].live) oldest = i;
            RemoveAt(oldest, L"too many");
        }
        Item item;
        item.sender = sender;
        item.key = notice.key;
        g_items.push_back(item);
        index = (int)g_items.size() - 1;
    } else if (!lost) {
        FreeItem(&g_items[index]); // the same notice again: new content, no new card
    }
    Item& item = g_items[index];
    item.title = BoundedString(notice.title, ARRAYSIZE(notice.title));
    item.text = BoundedString(notice.text, ARRAYSIZE(notice.text));
    if (!lost) item.icon = copy;
    item.quiet = (notice.flags & NOTEPOP_QUIET) != 0;
    item.live = (notice.flags & NOTEPOP_LIVE) != 0;
    if (!item.live) { // showing a notice again starts its time again
        item.ttlSec = std::max((int)GetPrivateProfileIntW(L"notices", L"ttl", kDefaultTtlSec, g_iniPath.c_str()), 0);
        item.waiting = true;
        item.since = GetTickCount();
    }
    Log(L"show sender=%p key=%llX%s \"%s\" \"%s\"", sender, notice.key, item.live ? L" live" : item.quiet ? L" quiet" : L"",
        item.title.c_str(), item.text.c_str());
    Layout();
}

// The user chose a notice or a live item: tell its sender. One nobody answers for is done with.
static void Choose(int index, int button) {
    if (index < 0 || index >= (int)g_items.size()) return;
    const Item item = g_items[index];
    Log(L"chosen%s sender=%p key=%llX \"%s\"", button == NOTEPOP_BUTTON_RIGHT ? L" (right button)" : L"", item.sender, item.key,
        item.title.c_str());
    if (item.sender && IsWindow(item.sender)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(item.sender, &pid);
        AllowSetForegroundWindow(pid); // the sender is about to bring a window forward
        PostMessageW(item.sender, g_msgChosen, (WPARAM)item.key, button);
    } else {
        RemoveAt(index, L"chosen, no sender");
        Layout();
    }
}

// Can the user see the screen's windows? Not while the computer is locked.
static bool IsUnlocked() {
    const HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (desk) CloseDesktop(desk);
    return desk != nullptr;
}

// The time of a notice. Returns false when it is over.
static bool Age(Item* item, bool visible, DWORD lastInput) {
    const ULONGLONG now = GetTickCount64();
    if (!visible) { // begins anew when it can be seen again
        item->waiting = true;
        item->since = GetTickCount();
    } else if (item->waiting) {
        if ((LONG)(lastInput - item->since) <= 0) return true; // the user may be away
        item->waiting = false;
        item->cardUntil = now + kCardMs;
        item->expires = now + (ULONGLONG)item->ttlSec * 1000;
    } else {
        if (now >= item->cardUntil) item->cardOver = true;
        if (item->ttlSec && now >= item->expires) return false;
    }
    return true;
}

// A few times a second while there are notices: cards that have had their time
// shrink to icons, notices that are too old or whose program is gone are dropped,
// and the strip stays with its taskbar and makes room for a full screen window.
// Following the active window (or the mouse) to another monitor has a faster timer
// of its own, because that look costs much less than these.
static void Tick() {
    // Explorer may have ended or started: no strip, or one for another taskbar.
    bool changed = !IsWindow(g_strip) || WantedMonitor() != g_monitor ||
                   (g_onTaskbar && StripFor(TaskbarOn(g_monitor)) != g_strip) || IsCovered(g_monitor) != g_covered;
    const bool visible = !g_covered && IsUnlocked();
    LASTINPUTINFO input = {sizeof(input)};
    GetLastInputInfo(&input);
    for (int i = (int)g_items.size() - 1; i >= 0; --i) {
        if (g_items[i].sender && !IsWindow(g_items[i].sender)) {
            RemoveAt(i, L"sender gone");
            changed = true;
        } else if (!g_items[i].live && !Age(&g_items[i], visible, input.dwTime)) { // the sender is not told: its own list still has the mark
            RemoveAt(i, L"its time is over");
            changed = true;
        } else if (g_items[i].card != IsCard(g_items[i])) {
            changed = true;
        }
    }
    if (changed) Layout();
    else if (!g_covered && g_onTaskbar && IsBehind(g_strip, TaskbarOn(g_monitor)))
        SetWindowPos(g_strip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// ---------------------------------------------------------------------------
// New versions
// ---------------------------------------------------------------------------

static const wchar_t kVersion[] = L"" NOEXPLORER_VERSION_TEXT;
static const UINT kLookMs = 60 * 60 * 1000; // how often it is looked whether the daily check is due
static const UINT64 kUpdateKey = 1;         // our own notice; its sender is g_wnd

static std::unique_ptr<ghupdate::Updater> g_updater;
static bool g_updating;      // it installs, it does not only look
static bool g_updateTried;   // what it said last was about installing
static bool g_updateAsked;   // the user waits for the answer
static bool g_updateBox;     // a message box of ours is open

static void RemoveUpdateNotice() {
    RemoveAt(FindItem(g_wnd, kUpdateKey), L"update");
    Layout();
}

// Always as a new card, also when the last one has shrunk to its icon.
static void ShowUpdateNotice(const std::wstring& title, const std::wstring& text) {
    RemoveAt(FindItem(g_wnd, kUpdateKey), L"update");
    NotePopNotice notice = {};
    notice.size = sizeof(notice);
    notice.key = kUpdateKey;
    notice.sender = (UINT32)(UINT_PTR)g_wnd;
    lstrcpynW(notice.title, title.c_str(), ARRAYSIZE(notice.title));
    lstrcpynW(notice.text, text.c_str(), ARRAYSIZE(notice.text));
    ShowNotice(notice);
}

// Only after the user chose our notice or asked. Returns 0 when notepop was closed meanwhile.
static int UpdateBox(const std::wstring& text, UINT type) {
    RemoveUpdateNotice();
    g_updateBox = true;
    const int answer = MessageBoxW(nullptr, text.c_str(), L"noexplorer updates", type | MB_SETFOREGROUND | MB_TOPMOST);
    g_updateBox = false;
    return IsWindow(g_wnd) ? answer : 0;
}

// "yes", "no", or "" when the question was not answered yet.
static std::wstring UpdateSetting() {
    wchar_t buf[8];
    GetPrivateProfileStringW(L"update", L"check", L"", buf, ARRAYSIZE(buf), g_iniPath.c_str());
    return buf;
}

// Without a file that can take the answer the question would come back at every start.
static bool CanSaveSettings() {
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE file = CreateFileW(g_iniPath.c_str(), GENERIC_WRITE, share, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND) // it would be made: try that
        file = CreateFileW(g_iniPath.c_str(), GENERIC_WRITE | DELETE, share, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}

// Not while something about the last answer is on the screen.
static void CheckUpdatesIfDue() {
    if (!g_updateBox && FindItem(g_wnd, kUpdateKey) < 0 && _wcsicmp(UpdateSetting().c_str(), L"yes") == 0)
        g_updater->check_if_due(g_wnd, kMsgUpdate);
}

// Once at start.
static void StartUpdates() {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    ghupdate::Config config;
    config.owner = L"joye-ramone";
    config.repo = L"noexplorer";
    config.version = kVersion;
    config.prereleases = true; // all releases are marked as that so far
    if (n > 0 && n < MAX_PATH) {
        const std::wstring self(path, n), dir = self.substr(0, self.find_last_of(L'\\') + 1);
        config.files.push_back({L"notepop.exe", self});
        for (const wchar_t* name : {L"taskpop.exe", L"traypop.exe", L"traycore.exe", L"volpop.exe"})
            config.files.push_back({name, dir + name});
    }
    g_updater = std::make_unique<ghupdate::Updater>(std::move(config));
    g_updater->clean_up(); // what the last update has left
    SetTimer(g_wnd, kTimerUpdate, kLookMs, nullptr);
    if (UpdateSetting().empty() && wcscmp(kVersion, L"0.0.0") != 0 && CanSaveSettings())
        ShowUpdateNotice(L"noexplorer updates", L"Look for new versions once a day? Click to answer");
    else
        CheckUpdatesIfDue();
}

static void AskAboutDailyCheck() {
    const int answer = UpdateBox(L"Look for a new version of noexplorer once a day?\n\n"
                                 L"notepop then asks github.com, which sees the address of this computer. "
                                 L"A new version is installed only when you say so.\n\n"
                                 L"The answer is kept in notepop.ini: check, in [update].",
                                 MB_YESNO | MB_ICONQUESTION);
    if (answer != IDYES && answer != IDNO) return;
    WritePrivateProfileStringW(L"update", L"check", answer == IDYES ? L"yes" : L"no", g_iniPath.c_str());
    CheckUpdatesIfDue();
}

// What the last check or installation came to, in a message box.
static void TellUpdateResult() {
    const ghupdate::State state = g_updater->state();
    const std::wstring name = L"noexplorer " + state.release.version;
    switch (state.status) {
    case ghupdate::Status::Available: {
        const std::wstring text = name + L" is available. This is " + kVersion + L".\n\n" +
                                  (state.writable ? L"Install it? The programs that are running go on as they are; "
                                                    L"the new ones run from the next start."
                                                  : L"The folder of the programs cannot be written to, so the new version has "
                                                    L"to be put there by hand. Open its page?") +
                                  L"\n\nWhat is new:\n" + state.release.page;
        if (UpdateBox(text, MB_YESNO | MB_ICONQUESTION) != IDYES) break;
        if (!state.writable) {
            ShellExecuteW(nullptr, nullptr, state.release.page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (g_updater->install(g_wnd, kMsgUpdate)) {
            g_updating = true;
            ShowUpdateNotice(L"Getting " + name, L"from github.com");
        }
        break;
    }
    case ghupdate::Status::Installed:
    case ghupdate::Status::RestartNeeded:
        UpdateBox(name + L" is installed.\n\nEach program runs the new version when it is started again: "
                         L"close it with --exit and start it, or sign out and in.",
                  MB_OK | MB_ICONINFORMATION);
        break;
    case ghupdate::Status::UpToDate:
        UpdateBox(L"This is noexplorer " + std::wstring(kVersion) + L".\n\n" + ghupdate::text(state.status), MB_OK | MB_ICONINFORMATION);
        break;
    default:
        UpdateBox(std::wstring(g_updateTried ? L"noexplorer could not be updated." : L"Could not check for updates.") + L"\n\n" +
                      ghupdate::text(state.status) + (state.error ? L" (" + std::to_wstring(state.error) + L")" : std::wstring()),
                  MB_OK | MB_ICONWARNING);
    }
}

// NP_UPDATE. What runs already, runs on: its answer is as good.
static void CheckForUpdates() {
    if (g_updateBox) return;
    g_updater->check(g_wnd, kMsgUpdate);
    g_updateAsked = true;
    if (!g_updating) ShowUpdateNotice(L"noexplorer updates", L"Asking github.com for a newer version...");
}

// kMsgUpdate: a check or an installation is done.
static void OnUpdate() {
    const ghupdate::State state = g_updater->state();
    const std::wstring name = L"noexplorer " + state.release.version;
    Log(L"updates: %s (%lu) %s", ghupdate::text(state.status), state.error, state.release.version.c_str());
    const bool asked = g_updateAsked && !g_updating;
    g_updateTried = g_updating;
    g_updating = g_updateAsked = false;
    if (asked && !g_updateBox) TellUpdateResult();
    else if (state.status == ghupdate::Status::Available) ShowUpdateNotice(name + L" is available", L"Click to install it");
    else if (state.status == ghupdate::Status::Installed) ShowUpdateNotice(name + L" is installed", L"Runs when the programs are started again");
    else if (g_updateTried) ShowUpdateNotice(L"noexplorer could not be updated", L"Click to see why");
    // a check that found nothing is not worth a word
}

// The user chose our notice.
static void OnUpdateChosen() {
    if (g_updateBox) return;
    if (g_updater->busy()) RemoveUpdateNotice(); // "Asking...", "Getting...": its end is told
    else if (g_updater->state().status == ghupdate::Status::Idle) AskAboutDailyCheck();
    else TellUpdateResult();
}

// ---------------------------------------------------------------------------
// Hotkey
// ---------------------------------------------------------------------------

// Parses "Ctrl+Alt+G", "Win+Shift+G", "Win+F12"... Returns false for text it does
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

// Draws an item's icon with its top left corner at x, y. An item without one gets a bell.
static void DrawItemIcon(HDC dc, const Item& item, int x, int y, int size) {
    if (item.icon || !g_glyph) {
        DrawIconEx(dc, x, y, item.icon ? item.icon : LoadIconW(nullptr, IDI_INFORMATION), size, size, 0, nullptr, DI_NORMAL);
        return;
    }
    HGDIOBJ old = SelectObject(dc, g_glyph);
    const COLORREF oldColor = SetTextColor(dc, RGB(255, 190, 90));
    RECT rc = {x, y, x + size, y + size};
    DrawTextW(dc, L"\xEA8F", 1, &rc, DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP | DT_CENTER | DT_VCENTER);
    SetTextColor(dc, oldColor);
    SelectObject(dc, old);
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
    HBRUSH attention = CreateSolidBrush(RGB(240, 150, 40));
    HBRUSH fresh = CreateSolidBrush(RGB(86, 56, 18)); // background of a notice while it is new
    FillRect(mem, &rc, back);

    EnsureFont();
    HGDIOBJ oldFont = SelectObject(mem, g_font);
    SetBkMode(mem, TRANSPARENT);
    const UINT textFlags = DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    const int size = IconSize(), height = StripHeight();
    for (size_t i = 0; i < g_items.size(); ++i) {
        const Item& item = g_items[i];
        // A new notice shows by its colour, steadily: nothing blinks. When it has
        // had its time as a card it becomes a plain icon with the orange line.
        if (item.card) FillRect(mem, &item.rc, fresh);
        if (item.rc.left > 0) { // a hairline between neighbours
            const RECT line = {item.rc.left, item.rc.top + Scale(6), item.rc.left + 1, item.rc.bottom - Scale(8)};
            FillRect(mem, &line, border);
        }
        if (item.live) { // not a notice: the icon alone, in the middle
            DrawItemIcon(mem, item, item.rc.left + (height - size) / 2, item.rc.top + (height - size) / 2, size);
            continue;
        }
        const int lineTop = item.rc.bottom - 1 - Scale(2); // the orange line sits on the bottom edge
        const RECT mark = {item.rc.left + 1, lineTop, item.rc.right - 1, item.rc.bottom - 1};
        FillRect(mem, &mark, attention);
        DrawItemIcon(mem, item, item.rc.left + (height - size) / 2, item.rc.top + (lineTop - size) / 2, size);
        if (!item.card) continue;

        const int middle = item.rc.top + (lineTop - Scale(1)) / 2;
        RECT text = {item.rc.left + height, item.rc.top + Scale(2), item.rc.right - Scale(8), middle};
        SetTextColor(mem, RGB(245, 245, 245));
        DrawTextW(mem, item.title.c_str(), (int)item.title.size(), &text, textFlags | DT_BOTTOM);
        text.top = middle;
        text.bottom = lineTop - Scale(2);
        SetTextColor(mem, RGB(215, 190, 150));
        DrawTextW(mem, item.text.c_str(), (int)item.text.size(), &text, textFlags | DT_TOP);
    }
    SelectObject(mem, oldFont);
    FrameRect(mem, &rc, border);

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    DeleteObject(back);
    DeleteObject(border);
    DeleteObject(attention);
    DeleteObject(fresh);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK StripProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE; // a click never takes the keyboard away from the user's window
    case WM_LBUTTONUP: {
        const POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        Choose(HitTest(pt), NOTEPOP_BUTTON_LEFT);
        return 0;
    }
    case WM_RBUTTONUP: {
        const POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        const int index = HitTest(pt);
        if (index >= 0 && g_items[index].live) {
            Choose(index, NOTEPOP_BUTTON_RIGHT); // the sender's icon, not ours to remove
        } else if (index >= 0) {
            RemoveAt(index, L"dismissed");
            Layout();
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_DESTROY: // by us at the end, or by Windows together with the taskbar: Tick() makes a new one
        if (hwnd == g_strip) g_strip = nullptr;
        DropStrip(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        Layout(); // Explorer has started: the strip gets the new taskbar as its owner
        return 0;
    }
    if (msg == g_msgChosen && g_updater) { // one of our own notices
        OnUpdateChosen();
        return 0;
    }
    switch (msg) {
    case WM_COPYDATA: {
        const COPYDATASTRUCT* data = (const COPYDATASTRUCT*)lp;
        if (!data || data->dwData != NOTEPOP_SHOW || !data->lpData || data->cbData < sizeof(NotePopNotice)) return 0;
        NotePopNotice notice;
        memcpy(&notice, data->lpData, sizeof(notice));
        if (notice.size != sizeof(notice)) return 0;
        ShowNotice(notice);
        return 1;
    }
    case NP_REMOVE: {
        const int index = FindItem((HWND)wp, (UINT64)lp);
        if (index < 0) return 0;
        RemoveAt(index, L"sender asked");
        Layout();
        return 1;
    }
    case NP_CLEAR:
        for (int i = (int)g_items.size() - 1; i >= 0; --i)
            if (g_items[i].sender == (HWND)wp) RemoveAt(i, L"sender cleared");
        Layout();
        return 1;
    case NP_UPDATE:
        if (g_updater) CheckForUpdates();
        return 0;
    case kMsgUpdate:
        if (g_updater) OnUpdate();
        return 0;
    case WM_HOTKEY:
        if (wp == kHotkeyId) { // the newest notice; live items are not notices
            for (int i = (int)g_items.size() - 1; i >= 0; --i) {
                if (g_items[i].live) continue;
                Choose(i, NOTEPOP_BUTTON_LEFT);
                break;
            }
        }
        return 0;
    case kMsgReloadHotkey:
        ApplyHotkey(ReadHotkeySetting());
        return 0;
    case WM_TIMER:
        if (wp == kTimerTick) Tick();
        if (wp == kTimerFollow && WantedMonitor() != g_monitor) Layout();
        if (wp == kTimerLines) FollowLines();
        if (wp == kTimerUpdate) CheckUpdatesIfDue();
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        Layout(); // the monitor or its work area may have changed
        if (g_linesMonitor && !IsCovered(g_linesMonitor)) PlaceLines(g_linesMonitor);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_hotRegistered) UnregisterHotKey(hwnd, kHotkeyId);
        g_hotRegistered = false;
        g_updater.reset(); // waits for an exchange of files that has begun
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
    bool update = false;
    bool show = false;
    bool hasHotkey = false;
    std::wstring hotkey, logPath, showTitle, showText;
};

static Options ParseCommandLine() {
    Options opt;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return opt;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--exit") {
            opt.exit = true;
        } else if (a == L"--update") {
            opt.update = true;
        } else if (a == L"--hotkey" && i + 1 < argc) {
            opt.hotkey = argv[++i];
            opt.hasHotkey = true;
        } else if (a == L"--log" && i + 1 < argc) {
            opt.logPath = argv[++i];
        } else if (a == L"--show" && i + 1 < argc) {
            opt.show = true;
            opt.showTitle = argv[++i];
            if (i + 1 < argc && wcsncmp(argv[i + 1], L"--", 2) != 0) opt.showText = argv[++i];
        }
    }
    LocalFree(argv);
    return opt;
}

// Creates the window and runs until it is closed. Everything acquired here is
// released again on every way out.
static int Run(HINSTANCE inst, const Options& opt) {
    auto cleanup = [&] {
        while (!g_strips.empty()) {
            const HWND wnd = g_strips.back().wnd;
            g_strips.pop_back();
            DestroyWindow(wnd);
        }
        for (const Line& line : g_lines)
            if (line.wnd) DestroyWindow(line.wnd); // its WM_DESTROY forgets it
        if (g_wnd && IsWindow(g_wnd)) DestroyWindow(g_wnd);
        g_wnd = nullptr;
        for (Item& item : g_items) FreeItem(&item);
        g_items.clear();
        FreeFonts();
        Log(L"exit");
        if (g_log) fclose(g_log);
        g_log = nullptr;
    };

    if (!opt.logPath.empty()) g_log = _wfsopen(opt.logPath.c_str(), L"w, ccs=UTF-8", _SH_DENYWR); // others may read it
    g_msgChosen = RegisterWindowMessageW(NOTEPOP_CHOSEN_MSG);
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_inst = inst;

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = NOTEPOP_WINDOW_CLASS;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = StripProc;
    wc.lpszClassName = kStripClass;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = LineProc;
    wc.lpszClassName = kLineClass;
    RegisterClassExW(&wc);

    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, NOTEPOP_WINDOW_CLASS, L"Note pop", WS_POPUP, 0, 0, 0, 0, nullptr,
                            nullptr, inst, nullptr);
    if (!g_wnd) {
        cleanup();
        return 2;
    }

    StartLines();
    ApplyHotkey(ReadHotkeySetting());
    Log(L"started window=%p", g_wnd);
    if (g_hotVk && !g_hotRegistered) {
        const std::wstring text = L"The hotkey " + g_hotText +
                                  L" is in use by another program, so it does not choose the newest notice.\n\n"
                                  L"Notices still appear and can be clicked. To choose another hotkey:\n"
                                  L"notepop.exe --hotkey Ctrl+Alt+G";
        MessageBoxW(nullptr, text.c_str(), L"Note pop", MB_OK | MB_ICONWARNING);
    }
    if (IsWindow(g_wnd)) StartUpdates();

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
        if (HWND running = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr)) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }
    if (opt.update) {
        NotePopCheckUpdates();
        return 0;
    }
    if (opt.show) // a notice from a script: nobody answers for it, so it goes away when chosen
        return NotePopShow(nullptr, GetTickCount64(), opt.showTitle.c_str(), opt.showText.c_str(), nullptr, 0) ? 0 : 1;

    // --hotkey saves the setting; whichever instance is (or becomes) the running one reads it from the ini.
    if (opt.hasHotkey) {
        UINT mods, vk;
        if (ParseHotkey(opt.hotkey, &mods, &vk)) {
            WritePrivateProfileStringW(L"keys", L"hotkey", opt.hotkey.c_str(), g_iniPath.c_str());
        } else {
            const std::wstring text = L"The hotkey \"" + opt.hotkey +
                                      L"\" was not understood, so the hotkey was not changed.\n\n"
                                      L"Examples: Ctrl+Alt+G, Win+Shift+G, Win+F12, none.\n"
                                      L"Keys other than F1-F24 need Ctrl, Alt or Win.";
            MessageBoxW(nullptr, text.c_str(), L"Note pop", MB_OK | MB_ICONWARNING);
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\NotePop.SingleInstance");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running. With --hotkey, the running one switches to the new hotkey.
        if (opt.hasHotkey)
            if (HWND running = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr)) PostMessageW(running, kMsgReloadHotkey, 0, 0);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    const int result = Run(inst, opt);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
