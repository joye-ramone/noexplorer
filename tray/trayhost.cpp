// trayhost.cpp - shows the notification-area ("system tray") icons in a list of its
// own, for Windows 10/11 with the taskbar hidden.
//
// How it works
//   The icons are recorded by traycore.exe, which runs from logon on (see
//   traycore.cpp and traycore.h). This program only displays them: it reads
//   traycore's records, draws them in a small always-on-top bar, and asks
//   traycore to pass mouse input on an icon to the program that owns it, which
//   is what makes that program show its own menu or flyout.
//   It can be closed and started again at any time without losing an icon.
//   While traycore.exe is not running the list is empty and says so.
//
// Views
//   list (default)  one row per icon: the icon, its title (the first line of
//                   the icon's tooltip) and, in grey, the program's file name
//   bar             a single row of icons
//   Switch with "Vertical list with titles" in the bar's own menu; the choice
//   is kept in trayhost.ini. --view picks one for a single run.
//
// Show only on the hotkey (default)
//   The bar stays hidden. The hotkey opens it in the middle of the monitor of
//   the active window, with the keyboard. Esc, or the hotkey again, closes it,
//   gives the keyboard back, and puts the mouse pointer back where it was
//   before the bar opened (a keyboard click moves the pointer onto the icon),
//   unless the user has moved the mouse meanwhile: then the pointer is theirs.
//   After a click that opens the icon's menu the bar stays open, and takes the
//   keyboard back when that menu closes. A click that opens a window (or any
//   other window getting the keyboard) closes the bar by itself.
//   Shift with an arrow key (or Home / End) also puts the mouse pointer on the
//   icon it selects, so that icon shows what it shows under the mouse: the
//   standard tooltip, or the program's own popup. Both come up at once then,
//   without the wait that follows a real mouse move. Releasing Shift puts the
//   pointer back where it was before (a click moves it onto the icon again).
//   Tab closes the list and opens taskpop's list of windows in its place, when
//   taskpop.exe is running (without it Tab selects the next icon).
//   Under the list a few lines name these keys; [bar] hints=0 in trayhost.ini
//   hides them.
//   Switch off with "Show only on the hotkey, centred" in the bar's own menu:
//   then the bar is always visible at the place it was dragged to. The choice
//   is kept in trayhost.ini; --popup picks one for a single run. Without a
//   working hotkey the bar stays visible.
//
// Icons that changed
//   An icon whose picture changed while the bar was closed gets an orange dot
//   and an orange title, and the bar opens with it selected. If notepop.exe is
//   running it also shows the icon as a small notice (notepop.h); choosing
//   the notice opens the bar. Closing the bar clears all marks. The pixels
//   are compared, because programs send the same picture again and again.
//   In trayhost.ini, [marks] changed=0 turns this off.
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
//   trayhost.exe [--log FILE] [--pos RIGHT BOTTOM] [--keys]
//                [--hotkey COMBO] [--view list|bar] [--popup on|off]
//   trayhost.exe --exit        close the running instance (traycore keeps running)
//
//   --hotkey sets the global hotkey and remembers it in trayhost.ini, for
//   example "Ctrl+Alt+T", "Win+F12" or "none". The default is Win+Shift+B.
//   It also works while the host is running: the running host switches over.
//   Keys other than F1-F24 need Ctrl, Alt or Win.
//
//   Drag the bar by its grip: the dotted strip above the list, or the left
//   edge of the icon row. Right-click the grip for the bar's own menu
//   (Keyboard mode / Vertical list with titles / Reload icons / Exit).
//
//   Only icons that can be clicked are listed. An icon whose program never told
//   traycore its callback message (it was picked up from an update, or it is
//   one of Explorer's own, like the volume icon) is left out; the menu's
//   "Not usable" entry names those.
//
// Keyboard
//   The global hotkey, or starting trayhost.exe while it is already running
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
#include "../notepop/notepop.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")

static const wchar_t kBarClass[] = L"TrayHostBar";

enum { kTimerCore = 1, kTimerHover = 2, kTimerRegain = 4 };
enum { kCmdReload = 100, kCmdExit = 101, kCmdKeys = 102, kCmdView = 103, kCmdPopup = 104 };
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
    // here they are named in the "Not usable" list of the bar's menu.
    bool shown() const { return !hidden && callbackMsg != 0; }
};

static HINSTANCE g_inst;
static HWND g_bar, g_tooltip;
static HANDLE g_coreMap;              // traycore's shared memory
static const TrayCoreData* g_shared;  // ... mapped read-only; null until traycore has run once
static HWND g_core;                   // traycore's command window, null while it is not running
static LONG g_lastSeq = -1;           // sequence of the records g_icons was built from
static UINT g_msgCoreChanged;         // traycore's "records changed" notice
static std::vector<TrayIcon> g_icons; // in the order they are shown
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
static POINT g_cursorBefore = {}; // where the mouse pointer was when the bar opened
static POINT g_cursorSet = {};    // where the keyboard (a click, or Shift+arrow) last put the mouse pointer
static bool g_cursorMoved = false; // the keyboard moved the mouse pointer since the bar opened
static bool g_userMoved = false;   // the user moved the mouse since the bar opened: closing leaves the pointer alone
static bool g_pointerOnSel = false; // Shift+arrow put the pointer on the selected icon, and it is still there
static bool g_quickTips = false;    // tooltips and popups come up without the usual wait (after Shift+arrow)
static POINT g_pointBack = {};      // where the pointer was before the first Shift+arrow of the current Shift press
static DWORD g_lastClickPid = 0;   // program whose icon was clicked last
static bool g_listView = true;  // one row per icon with its title and program; false: a single row of icons
static HFONT g_font;            // text font of the list view, made for g_dpi
static int g_titleWidth, g_exeWidth; // column widths of the list view
static FILE* g_log;
static std::wstring g_iniPath;
static bool g_markChanges = true;         // setting: mark icons that changed their picture while the list was closed
static std::vector<std::wstring> g_quiet; // setting: programs whose icons are never marked (lower case file names)
static std::vector<std::wstring> g_live;   // setting: programs whose icons are always live
static std::vector<std::wstring> g_normal; // setting: programs whose icons never become live by themselves
static UINT g_often = 5;                   // setting: this many changes within a minute make an icon live, 0 = never
static UINT g_stillSec = 600;              // setting: a live icon that did not change for this long is ordinary again
static HWND g_notepop;                     // notepop's window when last looked
static UINT g_msgChosen;                  // notepop: the user chose one of our notices
static UINT g_msgOpen;                    // another tool asks for the list ("TrayHost.Open"; taskpop sends it on Tab)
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
static int CellSize() { return IconSize() + Scale(10); }
static int GripWidth() { return Scale(12); } // also the height of the list view's grip strip
static int Margin() { return Scale(3); }

// Popup mode needs a way to open the bar. Without a working hotkey the bar
// stays on screen at its saved place, as if the setting were off.
static bool PopupMode() { return g_popup && g_hotRegistered; }
static bool BarVisible() { return !PopupMode() || g_shown; }

// The grip is the left edge of the icon row, or the strip above the list.
static bool InGrip(POINT clientPt) { return (g_listView ? clientPt.y : clientPt.x) < GripWidth(); }

// First non-empty line of a tooltip, without surrounding blanks.
static std::wstring FirstLine(const std::wstring& tip) {
    const wchar_t* blanks = L" \t\r\n";
    const size_t start = tip.find_first_not_of(blanks);
    if (start == std::wstring::npos) return L"";
    size_t end = tip.find_first_of(L"\r\n", start);
    if (end == std::wstring::npos) end = tip.size();
    const size_t last = tip.find_last_not_of(blanks, end - 1);
    return tip.substr(start, last - start + 1);
}

// What a list row shows: the program's own title for the icon (the first line of
// its tooltip) and, in grey, the program. An icon without a tooltip is named by
// its program alone.
static std::wstring RowTitle(const TrayIcon& ic) {
    const std::wstring title = FirstLine(ic.tip);
    if (!title.empty()) return title;
    return ic.exe.empty() ? L"(no title)" : ic.exe;
}
static std::wstring RowExe(const TrayIcon& ic) { return FirstLine(ic.tip).empty() ? L"" : ic.exe; }

static void EnsureFont() {
    static UINT fontDpi = 0;
    if (g_font && fontDpi == g_dpi) return;
    if (g_font) DeleteObject(g_font);
    NONCLIENTMETRICSW ncm = {sizeof(ncm)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g_dpi);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    fontDpi = g_dpi;
}

// Column widths the list view needs for the current icons. The title column moves
// in steps, so that a title changing by a few pixels does not resize the list.
static void MeasureList(int* titleWidth, int* exeWidth) {
    EnsureFont();
    HDC dc = GetDC(g_bar);
    HGDIOBJ old = SelectObject(dc, g_font);
    int title = 0, exe = 0;
    for (auto& ic : g_icons) {
        if (!ic.shown()) continue;
        SIZE sz = {};
        const std::wstring t = RowTitle(ic), e = RowExe(ic);
        GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
        title = std::max<int>(title, sz.cx);
        GetTextExtentPoint32W(dc, e.c_str(), (int)e.size(), &sz);
        exe = std::max<int>(exe, sz.cx);
    }
    SelectObject(dc, old);
    ReleaseDC(g_bar, dc);
    const int step = Scale(16);
    title = (std::max(title, Scale(96)) + step - 1) / step * step;
    *titleWidth = std::min(title, Scale(320));
    *exeWidth = std::min(exe, Scale(160));
}

static bool ListColumnsChanged() {
    int title, exe;
    MeasureList(&title, &exe);
    return title != g_titleWidth || exe != g_exeWidth;
}

// What an empty list says.
static const wchar_t* EmptyText() { return g_core ? L"No icons" : L"traycore.exe is not running"; }

static int TextWidth(const wchar_t* text) {
    EnsureFont();
    HDC dc = GetDC(g_bar);
    HGDIOBJ old = SelectObject(dc, g_font);
    SIZE sz = {};
    GetTextExtentPoint32W(dc, text, (int)wcslen(text), &sz);
    SelectObject(dc, old);
    ReleaseDC(g_bar, dc);
    return sz.cx;
}

// ---------------------------------------------------------------------------
// Key hints: a few lines under the list that name the keys
// ---------------------------------------------------------------------------

struct Hint {
    const wchar_t* keys; // "Shift+Enter"
    const wchar_t* what; // "menu"
};
struct HintPlace { // where Layout() put a hint, in client coordinates
    const Hint* hint;
    int x, y, keysWidth;
};
static const Hint kHints[] = {
    {L"\u2191\u2193", L"select"}, {L"Shift+\u2191\u2193", L"tooltip"}, {L"Enter", L"click"},  {L"Shift+Enter", L"menu"},
    {L"Ctrl+Enter", L"double click"}, {L"Tab", L"windows"},              {L"Esc", L"close"},
};
static std::vector<HintPlace> g_hintPlaces;
static int g_hintsTop; // y of the line above the hints

// taskpop's window, when taskpop.exe is running: Tab goes to its list.
static HWND WindowList() { return FindWindowW(L"TaskPopWindow", nullptr); }

// Puts the hints in lines under "top", as many to a line as "width" holds, and
// returns the height they take (0 when they are switched off). "width" grows
// when a single hint is wider than it.
static int PlaceHints(int top, int* width) {
    g_hintPlaces.clear();
    g_hintsTop = top;
    if (!g_hints) return 0;
    const bool windows = WindowList() != nullptr;
    EnsureFont();
    HDC dc = GetDC(g_bar);
    HGDIOBJ old = SelectObject(dc, g_font);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    const int pad = Scale(8), between = Scale(14), keyGap = Scale(5), lineHeight = tm.tmHeight + Scale(3);
    int x = pad, y = top + Scale(5);
    for (const Hint& hint : kHints) {
        if (!windows && wcscmp(hint.keys, L"Tab") == 0) continue; // nothing to switch to
        SIZE keys = {}, what = {};
        GetTextExtentPoint32W(dc, hint.keys, (int)wcslen(hint.keys), &keys);
        GetTextExtentPoint32W(dc, hint.what, (int)wcslen(hint.what), &what);
        const int w = keys.cx + keyGap + what.cx;
        *width = std::max<int>(*width, w + 2 * pad);
        if (x > pad && x + w > *width - pad) {
            x = pad;
            y += lineHeight;
        }
        g_hintPlaces.push_back({&hint, x, y, (int)keys.cx});
        x += w + between;
    }
    SelectObject(dc, old);
    ReleaseDC(g_bar, dc);
    return y + lineHeight + Scale(3) - top;
}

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

static void SetHover(int index, POINT screenPt);
static void UpdateKeyTip();

// Before the keyboard moves the pointer: is the pointer still where it was left
// (where it was when the bar opened, or where the keyboard last put it)? If
// not, the user has moved the mouse, and the pointer will not be put back.
static void NoteUserMouse() {
    POINT now;
    GetCursorPos(&now);
    const POINT left = g_cursorMoved ? g_cursorSet : g_cursorBefore;
    if (now.x == left.x && now.y == left.y) return;
    g_userMoved = true;
    g_pointerOnSel = false;
}

// The tooltip, and the notice that makes a version-4 icon open its own popup,
// wait until the mouse has rested on the icon. After the keyboard put the
// pointer there, there is nothing to wait for. A real mouse move ends this.
static void SetQuickTips(bool quick) {
    if (quick == g_quickTips) return;
    g_quickTips = quick;
    if (quick) {
        SendMessageW(g_tooltip, TTM_SETDELAYTIME, TTDT_INITIAL, MAKELPARAM(30, 0));
        SendMessageW(g_tooltip, TTM_SETDELAYTIME, TTDT_RESHOW, MAKELPARAM(30, 0));
    } else {
        SendMessageW(g_tooltip, TTM_SETDELAYTIME, TTDT_AUTOMATIC, (LPARAM)-1); // back to the system's times
    }
}

// Shift+arrow: puts the mouse pointer on the selected icon. The bar then sees
// the mouse there and does what it does for the mouse: the tooltip, and for a
// version-4 icon the notice that opens the program's own popup.
static void PointAtSelection() {
    if (!g_keyMode || !SelectionValid() || !IsWindowVisible(g_bar)) return;
    NoteUserMouse();
    if (!g_pointerOnSel) GetCursorPos(&g_pointBack); // the first of a run: Shift's release goes back here
    SetQuickTips(true);
    const RECT rc = g_icons[g_sel].iconRc;
    POINT pt = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2}, now;
    ClientToScreen(g_bar, &pt);
    GetCursorPos(&now);
    if (now.x != pt.x || now.y != pt.y) {
        SetCursorPos(pt.x, pt.y);
        GetCursorPos(&g_cursorSet); // read back: the system may adjust the position
        g_cursorMoved = true;
    }
    g_pointerOnSel = true;
}

// Shift was released after Shift+arrow: the pointer goes back to where it was
// before, unless the user has taken the mouse since.
static void PointBack() {
    if (!g_pointerOnSel) return;
    g_pointerOnSel = false;
    POINT now;
    GetCursorPos(&now);
    if (!g_cursorMoved || now.x != g_cursorSet.x || now.y != g_cursorSet.y) return; // the user has the mouse
    SetHover(-1, now); // ends the icon's tooltip or popup
    SetCursorPos(g_pointBack.x, g_pointBack.y);
    GetCursorPos(&g_cursorSet); // read back: a move to here is still the keyboard's, not the user's
    // Back where it was when the list opened: at rest, as then. The row under it is
    // not hovered (no tooltip or popup for an icon nobody pointed at), and closing
    // the list has nothing to put back.
    if (!g_userMoved && g_cursorSet.x == g_cursorBefore.x && g_cursorSet.y == g_cursorBefore.y) g_cursorMoved = false;
    SetQuickTips(false);
    UpdateKeyTip();
    Log(L"Shift released: pointer back at %ld,%ld", g_cursorSet.x, g_cursorSet.y);
}

// The rows moved under the pointer (icons came or went). The pointer goes along
// with the selection, unless the user has taken the mouse since.
static void KeepPointerOnSelection() {
    POINT now;
    GetCursorPos(&now);
    if (g_pointerOnSel && g_cursorMoved && now.x == g_cursorSet.x && now.y == g_cursorSet.y) PointAtSelection();
}

// Icon row only: shows the selected icon's tooltip while in keyboard mode, above
// (or below) the row. The list names its icons itself; for the whole tooltip
// there is Shift+arrow, which puts the mouse pointer on the icon.
static void UpdateKeyTip() {
    if (!g_keyTip) return;
    static std::wstring shownText;
    static POINT shownAt = {LONG_MIN, LONG_MIN};
    static bool active = false;
    TOOLINFOW ti = {};
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = g_bar;
    ti.uId = 1;
    // With the pointer on the selected icon the standard tooltip shows the same text.
    const bool pointerShowsIt = g_pointerOnSel && g_keyMode && SelectionValid() && !g_icons[g_sel].tip.empty() &&
                                (g_icons[g_sel].version < NOTIFYICON_VERSION_4 || g_icons[g_sel].showTip);
    if (!g_keyMode || !SelectionValid() || pointerShowsIt || g_listView) {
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
        // Grip strip on top, then one row per icon: icon, title, program.
        MeasureList(&g_titleWidth, &g_exeWidth);
        width = margin + cell + Scale(4) + g_titleWidth + (g_exeWidth ? Scale(14) + g_exeWidth : 0) + Scale(8) + margin;
        PlaceHints(0, &width); // only for the width: the widest hint has to fit
        int y = GripWidth();
        int visible = 0;
        for (auto& ic : g_icons) {
            if (!ic.shown()) {
                SetRectEmpty(&ic.rc);
                SetRectEmpty(&ic.iconRc);
                continue;
            }
            SetRect(&ic.rc, margin, y, width - margin, y + cell);
            SetRect(&ic.iconRc, margin, y, margin + cell, y + cell);
            y += cell;
            ++visible;
        }
        if (visible == 0) { // one row that says why there is nothing to list
            y += cell;
            width = std::max(width, 2 * margin + Scale(16) + TextWidth(EmptyText()));
        }
        height = y + margin;
        height += PlaceHints(height, &width);
    } else {
        g_hintPlaces.clear();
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
    KeepPointerOnSelection();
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
// name programs for the three modes; often= and still= say when an icon becomes
// live by itself and when it stops being live.
static void ReadListSettings() { g_hints = GetPrivateProfileIntW(L"bar", L"hints", 1, g_iniPath.c_str()) != 0; }

static void ReadMarkSettings() {
    g_markChanges = GetPrivateProfileIntW(L"marks", L"changed", 1, g_iniPath.c_str()) != 0;
    g_often = GetPrivateProfileIntW(L"marks", L"often", 5, g_iniPath.c_str());
    g_stillSec = GetPrivateProfileIntW(L"marks", L"still", 600, g_iniPath.c_str());
    ReadProgramList(L"quiet", &g_quiet);
    ReadProgramList(L"live", &g_live);
    ReadProgramList(L"normal", &g_normal);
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
                next.push_back(std::move(ic));
            }
            std::sort(next.begin(), next.end(), [](const TrayIcon& a, const TrayIcon& b) { return a.order < b.order; });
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
        }
        if (!ic.shown()) {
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
        if (g_quickTips) delay = 150; // the keyboard put the pointer here: no need to see it rest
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

static void ForwardButton(UINT msg, POINT clientPt) {
    const int index = HitTest(clientPt);
    if (index < 0) return;
    const TrayIcon ic = g_icons[index]; // copy: the list may change while we notify
    POINT screenPt = clientPt;
    ClientToScreen(g_bar, &screenPt);

    // Let the owner take the foreground; without this its popup menu would not
    // close when the user clicks elsewhere.
    const BOOL allowed = ic.pid ? AllowSetForegroundWindow(ic.pid) : FALSE;
    g_lastClickPid = ic.pid;
    Log(L"input 0x%04X -> hwnd=%p id=%u ver=%u \"%s\" (foreground handoff=%d)", msg, ic.hwnd, ic.id, ic.version,
        ic.tip.c_str(), allowed);

    NotifyIcon(ic, msg, screenPt);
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
static void ShowPopup() {
    GetCursorPos(&g_cursorBefore);
    g_cursorMoved = false;
    g_userMoved = false;
    g_pointerOnSel = false;
    // "Working on" is the monitor of the active window. The desktop and the taskbar
    // are active when nothing else is; they say nothing, so then go by the pointer.
    HMONITOR mon = nullptr;
    const HWND fg = GetForegroundWindow();
    if (fg && fg != g_bar && IsWindowVisible(fg) && !IsIconic(fg)) {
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
    const BOOL ok = valid ? SetForegroundWindow(g_prevForeground) : FALSE;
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
    // Closed with Shift still down after Shift+arrow: its release goes elsewhere,
    // so the pointer goes back now. (Losing the keyboard to the icon's own popup
    // is not a close: the pointer stays on the icon then.)
    if (restoreForeground) PointBack();
    g_keyMode = false;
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

// Popup mode: closes the bar. The keyboard goes back to the window that had it (when
// the bar still has it), and the mouse pointer goes back to where it was before the
// bar opened, when only the keyboard has moved it. Once the user has moved the
// mouse while the bar was open, the pointer is theirs and stays where it is.
static void HidePopup() {
    KillTimer(g_bar, kTimerRegain);
    if (g_keyMode) {
        ExitKeyMode(true);
    } else {
        // A program whose icon menu was just used keeps the keyboard on a window of
        // its own that nobody can see. Leaving it there would leave the user typing
        // into nothing. A real window (one that a click opened) keeps the keyboard.
        const HWND fg = GetForegroundWindow();
        if (fg == g_bar || !IsRealWindow(fg)) RestoreForeground();
    }
    g_shown = false;
    g_popupTopSet = false;
    ClearMarks();
    POINT now;
    GetCursorPos(&now);
    SetHover(-1, now);
    ShowWindow(g_bar, SW_HIDE);
    const bool restore = g_cursorMoved && !g_userMoved && now.x == g_cursorSet.x && now.y == g_cursorSet.y;
    if (restore) SetCursorPos(g_cursorBefore.x, g_cursorBefore.y);
    Log(L"popup: closed, pointer %s", restore ? L"put back" : !g_cursorMoved ? L"was not moved" : L"left alone, the user moved the mouse");
    g_cursorMoved = false;
    g_userMoved = false;
    g_pointerOnSel = false;
    SetQuickTips(false);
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

// dir is +1 or -1; wraps around and skips hidden icons. "point": the mouse
// pointer goes to the selected icon as well (Shift+arrow).
static void MoveSelection(int dir, bool point) {
    const int n = (int)g_icons.size();
    if (n == 0) return;
    int i = SelectionValid() ? g_sel : (dir > 0 ? -1 : 0);
    for (int step = 0; step < n; ++step) {
        i = (i + dir + n) % n;
        if (g_icons[i].shown()) {
            g_sel = i;
            break;
        }
    }
    InvalidateRect(g_bar, nullptr, FALSE);
    if (point) PointAtSelection();
    else PointBack(); // the pointer was on the icon before: it does not follow the selection now
    UpdateKeyTip();
}

// Clicks the selected icon the same way the mouse would.
static void ClickSelection(ClickKind kind) {
    if (!SelectionValid()) return;
    const RECT rc = g_icons[g_sel].iconRc;
    const POINT client = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    // Many programs open their menu at the mouse position, so put the mouse on the icon.
    POINT screen = client;
    ClientToScreen(g_bar, &screen);
    NoteUserMouse();
    SetCursorPos(screen.x, screen.y);
    GetCursorPos(&g_cursorSet); // read back: the system may adjust the position
    g_cursorMoved = true;
    g_pointerOnSel = false; // the click put it here: releasing Shift (Shift+Enter) leaves it
    switch (kind) {
    case kClickLeft:
        ForwardButton(WM_LBUTTONDOWN, client);
        ForwardButton(WM_LBUTTONUP, client);
        break;
    case kClickRight:
        ForwardButton(WM_RBUTTONDOWN, client);
        ForwardButton(WM_RBUTTONUP, client);
        break;
    case kClickDouble:
        ForwardButton(WM_LBUTTONDOWN, client);
        ForwardButton(WM_LBUTTONUP, client);
        ForwardButton(WM_LBUTTONDBLCLK, client);
        ForwardButton(WM_LBUTTONUP, client);
        break;
    }
}

static void OnKeyDown(WPARAM vk, LPARAM lp) {
    if (!g_keyMode) return;
    const bool repeat = (lp & 0x40000000) != 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    switch (vk) {
    case VK_LEFT:
    case VK_UP:
        MoveSelection(-1, shift);
        break;
    case VK_RIGHT:
    case VK_DOWN:
        MoveSelection(1, shift);
        break;
    case VK_TAB:
        // With taskpop running Tab goes to its list. A Tab that is still held down
        // from there does nothing, or the two lists would take turns.
        if (!WindowList()) MoveSelection(shift ? -1 : 1, false);
        else if (!repeat) SwitchToWindowList();
        break;
    case VK_HOME:
        g_sel = -1;
        MoveSelection(1, shift);
        break;
    case VK_END:
        g_sel = -1;
        MoveSelection(-1, shift);
        break;
    case VK_RETURN:
    case VK_SPACE:
        if (!repeat) ClickSelection(shift ? kClickRight : ctrl ? kClickDouble : kClickLeft);
        break;
    case VK_ESCAPE:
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

    // Grip: three dots, in a column left of the icon row or in a row above the list.
    const int dot = std::max(2, Scale(2));
    for (int i = -1; i <= 1; ++i) {
        RECT d;
        if (g_listView) {
            const int cx = rc.right / 2 + i * dot * 3, gy = (GripWidth() - dot) / 2 + 1;
            d = {cx - dot / 2, gy, cx - dot / 2 + dot, gy + dot};
        } else {
            const int cy = rc.bottom / 2 + i * dot * 3, gx = (GripWidth() - dot) / 2 + 1;
            d = {gx, cy - dot / 2, gx + dot, cy - dot / 2 + dot};
        }
        FillRect(mem, &d, border);
    }

    HGDIOBJ oldFont = nullptr;
    if (g_listView) {
        EnsureFont();
        oldFont = SelectObject(mem, g_font);
        SetBkMode(mem, TRANSPARENT);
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
            const int d = Scale(6);
            HGDIOBJ oldBrush = SelectObject(mem, changed), oldPen = SelectObject(mem, GetStockObject(NULL_PEN));
            Ellipse(mem, ic.iconRc.right - d - Scale(1), ic.iconRc.top + Scale(2), ic.iconRc.right - Scale(1) + 1,
                    ic.iconRc.top + Scale(2) + d + 1);
            SelectObject(mem, oldBrush);
            SelectObject(mem, oldPen);
        }
        if (!g_listView) continue;

        RECT text = {ic.iconRc.right + Scale(4), ic.rc.top, 0, ic.rc.bottom};
        text.right = text.left + g_titleWidth;
        const std::wstring title = RowTitle(ic), exe = RowExe(ic);
        SetTextColor(mem, ic.changed ? RGB(240, 150, 40) : RGB(236, 236, 236));
        DrawTextW(mem, title.c_str(), (int)title.size(), &text, textFlags);
        if (g_exeWidth && !exe.empty()) {
            text.left = text.right + Scale(14);
            text.right = text.left + g_exeWidth;
            SetTextColor(mem, RGB(150, 150, 150));
            DrawTextW(mem, exe.c_str(), (int)exe.size(), &text, textFlags);
        }
    }
    if (g_listView && FirstVisible() < 0) {
        RECT text = {Margin(), GripWidth(), rc.right - Margin(), GripWidth() + CellSize()};
        SetTextColor(mem, RGB(150, 150, 150));
        DrawTextW(mem, EmptyText(), -1, &text, textFlags | DT_CENTER);
    }
    if (g_listView && !g_hintPlaces.empty()) { // the key hints, under a line
        const RECT line = {1, g_hintsTop, rc.right - 1, g_hintsTop + 1};
        FillRect(mem, &line, border);
        for (const HintPlace& p : g_hintPlaces) {
            SetTextColor(mem, RGB(196, 196, 196));
            TextOutW(mem, p.x, p.y, p.hint->keys, (int)wcslen(p.hint->keys));
            SetTextColor(mem, RGB(134, 134, 134));
            TextOutW(mem, p.x + p.keysWidth + Scale(5), p.y, p.hint->what, (int)wcslen(p.hint->what));
        }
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
    std::wstring popup = L"Show only on the hotkey, centred";
    if (g_popup && !g_hotRegistered) popup += L"  (no working hotkey, so staying visible)";
    AppendMenuW(menu, MF_STRING | (g_popup ? MF_CHECKED : 0), kCmdPopup, popup.c_str());
    AppendMenuW(menu, MF_STRING | (g_core ? 0 : MF_GRAYED), kCmdReload,
                g_core ? L"Reload icons" : L"Reload icons  (traycore.exe is not running)");

    // Debug list: icons traycore has recorded but that are kept out of the list.
    HMENU unusable = CreatePopupMenu();
    int unusableCount = 0;
    for (const TrayIcon& ic : g_icons) {
        if (ic.shown()) continue;
        std::wstring line = RowTitle(ic);
        if (!RowExe(ic).empty()) line += L"  -  " + ic.exe;
        line += ic.callbackMsg ? L"  (hidden by its program)" : L"  (no callback message: clicks cannot be sent)";
        for (size_t i = 0; i < line.size(); ++i) { // menu text: "&" underlines, a tab starts a column
            if (line[i] == L'\t') line[i] = L' ';
            if (line[i] == L'&') line.insert(i++, 1, L'&');
        }
        AppendMenuW(unusable, MF_STRING | MF_GRAYED, 0, line.c_str());
        ++unusableCount;
    }
    if (unusableCount) {
        const std::wstring label = L"Not usable (" + std::to_wstring(unusableCount) + L")";
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)unusable, label.c_str()); // destroyed together with the menu
    } else {
        DestroyMenu(unusable);
    }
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

    case WM_KEYUP:
        if (wp == VK_SHIFT && g_keyMode) PointBack();
        return 0;

    case WM_CONTEXTMENU:
        // Menu key or Shift+F10 (the mouse path never gets here).
        if (g_keyMode && lp == -1) ClickSelection(kClickRight);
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
            g_anchor = {screenPt.x - g_dragOffset.x + w, screenPt.y - g_dragOffset.y + h};
            SetWindowPos(hwnd, nullptr, g_anchor.x - w, g_anchor.y - h, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        // The popup can open right under a resting mouse pointer. That is not the
        // user pointing at an icon: wait until the mouse really moves.
        if (PopupMode() && g_shown && !g_cursorMoved && screenPt.x == g_cursorBefore.x && screenPt.y == g_cursorBefore.y)
            return 0;
        // A move to anywhere but the place the keyboard put the pointer is the user's.
        if (!g_cursorMoved || screenPt.x != g_cursorSet.x || screenPt.y != g_cursorSet.y) {
            g_userMoved = true;
            SetQuickTips(false);
            if (g_pointerOnSel) {
                g_pointerOnSel = false;
                UpdateKeyTip();
            }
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
            if (PopupMode()) return 0; // the popup always opens centred; there is no place to drag it to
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
            SaveAnchor();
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
            text.clear();
            if (index < g_icons.size()) {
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
            CheckLive();
        } else if (wp == kTimerHover) {
            OnHoverTimer();
        } else if (wp == kTimerRegain) {
            OnRegainTimer();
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
        if (g_font) DeleteObject(g_font);
        g_font = nullptr;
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
    g_msgOpen = RegisterWindowMessageW(L"TrayHost.Open");
    g_msgOpenWindows = RegisterWindowMessageW(L"TaskPop.Open");
    g_notepop = FindWindowW(NOTEPOP_WINDOW_CLASS, nullptr); // CheckLive() notices when another one starts

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = BarProc;
    wc.lpszClassName = kBarClass;
    wc.style = CS_DBLCLKS;
    RegisterClassExW(&wc);

    g_bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kBarClass, L"Tray host", WS_POPUP, 0, 0,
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
            MessageBoxW(nullptr, text.c_str(), L"Tray host", MB_OK | MB_ICONWARNING);
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\TrayHost.SingleInstance");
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
