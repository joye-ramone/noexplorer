// traypop.cpp - shows the notification-area ("system tray") icons in a list of its
// own, for Windows 10/11 with the taskbar hidden.
//
// How it works
//   The icons are recorded by traycore.exe, which runs from logon on (see
//   traycore.cpp and traycore.h). This program only displays them: it reads
//   traycore's records, draws them in a small always-on-top bar, and asks
//   traycore to pass mouse input on an icon to the program that owns it, which
//   is what makes that program show its own menu or flyout.
//   It can be closed and started again at any time without losing an icon.
//   While traycore.exe is not running the list is empty and says so. When it was
//   not closed but is gone, or was never started, it is started again after a few
//   seconds; [core] start=0 in traypop.ini turns this off.
//
// Views
//   list (default)  one row per icon: the icon, its title (the icon's
//                   tooltip, its lines joined with " | ") and, in grey, the
//                   program's file name
//   bar             a single row of icons
//   Switch with "Vertical list with titles" in the bar's own menu; the choice
//   is kept in traypop.ini. --view picks one for a single run.
//
// Show only on the hotkey (default)
//   The bar stays hidden. The hotkey opens it in the middle of the monitor of
//   the active window, with the keyboard. Esc, or the hotkey again, closes it,
//   gives the keyboard back, and puts the mouse pointer back where it was
//   before the bar opened, unless the user has moved the mouse meanwhile: then
//   the pointer is theirs.
//   A keyboard click (Enter, Shift+Enter, Ctrl+Enter, the Menu key) closes the
//   bar a moment later, once the clicked program has taken the keyboard. The
//   click puts the mouse pointer on one fixed place, a little above and left of
//   the middle of the bar's monitor, whichever icon it is for: most menus open at
//   the pointer, so they all open there. The pointer stays there. If that
//   program shows a menu, the keyboard goes back to the window from before the
//   bar when the menu closes; a window the click opened keeps the keyboard.
//   After a mouse click that opens the icon's menu the bar stays open, and
//   takes the keyboard back when that menu closes. A click that opens a window
//   (or any other window getting the keyboard) closes the bar by itself.
//   The first menu or panel that a keyboard click opens far from the click
//   (programs place them by the hidden taskbar, or by a place of their own) is
//   moved: a standard menu to that fixed place, as if it had opened at the
//   pointer, anything else (a panel) to the middle of the monitor. What opens at
//   the click, and what opens after the first (a submenu), stays where its
//   program puts it.
//   Tab closes the list and opens taskpop's list of windows in its place, when
//   taskpop.exe is running (without it Tab selects the next icon).
//   Letters and digits typed into the list find an icon by its title or program:
//   the selection goes to the best row, the others are drawn darker, and the
//   arrow keys go from one found row to another. Backspace takes a letter back,
//   Esc all of them; a second Esc closes the list (poplist.h).
//   Shift+Delete kills the icon's program without asking it, for one that hangs;
//   the bottom line asks first: Enter, or Esc. Only in the list view.
//   Under the list a line names these keys; [bar] hints=0 in traypop.ini
//   hides it.
//   Switch off with "Show only on the hotkey, centred" in the bar's own menu:
//   then the bar is always visible at the place it was dragged to. The choice
//   is kept in traypop.ini; --popup picks one for a single run. Without a
//   working hotkey the bar stays visible.
//
// Icons that changed
//   An icon whose picture changed while the bar was closed gets an orange dot
//   and an orange title, and the bar opens with it selected. If notepop.exe is
//   running it also shows the icon as a small notice (notepop.h); choosing
//   the notice opens the bar. Closing the bar clears all marks. The pixels
//   are compared, because programs send the same picture again and again.
//   In traypop.ini, [marks] changed=0 turns this off.
//
//   Each icon is in one of three modes:
//     normal  marked when it changes, as above
//     quiet   never marked, never shown outside the bar ([marks] quiet=a.exe,b.exe)
//     live    shown all the time in notepop's strip with its current picture,
//             and not treated as a notice: no mark, and closing the bar leaves
//             it there. A click or right-click on it in the strip goes
//             straight to the icon's program.
//   An icon becomes live by itself when it changes often ([marks] often=5:
//   five changes within a minute; 0 = never), and is an ordinary icon again
//   when it has been still for a while (still=600, in seconds). live=a.exe
//   makes a program's icons live always; normal=a.exe keeps them normal however
//   often they change. The [marks] settings are read at start and each time
//   the bar opens.
//
// Usage
//   traypop.exe [--log FILE] [--pos RIGHT BOTTOM] [--keys]
//                [--hotkey COMBO] [--view list|bar] [--popup on|off]
//   traypop.exe --exit        close the running instance (traycore keeps running)
//
//   --hotkey sets the global hotkey and remembers it in traypop.ini, for
//   example "Ctrl+Alt+T", "Win+F12" or "none". The default is Win+Shift+B.
//   It also works while the host is running: the running host switches over.
//   Keys other than F1-F24 need Ctrl, Alt or Win.
//
//   Drag the bar by its grip: the title line of the list, or the left edge of
//   the icon row. The list that opens on the hotkey keeps that place until it
//   closes; the next time it opens in the middle again. Right-click the grip
//   for the bar's own menu (Keyboard mode / Vertical list with titles / Key
//   hints / Reload icons / Exit).
//
//   Only icons that can be clicked are listed. An icon whose program never told
//   traycore its callback message (it was picked up from an update, or it is
//   one of Explorer's own, like the volume icon) is left out; the menu's
//   "Not listed" entry names those.
//   hide= under [marks] in traypop.ini keeps more icons out: hide=a.exe for all
//   of a program, hide=a.exe#7 for the one it numbered 7 (--log tells the number).
//
// Keyboard
//   The global hotkey, or starting traypop.exe while it is already running
//   (or starting it with --keys), gives the bar the keyboard. The hotkey
//   pressed again gives it back.
//     Up / Down or Left / Right, Home / End   select an icon
//     Enter or Space             left click
//     Shift+Enter, Menu key      right click (the icon's menu)
//     Ctrl+Enter                 double click
//     Esc                        give the keyboard back to the previous window

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <share.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>
#include "traycore.h"
#include "../common/poplist.h"
#include "../notepop/notepop.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
// Message boxes and other Windows controls with the current look (Common Controls version 6).
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' " \
                        "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const wchar_t kBarClass[] = L"TrayPopWindow";

enum { kTimerCore = 1, kTimerHover = 2, kTimerRegain = 4, kTimerClickClose = 8, kTimerAfterClick = 16, kTimerCatch = 32, kTimerBusy = 64 };
enum { kCmdReload = 100, kCmdExit = 101, kCmdKeys = 102, kCmdView = 103, kCmdPopup = 104, kCmdHints = 105, kCmdUpdate = 106 };
enum { kHotkeyId = 1 };
static const wchar_t kDefaultHotkey[] = L"Win+Shift+B";
static const UINT kMsgEnterKeys = WM_APP + 10; // posted to the bar: enter keyboard mode
static const UINT kMsgPassOn = WM_APP + 11;    // posted to the bar: give away uninvited focus
static const UINT kMsgReloadHotkey = WM_APP + 12; // posted to the bar: the hotkey in the ini changed
enum ClickKind { kClickLeft, kClickRight, kClickDouble };

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct TrayIcon { // one of traycore's records, plus where this program draws it
    UINT slot = 0, generation = 0; // how traycore names the icon in a command
    UINT order = 0;                // registration order
    HWND hwnd = nullptr;
    UINT id = 0;
    DWORD pid = 0;        // the program that owns the icon
    UINT callbackMsg = 0;
    HICON icon = nullptr; // owned by traycore: only drawn here
    std::wstring tip;
    bool showTip = false; // NIF_SHOWTIP: version-4 icon still wants the standard tooltip
    UINT version = 0;
    bool hidden = false;  // NIS_HIDDEN: the program itself does not want it shown
    bool hiddenByUser = false; // setting [marks] hide=
    std::wstring exe; // file name of the program that owns the icon, "" when unknown
    RECT rc = {};     // clickable area in bar client coordinates (the whole row in list view); empty while hidden
    RECT iconRc = {}; // the icon's own cell inside rc
    UINT64 look = 0;      // what the picture looks like (a number made from its pixels), 0 = not known
    HICON lookOf = nullptr; // traycore's handle that "look" was taken from: the same handle is the same picture
    bool changed = false; // the picture changed while the list was closed, and the list was not opened since
    bool live = false;        // live mode: notepop shows it all the time, and it is never marked
    bool liveSent = false;    // notepop has its current picture
    UINT burst = 0;           // picture changes since burstStart
    ULONGLONG burstStart = 0; // tick count
    ULONGLONG lastChange = 0; // tick count of the last picture change

    // An icon is listed only when it can be used. Without a callback message there
    // is no way to tell its program about a click: that is the case for icons that
    // were picked up from an update instead of being registered with traycore, and
    // for Explorer's own system icons (volume), which Explorer handles internally.
    // traycore keeps such icons, in case a later message supplies the callback;
    // here they are named in the "Not listed" part of the bar's menu.
    bool shown() const { return !hidden && !hiddenByUser && callbackMsg != 0; }
};

static HINSTANCE g_inst;
static HWND g_bar, g_tooltip;
static HANDLE g_coreMap;              // traycore's shared memory
static const TrayCoreData* g_shared;  // ... mapped read-only; null until traycore has run once
static std::wstring g_clock;          // the date and time as last drawn in the title line
static HWND g_core;                   // traycore's command window, null while it is not running
static LONG g_lastSeq = -1;           // sequence of the records g_icons was built from
static UINT g_msgCoreChanged;         // traycore's "records changed" notice
static std::vector<TrayIcon> g_icons; // in the order they are shown: by program name (SyncIcons)
static int g_hover = -1;      // index into g_icons, -1 for none
static bool g_popupOpen = false; // NIN_POPUPOPEN was sent to the hovered icon
static bool g_keyMode = false;   // the bar has the keyboard
static int g_sel = -1;           // icon selected with the keyboard, index into g_icons
static HWND g_keyTip;            // tooltip that names the selected icon
static HWND g_prevForeground;    // window to give the keyboard back to on Esc
static std::wstring g_hotText;   // hotkey as the user wrote it, empty when disabled
static UINT g_hotMods, g_hotVk;
static bool g_hotRegistered = false;
static bool g_menuOpen = false;  // the bar's own menu is showing
static bool g_inviting = false;  // we are taking the foreground ourselves right now
static int g_toolCount = 0;   // tooltip tools currently registered
static UINT g_dpi = 96;
static POINT g_anchor = {};   // bottom-right corner of the bar, screen coordinates
static bool g_haveAnchor = false;
static bool g_dragging = false;
static POINT g_dragOffset = {};
static bool g_popup = true;     // setting: stay hidden until the hotkey, then open centred on the active monitor
static bool g_shown = false;    // popup mode: the bar is open right now
static RECT g_popupArea = {};   // popup mode: work area of the monitor the bar opens on
static int g_popupTop = 0;      // popup mode: top edge, kept while the bar is open so rows do not jump
static bool g_popupTopSet = false;
static int g_popupLeft = 0;         // popup mode: left edge, once the user has dragged the open bar
static bool g_popupMoved = false;   // ... which holds until the bar closes
static POINT g_cursorBefore = {}; // where the mouse pointer was when the bar opened
static POINT g_cursorSet = {};    // where a keyboard click last put the mouse pointer
static bool g_cursorMoved = false; // the keyboard moved the mouse pointer since the bar opened
static bool g_userMoved = false;   // the user moved the mouse since the bar opened: closing leaves the pointer alone
static DWORD g_lastClickPid = 0;   // program whose icon was clicked last
static HWND g_keyClickHwnd = nullptr; // icon window of the last keyboard click: its menu is watched
static ULONGLONG g_keyClickAt = 0;    // when that click was sent
static bool g_listView = true;  // one row per icon with its title and program; false: a single row of icons
static PopListFonts g_fonts;    // of the list view, made for g_dpi
static PopListFind g_find;      // what was typed to find an icon
static PopListKill g_kill;      // the question whether to kill a program
static int g_titleWidth, g_exeWidth; // column widths of the list view
static FILE* g_log;
static std::wstring g_iniPath;
static bool g_markChanges = true;         // setting: mark icons that changed their picture while the list was closed
static std::vector<std::wstring> g_quiet; // setting: programs whose icons are never marked (lower case file names)
static std::vector<std::wstring> g_live;   // setting: programs whose icons are always live
static std::vector<std::wstring> g_hide;   // setting: icons kept out of the list: "a.exe", or "a.exe#7" for one of them
static std::vector<std::wstring> g_normal; // setting: programs whose icons never become live by themselves
static UINT g_often = 5;                   // setting: this many changes within a minute make an icon live, 0 = never
static UINT g_stillSec = 600;              // setting: a live icon that did not change for this long is ordinary again
static HWND g_notepop;                     // notepop's window when last looked
static UINT g_msgChosen;                  // notepop: the user chose one of our notices
static UINT g_msgOpen;                    // another tool asks for the list ("TrayPop.Open"; taskpop sends it on Tab)
static UINT g_msgOpenWindows;             // what opens taskpop's list ("TaskPop.Open")
static bool g_hints = true;               // setting [bar] hints=0: no key hints under the list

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
static HWND HandleFromWire(DWORD h) { return (HWND)(LONG_PTR)(LONG)h; }

static std::wstring BoundedString(const WCHAR* s, size_t cap) {
    size_t n = 0;
    while (n < cap && s[n]) ++n;
    return std::wstring(s, n);
}

// ---------------------------------------------------------------------------
// Bar layout
// ---------------------------------------------------------------------------

static int IconSize() { return GetSystemMetricsForDpi(SM_CXSMICON, g_dpi); }
static int CellSize() { return IconSize() + Scale(g_listView ? 14 : 10); } // also the height of a list row
static int GripWidth() { return Scale(12); } // of the icon row
static int Margin() { return Scale(g_listView ? 4 : 3); }
// In the list, from the window's left edge: the icon's cell, and the title. The
// icon and the title stand where taskpop's list has them.
static int ListCellLeft() { return Margin() + Scale(6); }
static int ListTitleLeft() { return ListCellLeft() + CellSize() + Scale(1); }

// Popup mode needs a way to open the bar. Without a working hotkey the bar
// stays on screen at its saved place, as if the setting were off.
static bool PopupMode() { return g_popup && g_hotRegistered; }
static bool BarVisible() { return !PopupMode() || g_shown; }

static int g_hintsTop; // y of the line of key hints under the list

static int TitleHeight() { return PopListTitleHeight(g_fonts); } // of the list; Layout() has made the fonts
static int ListTop() { return TitleHeight() + Margin(); }        // where the first row starts

// The grip is the left edge of the icon row, or the title line of the list. It
// drags the bar, and a right-click on it opens the bar's menu.
static bool InGrip(POINT clientPt) { return g_listView ? clientPt.y < TitleHeight() : clientPt.x < GripWidth(); }

// A tooltip on one line: its non-empty lines, without surrounding blanks, joined
// with " | ". "OneDrive - Personal" over "Backed up and synced" becomes
// "OneDrive - Personal | Backed up and synced".
static std::wstring TipOneLine(const std::wstring& tip) {
    const wchar_t* blanks = L" \t\r\n";
    std::wstring out;
    size_t pos = 0;
    while (pos < tip.size()) {
        size_t end = tip.find_first_of(L"\r\n", pos);
        if (end == std::wstring::npos) end = tip.size();
        const size_t first = tip.find_first_not_of(L" \t", pos);
        if (first != std::wstring::npos && first < end) {
            const size_t last = tip.find_last_not_of(blanks, end - 1);
            if (!out.empty()) out += L" | ";
            out += tip.substr(first, last - first + 1);
        }
        pos = end + 1;
    }
    return out;
}

// What a list row shows: the program's own title for the icon (its tooltip) and,
// in grey, the program. An icon without a tooltip is named by its program alone.
static std::wstring RowTitle(const TrayIcon& ic) {
    const std::wstring title = TipOneLine(ic.tip);
    if (!title.empty()) return title;
    return ic.exe.empty() ? L"(no title)" : ic.exe;
}
static std::wstring RowExe(const TrayIcon& ic) { return TipOneLine(ic.tip).empty() ? L"" : ic.exe; }

// Column widths of the list view for the current icons. The title has what the
// program names leave.
static void MeasureList(int width, int* titleWidth, int* exeWidth) {
    PopListEnsureFonts(&g_fonts, g_dpi);
    HDC dc = GetDC(g_bar);
    HGDIOBJ old = SelectObject(dc, g_fonts.rows);
    int exe = 0;
    for (auto& ic : g_icons) {
        if (!ic.shown()) continue;
        const std::wstring e = RowExe(ic);
        exe = std::max(exe, PopListTextWidth(dc, e.c_str(), e.size()));
    }
    SelectObject(dc, old);
    ReleaseDC(g_bar, dc);
    *exeWidth = std::min(exe + Scale(2), width / 4);
    *titleWidth = std::max(1, width - ListTitleLeft() - Scale(14) - *exeWidth - Scale(8) - Margin());
}

// Room for the list: the monitor it opens on, or (always visible) the one it is on.
static int ListWidth() {
    RECT area = g_popupArea;
    if (!PopupMode()) {
        MONITORINFO mi = {sizeof(mi)};
        if (GetMonitorInfoW(MonitorFromPoint(g_anchor, MONITOR_DEFAULTTOPRIMARY), &mi)) area = mi.rcWork;
    }
    if (IsRectEmpty(&area)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    return PopListWidth(area.right - area.left, g_dpi);
}

static bool ListColumnsChanged() {
    int title, exe;
    MeasureList(ListWidth(), &title, &exe);
    return title != g_titleWidth || exe != g_exeWidth;
}

// What an empty list says.
static const wchar_t* EmptyText() { return g_core ? L"No icons" : L"traycore.exe is not running"; }

// taskpop's window, when taskpop.exe is running: Tab goes to its list.
static HWND WindowList() { return FindWindowW(L"TaskPopWindow", nullptr); }

static WPARAM IconParam(const TrayIcon& ic, UINT extra) { return TrayCoreIconParam(ic.slot, ic.generation, extra); }

// Tells traycore where each icon is drawn, so that it can answer a program that
// asks where its icon is (programs place their menus and flyouts by that).
static void ReportRects(int barLeft, int barTop) {
    if (!g_core) return;
    PostMessageW(g_core, TC_SETSIZE, 0, MAKELPARAM(CellSize(), CellSize()));
    for (const TrayIcon& ic : g_icons) {
        const bool shown = ic.shown();
        const UINT at = shown ? (UINT)MAKELONG(barLeft + ic.iconRc.left, barTop + ic.iconRc.top) : 0;
        PostMessageW(g_core, TC_SETRECT, IconParam(ic, at), shown);
    }
}

static void RebuildTooltips() {
    TOOLINFOW ti = {};
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = g_bar;
    for (int i = 0; i < g_toolCount; ++i) {
        ti.uId = (UINT_PTR)i;
        SendMessageW(g_tooltip, TTM_DELTOOLW, 0, (LPARAM)&ti);
    }
    g_toolCount = 0;
    for (size_t i = 0; i < g_icons.size(); ++i) {
        if (!g_icons[i].shown()) continue;
        ti.uFlags = TTF_SUBCLASS;
        ti.uId = (UINT_PTR)i; // index into g_icons
        ti.rect = g_icons[i].rc;
        ti.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        g_toolCount = (int)i + 1;
    }
}

static int FirstVisible() {
    for (size_t i = 0; i < g_icons.size(); ++i)
        if (g_icons[i].shown()) return (int)i;
    return -1;
}

static bool SelectionValid() {
    return g_sel >= 0 && g_sel < (int)g_icons.size() && g_icons[g_sel].shown();
}

// Before the keyboard moves the pointer: is the pointer still where it was left
// (where it was when the bar opened, or where the keyboard last put it)? If
// not, the user has moved the mouse, and the pointer will not be put back.
static void NoteUserMouse() {
    POINT now;
    GetCursorPos(&now);
    const POINT left = g_cursorMoved ? g_cursorSet : g_cursorBefore;
    if (now.x == left.x && now.y == left.y) return;
    g_userMoved = true;
}

// Icon row only: shows the selected icon's tooltip while in keyboard mode, above
// (or below) the row. The list names its icons itself.
static void UpdateKeyTip() {
    if (!g_keyTip) return;
    static std::wstring shownText;
    static POINT shownAt = {LONG_MIN, LONG_MIN};
    static bool active = false;
    TOOLINFOW ti = {};
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = g_bar;
    ti.uId = 1;
    if (!g_keyMode || !SelectionValid() || g_listView) {
        if (active) SendMessageW(g_keyTip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
        active = false;
        return;
    }
    const std::wstring text = g_icons[g_sel].tip.empty() ? L"(no tooltip)" : g_icons[g_sel].tip;
    RECT rc = g_icons[g_sel].rc, bar;
    MapWindowPoints(g_bar, nullptr, (POINT*)&rc, 2);
    GetWindowRect(g_bar, &bar);
    const POINT at = {rc.left, bar.top};
    if (active && text == shownText && shownAt.x == at.x && shownAt.y == at.y) return;

    if (active) SendMessageW(g_keyTip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
    shownText = text;
    shownAt = at;
    ti.lpszText = const_cast<LPWSTR>(shownText.c_str());
    SendMessageW(g_keyTip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
    SendMessageW(g_keyTip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&ti);
    active = true;

    RECT tip;
    GetWindowRect(g_keyTip, &tip);
    const int w = tip.right - tip.left, h = tip.bottom - tip.top;
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g_bar, MONITOR_DEFAULTTONEAREST), &mi);
    const int x = std::max<int>(mi.rcMonitor.left, std::min<int>(rc.left, mi.rcMonitor.right - w));
    int y = bar.top - h - Scale(4);
    if (y < mi.rcMonitor.top) y = bar.bottom + Scale(4);
    SendMessageW(g_keyTip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
}

// Bottom-right corner of the primary work area.
static POINT DefaultAnchor() {
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    return {wa.right - Scale(8), wa.bottom - Scale(8)};
}

static void Layout() {
    if (!g_bar) return;
    const int cell = CellSize(), margin = Margin();
    int width, height;
    if (g_listView) {
        // The title line, then one row per icon: icon, title, program.
        width = ListWidth();
        MeasureList(width, &g_titleWidth, &g_exeWidth);
        int y = ListTop();
        int visible = 0;
        for (auto& ic : g_icons) {
            if (!ic.shown()) {
                SetRectEmpty(&ic.rc);
                SetRectEmpty(&ic.iconRc);
                continue;
            }
            SetRect(&ic.rc, margin, y, width - margin, y + cell);
            SetRect(&ic.iconRc, ListCellLeft(), y, ListCellLeft() + cell, y + cell);
            y += cell;
            ++visible;
        }
        if (visible == 0) y += cell; // one row that says why there is nothing to list
        g_hintsTop = y + margin;
        height = g_hintsTop + (g_hints || g_kill.active() ? PopListHintsHeight(g_fonts) : 0);
    } else {
        int x = GripWidth();
        int visible = 0;
        for (auto& ic : g_icons) {
            if (!ic.shown()) {
                SetRectEmpty(&ic.rc);
                SetRectEmpty(&ic.iconRc);
                continue;
            }
            SetRect(&ic.rc, x, margin, x + cell, margin + cell);
            ic.iconRc = ic.rc;
            x += cell;
            ++visible;
        }
        if (visible == 0) x += cell; // keep an empty bar grabbable
        width = x + margin;
        height = cell + 2 * margin;
    }

    if (!g_haveAnchor) {
        g_anchor = DefaultAnchor();
        g_haveAnchor = true;
    }
    int left = g_anchor.x - width, top = g_anchor.y - height;
    if (PopupMode()) {
        // Centred on the monitor that was active when the bar opened. While it is
        // open the top edge stays put, so an icon coming or going does not move
        // the rows under the user's selection.
        if (IsRectEmpty(&g_popupArea)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &g_popupArea, 0);
        const RECT& area = g_popupArea;
        left = std::max<int>(area.left, area.left + (area.right - area.left - width) / 2);
        if (!g_popupTopSet) {
            g_popupTop = std::max<int>(area.top, area.top + (area.bottom - area.top - height) / 2);
            g_popupTopSet = g_shown;
        }
        if (g_popupMoved) left = g_popupLeft;
        top = g_popupTop;
    } else if (!g_dragging) {
        // A saved position can point at a monitor that is no longer there.
        RECT want = {left, top, left + width, top + height};
        HMONITOR mon = MonitorFromRect(&want, MONITOR_DEFAULTTONULL);
        if (!mon) {
            Log(L"bar position %ld,%ld is off screen, using the default", g_anchor.x, g_anchor.y);
            g_anchor = DefaultAnchor();
            left = g_anchor.x - width;
            top = g_anchor.y - height;
            want = {left, top, left + width, top + height};
            mon = MonitorFromRect(&want, MONITOR_DEFAULTTONEAREST);
        }
        // The bar grows to the left and upwards from its corner. The grip sits at
        // that far end and is the only way to move the bar, so keep that end on the
        // monitor even when the bar no longer fits above or left of its corner.
        MONITORINFO mi = {sizeof(mi)};
        if (GetMonitorInfoW(mon, &mi)) {
            left = std::max<int>(left, mi.rcMonitor.left);
            top = std::max<int>(top, mi.rcMonitor.top);
        }
    }
    SetWindowPos(g_bar, HWND_TOPMOST, left, top, width, height,
                 SWP_NOACTIVATE | (BarVisible() ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    ReportRects(left, top);
    if (g_hover >= (int)g_icons.size()) g_hover = -1;
    if (g_keyMode && !SelectionValid()) {
        // The selected icon went away: fall back to its neighbour, else the first icon.
        g_sel = std::min(g_sel, (int)g_icons.size() - 1);
        if (!SelectionValid()) g_sel = FirstVisible();
    }
    UpdateKeyTip();
    RebuildTooltips();
    InvalidateRect(g_bar, nullptr, FALSE);
}

static int HitTest(POINT pt) {
    for (size_t i = 0; i < g_icons.size(); ++i)
        if (g_icons[i].shown() && PtInRect(&g_icons[i].rc, pt)) return (int)i;
    return -1;
}

// ---------------------------------------------------------------------------
// The icons: recorded by traycore.exe, read from its shared memory (traycore.h)
// ---------------------------------------------------------------------------

static LRESULT SendCore(UINT msg, WPARAM wp, LPARAM lp) {
    DWORD_PTR res = 0;
    if (!g_core || !SendMessageTimeoutW(g_core, msg, wp, lp, SMTO_ABORTIFHUNG, 2000, &res)) return 0;
    return (LRESULT)res;
}

// ---------------------------------------------------------------------------
// Icons that changed their picture
// ---------------------------------------------------------------------------
//
// A program that wants the user changes its tray icon (a red dot, another
// colour). With the list closed nobody sees that, so the icon is marked: an
// orange dot in the list, and a small notice through notepop.exe when that is
// running. Opening the list and closing it again clears all marks.
// Programs resend the same picture all the time, so the pixels are compared.
//
// An icon that changes often (a network or CPU meter, an animation) would be
// marked all the time, which says nothing. Such an icon is "live" instead:
// notepop shows it all the time with its current picture, as a small tray of
// the busiest icons, and it is not marked. See the top of this file.

// A number made from the icon's pixels, drawn at 16 x 16. 0 when it cannot be drawn.
static UINT64 IconLook(HICON icon) {
    enum { kSide = 16 };
    if (!icon) return 0;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = kSide;
    bi.bmiHeader.biHeight = -kSide;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return 0;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    UINT64 look = 0;
    if (bmp && bits) {
        memset(bits, 0, kSide * kSide * 4);
        HGDIOBJ old = SelectObject(dc, bmp);
        if (DrawIconEx(dc, 0, 0, icon, kSide, kSide, 0, nullptr, DI_NORMAL)) {
            GdiFlush();
            look = 14695981039346656037ull; // FNV-1a
            const BYTE* p = (const BYTE*)bits;
            for (int i = 0; i < kSide * kSide * 4; ++i) look = (look ^ p[i]) * 1099511628211ull;
            if (!look) look = 1;
        }
        SelectObject(dc, old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(dc);
    return look;
}

static UINT64 IconKey(const TrayIcon& ic) { return ((UINT64)ic.slot << 32) | ic.generation; } // names the icon in a notice

enum { kMaxLive = 8 }; // icons that become live by themselves; notepop's strip has room for 12 items

static bool InProgramList(const std::vector<std::wstring>& list, const std::wstring& exe) {
    std::wstring lower = exe;
    for (wchar_t& c : lower) c = (wchar_t)towlower(c);
    return std::find(list.begin(), list.end(), lower) != list.end();
}

// Reads a list of program file names, "a.exe,b.exe", from [marks] in the ini.
static void ReadProgramList(const wchar_t* key, std::vector<std::wstring>* list) {
    wchar_t buf[1024];
    GetPrivateProfileStringW(L"marks", key, L"", buf, ARRAYSIZE(buf), g_iniPath.c_str());
    list->clear();
    std::wstring name;
    for (const wchar_t* p = buf;; ++p) {
        if (*p && *p != L',' && *p != L';') {
            if (!iswspace(*p) || !name.empty()) name += (wchar_t)towlower(*p);
            continue;
        }
        while (!name.empty() && iswspace(name.back())) name.pop_back();
        if (!name.empty()) list->push_back(name);
        name.clear();
        if (!*p) break;
    }
}

// Settings in [marks]: changed=0 turns the marks off; quiet=, live= and normal=
// name programs for the three modes; hide= names icons to keep out of the list; often= and still= say when an icon becomes
// live by itself and when it stops being live.
static void ReadOpeners();
static void ReadListSettings() {
    g_hints = GetPrivateProfileIntW(L"bar", L"hints", 1, g_iniPath.c_str()) != 0;
    ReadOpeners();
}

static void ReadMarkSettings() {
    g_markChanges = GetPrivateProfileIntW(L"marks", L"changed", 1, g_iniPath.c_str()) != 0;
    g_often = GetPrivateProfileIntW(L"marks", L"often", 5, g_iniPath.c_str());
    g_stillSec = GetPrivateProfileIntW(L"marks", L"still", 600, g_iniPath.c_str());
    ReadProgramList(L"quiet", &g_quiet);
    ReadProgramList(L"live", &g_live);
    ReadProgramList(L"normal", &g_normal);
    ReadProgramList(L"hide", &g_hide);
}

// The list was opened and closed: the user has seen every mark. Live icons are
// not notices and stay in notepop's strip.
static void ClearMarks() {
    bool any = false;
    for (TrayIcon& ic : g_icons) {
        if (!ic.changed) continue;
        any = true;
        ic.changed = false;
        NotePopRemove(g_bar, IconKey(ic));
    }
    if (any) Log(L"marks cleared");
}

// Should this icon be live now? "differs": its picture has just changed.
// "liveCount": how many icons are live already.
static bool WantsLive(const TrayIcon& ic, bool differs, ULONGLONG now, int liveCount) {
    if (InProgramList(g_quiet, ic.exe)) return false;
    if (InProgramList(g_live, ic.exe)) return true;
    if (!g_often || InProgramList(g_normal, ic.exe)) return false;
    if (ic.live) return now - ic.lastChange < (ULONGLONG)g_stillSec * 1000; // until it has been still for a while
    return differs && ic.burst >= g_often && liveCount < kMaxLive;
}

// Shows an icon in notepop, as a notice or as a live item. notepop copies the
// picture while it handles the message. traycore makes a new icon handle each
// time the program sends a picture (also the same picture again) and destroys
// the one before, and a handle that goes at that moment would leave notepop
// without the picture. So notepop gets a copy of our own: "own" when the caller
// has made one, else one is made here. False: nothing was shown, because
// traycore's handle is gone already; its next handle is on the way.
static bool ShowInPop(const TrayIcon& ic, HICON own, UINT32 flags) {
    if (!FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr)) return false; // nobody to show it
    HICON made = nullptr;
    if (!own && ic.icon) {
        made = CopyIcon(ic.icon);
        if (!made) {
            Log(L"slot %u \"%s\": the picture was replaced before it could be sent", ic.slot, RowTitle(ic).c_str());
            return false;
        }
        own = made;
    }
    const bool shown = NotePopShow(g_bar, IconKey(ic), RowTitle(ic).c_str(), ic.exe.c_str(), own, flags);
    if (made) DestroyIcon(made);
    return shown;
}

static void SendLive(TrayIcon* ic, HICON own = nullptr) { ic->liveSent = ShowInPop(*ic, own, NOTEPOP_LIVE); }

// Moves an icon into live mode or out of it. Going live turns its notice, if it
// has one, into the live item (same key); leaving takes the item out of the strip.
static void SetLive(TrayIcon* ic, bool live, HICON own = nullptr) {
    if (ic->live == live) return;
    Log(L"live %s: slot %u \"%s\" (%s)%s", live ? L"on" : L"off", ic->slot, RowTitle(*ic).c_str(), ic->exe.c_str(),
        !live ? L"" : InProgramList(g_live, ic->exe) ? L", listed" : L", changes often");
    ic->live = live;
    ic->liveSent = false;
    ic->changed = false;
    ic->burst = 0;
    if (live) SendLive(ic, own);
    else NotePopRemove(g_bar, IconKey(*ic));
}

static int LiveCount() {
    int n = 0;
    for (const TrayIcon& ic : g_icons) n += ic.live ? 1 : 0;
    return n;
}

// Once a second: live icons that have been still for long enough, or that the
// settings no longer want live, become ordinary; programs listed as live get
// their icons shown; and a notepop that started after us is given the live icons.
static void CheckLive() {
    const HWND pop = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr);
    const bool another = pop != g_notepop;
    g_notepop = pop;
    const ULONGLONG now = GetTickCount64();
    for (TrayIcon& ic : g_icons) {
        const bool want = ic.shown() && WantsLive(ic, false, now, LiveCount());
        if (want != ic.live) SetLive(&ic, want);
        if (!ic.live) continue;
        if (another) ic.liveSent = false;
        if (!ic.liveSent && pop) SendLive(&ic);
    }
}

// Rebuilds g_icons from traycore's records. Programs update their icon or tooltip
// all the time; only a change in which icons exist or are shown needs a new
// layout (rebuilding it for every update would also dismiss the tooltip the user
// is reading). In list view a new title can need a wider or narrower list.
static void SyncIcons() {
    static TrayCoreData snap;
    std::vector<TrayIcon> next;
    if (g_shared) {
        if (!TrayCoreRead(g_shared, &snap)) return; // traycore's next notice, or the timer, brings us back
        g_lastSeq = snap.sequence;
        if (g_core && HandleFromWire(snap.coreWindow) == g_core) {
            for (UINT slot = 0; slot < TRAYCORE_SLOTS; ++slot) {
                const TrayCoreIcon& rec = snap.icons[slot];
                if (!rec.used) continue;
                TrayIcon ic;
                ic.slot = slot;
                ic.generation = rec.generation;
                ic.order = rec.order;
                ic.hwnd = HandleFromWire(rec.hwnd);
                ic.id = rec.id;
                ic.pid = rec.pid;
                ic.callbackMsg = rec.callbackMsg;
                ic.icon = (HICON)(LONG_PTR)(LONG)rec.hicon;
                ic.tip = BoundedString(rec.tip, ARRAYSIZE(rec.tip));
                ic.exe = BoundedString(rec.exe, ARRAYSIZE(rec.exe));
                ic.showTip = (rec.flags & TRAYCORE_SHOWTIP) != 0;
                ic.hidden = (rec.flags & TRAYCORE_HIDDEN) != 0;
                ic.version = rec.version;
                ic.hiddenByUser = InProgramList(g_hide, ic.exe) || InProgramList(g_hide, ic.exe + L"#" + std::to_wstring(ic.id));
                next.push_back(std::move(ic));
            }
            // By program name, ignoring case; one program's icons in the order they came.
            // Icons whose program is not known go last.
            std::sort(next.begin(), next.end(), [](const TrayIcon& a, const TrayIcon& b) {
                if (a.exe.empty() != b.exe.empty()) return b.exe.empty();
                const int byName = _wcsicmp(a.exe.c_str(), b.exe.c_str());
                return byName != 0 ? byName < 0 : a.order < b.order;
            });
        }
    }

    // What each icon looks like now, against what it looked like before.
    const ULONGLONG now = GetTickCount64();
    int liveCount = LiveCount();
    for (TrayIcon& ic : next) {
        const TrayIcon* was = nullptr;
        for (const TrayIcon& old : g_icons)
            if (old.slot == ic.slot && old.generation == ic.generation) was = &old;
        if (was) {
            ic.look = was->look;
            ic.lookOf = was->lookOf;
            ic.changed = was->changed;
            ic.live = was->live;
            ic.liveSent = was->liveSent;
            ic.burst = was->burst;
            ic.burstStart = was->burstStart;
            ic.lastChange = was->lastChange;
        } else {
            Log(L"icon: slot %u \"%s\" (%s#%u)%s", ic.slot, RowTitle(ic).c_str(), ic.exe.c_str(), ic.id,
                ic.shown() ? L"" : L", not listed");
        }
        if (!ic.shown()) {
            if (ic.changed) { // nor a notice
                NotePopRemove(g_bar, IconKey(ic));
                ic.changed = false;
            }
            if (ic.live) { // an icon that cannot be used has no place in the strip
                SetLive(&ic, false);
                --liveCount;
            }
            continue;
        }
        // The pixels are read from a copy of our own, and that copy is what notepop
        // gets: traycore can replace its handle at any moment. A handle seen before
        // needs no second look.
        struct OwnIcon {
            HICON h = nullptr;
            ~OwnIcon() { if (h) DestroyIcon(h); }
        } own;
        const bool sameHandle = ic.look && ic.lookOf == ic.icon;
        if (!sameHandle) own.h = ic.icon ? CopyIcon(ic.icon) : nullptr;
        const UINT64 look = sameHandle ? ic.look : IconLook(own.h);
        if (!look) {
            if (ic.icon) Log(L"slot %u \"%s\": the picture was replaced while it was read", ic.slot, RowTitle(ic).c_str());
            continue; // the handle is gone already: traycore's next notice brings the new one
        }
        const bool differs = was && was->look && look != was->look;
        ic.look = look;
        ic.lookOf = ic.icon;
        if (differs) { // how often it changes: counted in one-minute stretches
            if (now - ic.burstStart > 60000) {
                ic.burstStart = now;
                ic.burst = 0;
            }
            ++ic.burst;
            ic.lastChange = now;
        }
        const bool wantLive = WantsLive(ic, differs, now, liveCount);
        if (wantLive != ic.live) {
            liveCount += wantLive ? 1 : -1;
            SetLive(&ic, wantLive, own.h); // also sends the picture
        } else if (ic.live && (differs || !ic.liveSent)) {
            SendLive(&ic, own.h);
        }
        if (ic.live) continue; // not a notice: no mark
        if (!differs || !g_markChanges || BarVisible() || InProgramList(g_quiet, ic.exe)) continue;
        if (!ic.changed) Log(L"mark: slot %u \"%s\" (%s) changed its picture", ic.slot, RowTitle(ic).c_str(), ic.exe.c_str());
        ic.changed = true;
        ShowInPop(ic, own.h, NOTEPOP_QUIET); // also updates the picture
    }
    for (const TrayIcon& old : g_icons) { // a marked or live icon that is gone takes its notice along
        if (!old.changed && !old.live) continue;
        bool still = false;
        for (const TrayIcon& ic : next) still = still || (ic.slot == old.slot && ic.generation == old.generation);
        if (!still) NotePopRemove(g_bar, IconKey(old));
    }

    bool same = next.size() == g_icons.size(), textChanged = false;
    for (size_t i = 0; same && i < next.size(); ++i) {
        const TrayIcon& was = g_icons[i];
        same = next[i].slot == was.slot && next[i].generation == was.generation && next[i].shown() == was.shown();
    }
    if (same) {
        for (size_t i = 0; i < next.size(); ++i) {
            const TrayIcon& was = g_icons[i];
            if (next[i].shown() && (next[i].tip != was.tip || next[i].exe != was.exe)) textChanged = true;
            next[i].rc = was.rc;
            next[i].iconRc = was.iconRc;
        }
        g_icons.swap(next);
        if (g_listView && textChanged && ListColumnsChanged()) {
            Layout();
        } else {
            InvalidateRect(g_bar, nullptr, FALSE);
            UpdateKeyTip();
        }
        return;
    }

    // Icons came or went: the selection and the hovered icon follow their icon.
    // A selected icon that is gone leaves g_sel on its neighbour; Layout() checks it.
    const bool hadSel = SelectionValid(), hadHover = g_hover >= 0 && g_hover < (int)g_icons.size();
    const UINT selSlot = hadSel ? g_icons[g_sel].slot : 0, selGen = hadSel ? g_icons[g_sel].generation : 0;
    const UINT hoverSlot = hadHover ? g_icons[g_hover].slot : 0, hoverGen = hadHover ? g_icons[g_hover].generation : 0;
    g_icons.swap(next);
    int hover = -1;
    for (size_t i = 0; i < g_icons.size(); ++i) {
        if (hadSel && g_icons[i].slot == selSlot && g_icons[i].generation == selGen) g_sel = (int)i;
        if (hadHover && g_icons[i].slot == hoverSlot && g_icons[i].generation == hoverGen) hover = (int)i;
    }
    if (hover < 0) {
        KillTimer(g_bar, kTimerHover);
        g_popupOpen = false;
    }
    g_hover = hover;
    Layout();
}

// Finds traycore (it may start after us, or be restarted), subscribes to its
// change notices, and catches up should a notice have gone missing.
static void ConnectCore() {
    if (!g_shared) {
        g_coreMap = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_MAPPING_NAME);
        if (!g_coreMap) return;
        g_shared = (const TrayCoreData*)MapViewOfFile(g_coreMap, FILE_MAP_READ, 0, 0, 0);
        if (!g_shared) {
            CloseHandle(g_coreMap);
            g_coreMap = nullptr;
            return;
        }
    }
    HWND core = g_shared->magic == TRAYCORE_MAGIC ? HandleFromWire(g_shared->coreWindow) : nullptr;
    if (core && !IsWindow(core)) core = nullptr;
    if (core != g_core) {
        g_core = core;
        Log(L"traycore: %s (window %p)", core ? L"connected" : L"not running", core);
        if (g_core) SendCore(TC_SUBSCRIBE, (WPARAM)g_bar, 1);
        SyncIcons();
        Layout(); // tells a new traycore where the icons are; without one, the list says so
    } else if (g_shared->sequence != g_lastSeq) {
        SyncIcons();
    }
}

// Once a second: a traycore that is gone without having been closed, or that was
// never started, is started again: without it no icon is recorded. One that was
// closed with --exit left a zero behind and stays closed. It gets a few seconds to
// come up by itself first (both may be starting at logon), and one that keeps
// ending is not started more than once a minute. [core] start=0 turns this off.
static void WatchCore() {
    static int missing;
    static ULONGLONG lastStart;
    const bool closed = g_shared && g_shared->magic == TRAYCORE_MAGIC && !g_shared->coreWindow;
    const bool waiting = FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr) != nullptr; // for Explorer's taskbar, after logon
    if (g_core || closed || waiting) {
        missing = 0;
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (++missing < 5 || (lastStart && now - lastStart < 60000)) return;
    if (!GetPrivateProfileIntW(L"core", L"start", 1, g_iniPath.c_str())) return;
    lastStart = now;
    wchar_t path[MAX_PATH] = L"";
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    wchar_t* name = length && length < ARRAYSIZE(path) ? wcsrchr(path, L'\\') : nullptr;
    if (!name || name + 1 + ARRAYSIZE(L"traycore.exe") > path + ARRAYSIZE(path)) return;
    wcscpy_s(name + 1, path + ARRAYSIZE(path) - (name + 1), L"traycore.exe");
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    const BOOL ok = CreateProcessW(path, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    Log(L"traycore is gone: started %s: %s, error %lu", path, ok ? L"yes" : L"no", ok ? 0 : GetLastError());
    if (!ok) return;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

// ---------------------------------------------------------------------------
// Sending side: tell the owning application about input on its icon
// ---------------------------------------------------------------------------

// traycore sends the event to the program as its tray callback message. For newer
// icons it also adds what the taskbar adds: NIN_SELECT after a left button release,
// WM_CONTEXTMENU after a right one.
static void NotifyIcon(const TrayIcon& ic, UINT event, POINT screenPt) {
    SendCore(TC_EVENT, IconParam(ic, (UINT)MAKELONG(screenPt.x, screenPt.y)), MAKELPARAM(event, 1));
}

// A click on a live icon in notepop's strip. The mouse is on that icon, so a
// menu the program opens at the mouse position appears there.
static void ClickFromStrip(const TrayIcon& icon, bool right) {
    const TrayIcon ic = icon; // copy: the list may change while we notify
    POINT pt = {};
    GetCursorPos(&pt);
    // notepop let us take the foreground; pass that on to the icon's program,
    // or its menu would not close when the user clicks elsewhere.
    const BOOL allowed = ic.pid ? AllowSetForegroundWindow(ic.pid) : FALSE;
    Log(L"strip %s click -> hwnd=%p id=%u ver=%u \"%s\" (foreground handoff=%d)", right ? L"right" : L"left", ic.hwnd, ic.id,
        ic.version, ic.tip.c_str(), allowed);
    NotifyIcon(ic, right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, pt);
    NotifyIcon(ic, right ? WM_RBUTTONUP : WM_LBUTTONUP, pt);
}

static void SetHover(int index, POINT screenPt) {
    if (index == g_hover) return;
    KillTimer(g_bar, kTimerHover);
    if (g_popupOpen && g_hover >= 0 && g_hover < (int)g_icons.size())
        NotifyIcon(g_icons[g_hover], NIN_POPUPCLOSE, screenPt);
    g_popupOpen = false;
    g_hover = index;
    // Like Explorer, tell a version-4 icon to open its popup only once the cursor has rested on it.
    if (g_hover >= 0 && g_icons[g_hover].version >= NOTIFYICON_VERSION_4) {
        UINT delay = 400;
        SystemParametersInfoW(SPI_GETMOUSEHOVERTIME, 0, &delay, 0);
        SetTimer(g_bar, kTimerHover, delay, nullptr);
    }
    InvalidateRect(g_bar, nullptr, FALSE);
}

static void OnHoverTimer() {
    KillTimer(g_bar, kTimerHover);
    if (g_popupOpen || g_hover < 0 || g_hover >= (int)g_icons.size()) return;
    if (g_icons[g_hover].version < NOTIFYICON_VERSION_4) return;
    POINT pt;
    GetCursorPos(&pt);
    NotifyIcon(g_icons[g_hover], NIN_POPUPOPEN, pt);
    g_popupOpen = true;
}

static void SendButton(const TrayIcon& icon, UINT msg, POINT screenPt) {
    const TrayIcon ic = icon; // copy: the list may change while we notify
    // Let the owner take the foreground; without this its popup menu would not
    // close when the user clicks elsewhere.
    const BOOL allowed = ic.pid ? AllowSetForegroundWindow(ic.pid) : FALSE;
    g_lastClickPid = ic.pid;
    Log(L"input 0x%04X -> hwnd=%p id=%u ver=%u \"%s\" (foreground handoff=%d)", msg, ic.hwnd, ic.id, ic.version,
        ic.tip.c_str(), allowed);

    NotifyIcon(ic, msg, screenPt);
}

// A mouse button on the bar itself.
static void ForwardButton(UINT msg, POINT clientPt) {
    const int index = HitTest(clientPt);
    if (index < 0) return;
    POINT screenPt = clientPt;
    ClientToScreen(g_bar, &screenPt);
    SendButton(g_icons[index], msg, screenPt);
}

// ---------------------------------------------------------------------------
// Keyboard mode
// ---------------------------------------------------------------------------

// Makes the bar the foreground window so it receives key presses.
static bool ActivateBar() {
    if (GetForegroundWindow() == g_bar) return true;
    if (SetForegroundWindow(g_bar) || GetForegroundWindow() == g_bar) return true;

    // We were asked from a process without foreground rights. Borrow them from
    // the thread that owns the foreground window.
    const HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    if (fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE)) {
        SetForegroundWindow(g_bar);
        AttachThreadInput(me, fgThread, FALSE);
    }
    if (GetForegroundWindow() == g_bar) return true;

    // Last resort: input injected by this process counts as the user's own.
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetForegroundWindow(g_bar);
    return GetForegroundWindow() == g_bar;
}

// Popup mode: opens the bar in the middle of the monitor the user is working on,
// and remembers where the mouse pointer is so that closing can put it back.
// ---------------------------------------------------------------------------
// Right after a keyboard click
// ---------------------------------------------------------------------------
// The list vanishes on the click: it becomes fully transparent (and so also lets
// the mouse through) but keeps the keyboard until the clicked program takes it,
// which that program needs to bring its menu or window to the front. Closing it
// for real follows as before (OnClickCloseTimer). Keys pressed meanwhile are ignored.
static bool g_clickHidden = false;

static void HideAtOnce() {
    if (g_clickHidden) return;
    SetWindowLongW(g_bar, GWL_EXSTYLE, GetWindowLongW(g_bar, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(g_bar, 0, 0, LWA_ALPHA);
    g_clickHidden = true;
}

// After the list is really hidden: an ordinary window again for its next opening.
static void UndoHideAtOnce() {
    if (!g_clickHidden) return;
    SetWindowLongW(g_bar, GWL_EXSTYLE, GetWindowLongW(g_bar, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    g_clickHidden = false;
}

// Until the clicked program answers (its menu or panel shows, a window takes the
// keyboard, or nothing came), the normal arrow is the "working in background"
// arrow, at most 2 s. Then the arrow from before comes back: a copy of it is kept,
// so that an arrow another program set (a script that hides or changes it) stays.
// [state] busy=1 in the ini while it shows: a traypop that ended in the middle
// reloads the pointer scheme when it starts again.
static bool g_busy = false;
static HCURSOR g_arrowBefore = nullptr;
static const DWORD kNormalCursor = 32512; // OCR_NORMAL

static void SetBusy(bool on, const wchar_t* why) {
    if (on == g_busy) return;
    if (on) {
        const HCURSOR busy = CopyCursor(LoadCursorW(nullptr, IDC_APPSTARTING));
        g_arrowBefore = CopyCursor(LoadCursorW(nullptr, IDC_ARROW)); // the arrow as it is now
        if (!busy || !g_arrowBefore || !SetSystemCursor(busy, kNormalCursor)) {
            if (busy) DestroyCursor(busy); // SetSystemCursor owns it only when it succeeds
            if (g_arrowBefore) DestroyCursor(g_arrowBefore);
            g_arrowBefore = nullptr;
            Log(L"busy pointer: could not be set");
            return;
        }
        WritePrivateProfileStringW(L"state", L"busy", L"1", g_iniPath.c_str());
        SetTimer(g_bar, kTimerBusy, 2000, nullptr);
    } else {
        KillTimer(g_bar, kTimerBusy);
        if (!SetSystemCursor(g_arrowBefore, kNormalCursor)) {
            DestroyCursor(g_arrowBefore);
            SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        }
        g_arrowBefore = nullptr;
        WritePrivateProfileStringW(L"state", nullptr, nullptr, g_iniPath.c_str());
    }
    g_busy = on;
    Log(L"busy pointer %s (%s)", on ? L"on" : L"off", why);
}

static bool WindowOfProgram(HWND h, DWORD pid);

static void ShowPopup() {
    KillTimer(g_bar, kTimerAfterClick); // a watch from the last keyboard click: the list is back now
    SetBusy(false, L"the list opens");
    GetCursorPos(&g_cursorBefore);
    g_cursorMoved = false;
    g_userMoved = false;
    // "Working on" is the monitor of the active window. The desktop and the taskbar
    // are active when nothing else is; they say nothing, so then go by the pointer.
    // So does a panel, like the one a tray icon just opened (GlobalProtect's sits at
    // the bottom of the main monitor, wherever the user is working): a tool window,
    // or an always-on-top popup or window of the program clicked last. An ordinary
    // window kept on top (notes, a video) is a place of work like any other.
    HMONITOR mon = nullptr;
    const HWND fg = GetForegroundWindow();
    const LONG fgEx = fg ? GetWindowLongW(fg, GWL_EXSTYLE) : 0, fgStyle = fg ? GetWindowLongW(fg, GWL_STYLE) : 0;
    const bool panel = (fgEx & WS_EX_TOOLWINDOW) ||
                       ((fgEx & WS_EX_TOPMOST) && ((fgStyle & WS_POPUP) || WindowOfProgram(fg, g_lastClickPid)));
    if (fg && fg != g_bar && IsWindowVisible(fg) && !IsIconic(fg) && !panel) {
        wchar_t cls[64] = L"";
        GetClassNameW(fg, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0 && wcscmp(cls, L"Shell_TrayWnd") != 0 &&
            wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0)
            mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    }
    if (!mon) mon = MonitorFromPoint(g_cursorBefore, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(mon, &mi)) g_popupArea = mi.rcWork;
    g_shown = true;
    g_popupTopSet = false;
    g_popupMoved = false;
    Log(L"popup: open on monitor %ld,%ld-%ld,%ld, pointer was at %ld,%ld", g_popupArea.left, g_popupArea.top,
        g_popupArea.right, g_popupArea.bottom, g_cursorBefore.x, g_cursorBefore.y);
    Layout();
}

static void EnterKeyMode() {
    const HWND fg = GetForegroundWindow();
    if (fg != g_bar) g_prevForeground = fg;
    const bool opened = PopupMode() && !g_shown;
    if (opened) {
        ReadMarkSettings(); // lists edited in the ini take effect without a restart
        ReadListSettings();
        SyncIcons(); // hide= may have changed
        ShowPopup();
    }
    g_inviting = true;
    const bool activated = ActivateBar();
    g_inviting = false;
    if (!activated) {
        Log(L"keyboard mode: could not take the foreground");
        if (opened) { // a list nobody can type into is of no use
            g_shown = false;
            Layout();
        }
        return;
    }
    SetFocus(g_bar);
    g_keyMode = true;
    g_find.clear();
    g_kill.clear();
    if (opened) { // an icon that changed its picture comes first
        for (size_t i = 0; i < g_icons.size(); ++i) {
            if (!g_icons[i].shown() || !g_icons[i].changed) continue;
            g_sel = (int)i;
            break;
        }
    }
    if (!SelectionValid()) g_sel = FirstVisible();
    Log(L"keyboard mode on, selection=%d%s, previous foreground=%p", g_sel,
        SelectionValid() && g_icons[g_sel].changed ? L" (marked)" : L"", g_prevForeground);
    InvalidateRect(g_bar, nullptr, FALSE);
    UpdateKeyTip();
}

// The topmost ordinary application window, for when the previous foreground
// window is gone or refuses the keyboard.
static HWND NextAppWindow() {
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == g_bar || !IsWindowVisible(h) || IsIconic(h) || GetWindow(h, GW_OWNER)) continue;
        if (GetWindowLongW(h, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId()) continue;
        RECT r;
        if (!GetWindowRect(h, &r) || IsRectEmpty(&r)) continue;
        BOOL cloaked = FALSE; // hidden store-app windows report themselves as visible
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
        return h;
    }
    return nullptr;
}

// Gives the keyboard back to the window that had it before the bar, or, when that
// window is gone or refuses, to the topmost application window.
static void RestoreForeground() {
    wchar_t cls[64] = L"";
    if (g_prevForeground) GetClassNameW(g_prevForeground, cls, ARRAYSIZE(cls));
    const BOOL valid = IsWindow(g_prevForeground) && IsWindowVisible(g_prevForeground);
    BOOL ok = valid ? SetForegroundWindow(g_prevForeground) : FALSE;
    // After a keyboard click another program has the foreground, and only it may hand
    // the foreground on. Borrow its right for a moment, as ActivateBar does.
    const HWND fg = GetForegroundWindow();
    if (valid && fg != g_prevForeground && fg != g_bar && fg) {
        const DWORD fgThread = GetWindowThreadProcessId(fg, nullptr), me = GetCurrentThreadId();
        if (fgThread != me && AttachThreadInput(me, fgThread, TRUE)) {
            ok = SetForegroundWindow(g_prevForeground);
            AttachThreadInput(me, fgThread, FALSE);
        }
    }
    Log(L"restore foreground: prev=%p class=\"%s\" valid=%d result=%d now=%p", g_prevForeground, cls, valid, ok,
        GetForegroundWindow());
    if (GetForegroundWindow() == g_bar) {
        const HWND next = NextAppWindow();
        const BOOL ok2 = next ? SetForegroundWindow(next) : FALSE;
        Log(L"restore foreground fallback: next=%p result=%d now=%p", next, ok2, GetForegroundWindow());
    }
}

static void ExitKeyMode(bool restoreForeground) {
    if (!g_keyMode) return;
    g_keyMode = false;
    g_find.clear();
    g_kill.clear();
    Log(L"keyboard mode off");
    InvalidateRect(g_bar, nullptr, FALSE);
    UpdateKeyTip();
    if (restoreForeground) RestoreForeground();
}

// A window the user can actually see and type into. Programs keep hidden helper
// windows for their tray icon; some of those are "visible" but empty or cloaked.
static bool IsRealWindow(HWND h) {
    if (!h || !IsWindowVisible(h) || IsIconic(h)) return false;
    RECT r;
    if (!GetWindowRect(h, &r) || IsRectEmpty(&r)) return false;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    return true;
}

// The mouse pointer goes back to where it was before the bar opened, when only
// the keyboard has moved it. Once the user has moved the mouse, the pointer is
// theirs and stays where it is.
static void PutPointerBack(const wchar_t* what) {
    POINT now;
    GetCursorPos(&now);
    const bool restore = g_cursorMoved && !g_userMoved && now.x == g_cursorSet.x && now.y == g_cursorSet.y;
    if (restore) SetCursorPos(g_cursorBefore.x, g_cursorBefore.y);
    Log(L"%s, pointer %s (at %ld,%ld, keyboard left it at %ld,%ld)", what,
        restore ? L"put back" : !g_cursorMoved ? L"was not moved" : L"left alone, the user moved the mouse", now.x, now.y,
        g_cursorSet.x, g_cursorSet.y);
    g_cursorMoved = false;
    g_userMoved = false;
}

// Popup mode: closes the bar. The keyboard goes back to the window that had it (when
// the bar still has it), and the mouse pointer goes back (PutPointerBack).
// "afterClick": closed because of a keyboard click. The clicked program has the
// keyboard now, for its menu or a window, and keeps it. The pointer stays where
// the click put it, next to the menu. A watch (OnAfterClickTimer) gives the
// keyboard back when the menu is gone.
static void HidePopup(bool afterClick = false) {
    KillTimer(g_bar, kTimerRegain);
    KillTimer(g_bar, kTimerClickClose);
    KillTimer(g_bar, kTimerAfterClick);
    if (afterClick) {
        ExitKeyMode(false);
    } else if (g_keyMode) {
        ExitKeyMode(true);
    } else {
        // A program whose icon menu was just used keeps the keyboard on a window of
        // its own that nobody can see. Leaving it there would leave the user typing
        // into nothing. A real window (one that a click opened) keeps the keyboard.
        const HWND fg = GetForegroundWindow();
        if (fg == g_bar || !IsRealWindow(fg)) RestoreForeground();
    }
    if (g_dragging) ReleaseCapture(); // closed with a key in the middle of a drag
    g_shown = false;
    g_popupTopSet = false;
    g_popupMoved = false;
    ClearMarks();
    POINT now;
    GetCursorPos(&now);
    SetHover(-1, now);
    ShowWindow(g_bar, SW_HIDE);
    UndoHideAtOnce();
    if (!afterClick) SetBusy(false, L"the list closed");
    if (afterClick) {
        Log(L"popup: closed after a keyboard click, foreground=%p, pointer stays", GetForegroundWindow());
        g_cursorMoved = false;
        g_userMoved = false;
        SetTimer(g_bar, kTimerAfterClick, 200, nullptr);
        return;
    }
    PutPointerBack(L"popup: closed");
}

// True while the thread that owns a window is showing a standard menu.
static bool InMenuMode(HWND h) {
    GUITHREADINFO gti = {sizeof(gti)};
    return GetGUIThreadInfo(GetWindowThreadProcessId(h, nullptr), &gti) &&
           (gti.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE)) != 0;
}

// True while the program that has the keyboard is showing a menu: a standard one, or
// a home-made one, which is a visible always-on-top window of that program.
static bool ForegroundShowsMenu(HWND fg) {
    struct Search {
        DWORD pid;
        bool found;
    } search = {0, false};
    GetWindowThreadProcessId(fg, &search.pid);
    if (InMenuMode(fg)) return true;
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            Search* s = (Search*)lp;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            RECT r;
            if (pid != s->pid || !IsWindowVisible(h) || !(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOPMOST)) return TRUE;
            if (!GetWindowRect(h, &r) || IsRectEmpty(&r)) return TRUE;
            BOOL cloaked = FALSE;
            if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
            s->found = true;
            return FALSE;
        },
        (LPARAM)&search);
    return search.found;
}

// Popup mode, after the open list lost the keyboard (normally to the icon just
// clicked). Watches who has the keyboard and settles one of three ways:
//   a menu is showing             -> wait
//   a real window has it          -> the click opened that window (or the user went
//                                    elsewhere): the list is done, close it
//   only a hidden window has it   -> the icon's menu has closed: the list takes the
//                                    keyboard back, for the next icon or for Esc
// Each state must hold for two ticks, so that the moment between a click and its
// menu or window appearing is not mistaken for the outcome.
static void OnRegainTimer() {
    static int idleTicks = 0, windowTicks = 0;
    if (!PopupMode() || !g_shown || g_keyMode) {
        KillTimer(g_bar, kTimerRegain);
        idleTicks = windowTicks = 0;
        return;
    }
    const HWND fg = GetForegroundWindow();
    if (g_menuOpen || fg == g_bar) {
        idleTicks = windowTicks = 0;
        return;
    }
    if (IsRealWindow(fg)) {
        idleTicks = 0;
        if (InMenuMode(fg)) { // a program that shows its icon menu from its main window
            windowTicks = 0;
            return;
        }
        if (++windowTicks < 2) return;
        windowTicks = 0;
        Log(L"popup: a window (%p) has the keyboard, closing", fg);
        HidePopup();
        return;
    }
    windowTicks = 0;
    if (fg && ForegroundShowsMenu(fg)) {
        idleTicks = 0;
        return;
    }
    if (++idleTicks < 2) return;
    idleTicks = 0;
    KillTimer(g_bar, kTimerRegain);
    Log(L"popup: the keyboard is with a hidden window (%p), taking it back", fg);
    const HWND original = g_prevForeground; // closing must still return to the window from before the popup
    EnterKeyMode();
    g_prevForeground = original;
    // A menu item may open a window a moment from now; that program must still be
    // able to bring it to the front.
    if (g_lastClickPid) AllowSetForegroundWindow(g_lastClickPid);
}

static void ClickSelection(ClickKind kind, bool again = false);
static bool CaughtAnything();
static bool ClickHidWindow();
static bool IsCaught(HWND h);
static ClickKind g_keyClickKind;      // the last keyboard click
static UINT g_keyClickId;             // its icon: g_keyClickHwnd and this id
static bool g_keyClickAgain = false;  // it was the repeat of a click that brought up nothing
static std::wstring g_keyClickExe;     // program of its icon, lower case
// Keyboard clicks that opened something of the clicked program (a window, a panel
// or a menu), for every icon: "onedrive.exe#501#0" is program, icon id and click
// (0 left, 1 right, 2 double). Kept in traypop.ini under [opens], so that neither
// switching between icons nor a restart of traypop forgets one.
static std::vector<std::wstring> g_openers;
// Keyboard clicks that do not need the mouse pointer moved (ClickPlace): nothing they
// opened was at the pointer (a switch like mute, a main window, a panel far away).
// traypop.ini, [pointer], "key=0". A click not listed gets the pointer moved.
static std::vector<std::wstring> g_noPointer;

// "" when the program is not known: icons of unknown programs would share keys
// ("#1#0"), so nothing is learnt for them.
static std::wstring OpenerKey(const std::wstring& exe, UINT id, ClickKind kind) {
    if (exe.empty()) return std::wstring();
    wchar_t key[160];
    swprintf_s(key, L"%s#%u#%d", exe.c_str(), id, (int)kind);
    return key;
}

static void ReadKeys(const wchar_t* section, std::vector<std::wstring>* keys) {
    keys->clear();
    std::vector<wchar_t> buf(16384);
    const DWORD n = GetPrivateProfileSectionW(section, buf.data(), (DWORD)buf.size(), g_iniPath.c_str());
    for (const wchar_t* p = buf.data(); p < buf.data() + n && *p; p += wcslen(p) + 1) {
        std::wstring line = p;
        const size_t eq = line.find(L'=');
        keys->push_back(eq == std::wstring::npos ? line : line.substr(0, eq));
    }
}

static void ReadOpeners() {
    ReadKeys(L"opens", &g_openers);
    ReadKeys(L"pointer", &g_noPointer);
}

static void SetNoPointer(const std::wstring& key, bool no, const wchar_t* why) {
    const auto it = std::find(g_noPointer.begin(), g_noPointer.end(), key);
    if (no == (it != g_noPointer.end())) {
        Log(L"pointer: %s %s (%s)", key.c_str(), no ? L"still not needed" : L"still needed", why);
        return;
    }
    if (no) g_noPointer.push_back(key);
    else g_noPointer.erase(it);
    WritePrivateProfileStringW(L"pointer", key.c_str(), no ? L"0" : nullptr, g_iniPath.c_str());
    Log(L"pointer: %s learned: %s (%s)", key.c_str(), no ? L"not needed" : L"needed", why);
}

static void SetOpener(const std::wstring& key, bool opens) {
    if (key.empty()) return;
    const auto it = std::find(g_openers.begin(), g_openers.end(), key);
    if (opens == (it != g_openers.end())) return;
    if (opens) g_openers.push_back(key);
    else g_openers.erase(it);
    WritePrivateProfileStringW(L"opens", key.c_str(), opens ? L"1" : nullptr, g_iniPath.c_str());
    Log(L"opens: %s %s", key.c_str(), opens ? L"opens something" : L"forgotten (twice nothing)");
}

// A window of this program. (Its icon window is hidden and never has the keyboard.)
static bool WindowOfProgram(HWND h, DWORD pid) {
    if (!h || !pid || !IsWindow(h)) return false;
    DWORD owner = 0;
    GetWindowThreadProcessId(h, &owner);
    return owner == pid;
}

// A moment after a keyboard click: closes the list once the clicked program has
// taken the keyboard (for its menu or a window), or after 0.6 s when it did not.
// GlobalProtect and OneDrive toggle their panel, and the second click from the list
// finds the panel "open" (still open behind the list, or hidden by itself while the
// program still counts it as open): it only closes it, and nothing comes up. So a
// click that brings up nothing, where the same click on the same icon opened
// something last time, is sent once more. An icon whose click only switches
// something (mute) never opened anything and is clicked once.
static void OnClickCloseTimer() {
    const ULONGLONG waited = GetTickCount64() - g_keyClickAt;
    const HWND fg = GetForegroundWindow();
    const bool taken = fg != g_bar;
    const std::wstring key = OpenerKey(g_keyClickExe, g_keyClickId, g_keyClickKind);
    const bool opener = !key.empty() && std::find(g_openers.begin(), g_openers.end(), key) != g_openers.end();
    // A click known to open something shows it within a few ms (OneDrive and
    // GlobalProtect: under 20): when nothing came after 0.3 s, it is not coming.
    if (waited < 150 || (!taken && waited < (opener ? 300u : 600u))) return;
    KillTimer(g_bar, kTimerClickClose);
    if (taken && (WindowOfProgram(fg, g_lastClickPid) || CaughtAnything())) {
        SetOpener(key, true);
    } else if (!taken && opener) {
        if (ClickHidWindow()) {
            // It shows and hides its main window, and this click hid it: done.
            Log(L"click: it hid its window, not clicked again");
        } else if (!g_keyClickAgain && PopupMode() && g_shown && g_keyMode) {
            Log(L"click: nothing came up, but this click opened something last time (it only closed it): clicking again");
            ClickSelection(g_keyClickKind, true);
            return;
        } else {
            SetOpener(key, false); // twice nothing: it does not open anything any more
        }
    }
    // A window has the keyboard, or nothing came: that is the answer. A hidden window
    // of the program has it: its menu is on the way (Explorer's take 0.6 s).
    if (!taken) SetBusy(false, L"nothing came");
    else if (IsRealWindow(fg)) SetBusy(false, L"a window has the keyboard");
    if (PopupMode() && g_shown) HidePopup(true);
}

// After the list closed on a keyboard click: waits while the clicked program shows
// a menu, or while a window of it (a panel like OneDrive's) has the keyboard. When
// neither is left (two ticks in a row), the keyboard goes back to the window from
// before the list, unless a real window has it (a window the click or a menu item
// opened, or one the user went to). A panel that hides itself keeps the keyboard
// on its now hidden window; left there, the user would type into nothing, and the
// next list would open over it, which makes OneDrive ignore the next click.
static void OnAfterClickTimer() {
    static int quietTicks = 0;
    if (g_shown) { // the list was opened again
        KillTimer(g_bar, kTimerAfterClick);
        quietTicks = 0;
        return;
    }
    const HWND fg = GetForegroundWindow();
    const bool real = fg && fg != g_bar && IsRealWindow(fg);
    const bool panel = real && IsCaught(fg); // the panel the click opened (a main window is not waited for)
    const bool menu = panel || (fg && fg != g_bar && (real ? InMenuMode(fg) : ForegroundShowsMenu(fg))) ||
                      (g_keyClickHwnd && IsWindow(g_keyClickHwnd) && InMenuMode(g_keyClickHwnd));
    if (menu) {
        quietTicks = 0;
        return;
    }
    if (++quietTicks < 2) return;
    quietTicks = 0;
    KillTimer(g_bar, kTimerAfterClick);
    if (!real) RestoreForeground(); // the menu is gone and left the keyboard with a hidden window
    Log(L"after the click: %s", real ? L"a window has the keyboard" : L"no menu left, keyboard given back");
}

// Tab: closes this list and opens taskpop's list of windows in its place.
static void SwitchToWindowList() {
    const HWND windows = WindowList();
    if (!windows) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(windows, &pid);
    AllowSetForegroundWindow(pid); // it has to take the keyboard, and we are the one who has it
    Log(L"Tab: over to the window list (%p)", windows);
    if (PopupMode()) HidePopup();
    else ExitKeyMode(true);
    PostMessageW(windows, g_msgOpenWindows, 0, 0);
}

static int RankOf(const TrayIcon& ic) { return PopListRank(g_find, RowTitle(ic), RowExe(ic)); }

// dir is +1 or -1; wraps around and skips hidden icons. With a text typed it goes
// from one found icon to another, as long as there is one.
static void MoveSelection(int dir) {
    const int n = (int)g_icons.size();
    if (n == 0) return;
    bool found = false;
    for (const TrayIcon& ic : g_icons) found = found || (g_find.active() && ic.shown() && RankOf(ic) >= 0);
    int i = SelectionValid() ? g_sel : (dir > 0 ? -1 : 0);
    for (int step = 0; step < n; ++step) {
        i = (i + dir + n) % n;
        if (g_icons[i].shown() && (!found || RankOf(g_icons[i]) >= 0)) {
            g_sel = i;
            break;
        }
    }
    InvalidateRect(g_bar, nullptr, FALSE);
    UpdateKeyTip();
}

// Selects the icon the typed text fits best; among equals the selected one stays.
// False: no icon has the text.
static bool SelectFound() {
    int best = -1, bestRank = INT_MAX;
    for (int i = 0; i < (int)g_icons.size(); ++i) {
        const int fits = g_icons[i].shown() ? RankOf(g_icons[i]) : -1;
        if (fits < 0) continue;
        const int rank = fits * 2 + (i == g_sel ? 0 : 1);
        if (rank < bestRank) {
            best = i;
            bestRank = rank;
        }
    }
    if (best < 0) return false;
    g_sel = best;
    return true;
}

// A typed character: find an icon. One that would leave no icon is not taken.
static void OnChar(wchar_t ch, LPARAM lp) {
    if (!g_keyMode || g_clickHidden || g_kill.active()) return;
    PopListFind before = g_find;
    if (!PopListTyped(&g_find, ch, lp)) return;
    if (!SelectFound()) {
        Log(L"find: nothing has \"%s\"", g_find.readings[0].text.c_str());
        g_find = std::move(before);
        return;
    }
    Log(L"find \"%s\": %d \"%s\"", g_find.readings[0].text.c_str(), g_sel, RowTitle(g_icons[g_sel]).c_str());
    InvalidateRect(g_bar, nullptr, FALSE);
    UpdateKeyTip();
}

// ---------------------------------------------------------------------------
// Catching the menu or panel of a keyboard click
// ---------------------------------------------------------------------------
// A program places its icon menu or panel at the mouse pointer (the click's place,
// ClickPlace), at its icon (its row in the list), at the taskbar (hidden, at the
// bottom of the primary monitor) or at a place of its own. For 1.5 s after a
// keyboard click, a menu-like window that the clicked program shows anew, far from
// the click, is moved: a standard menu with its corner to the click, as one opened
// at the pointer would be, a panel to the middle of the monitor. Each window is
// moved once; when the program moves it again, it is left where the program wants
// it (logged).

struct Caught {
    HWND h;
    POINT to;          // where it was moved, when it was moved
    bool moved;
    ULONGLONG checkAt; // when to see whether it stayed there; 0 = done
};
static DWORD g_catchPid;
static ULONGLONG g_catchUntil;
static POINT g_catchAt;
static RECT g_catchArea;
static std::vector<HWND> g_catchBefore; // the program's windows that were visible before the click
static std::vector<HWND> g_catchBeforeMain; // of those, the ordinary windows (not menus or panels)
static std::vector<Caught> g_caught;

static void VisibleWindowsOf(DWORD pid, std::vector<HWND>* out) {
    struct Ctx {
        DWORD pid;
        std::vector<HWND>* out;
    } ctx = {pid, out};
    out->clear();
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            Ctx* c = (Ctx*)lp;
            DWORD p = 0;
            GetWindowThreadProcessId(h, &p);
            if (p == c->pid && IsWindowVisible(h)) c->out->push_back(h);
            return TRUE;
        },
        (LPARAM)&ctx);
}

// A standard menu, or a borderless (or always-on-top) popup of reasonable size: a
// home-made menu or a panel. Not an ordinary window with a title bar, a tooltip or
// a full-screen overlay.
static bool IsMenuLike(HWND h, wchar_t* cls, int clsSize) {
    cls[0] = 0;
    GetClassNameW(h, cls, clsSize);
    if (!wcscmp(cls, L"#32768")) return true;
    if (!wcscmp(cls, L"tooltips_class32") || !wcscmp(cls, L"SysShadow")) return false;
    const LONG style = GetWindowLongW(h, GWL_STYLE), ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (!(style & WS_POPUP)) return false;
    // GlobalProtect's panel is a dialog with title bar bits (it draws none): an
    // always-on-top popup counts as a panel all the same.
    if ((style & WS_CAPTION) == WS_CAPTION && !(ex & WS_EX_TOPMOST)) return false;
    RECT r;
    if (!GetWindowRect(h, &r) || IsRectEmpty(&r)) return false;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& m = mi.rcMonitor;
    return (r.right - r.left) * 4 < (m.right - m.left) * 3 && (r.bottom - r.top) * 4 < (m.bottom - m.top) * 3;
}

static void CatchWindow(HWND h, ULONGLONG now);
static void CatchOtherWindow(HWND h);
static HWINEVENTHOOK g_catchHook;

// Windows reports each window the clicked program shows, as it shows it, so that
// it is moved before much of it is seen. The timer looks as well, for anything
// the report missed. For a click without the pointer, every program is heard:
// a menu at the pointer shown by a helper program says the pointer is needed.
static void CALLBACK OnShowEvent(HWINEVENTHOOK, DWORD, HWND h, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !h || GetAncestor(h, GA_ROOT) != h) return;
    const ULONGLONG now = GetTickCount64();
    if (now > g_catchUntil || !IsWindowVisible(h)) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == g_catchPid) CatchWindow(h, now);
    else CatchOtherWindow(h);
}

static void StopCatchHook() {
    if (g_catchHook) UnhookWinEvent(g_catchHook);
    g_catchHook = nullptr;
}

// What the click being caught teaches about the mouse pointer (SetNoPointer).
static std::wstring g_catchKey;       // the click: program, icon id, kind
static bool g_catchPointerMoved;      // the pointer was put at the click for it
static POINT g_catchPointer;          // where the pointer was at the click
static bool g_catchLearned;           // learnt already (once per click)

// Clicks that brought up no menu or panel once, with the pointer moved. A second
// time in a row says the pointer is not needed; once can be a program too busy to
// show its menu in time.
static std::vector<std::wstring> g_nothingOnce;

static void LearnPointer(bool needed, const wchar_t* why) {
    if (g_catchLearned || g_catchKey.empty()) return;
    g_catchLearned = true;
    const auto once = std::find(g_nothingOnce.begin(), g_nothingOnce.end(), g_catchKey);
    if (once != g_nothingOnce.end()) g_nothingOnce.erase(once);
    SetNoPointer(g_catchKey, !needed, why);
}

// The click showed no menu or panel within the catch time.
static void LearnFromNoMenu() {
    if (g_catchLearned || g_catchKey.empty()) return;
    const HWND fg = GetForegroundWindow();
    if (fg != g_prevForeground && IsRealWindow(fg) && WindowOfProgram(fg, g_catchPid)) {
        LearnPointer(false, L"it brought up a window");
        return;
    }
    if (!g_catchPointerMoved) { // already not needed, and nothing says otherwise
        g_catchLearned = true;
        return;
    }
    if (std::find(g_nothingOnce.begin(), g_nothingOnce.end(), g_catchKey) == g_nothingOnce.end()) {
        g_catchLearned = true;
        g_nothingOnce.push_back(g_catchKey);
        Log(L"pointer: %s brought up no menu or panel; the next time too and it is not needed", g_catchKey.c_str());
        return;
    }
    LearnPointer(false, L"twice no menu or panel: a switch, or nothing");
}

// Within the slack of a window's rectangle: "at" that place.
static bool CloseTo(const RECT& r, POINT p) {
    const int slack = Scale(100); // ShareX's menu opens 39 px below the click
    return p.x >= r.left - slack && p.x <= r.right + slack && p.y >= r.top - slack && p.y <= r.bottom + slack;
}

static void StartCatch(DWORD pid, POINT at, const std::wstring& key, bool pointerMoved, POINT pointer) {
    // Nothing of the click before stays: an icon without a program to watch learns
    // nothing and catches nothing.
    StopCatchHook();
    KillTimer(g_bar, kTimerCatch);
    g_caught.clear();
    g_catchBefore.clear();
    g_catchBeforeMain.clear();
    g_catchKey.clear();
    g_catchLearned = true;
    g_catchUntil = 0;
    g_catchPid = 0;
    if (!pid || pid == GetCurrentProcessId()) return;
    g_catchKey = key;
    g_catchPointerMoved = pointerMoved;
    g_catchPointer = pointer;
    g_catchLearned = false;
    g_catchHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, OnShowEvent, pointerMoved ? pid : 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_catchPid = pid;
    g_catchAt = at;
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
    g_catchArea = mi.rcWork;
    VisibleWindowsOf(pid, &g_catchBefore);
    for (HWND h : g_catchBefore) {
        wchar_t cls[64];
        if (IsRealWindow(h) && !IsMenuLike(h, cls, ARRAYSIZE(cls))) g_catchBeforeMain.push_back(h);
    }
    g_catchUntil = GetTickCount64() + 1500;
    SetTimer(g_bar, kTimerCatch, 30, nullptr);
}

// A window of another program shown during a click without the pointer: a menu at
// the pointer means the clicked program has a helper show its menu there.
static void CatchOtherWindow(HWND h) {
    if (g_catchLearned || g_catchPointerMoved) return;
    wchar_t cls[64];
    if (!IsMenuLike(h, cls, ARRAYSIZE(cls))) return;
    RECT r;
    if (!GetWindowRect(h, &r) || !CloseTo(r, g_catchPointer)) return;
    Log(L"catch: \"%s\" %p of another program opened at the pointer", cls, h);
    LearnPointer(true, L"a menu of another program opened at the pointer");
}

// A main window of the clicked program that was on screen before the click and is
// not any more: the click hid it.
static bool ClickHidWindow() {
    return std::any_of(g_catchBeforeMain.begin(), g_catchBeforeMain.end(),
                       [](HWND h) { return IsWindow(h) && !IsRealWindow(h); });
}

static bool IsCaught(HWND h) {
    return std::any_of(g_caught.begin(), g_caught.end(), [h](const Caught& c) { return c.h == h; });
}

// A window the clicked program has just shown: moved next to the click when it is a
// menu or panel that opened far from it.
static void CatchWindow(HWND h, ULONGLONG now) {
    // Only the first menu or panel of a click: what opens from it (ShareX's Capture
    // submenu, a standard submenu) belongs where its program puts it.
    if (!g_caught.empty()) return;
    if (std::find(g_catchBefore.begin(), g_catchBefore.end(), h) != g_catchBefore.end()) return;
    if (std::any_of(g_caught.begin(), g_caught.end(), [h](const Caught& c) { return c.h == h; })) return;
    wchar_t cls[64];
    if (!IsMenuLike(h, cls, ARRAYSIZE(cls))) return;
    SetBusy(false, L"a menu or panel showed");
    RECT r;
    GetWindowRect(h, &r);
    const int w = r.right - r.left, ht = r.bottom - r.top;
    Caught c = {h, {r.left, r.top}, false, 0};
    const RECT& a = g_catchArea;
    // Whatever opened at the click is where it belongs: a menu at the pointer, a
    // standard one, or a home-made one like ShareX's.
    if (CloseTo(r, g_catchAt)) {
        Log(L"catch: \"%s\" %p opened at the click (%ld,%ld %dx%d), left there", cls, h, r.left, r.top, w, ht);
        g_caught.push_back(c);
        // With the pointer there it may have gone by the pointer; without it, it went
        // by the place named in the click.
        if (g_catchPointerMoved) LearnPointer(true, L"it opened at the pointer");
        else LearnPointer(false, L"it opened at the click without the pointer");
        return;
    }
    // Far from the click. At the pointer, left elsewhere for this click: the program
    // needs it after all. Anywhere else: it goes by a place of its own.
    if (!g_catchPointerMoved && CloseTo(r, g_catchPointer)) LearnPointer(true, L"it opened at the pointer, away from the list");
    else LearnPointer(false, L"it opened far from the pointer");
    int x, y;
    if (!wcscmp(cls, L"#32768")) {
        // A standard menu far away goes to the click: corner at the click, flipped
        // to the left or upwards when it would not fit.
        x = g_catchAt.x, y = g_catchAt.y;
        if (x + w > a.right) x = g_catchAt.x - w;
        if (y + ht > a.bottom) y = g_catchAt.y - ht;
    } else {
        // A panel far away (GlobalProtect's sits at the bottom of the main monitor)
        // goes to the middle of the monitor, where the list was.
        x = (a.left + a.right - w) / 2;
        y = (a.top + a.bottom - ht) / 2;
    }
    x = std::max((int)a.left, std::min(x, (int)a.right - w));
    y = std::max((int)a.top, std::min(y, (int)a.bottom - ht));
    // Listed before the move, so that nothing else counts as the first. The move is
    // asked for without waiting: a program that hangs right after showing its panel
    // does not hang traypop. The check 400 ms later says whether it happened.
    const size_t i = g_caught.size();
    g_caught.push_back(c);
    const BOOL ok = SetWindowPos(h, nullptr, x, y, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    Log(L"catch: \"%s\" %p opened at %ld,%ld %dx%d, moving to %d,%d%s", cls, h, r.left, r.top, w, ht, x, y,
        ok ? L"" : L": refused");
    g_caught[i].to = {x, y};
    g_caught[i].moved = ok != FALSE;
    g_caught[i].checkAt = ok ? now + 400 : 0;
}

static void OnCatchTimer() {
    const ULONGLONG now = GetTickCount64();
    if (now <= g_catchUntil) {
        std::vector<HWND> visible;
        VisibleWindowsOf(g_catchPid, &visible);
        for (HWND h : visible) CatchWindow(h, now);
    }
    bool pending = false;
    for (Caught& c : g_caught) {
        if (!c.checkAt) continue;
        if (now < c.checkAt) {
            pending = true;
            continue;
        }
        c.checkAt = 0;
        RECT r;
        if (!IsWindow(c.h) || !IsWindowVisible(c.h) || !GetWindowRect(c.h, &r)) {
            Log(L"catch: %p closed", c.h);
        } else if (r.left == c.to.x && r.top == c.to.y) {
            Log(L"catch: %p stays where it was moved", c.h);
        } else {
            Log(L"catch: %p was moved again by its program, to %ld,%ld", c.h, r.left, r.top);
        }
    }
    if (now > g_catchUntil) {
        StopCatchHook();
        LearnFromNoMenu();
        SetBusy(false, L"no menu or panel came");
    }
    if (now > g_catchUntil && !pending) KillTimer(g_bar, kTimerCatch);
}

// The click being watched made its program show a menu-like window.
static bool CaughtAnything() { return !g_caught.empty(); }

// Where a keyboard click happens. The always visible bar: on the icon. The popup is
// gone with the click, so there it is one place for all icons, and their menus
// open in the same spot each time. Most open to the right of the pointer and
// downwards: from a little above and left of the middle they end up around it.
static POINT ClickPlace() {
    if (!PopupMode() || !g_shown) {
        const RECT& rc = g_icons[g_sel].iconRc;
        POINT at = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
        ClientToScreen(g_bar, &at);
        return at;
    }
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g_bar, MONITOR_DEFAULTTONEAREST), &mi); // the list can have been dragged to another one
    const RECT& a = mi.rcWork;
    return {std::max((int)a.left, (int)(a.left + a.right) / 2 - Scale(130)),
            std::max((int)a.top, (int)(a.top + a.bottom) / 2 - Scale(200))};
}

// Clicks the selected icon the same way the mouse would. "again": the repeat of a
// click that only closed the program's open panel (OnClickCloseTimer).
static void ClickSelection(ClickKind kind, bool again) {
    if (!SelectionValid()) return;
    g_keyClickKind = kind;
    g_keyClickId = g_icons[g_sel].id;
    g_keyClickExe = g_icons[g_sel].exe;
    for (wchar_t& ch : g_keyClickExe) ch = (wchar_t)towlower(ch);
    g_keyClickAgain = again;
    const TrayIcon ic = g_icons[g_sel]; // copy: the list may change while we notify
    const POINT screen = ClickPlace();
    // Many programs open their menu at the mouse position, so the mouse goes to the
    // click, unless this click was seen not to need it (SetNoPointer).
    const std::wstring key = OpenerKey(g_keyClickExe, g_keyClickId, kind);
    const bool usePointer = key.empty() || std::find(g_noPointer.begin(), g_noPointer.end(), key) == g_noPointer.end();
    NoteUserMouse();
    if (usePointer) {
        SetCursorPos(screen.x, screen.y);
        GetCursorPos(&g_cursorSet); // read back: the system may adjust the position
        g_cursorMoved = true;
    }
    POINT pointer;
    GetCursorPos(&pointer);
    Log(L"click %s: pointer %s", key.empty() ? L"(program not known)" : key.c_str(), usePointer ? L"put at the click" : L"left where it is (not needed)");
    g_keyClickHwnd = ic.hwnd;
    StartCatch(ic.pid, screen, key, usePointer, pointer);
    if (PopupMode() && g_shown) {
        HideAtOnce();
        SetBusy(true, key.c_str());
    }
    switch (kind) {
    case kClickLeft:
        SendButton(ic, WM_LBUTTONDOWN, screen);
        SendButton(ic, WM_LBUTTONUP, screen);
        break;
    case kClickRight:
        SendButton(ic, WM_RBUTTONDOWN, screen);
        SendButton(ic, WM_RBUTTONUP, screen);
        break;
    case kClickDouble:
        SendButton(ic, WM_LBUTTONDOWN, screen);
        SendButton(ic, WM_LBUTTONUP, screen);
        SendButton(ic, WM_LBUTTONDBLCLK, screen);
        SendButton(ic, WM_LBUTTONUP, screen);
        break;
    }
    // The list closes a moment later: the icon's menu or window takes over.
    if (PopupMode() && g_shown) {
        g_keyClickAt = GetTickCount64();
        SetTimer(g_bar, kTimerClickClose, 50, nullptr);
    }
}

// Shift+Delete: asks whether to kill the selected icon's program.
static void AskKill() {
    if (!SelectionValid() || !g_listView) return; // the icon row has no line for the question
    PopListAskKill(&g_kill, g_icons[g_sel].pid, g_icons[g_sel].exe, 0);
    Log(L"kill, process %lu: %s", g_icons[g_sel].pid, g_kill.text.c_str());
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
        Layout(); // traycore reports the icon's end
    } else if (vk == VK_ESCAPE || (vk == VK_RETURN && !g_kill.process)) {
        Log(L"kill: no");
        g_kill.clear();
        Layout();
    }
}

static void OnKeyDown(WPARAM vk, LPARAM lp) {
    if (!g_keyMode || g_clickHidden) return; // after a click the list is gone already
    const bool repeat = (lp & 0x40000000) != 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    if (g_kill.active()) {
        OnKillKey(vk, repeat);
        return;
    }
    switch (vk) {
    case VK_DELETE:
        if (shift && !repeat) AskKill();
        break;
    case VK_LEFT:
    case VK_UP:
        MoveSelection(-1);
        break;
    case VK_RIGHT:
    case VK_DOWN:
        MoveSelection(1);
        break;
    case VK_TAB:
        // With taskpop running Tab goes to its list. A Tab that is still held down
        // from there does nothing, or the two lists would take turns.
        if (!WindowList()) MoveSelection(shift ? -1 : 1);
        else if (!repeat) SwitchToWindowList();
        break;
    case VK_HOME:
        g_sel = -1;
        MoveSelection(1);
        break;
    case VK_END:
        g_sel = -1;
        MoveSelection(-1);
        break;
    case VK_SPACE:
        if (g_find.active()) break; // part of the typed text (OnChar)
        [[fallthrough]];
    case VK_RETURN:
        if (!repeat) ClickSelection(shift ? kClickRight : ctrl ? kClickDouble : kClickLeft);
        break;
    case VK_BACK:
        PopListBackspace(&g_find);
        InvalidateRect(g_bar, nullptr, FALSE);
        break;
    case VK_ESCAPE:
        if (g_find.active()) { // first the typed text goes, then the list
            g_find.clear();
            InvalidateRect(g_bar, nullptr, FALSE);
            break;
        }
        if (PopupMode()) HidePopup();
        else ExitKeyMode(true);
        break;
    }
}

// Parses "Ctrl+Alt+T", "Win+Shift+B", "Win+F12"... Returns false for text it does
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
    if (g_hotRegistered) UnregisterHotKey(g_bar, kHotkeyId);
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
    g_hotRegistered = RegisterHotKey(g_bar, kHotkeyId, g_hotMods | MOD_NOREPEAT, g_hotVk) != FALSE;
    Log(L"hotkey %s: %s", g_hotText.c_str(), g_hotRegistered ? L"registered" : L"in use by another program");
}

// ---------------------------------------------------------------------------
// Bar window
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
    HBRUSH hover = CreateSolidBrush(RGB(68, 68, 68));
    HBRUSH accent = CreateSolidBrush(RGB(96, 165, 250));
    HBRUSH changed = CreateSolidBrush(RGB(240, 150, 40));
    FillRect(mem, &rc, back);
    FrameRect(mem, &rc, border);

    if (!g_listView) { // the icon row's grip: three dots at its left edge
        const int dot = std::max(2, Scale(2));
        for (int i = -1; i <= 1; ++i) {
            const int cy = rc.bottom / 2 + i * dot * 3, gx = (GripWidth() - dot) / 2 + 1;
            const RECT d = {gx, cy - dot / 2, gx + dot, cy - dot / 2 + dot};
            FillRect(mem, &d, border);
        }
    }

    HGDIOBJ oldFont = nullptr;
    if (g_listView) {
        PopListEnsureFonts(&g_fonts, g_dpi);
        oldFont = SelectObject(mem, g_fonts.rows);
        SetBkMode(mem, TRANSPARENT);
        int total = 0, selected = -1; // among the icons shown
        for (size_t i = 0; i < g_icons.size(); ++i) {
            if (!g_icons[i].shown()) continue;
            if (g_keyMode && (int)i == g_sel) selected = total;
            ++total;
        }
        PopListDrawTitle(mem, g_fonts, {1, 1, rc.right - 1, TitleHeight()}, L"traypop", L"tray icons",
                         PopListCount(selected, total), g_clock = PopListClock());
    }
    const UINT textFlags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    const int size = IconSize();
    for (size_t i = 0; i < g_icons.size(); ++i) {
        const TrayIcon& ic = g_icons[i];
        if (!ic.shown()) continue;
        const bool selected = g_keyMode && (int)i == g_sel;
        if ((int)i == g_hover || selected) FillRect(mem, &ic.rc, hover);
        if (selected) FrameRect(mem, &ic.rc, accent);
        HICON icon = ic.icon ? ic.icon : LoadIconW(nullptr, IDI_APPLICATION);
        DrawIconEx(mem, ic.iconRc.left + (ic.iconRc.right - ic.iconRc.left - size) / 2,
                   ic.iconRc.top + (ic.iconRc.bottom - ic.iconRc.top - size) / 2, icon, size, size, 0, nullptr,
                   DI_NORMAL);
        if (ic.changed) { // orange dot in the corner of the icon's cell: the picture changed while the list was closed
            const int d = Scale(6), right = ic.iconRc.right - Scale(g_listView ? 4 : 1);
            HGDIOBJ oldBrush = SelectObject(mem, changed), oldPen = SelectObject(mem, GetStockObject(NULL_PEN));
            Ellipse(mem, right - d, ic.iconRc.top + Scale(2), right + 1,
                    ic.iconRc.top + Scale(2) + d + 1);
            SelectObject(mem, oldBrush);
            SelectObject(mem, oldPen);
        }
        if (!g_listView) continue;

        RECT text = {ListTitleLeft(), ic.rc.top, 0, ic.rc.bottom};
        text.right = text.left + g_titleWidth;
        const std::wstring title = RowTitle(ic), exe = RowExe(ic);
        const bool dark = g_find.active() && RankOf(ic) < 0; // a text is typed and this row does not have it
        SetTextColor(mem, dark ? RGB(96, 96, 96) : ic.changed ? RGB(240, 150, 40) : RGB(236, 236, 236));
        PopListDrawCell(mem, g_fonts, g_find, title, text);
        if (g_exeWidth && !exe.empty()) {
            text.left = text.right + Scale(14);
            text.right = text.left + g_exeWidth;
            SetTextColor(mem, dark ? RGB(80, 80, 80) : RGB(150, 150, 150));
            PopListDrawCell(mem, g_fonts, g_find, exe, text);
        }
    }
    if (g_listView && FirstVisible() < 0) {
        RECT text = {Margin(), ListTop(), rc.right - Margin(), ListTop() + CellSize()};
        SetTextColor(mem, RGB(150, 150, 150));
        DrawTextW(mem, EmptyText(), -1, &text, textFlags | DT_CENTER);
    }
    if (g_listView && (g_hints || g_kill.active())) {
        const bool typed = g_find.active();
        std::vector<PopListHint> hints = {{L"\u2191\u2193", typed ? L"next found" : L"select"},
                                          {L"Enter", L"click"},
                                          {L"Shift+Enter", L"menu"},
                                          {L"Ctrl+Enter", L"double click"}};
        if (!typed) hints.push_back({L"Shift+Del", L"kill"});
        if (!typed) hints.push_back({L"a-z", L"find"});
        if (!typed && WindowList()) hints.push_back({L"Tab", L"windows"});
        hints.push_back({L"Esc", typed ? L"clear" : L"close"});
        PopListDrawHints(mem, g_fonts, {1, g_hintsTop, rc.right - 1, rc.bottom - 1}, std::move(hints),
                         SelectionValid() ? PopListFoundText(g_find, RowTitle(g_icons[g_sel]), RowExe(g_icons[g_sel])) : L"", g_kill);
    }
    if (oldFont) SelectObject(mem, oldFont);

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    DeleteObject(back);
    DeleteObject(border);
    DeleteObject(hover);
    DeleteObject(accent);
    DeleteObject(changed);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static void SaveAnchor() {
    wchar_t buf[32];
    swprintf_s(buf, L"%ld", g_anchor.x);
    WritePrivateProfileStringW(L"bar", L"right", buf, g_iniPath.c_str());
    swprintf_s(buf, L"%ld", g_anchor.y);
    WritePrivateProfileStringW(L"bar", L"bottom", buf, g_iniPath.c_str());
}

static void ShowBarMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    std::wstring keys = L"Keyboard mode";
    if (g_hotRegistered) keys += L"\t" + g_hotText;
    else if (!g_hotText.empty()) keys += L"  (hotkey " + g_hotText + L" is in use by another program)";
    AppendMenuW(menu, MF_STRING, kCmdKeys, keys.c_str());
    AppendMenuW(menu, MF_STRING | (g_listView ? MF_CHECKED : 0), kCmdView, L"Vertical list with titles");
    AppendMenuW(menu, MF_STRING | (g_hints ? MF_CHECKED : 0), kCmdHints, L"Key hints under the list");
    std::wstring popup = L"Show only on the hotkey, centred";
    if (g_popup && !g_hotRegistered) popup += L"  (no working hotkey, so staying visible)";
    AppendMenuW(menu, MF_STRING | (g_popup ? MF_CHECKED : 0), kCmdPopup, popup.c_str());
    AppendMenuW(menu, MF_STRING | (g_core ? 0 : MF_GRAYED), kCmdReload,
                g_core ? L"Reload icons" : L"Reload icons  (traycore.exe is not running)");

    // Debug list: icons traycore has recorded but that are kept out of the list.
    HMENU unlisted = CreatePopupMenu();
    int unlistedCount = 0;
    for (const TrayIcon& ic : g_icons) {
        if (ic.shown()) continue;
        std::wstring line = RowTitle(ic);
        if (!RowExe(ic).empty()) line += L"  -  " + ic.exe;
        line += !ic.callbackMsg   ? L"  (no callback message: clicks cannot be sent)"
                : ic.hiddenByUser ? L"  (hidden by hide= in traypop.ini)"
                                  : L"  (hidden by its program)";
        for (size_t i = 0; i < line.size(); ++i) { // menu text: "&" underlines, a tab starts a column
            if (line[i] == L'\t') line[i] = L' ';
            if (line[i] == L'&') line.insert(i++, 1, L'&');
        }
        AppendMenuW(unlisted, MF_STRING | MF_GRAYED, 0, line.c_str());
        ++unlistedCount;
    }
    if (unlistedCount) {
        const std::wstring label = L"Not listed (" + std::to_wstring(unlistedCount) + L")";
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)unlisted, label.c_str()); // destroyed together with the menu
    } else {
        DestroyMenu(unlisted);
    }
    const bool notepop = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr) != nullptr; // it looks for all of us
    AppendMenuW(menu, MF_STRING | (notepop ? 0 : MF_GRAYED), kCmdUpdate,
                notepop ? L"Check for updates" : L"Check for updates  (notepop.exe is not running)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");
    const HWND before = GetForegroundWindow();
    if (before != hwnd) g_prevForeground = before;
    g_menuOpen = true;
    SetForegroundWindow(hwnd);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    g_menuOpen = false;
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    if (cmd == kCmdKeys) PostMessageW(hwnd, kMsgEnterKeys, 0, 0);
    else if (cmd != kCmdExit && !g_keyMode && GetForegroundWindow() == hwnd) RestoreForeground();
    if (cmd == kCmdView) {
        g_listView = !g_listView;
        WritePrivateProfileStringW(L"bar", L"view", g_listView ? L"list" : L"bar", g_iniPath.c_str());
        Layout();
    }
    if (cmd == kCmdHints) {
        g_hints = !g_hints;
        WritePrivateProfileStringW(L"bar", L"hints", g_hints ? L"1" : L"0", g_iniPath.c_str());
        Layout();
    }
    if (cmd == kCmdPopup) {
        g_popup = !g_popup;
        WritePrivateProfileStringW(L"bar", L"popup", g_popup ? L"1" : L"0", g_iniPath.c_str());
        if (PopupMode()) {
            HidePopup(); // from now on the hotkey opens it
        } else {
            g_shown = false;
            Layout(); // back at its saved place, always visible
        }
    }
    if (cmd == kCmdReload) SendCore(TC_RELOAD, 0, 0); // every program registers its icons again
    if (cmd == kCmdUpdate) NotePopCheckUpdates();
    if (cmd == kCmdExit) DestroyWindow(hwnd);
}

static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_msgCoreChanged && msg == g_msgCoreChanged) {
        // traycore changed its records. Notices can pile up; one read covers them all.
        if (g_shared && g_shared->sequence != g_lastSeq) SyncIcons();
        return 0;
    }
    if (g_msgOpen && msg == g_msgOpen) { // taskpop, on Tab: open the list in its place
        if (!g_keyMode) EnterKeyMode();
        return 0;
    }
    if (g_msgChosen && msg == g_msgChosen) {
        // The user chose one of our items in notepop. A live icon gets the click
        // itself. A notice opens the list: it opens with a marked icon selected,
        // and closing it clears the marks and the notices.
        for (const TrayIcon& ic : g_icons) {
            if (!ic.live || IconKey(ic) != (UINT64)wp) continue;
            ClickFromStrip(ic, lp == NOTEPOP_BUTTON_RIGHT);
            return 0;
        }
        Log(L"notice chosen (key %llX)", (UINT64)wp);
        if (PopupMode() && !g_shown) EnterKeyMode();
        return 0;
    }
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case kMsgEnterKeys:
        EnterKeyMode();
        return 0;

    case WM_HOTKEY:
        // The global hotkey toggles. Popup mode: open the bar with the keyboard, close
        // it again (wherever the keyboard is by then). Otherwise: keyboard on and off.
        if (wp == kHotkeyId) {
            if (PopupMode()) {
                if (g_shown) HidePopup();
                else EnterKeyMode();
            } else if (g_keyMode) {
                ExitKeyMode(true);
            } else {
                EnterKeyMode();
            }
        }
        return 0;

    case WM_ACTIVATE:
        // Another window took over (for example the menu of the icon just clicked).
        Log(L"activate: state=%u other=%p", (UINT)LOWORD(wp), (void*)lp);
        if (LOWORD(wp) == WA_INACTIVE) {
            ExitKeyMode(false);
            if (PopupMode() && g_shown) SetTimer(hwnd, kTimerRegain, 200, nullptr);
        } else if (!g_keyMode && !g_menuOpen && !g_inviting) {
            // Windows hands the keyboard to the bar by itself when the foreground
            // window closes. With the popup open that is welcome: the menu of the
            // icon just clicked has closed and the user is back in the list.
            // Otherwise nobody asked for keyboard mode, so pass it on.
            PostMessageW(hwnd, PopupMode() && g_shown ? kMsgEnterKeys : kMsgPassOn, 0, 0);
        }
        break;

    case kMsgPassOn:
        if (GetForegroundWindow() == hwnd && !g_keyMode && !g_menuOpen) {
            const HWND next = NextAppWindow();
            if (next) SetForegroundWindow(next);
            Log(L"uninvited activation passed on to %p", next);
        }
        return 0;

    case WM_KEYDOWN:
        OnKeyDown(wp, lp);
        return 0;

    case WM_CHAR:
        OnChar((wchar_t)wp, lp);
        return 0;

    case WM_CONTEXTMENU:
        // Menu key or Shift+F10 (the mouse path never gets here).
        if (g_keyMode && lp == -1 && !g_kill.active()) ClickSelection(kClickRight);
        return 0;

    case WM_SYSCOMMAND:
        // A lone Alt press must not start menu mode, and Alt+F4 while the bar has the
        // keyboard must not quit the host: it ends only through its menu or --exit.
        if ((wp & 0xFFF0) == SC_KEYMENU || (wp & 0xFFF0) == SC_CLOSE) return 0;
        break;

    case kMsgReloadHotkey:
        ApplyHotkey(ReadHotkeySetting());
        if (!PopupMode()) g_shown = false;
        Layout(); // popup mode depends on having a hotkey
        return 0;

    case WM_PAINT:
        Paint(hwnd);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        POINT screenPt = pt;
        ClientToScreen(hwnd, &screenPt);
        if (g_dragging) {
            RECT wr;
            GetWindowRect(hwnd, &wr);
            const int w = wr.right - wr.left, h = wr.bottom - wr.top;
            const POINT to = {screenPt.x - g_dragOffset.x, screenPt.y - g_dragOffset.y};
            if (PopupMode()) { // only until it closes: the saved place is for the always visible bar
                g_popupLeft = to.x;
                g_popupTop = to.y;
                g_popupMoved = true;
                g_userMoved = true; // the pointer is the user's
            } else {
                g_anchor = {to.x + w, to.y + h};
            }
            SetWindowPos(hwnd, nullptr, to.x, to.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        // The popup can open right under a resting mouse pointer. That is not the
        // user pointing at an icon: wait until the mouse really moves.
        if (PopupMode() && g_shown && !g_cursorMoved && screenPt.x == g_cursorBefore.x && screenPt.y == g_cursorBefore.y)
            return 0;
        // A move to anywhere but the place the keyboard put the pointer is the user's.
        if (!g_cursorMoved || screenPt.x != g_cursorSet.x || screenPt.y != g_cursorSet.y) g_userMoved = true;
        if (g_clickHidden) { // the click put the pointer over the list, which is gone for the user
            SetHover(-1, screenPt);
            return 0;
        }
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        const int index = HitTest(pt);
        SetHover(index, screenPt);
        if (index >= 0) NotifyIcon(g_icons[index], WM_MOUSEMOVE, screenPt);
        return 0;
    }

    case WM_MOUSELEAVE: {
        POINT pt;
        GetCursorPos(&pt);
        SetHover(-1, pt);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (InGrip(pt)) {
            g_dragging = true;
            g_dragOffset = pt;
            SetCapture(hwnd);
            return 0;
        }
        ForwardButton(msg, pt);
        return 0;
    }

    case WM_LBUTTONUP:
        if (g_dragging) {
            g_dragging = false;
            ReleaseCapture();
            Layout(); // brings the bar back if it was dropped off screen
            if (!PopupMode()) SaveAnchor();
            return 0;
        }
        ForwardButton(msg, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;

    case WM_CAPTURECHANGED:
        g_dragging = false;
        return 0;

    case WM_RBUTTONUP: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (InGrip(pt)) {
            ShowBarMenu(hwnd);
            return 0;
        }
        ForwardButton(msg, pt);
        return 0;
    }

    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
        ForwardButton(msg, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;

    case WM_NOTIFY: {
        NMHDR* hdr = (NMHDR*)lp;
        if (hdr->hwndFrom == g_tooltip && hdr->code == TTN_GETDISPINFOW) {
            NMTTDISPINFOW* info = (NMTTDISPINFOW*)lp;
            const size_t index = (size_t)hdr->idFrom;
            static std::wstring text;
            // Explorer shows the standard tooltip for a version-4 icon only when it asked for it.
            // The list shows the tooltip as the row's title already: no tooltip there (no
            // text, no tooltip).
            text.clear();
            if (!g_listView && index < g_icons.size()) {
                const TrayIcon& ic = g_icons[index];
                if (ic.version < NOTIFYICON_VERSION_4 || ic.showTip) text = ic.tip;
            }
            info->lpszText = const_cast<LPWSTR>(text.c_str());
            return 0;
        }
        break;
    }

    case WM_TIMER:
        if (wp == kTimerCore) {
            ConnectCore();
            WatchCore();
            CheckLive();
            if (g_listView && IsWindowVisible(g_bar) && PopListClock() != g_clock) InvalidateRect(g_bar, nullptr, FALSE);
        } else if (wp == kTimerHover) {
            OnHoverTimer();
        } else if (wp == kTimerRegain) {
            OnRegainTimer();
        } else if (wp == kTimerClickClose) {
            OnClickCloseTimer();
        } else if (wp == kTimerAfterClick) {
            OnAfterClickTimer();
        } else if (wp == kTimerCatch) {
            OnCatchTimer();
        } else if (wp == kTimerBusy) {
            SetBusy(false, L"no answer within 2 s");
        }
        return 0;

    case WM_DPICHANGED:
        g_dpi = HIWORD(wp);
        Layout();
        return 0;

    case WM_DISPLAYCHANGE:
        Layout();
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        SetBusy(false, L"exit");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

struct Options {
    bool any = false; // at least one argument was given
    bool exit = false, keys = false;
    bool hasPos = false;
    POINT pos = {};
    bool hasHotkey = false;
    std::wstring hotkey, logPath;
    std::wstring view;  // "list" or "bar", for this run only
    std::wstring popup; // "on" or "off", for this run only
};

// Only reads the command line; nothing here has a side effect.
static Options ParseCommandLine() {
    Options o;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i) {
        const std::wstring a = argv[i];
        o.any = true;
        if (a == L"--exit") {
            o.exit = true;
        } else if (a == L"--keys") {
            o.keys = true;
        } else if (a == L"--hotkey" && i + 1 < argc) {
            o.hasHotkey = true;
            o.hotkey = argv[++i];
        } else if (a == L"--log" && i + 1 < argc) {
            o.logPath = argv[++i];
        } else if (a == L"--view" && i + 1 < argc) {
            o.view = argv[++i];
        } else if (a == L"--popup" && i + 1 < argc) {
            o.popup = argv[++i];
        } else if (a == L"--pos" && i + 2 < argc) {
            o.pos.x = _wtoi(argv[++i]);
            o.pos.y = _wtoi(argv[++i]);
            o.hasPos = true;
        }
    }
    if (argv) LocalFree(argv);
    return o;
}

// Creates the windows and runs until the bar is closed. Everything acquired here
// is released again on every way out.
static int RunHost(HINSTANCE inst, const Options& opt) {
    auto cleanup = [&] {
        if (g_bar) SendCore(TC_SUBSCRIBE, (WPARAM)g_bar, 0); // traycore also forgets where the icons were drawn
        if (g_bar) NotePopClear(g_bar);
        if (g_bar && IsWindow(g_bar)) DestroyWindow(g_bar);
        g_bar = nullptr;
        g_icons.clear(); // the icon handles belong to traycore
        if (g_shared) UnmapViewOfFile(g_shared);
        if (g_coreMap) CloseHandle(g_coreMap);
        g_shared = nullptr;
        g_coreMap = nullptr;
        g_core = nullptr;
        PopListFreeFonts(&g_fonts);
        Log(L"exit");
        if (g_log) fclose(g_log);
        g_log = nullptr;
    };

    if (!opt.logPath.empty()) g_log = _wfsopen(opt.logPath.c_str(), L"w, ccs=UTF-8", _SH_DENYWR); // readable while we run

    const int stored = (int)GetPrivateProfileIntW(L"bar", L"right", INT_MIN, g_iniPath.c_str());
    if (stored != INT_MIN) {
        g_anchor.x = stored;
        g_anchor.y = (int)GetPrivateProfileIntW(L"bar", L"bottom", 0, g_iniPath.c_str());
        g_haveAnchor = true;
    }
    if (opt.hasPos) {
        g_anchor = opt.pos;
        g_haveAnchor = true;
    }
    wchar_t view[16];
    GetPrivateProfileStringW(L"bar", L"view", L"list", view, ARRAYSIZE(view), g_iniPath.c_str());
    g_listView = _wcsicmp(opt.view.empty() ? view : opt.view.c_str(), L"bar") != 0;
    g_popup = GetPrivateProfileIntW(L"bar", L"popup", 1, g_iniPath.c_str()) != 0;
    if (!opt.popup.empty()) g_popup = _wcsicmp(opt.popup.c_str(), L"off") != 0;

    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);
    g_msgCoreChanged = RegisterWindowMessageW(TRAYCORE_CHANGED_MSG);
    g_msgChosen = RegisterWindowMessageW(NOTEPOP_CHOSEN_MSG);
    ReadMarkSettings();
    ReadListSettings();
    g_msgOpen = RegisterWindowMessageW(L"TrayPop.Open");
    g_msgOpenWindows = RegisterWindowMessageW(L"TaskPop.Open");
    g_notepop = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr); // CheckLive() notices when another one starts

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = BarProc;
    wc.lpszClassName = kBarClass;
    wc.style = CS_DBLCLKS;
    RegisterClassExW(&wc);

    // A busy pointer left behind by a traypop that ended in the middle of a click.
    if (GetPrivateProfileIntW(L"state", L"busy", 0, g_iniPath.c_str())) {
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        WritePrivateProfileStringW(L"state", nullptr, nullptr, g_iniPath.c_str());
    }
    g_bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kBarClass, L"traypop", WS_POPUP, 0, 0,
                            0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_bar) {
        cleanup();
        return 2;
    }
    g_dpi = GetDpiForWindow(g_bar);

    g_tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0,
                                0, g_bar, nullptr, inst, nullptr);
    SendMessageW(g_tooltip, TTM_SETMAXTIPWIDTH, 0, Scale(400));

    g_keyTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0,
                               0, g_bar, nullptr, inst, nullptr);
    SendMessageW(g_keyTip, TTM_SETMAXTIPWIDTH, 0, Scale(400));
    TOOLINFOW keyTool = {};
    keyTool.cbSize = TTTOOLINFOW_V1_SIZE;
    keyTool.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    keyTool.hwnd = g_bar;
    keyTool.uId = 1;
    keyTool.lpszText = const_cast<LPWSTR>(L"");
    SendMessageW(g_keyTip, TTM_ADDTOOLW, 0, (LPARAM)&keyTool);

    ApplyHotkey(ReadHotkeySetting()); // before the first layout: popup mode hides the bar only if there is a hotkey
    ConnectCore();
    Layout();
    SetTimer(g_bar, kTimerCore, 1000, nullptr);
    Log(L"started bar=%p traycore=%p, %u icons", g_bar, g_core, (UINT)g_icons.size());

    if (opt.keys) PostMessageW(g_bar, kMsgEnterKeys, 0, 0);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    cleanup();
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    g_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    g_iniPath = exePath;
    const size_t dotPos = g_iniPath.find_last_of(L'.');
    if (dotPos != std::wstring::npos) g_iniPath.resize(dotPos);
    g_iniPath += L".ini";

    const Options opt = ParseCommandLine();

    if (opt.exit) {
        if (HWND running = FindWindowW(kBarClass, nullptr)) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }

    // --hotkey saves the setting; whichever instance is (or becomes) the host reads it from the ini.
    if (opt.hasHotkey) {
        UINT mods, vk;
        if (ParseHotkey(opt.hotkey, &mods, &vk)) {
            WritePrivateProfileStringW(L"keys", L"hotkey", opt.hotkey.c_str(), g_iniPath.c_str());
        } else {
            const std::wstring text = L"The hotkey \"" + opt.hotkey +
                                      L"\" was not understood, so the hotkey was not changed.\n\n"
                                      L"Examples: Ctrl+Alt+T, Win+Shift+B, Win+F12, none.\n"
                                      L"Keys other than F1-F24 need Ctrl, Alt or Win.";
            MessageBoxW(nullptr, text.c_str(), L"traypop", MB_OK | MB_ICONWARNING);
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\TrayPop.SingleInstance");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running. With --hotkey, the running host switches to the new hotkey.
        // Opened with no arguments (or --keys), it gives the running bar the keyboard.
        // Other options only make sense when starting the host and are ignored here.
        if (HWND running = FindWindowW(kBarClass, nullptr)) {
            if (opt.hasHotkey) PostMessageW(running, kMsgReloadHotkey, 0, 0);
            if (!opt.any || opt.keys) {
                DWORD pid = 0;
                GetWindowThreadProcessId(running, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(running, kMsgEnterKeys, 0, 0);
            }
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    const int result = RunHost(inst, opt);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
