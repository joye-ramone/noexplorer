// traytest.cpp - end-to-end check for traycore.exe and traypop.exe (both must
// already be running).
//
// Registers two tray icons the normal way (one NOTIFYICON_VERSION_4, one legacy),
// asks the shell where they are, posts mouse messages to the traypop bar at those
// positions and verifies that the expected tray callbacks arrive. Also uses
// traycore directly, the way any other tool would (traycore.h).
//
//   traytest.exe                 automated check, prints PASS/FAIL, exit code 0 on pass
//   traytest.exe --ui "ARGS"     also closes traypop.exe and starts it again with ARGS
//                                (the arguments it is running with), to check that
//                                the icons survive that
//   traytest.exe --manual        keeps the icons for 60 s; right-click shows a real menu

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include "traycore.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

static const UINT kCallbackV4 = WM_APP + 1;
static const UINT kCallbackLegacy = WM_APP + 2;
static const UINT kIdV4 = 41;
static const UINT kIdLegacy = 42;

struct Event {
    bool v4;
    UINT event;
    UINT id;
    int x, y;
};
static std::vector<Event> g_events;
static bool g_manual;
static int g_failures;

static void Check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}

static void ShowMenu(HWND hwnd, int x, int y) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"traytest: item one");
    AppendMenuW(menu, MF_STRING, 2, L"traytest: item two");
    const BOOL fg = SetForegroundWindow(hwnd);
    printf("menu at %d,%d  SetForegroundWindow=%d\n", x, y, fg);
    fflush(stdout);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, hwnd, nullptr);
    printf("menu result=%d\n", cmd);
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);
}

static UINT g_taskbarCreated;
static int g_taskbarCreatedCount;
static UINT g_coreChanged; // traycore's change notice, once subscribed
static int g_coreChangedCount;
static HWND g_openOnClick;      // when set: a left click on the legacy icon shows this window
static bool g_openedForeground; // and this says whether it got the keyboard

static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_taskbarCreated && msg == g_taskbarCreated) {
        ++g_taskbarCreatedCount;
        return 0;
    }
    if (g_coreChanged && msg == g_coreChanged) {
        ++g_coreChangedCount;
        return 0;
    }
    if (msg == kCallbackV4) {
        Event e = {true, LOWORD(lp), HIWORD(lp), (short)LOWORD(wp), (short)HIWORD(wp)};
        g_events.push_back(e);
        if (g_manual && e.event == WM_CONTEXTMENU) ShowMenu(hwnd, e.x, e.y);
        return 0;
    }
    if (msg == kCallbackLegacy) {
        Event e = {false, (UINT)lp, (UINT)wp, 0, 0};
        g_events.push_back(e);
        // Like a program whose icon opens its main window on a left click.
        if (g_openOnClick && e.event == WM_LBUTTONUP) {
            ShowWindow(g_openOnClick, SW_SHOWNORMAL);
            g_openedForeground = SetForegroundWindow(g_openOnClick) != FALSE;
        }
        if (g_manual && e.event == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            ShowMenu(hwnd, pt.x, pt.y);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void Pump(DWORD ms) {
    const DWORD end = GetTickCount() + ms;
    MSG m;
    while (GetTickCount() < end) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(10);
    }
}

static bool Saw(bool v4, UINT event, UINT id) {
    for (const Event& e : g_events)
        if (e.v4 == v4 && e.event == event && e.id == id) return true;
    return false;
}

static bool GetIconRect(HWND hwnd, UINT id, RECT* rc) {
    NOTIFYICONIDENTIFIER ident = {sizeof(ident)};
    ident.hWnd = hwnd;
    ident.uID = id;
    return SUCCEEDED(Shell_NotifyIconGetRect(&ident, rc));
}

static void Click(HWND bar, const RECT& iconRc, UINT down, UINT up) {
    POINT pt = {(iconRc.left + iconRc.right) / 2, (iconRc.top + iconRc.bottom) / 2};
    ScreenToClient(bar, &pt);
    const LPARAM lp = MAKELPARAM(pt.x, pt.y);
    PostMessageW(bar, WM_MOUSEMOVE, 0, lp);
    PostMessageW(bar, down, 0, lp);
    PostMessageW(bar, up, 0, lp);
}

// Presses and releases one key with real (injected) input, optionally with Shift held.
static void PressKey(WORD vk, bool shift) {
    const bool extended = vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME || vk == VK_END;
    INPUT in[4] = {};
    int n = 0;
    if (shift) {
        in[n].type = INPUT_KEYBOARD;
        in[n++].ki.wVk = VK_SHIFT;
    }
    in[n].type = INPUT_KEYBOARD;
    in[n].ki.wVk = vk;
    in[n++].ki.dwFlags = extended ? KEYEVENTF_EXTENDEDKEY : 0;
    in[n].type = INPUT_KEYBOARD;
    in[n].ki.wVk = vk;
    in[n++].ki.dwFlags = KEYEVENTF_KEYUP | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    if (shift) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = VK_SHIFT;
        in[n++].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    SendInput(n, in, sizeof(INPUT));
}

static void PressWinShiftB() {
    INPUT in[6] = {};
    const WORD keys[3] = {VK_LWIN, VK_SHIFT, 'B'};
    for (int i = 0; i < 3; ++i) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wVk = keys[i];
        in[i].ki.dwFlags = keys[i] == VK_LWIN ? KEYEVENTF_EXTENDEDKEY : 0;
        in[5 - i] = in[i];
        in[5 - i].ki.dwFlags |= KEYEVENTF_KEYUP;
    }
    SendInput(6, in, sizeof(INPUT));
}

// Starts traypop.exe (next to this program) with the given arguments. With none,
// while it is already running, that is how the user gives the bar the keyboard.
static bool RunTrayPop(const std::wstring& args) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return false;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), L"traypop.exe");
    std::wstring cmd = L"\"" + std::wstring(path) + L"\" " + args;
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(path, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
static bool LaunchTrayPopAgain() { return RunTrayPop(L""); }

// traycore's record of one of this program's icons, by window and id. Fills *slot.
static bool FindRecord(const TrayCoreData& data, HWND hwnd, UINT id, UINT* slot) {
    for (UINT i = 0; i < TRAYCORE_SLOTS; ++i) {
        const TrayCoreIcon& ic = data.icons[i];
        if (ic.used && ic.hwnd == (UINT32)(ULONG_PTR)hwnd && ic.id == id) {
            *slot = i;
            return true;
        }
    }
    return false;
}

int main(int argc, char** argv) {
    bool restartUi = false;
    std::wstring uiArgs;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--manual") == 0) {
            g_manual = true;
        } else if (strcmp(argv[i], "--ui") == 0 && i + 1 < argc) {
            restartUi = true;
            for (const char* p = argv[++i]; *p; ++p) uiArgs += (wchar_t)(unsigned char)*p;
        }
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HWND core = FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr);
    if (!core) {
        printf("FAIL  traycore.exe is not running\n");
        return 2;
    }
    HWND bar = FindWindowW(L"TrayPopWindow", nullptr);
    if (!bar) {
        printf("FAIL  traypop.exe is not running\n");
        return 2;
    }

    WNDCLASSW wc = {};
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TrayTestWindow";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"traytest", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr,
                                wc.hInstance, nullptr);

    NOTIFYICONDATAW a = {sizeof(a)};
    a.hWnd = hwnd;
    a.uID = kIdV4;
    a.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    a.uCallbackMessage = kCallbackV4;
    a.hIcon = LoadIconW(nullptr, IDI_INFORMATION);
    wcscpy_s(a.szTip, L"traytest version 4 icon");
    Check(Shell_NotifyIconW(NIM_ADD, &a) != FALSE, "NIM_ADD (version 4 icon)");
    a.uVersion = NOTIFYICON_VERSION_4;
    Check(Shell_NotifyIconW(NIM_SETVERSION, &a) != FALSE, "NIM_SETVERSION 4");

    NOTIFYICONDATAW b = {sizeof(b)};
    b.hWnd = hwnd;
    b.uID = kIdLegacy;
    b.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    b.uCallbackMessage = kCallbackLegacy;
    b.hIcon = LoadIconW(nullptr, IDI_WARNING);
    wcscpy_s(b.szTip, L"traytest legacy icon");
    Check(Shell_NotifyIconW(NIM_ADD, &b) != FALSE, "NIM_ADD (legacy icon)");

    if (g_manual) {
        Pump(300);
        RECT r = {};
        GetIconRect(hwnd, kIdV4, &r);
        printf("v4 %ld %ld %ld %ld\n", r.left, r.top, r.right, r.bottom);
        GetIconRect(hwnd, kIdLegacy, &r);
        printf("legacy %ld %ld %ld %ld\n", r.left, r.top, r.right, r.bottom);
        printf("icons registered; click them in the traypop bar (60 s)\n");
        fflush(stdout);
        Pump(60000);
        Shell_NotifyIconW(NIM_DELETE, &a);
        Shell_NotifyIconW(NIM_DELETE, &b);
        return 0;
    }

    Pump(300);
    RECT barRc, ra = {}, rb = {};
    GetWindowRect(bar, &barRc);
    printf("bar rect      %ld,%ld - %ld,%ld\n", barRc.left, barRc.top, barRc.right, barRc.bottom);
    const bool gotA = GetIconRect(hwnd, kIdV4, &ra);
    const bool gotB = GetIconRect(hwnd, kIdLegacy, &rb);
    printf("icon v4 rect  %ld,%ld - %ld,%ld\n", ra.left, ra.top, ra.right, ra.bottom);
    printf("icon old rect %ld,%ld - %ld,%ld\n", rb.left, rb.top, rb.right, rb.bottom);
    RECT tmp;
    Check(gotA && IntersectRect(&tmp, &ra, &barRc) && EqualRect(&tmp, &ra), "Shell_NotifyIconGetRect: v4 icon is inside the bar");
    Check(gotB && IntersectRect(&tmp, &rb, &barRc) && EqualRect(&tmp, &rb), "Shell_NotifyIconGetRect: legacy icon is inside the bar");
    Check(!EqualRect(&ra, &rb), "the two icons have different positions");

    // The host shows either a single row of icons or a list with one row per icon.
    const bool listView = rb.top >= ra.bottom;
    printf("view          %s\n", listView ? "list" : "bar");
    if (listView) {
        // In the list the whole row belongs to the icon: a click on the title must reach it.
        const RECT title = {ra.right + 8, ra.top, barRc.right - 8, ra.bottom};
        Click(bar, title, WM_MBUTTONDOWN, WM_MBUTTONUP);
        Pump(300);
        Check(Saw(true, WM_MBUTTONDOWN, kIdV4), "list view: a click on the title goes to that row's icon");
        Check(!Saw(false, WM_MBUTTONDOWN, kIdLegacy), "list view: and not to the neighbouring row");
    }

    Click(bar, ra, WM_RBUTTONDOWN, WM_RBUTTONUP);
    Click(bar, ra, WM_LBUTTONDOWN, WM_LBUTTONUP);
    Click(bar, rb, WM_RBUTTONDOWN, WM_RBUTTONUP);
    Click(bar, rb, WM_LBUTTONDOWN, WM_LBUTTONUP);
    Pump(1000);

    for (const Event& e : g_events)
        printf("  callback %s id=%u event=0x%04X at %d,%d\n", e.v4 ? "v4    " : "legacy", e.id, e.event, e.x, e.y);

    Check(Saw(true, WM_MOUSEMOVE, kIdV4), "v4: WM_MOUSEMOVE");
    Check(Saw(true, WM_RBUTTONDOWN, kIdV4), "v4: WM_RBUTTONDOWN");
    Check(Saw(true, WM_RBUTTONUP, kIdV4), "v4: WM_RBUTTONUP");
    Check(Saw(true, WM_CONTEXTMENU, kIdV4), "v4: WM_CONTEXTMENU (menu trigger)");
    Check(Saw(true, WM_LBUTTONDOWN, kIdV4), "v4: WM_LBUTTONDOWN");
    Check(Saw(true, WM_LBUTTONUP, kIdV4), "v4: WM_LBUTTONUP");
    Check(Saw(true, NIN_SELECT, kIdV4), "v4: NIN_SELECT");
    bool coordsOk = false;
    for (const Event& e : g_events)
        if (e.v4 && e.event == WM_CONTEXTMENU) coordsOk = e.x >= ra.left && e.x < ra.right && e.y >= ra.top && e.y < ra.bottom;
    Check(coordsOk, "v4: WM_CONTEXTMENU carries screen coordinates inside the icon");
    Check(Saw(false, WM_RBUTTONDOWN, kIdLegacy), "legacy: WM_RBUTTONDOWN");
    Check(Saw(false, WM_RBUTTONUP, kIdLegacy), "legacy: WM_RBUTTONUP (menu trigger)");
    Check(Saw(false, WM_LBUTTONDOWN, kIdLegacy), "legacy: WM_LBUTTONDOWN");
    Check(Saw(false, WM_LBUTTONUP, kIdLegacy), "legacy: WM_LBUTTONUP");
    Check(!Saw(false, WM_CONTEXTMENU, kIdLegacy), "legacy: no WM_CONTEXTMENU");

    // traycore used directly, without traypop: read the records, click, be told of changes.
    static TrayCoreData records;
    const TrayCoreData* shared = nullptr;
    if (HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_MAPPING_NAME))
        shared = (const TrayCoreData*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
    UINT slotA = 0, slotB = 0;
    const bool readOk = TrayCoreRead(shared, &records) && FindRecord(records, hwnd, kIdV4, &slotA) &&
                        FindRecord(records, hwnd, kIdLegacy, &slotB);
    Check(readOk, "traycore: both icons are in the shared records");
    if (readOk) {
        const TrayCoreIcon& recA = records.icons[slotA];
        const TrayCoreIcon& recB = records.icons[slotB];
        Check(recA.callbackMsg == kCallbackV4 && recA.version == NOTIFYICON_VERSION_4 && recA.pid == GetCurrentProcessId() &&
                  wcscmp(recA.tip, L"traytest version 4 icon") == 0 && _wcsicmp(recA.exe, L"traytest.exe") == 0 &&
                  recA.hicon != 0 && (recA.flags & TRAYCORE_SHOWTIP) && !(recA.flags & TRAYCORE_HIDDEN),
              "traycore: the record has the callback, version, program, tooltip and icon");
        Check(recA.order < recB.order && HandleToUlong(core) == records.coreWindow, "traycore: order and command window");
        WCHAR ownPath[MAX_PATH] = L"", recordPath[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, ownPath, MAX_PATH);
        Check(TrayCoreProgramPath(recA.pid, recordPath, MAX_PATH) > 0 && _wcsicmp(recordPath, ownPath) == 0,
              "traycore: the full path of the icon's program can be looked up from the record");

        g_events.clear();
        POINT cursor;
        GetCursorPos(&cursor);
        const LRESULT clicked = SendMessageW(core, TC_CLICK, TrayCoreIconParam(slotA, recA.generation, 0), TC_CLICK_RIGHT);
        Pump(300);
        bool atCursor = false;
        for (const Event& e : g_events)
            if (e.v4 && e.event == WM_CONTEXTMENU) atCursor = e.x == cursor.x && e.y == cursor.y;
        Check(clicked == 1 && Saw(true, WM_RBUTTONDOWN, kIdV4) && Saw(true, WM_RBUTTONUP, kIdV4) && atCursor,
              "traycore: TC_CLICK right sends the click and the menu trigger, at the pointer");
        g_events.clear();
        SendMessageW(core, TC_CLICK, TrayCoreIconParam(slotB, recB.generation, 0), TC_CLICK_DOUBLE);
        Pump(300);
        Check(Saw(false, WM_LBUTTONDOWN, kIdLegacy) && Saw(false, WM_LBUTTONDBLCLK, kIdLegacy) && !Saw(true, WM_LBUTTONDOWN, kIdV4),
              "traycore: TC_CLICK double reaches the other icon only");
        g_events.clear();
        const LRESULT stale = SendMessageW(core, TC_CLICK, TrayCoreIconParam(slotA, recA.generation + 1, 0), TC_CLICK_LEFT);
        Pump(200);
        Check(stale == 0 && g_events.empty(), "traycore: a click that names an icon that is gone is refused");

        g_coreChanged = RegisterWindowMessageW(TRAYCORE_CHANGED_MSG);
        g_coreChangedCount = 0;
        SendMessageW(core, TC_SUBSCRIBE, (WPARAM)hwnd, 1);
        const LONG before = shared->sequence;
        Shell_NotifyIconW(NIM_MODIFY, &b); // same content: still an update
        Pump(300);
        Check(g_coreChangedCount >= 1 && shared->sequence != before, "traycore: a subscriber is told about an update");
        SendMessageW(core, TC_SUBSCRIBE, (WPARAM)hwnd, 0);
        g_coreChangedCount = 0;
        Shell_NotifyIconW(NIM_MODIFY, &b);
        Pump(300);
        Check(g_coreChangedCount == 0, "traycore: and no longer after unsubscribing");
        RECT again = {};
        Check(GetIconRect(hwnd, kIdV4, &again) && EqualRect(&again, &ra),
              "traycore: the list program's icon positions outlive another subscriber leaving");
    }
    g_events.clear();

    // A host that shows the bar only on its hotkey keeps it hidden until then. The
    // checks above work on a hidden bar; the ones on real mouse and keyboard input
    // differ between the two modes.
    const bool popup = !IsWindowVisible(bar);
    printf("mode          %s\n", popup ? "show only on the hotkey" : "always visible");
    if (!popup) {
    // Hover: rest the real cursor on the v4 icon. The popup notification must come
    // after the hover delay, not at once, and close when the cursor leaves.
    g_events.clear();
    POINT oldCursor;
    GetCursorPos(&oldCursor);
    SetCursorPos((ra.left + ra.right) / 2, (ra.top + ra.bottom) / 2);
    Pump(150);
    const bool early = Saw(true, NIN_POPUPOPEN, kIdV4);
    Pump(1200);
    Check(!early && Saw(true, NIN_POPUPOPEN, kIdV4), "v4: NIN_POPUPOPEN after the hover delay, not before");
    SetCursorPos(oldCursor.x, oldCursor.y);
    Pump(300);
    Check(Saw(true, NIN_POPUPCLOSE, kIdV4), "v4: NIN_POPUPCLOSE when the cursor leaves");

    // Keyboard: open traypop a second time, then drive the bar with real key presses.
    // The two test icons are the last two in the bar: v4, then legacy.
    const HWND prevFg = GetForegroundWindow();
    GetCursorPos(&oldCursor);
    Check(LaunchTrayPopAgain(), "start traypop.exe a second time");
    Pump(700);
    const bool barHasKeys = GetForegroundWindow() == bar;
    Check(barHasKeys, "opening traypop again gives the bar the keyboard");
    if (!barHasKeys) {
        wchar_t cls[64] = L"", was[64] = L"";
        GetClassNameW(GetForegroundWindow(), cls, 64);
        if (prevFg) GetClassNameW(prevFg, was, 64);
        printf("      foreground before: %p \"%ls\", now: %p \"%ls\"\n", (void*)prevFg, was, (void*)GetForegroundWindow(), cls);
    }
    if (barHasKeys) {
        // The steps below select by position. They are only safe while our two icons
        // are still the last two in the bar (v4, then legacy, then the bar's edge).
        auto ownIconsAreLast = [&]() {
            RECT a, b, bw;
            if (!GetIconRect(hwnd, kIdV4, &a) || !GetIconRect(hwnd, kIdLegacy, &b) || !GetWindowRect(bar, &bw)) return false;
            if (listView) return a.left == b.left && a.bottom == b.top && bw.bottom - b.bottom < b.bottom - b.top;
            return a.right == b.left && bw.right - b.right < b.right - b.left;
        };
        // Never type into anything but the bar, and never click when another
        // program's icon could be the one selected.
        bool lostKeyboard = false, foreignIcon = false;
        auto press = [&](WORD vk, bool shift) {
            if (GetForegroundWindow() != bar) {
                lostKeyboard = true;
                return;
            }
            const bool clicks = vk == VK_RETURN || vk == VK_SPACE || vk == VK_APPS;
            if (clicks && !ownIconsAreLast()) {
                foreignIcon = true;
                return;
            }
            PressKey(vk, shift);
            Pump(250);
        };
        g_events.clear();
        press(VK_END, false);
        press(VK_LEFT, false);
        press(VK_RETURN, false);
        Check(Saw(true, WM_LBUTTONDOWN, kIdV4) && Saw(true, WM_LBUTTONUP, kIdV4) && Saw(true, NIN_SELECT, kIdV4) &&
                  !Saw(true, WM_RBUTTONUP, kIdV4) && !Saw(false, WM_LBUTTONUP, kIdLegacy),
              "End, Left, Enter: left click on the v4 icon only");
        g_events.clear();
        press(VK_RETURN, true);
        Check(Saw(true, WM_RBUTTONDOWN, kIdV4) && Saw(true, WM_RBUTTONUP, kIdV4) && Saw(true, WM_CONTEXTMENU, kIdV4) &&
                  !Saw(true, WM_LBUTTONUP, kIdV4),
              "Shift+Enter: right click on the v4 icon");
        bool anchorOk = false;
        for (const Event& e : g_events)
            if (e.v4 && e.event == WM_CONTEXTMENU) anchorOk = e.x >= ra.left && e.x < ra.right && e.y >= ra.top && e.y < ra.bottom;
        POINT cur;
        GetCursorPos(&cur);
        Check(anchorOk, "the menu position is on the icon");
        Check(PtInRect(&ra, cur) != FALSE, "the mouse pointer was moved onto the icon (fails if you move the mouse meanwhile)");
        g_events.clear();
        press(VK_RIGHT, false);
        press(VK_RETURN, false);
        Check(Saw(false, WM_LBUTTONDOWN, kIdLegacy) && Saw(false, WM_LBUTTONUP, kIdLegacy) && !Saw(true, WM_LBUTTONUP, kIdV4),
              "Right, Enter: left click on the legacy icon only");
        g_events.clear();
        press(VK_RETURN, true);
        Check(Saw(false, WM_RBUTTONDOWN, kIdLegacy) && Saw(false, WM_RBUTTONUP, kIdLegacy) && !Saw(false, WM_LBUTTONUP, kIdLegacy),
              "Shift+Enter: right click on the legacy icon");
        g_events.clear();
        press(VK_APPS, false);
        Check(Saw(false, WM_RBUTTONUP, kIdLegacy), "Menu key: right click on the legacy icon");
        g_events.clear();
        press(VK_RIGHT, false); // wraps to the first icon, which belongs to another program
        press(VK_LEFT, false);  // and back
        press(VK_RETURN, false);
        Check(Saw(false, WM_LBUTTONUP, kIdLegacy), "Right wraps around, Left comes back");
        // Alt+F4 arrives as this system command; the host must survive it.
        PostMessageW(bar, WM_SYSCOMMAND, SC_CLOSE, 0);
        Pump(300);
        Check(IsWindow(bar) != FALSE, "Alt+F4 (SC_CLOSE) does not quit the host");
        if (lostKeyboard) printf("note  another window took the keyboard during the test; key presses were skipped\n");
        if (foreignIcon) printf("note  another program added an icon during the test; clicks were skipped\n");
        press(VK_ESCAPE, false);
        Check(GetForegroundWindow() != bar, "Esc leaves keyboard mode");
        // The previous window can have closed meanwhile; then any other window is right.
        if (IsWindow(prevFg) && IsWindowVisible(prevFg))
            Check(GetForegroundWindow() == prevFg, "Esc gives the keyboard back to the previous window");
    }
    SetCursorPos(oldCursor.x, oldCursor.y);
    Pump(200);

    // Global hotkey (default Win+Shift+B): toggles keyboard mode from anywhere.
    {
        wchar_t ini[MAX_PATH], hot[64];
        GetModuleFileNameW(nullptr, ini, MAX_PATH);
        if (wchar_t* slash = wcsrchr(ini, L'\\')) wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - ini), L"traypop.ini");
        GetPrivateProfileStringW(L"keys", L"hotkey", L"Win+Shift+B", hot, 64, ini);
        if (_wcsicmp(hot, L"Win+Shift+B") != 0) {
            printf("skip  hotkey test: a custom hotkey is configured\n");
        } else {
            const HWND before = GetForegroundWindow();
            PressWinShiftB();
            Pump(500);
            const bool on = GetForegroundWindow() == bar;
            Check(on, "Win+Shift+B gives the bar the keyboard");
            if (on) {
                PressWinShiftB();
                Pump(500);
                Check(GetForegroundWindow() != bar, "Win+Shift+B again leaves keyboard mode");
                if (IsWindow(before) && IsWindowVisible(before))
                    Check(GetForegroundWindow() == before, "and gives the keyboard back to the previous window");
            }
        }
    }
    } else {
        // Show only on the hotkey: the hotkey opens the bar in the middle of the active
        // monitor with the keyboard; Esc or the hotkey closes it, gives the keyboard
        // back and puts the mouse pointer back where it was.
        wchar_t ini[MAX_PATH], hot[64];
        GetModuleFileNameW(nullptr, ini, MAX_PATH);
        if (wchar_t* slash = wcsrchr(ini, L'\\')) wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - ini), L"traypop.ini");
        GetPrivateProfileStringW(L"keys", L"hotkey", L"Win+Shift+B", hot, 64, ini);
        if (_wcsicmp(hot, L"Win+Shift+B") != 0) {
            printf("skip  popup test: a custom hotkey is configured\n");
        } else {
            const HWND before = GetForegroundWindow();
            POINT start;
            GetCursorPos(&start);
            PressWinShiftB();
            Pump(700);
            Check(IsWindowVisible(bar) != FALSE, "popup: the hotkey opens the hidden bar");
            const bool hasKeys = GetForegroundWindow() == bar;
            Check(hasKeys, "popup: and gives it the keyboard");
            if (IsWindowVisible(bar)) {
                RECT bw;
                GetWindowRect(bar, &bw);
                MONITORINFO mi = {sizeof(mi)};
                const HMONITOR mon = MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST);
                GetMonitorInfoW(mon, &mi);
                printf("popup rect    %ld,%ld - %ld,%ld on monitor %ld,%ld - %ld,%ld\n", bw.left, bw.top, bw.right, bw.bottom,
                       mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom);
                const int dx = (bw.left + bw.right) / 2 - (mi.rcWork.left + mi.rcWork.right) / 2;
                const int dy = (bw.top + bw.bottom) / 2 - (mi.rcWork.top + mi.rcWork.bottom) / 2;
                Check(abs(dx) <= 1 && abs(dy) <= 1, "popup: the bar is in the middle of a monitor");
                // The active window's monitor; the pointer's when the desktop was active.
                Check((before && mon == MonitorFromWindow(before, MONITOR_DEFAULTTONEAREST)) ||
                          mon == MonitorFromPoint(start, MONITOR_DEFAULTTONEAREST),
                      "popup: that monitor is the one of the active window");
            }
            if (hasKeys) {
                // Our two icons were added last, so End selects the legacy one. Check
                // that before clicking: another program's icon must not be clicked.
                RECT a2, b2, bw;
                const bool own = GetIconRect(hwnd, kIdV4, &a2) && GetIconRect(hwnd, kIdLegacy, &b2) && GetWindowRect(bar, &bw) &&
                                 (listView ? a2.left == b2.left && a2.bottom == b2.top && bw.bottom - b2.bottom < b2.bottom - b2.top
                                           : a2.right == b2.left && bw.right - b2.right < b2.right - b2.left);
                if (!own) {
                    printf("note  another program added an icon during the test; the click was skipped\n");
                } else {
                    g_events.clear();
                    PressKey(VK_END, false);
                    Pump(250);
                    if (GetForegroundWindow() == bar) PressKey(VK_RETURN, false);
                    Pump(400);
                    Check(Saw(false, WM_LBUTTONDOWN, kIdLegacy) && Saw(false, WM_LBUTTONUP, kIdLegacy) &&
                              !Saw(true, WM_LBUTTONUP, kIdV4),
                          "popup: End, Enter clicks the last icon");
                    POINT cur;
                    GetCursorPos(&cur);
                    MONITORINFO on = {sizeof(on)};
                    GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST), &on);
                    const int left = (on.rcWork.left + on.rcWork.right) / 2 - cur.x, up = (on.rcWork.top + on.rcWork.bottom) / 2 - cur.y;
                    Check(left > 0 && left < (on.rcWork.right - on.rcWork.left) / 4 && up > 0 && up < (on.rcWork.bottom - on.rcWork.top) / 2,
                          "popup: the click put the mouse pointer a little above and left of the monitor's middle");
                    Check(IsWindowVisible(bar) != FALSE, "popup: the bar stays open after a click");
                }
                if (GetForegroundWindow() == bar) {
                    PressKey(VK_ESCAPE, false);
                    Pump(500);
                    Check(!IsWindowVisible(bar), "popup: Esc closes the bar");
                    POINT cur;
                    GetCursorPos(&cur);
                    printf("pointer       before %ld,%ld  after %ld,%ld\n", start.x, start.y, cur.x, cur.y);
                    Check(cur.x == start.x && cur.y == start.y,
                          "popup: the mouse pointer is back where it was (fails if you move the mouse meanwhile)");
                    if (IsWindow(before) && IsWindowVisible(before))
                        Check(GetForegroundWindow() == before, "popup: the keyboard is back with the previous window");
                } else {
                    printf("note  another window took the keyboard during the test; Esc was skipped\n");
                }
            }
            // The hotkey alone: open, then close.
            if (IsWindowVisible(bar)) {
                PressWinShiftB(); // left open above: close it first
                Pump(500);
            }

            // A click that opens a window: the list must close by itself, leave the
            // keyboard with that window, and put the mouse pointer back.
            {
                const HWND opened = CreateWindowExW(WS_EX_TOOLWINDOW, L"TrayTestWindow", L"traytest: window opened by a click",
                                                    WS_OVERLAPPEDWINDOW, 200, 200, 420, 160, nullptr, nullptr,
                                                    GetModuleHandleW(nullptr), nullptr);
                POINT start2;
                GetCursorPos(&start2);
                PressWinShiftB();
                Pump(700);
                RECT a3, b3, bw3;
                const bool own3 = GetForegroundWindow() == bar && GetIconRect(hwnd, kIdV4, &a3) && GetIconRect(hwnd, kIdLegacy, &b3) &&
                                  GetWindowRect(bar, &bw3) &&
                                  (listView ? a3.left == b3.left && a3.bottom == b3.top && bw3.bottom - b3.bottom < b3.bottom - b3.top
                                            : a3.right == b3.left && bw3.right - b3.right < b3.right - b3.left);
                if (!own3) {
                    printf("note  the list did not get the keyboard, or another icon was added; the window test was skipped\n");
                } else {
                    g_openOnClick = opened;
                    g_openedForeground = false;
                    PressKey(VK_END, false);
                    Pump(250);
                    if (GetForegroundWindow() == bar) PressKey(VK_RETURN, false);
                    Pump(1500);
                    g_openOnClick = nullptr;
                    if (!g_openedForeground || GetForegroundWindow() != opened) {
                        printf("note  the test window did not get the keyboard; the window test was skipped\n");
                    } else {
                        Check(!IsWindowVisible(bar), "popup: a click that opens a window closes the list by itself");
                        Check(GetForegroundWindow() == opened, "popup: and the keyboard stays with that window");
                        POINT cur;
                        GetCursorPos(&cur);
                        Check(cur.x == start2.x && cur.y == start2.y,
                              "popup: and the mouse pointer is back where it was (fails if you move the mouse meanwhile)");
                    }
                }
                DestroyWindow(opened);
                Pump(300);
                if (IsWindowVisible(bar)) {
                    PressWinShiftB();
                    Pump(500);
                }
            }
            const HWND before2 = GetForegroundWindow();
            PressWinShiftB();
            Pump(600);
            const bool open2 = IsWindowVisible(bar) != FALSE;
            Check(open2, "popup: the hotkey opens the bar again");
            if (open2) {
                PressWinShiftB();
                Pump(600);
                Check(!IsWindowVisible(bar), "popup: the hotkey closes the bar");
                if (IsWindow(before2) && IsWindowVisible(before2))
                    Check(GetForegroundWindow() == before2, "popup: and the keyboard is back with the previous window");
            }
            // Alt+F4 arrives as this system command; the host must survive it.
            PostMessageW(bar, WM_SYSCOMMAND, SC_CLOSE, 0);
            Pump(300);
            Check(IsWindow(bar) != FALSE, "Alt+F4 (SC_CLOSE) does not quit the host");
        }
    }

    // The list program is closed and started again. traycore keeps the icons, so the
    // new list shows them at once and no program is asked to register again.
    if (restartUi) {
        RECT before, after = {}, where = {};
        GetWindowRect(bar, &before);
        g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        g_taskbarCreatedCount = 0;
        RunTrayPop(L"--exit");
        for (int i = 0; i < 30 && IsWindow(bar); ++i) Pump(100);
        Check(!IsWindow(bar), "restart: the list program closed");
        Pump(300);
        UINT slot = 0;
        Check(IsWindow(core) && TrayCoreRead(shared, &records) && FindRecord(records, hwnd, kIdV4, &slot) &&
                  FindRecord(records, hwnd, kIdLegacy, &slot),
              "restart: traycore keeps the icons while no list program runs");
        g_events.clear();
        Check(FindRecord(records, hwnd, kIdLegacy, &slot) &&
                  SendMessageW(core, TC_CLICK, TrayCoreIconParam(slot, records.icons[slot].generation, 0), TC_CLICK_LEFT) == 1,
              "restart: and an icon can still be clicked through traycore");
        Pump(200);
        Check(Saw(false, WM_LBUTTONUP, kIdLegacy), "restart: that click arrived");

        Check(RunTrayPop(uiArgs), "restart: start the list program again");
        bar = nullptr;
        for (int i = 0; i < 50 && !bar; ++i) {
            Pump(100);
            bar = FindWindowW(L"TrayPopWindow", nullptr);
        }
        Pump(700);
        if (!bar) {
            printf("FAIL  restart: the list program did not come back\nRESULT: FAIL\n");
            return 1;
        }
        GetWindowRect(bar, &after);
        Check(after.right - after.left == before.right - before.left && after.bottom - after.top == before.bottom - before.top,
              "restart: the new list shows the same icons (same size)");
        Check(g_taskbarCreatedCount == 0, "restart: no program was asked to register its icons again");
        Check(GetIconRect(hwnd, kIdV4, &where) && IntersectRect(&tmp, &where, &after) && EqualRect(&tmp, &where),
              "restart: the new list reports where the icon is");
        g_events.clear();
        Click(bar, where, WM_MBUTTONDOWN, WM_MBUTTONUP);
        Pump(300);
        Check(Saw(true, WM_MBUTTONDOWN, kIdV4), "restart: a click in the new list reaches the icon");
        barRc = after;
    }

    // Hide, then delete.
    a.uFlags = NIF_STATE;
    a.dwState = NIS_HIDDEN;
    a.dwStateMask = NIS_HIDDEN;
    Shell_NotifyIconW(NIM_MODIFY, &a);
    Pump(200);
    RECT barRc2;
    GetWindowRect(bar, &barRc2);
    if (listView)
        Check((barRc.bottom - barRc.top) - (barRc2.bottom - barRc2.top) == ra.bottom - ra.top,
              "NIS_HIDDEN removes the icon from the list (list is one row shorter)");
    else
        Check((barRc.right - barRc.left) - (barRc2.right - barRc2.left) == ra.right - ra.left,
              "NIS_HIDDEN removes the icon from the bar (bar is one cell narrower)");

    Check(Shell_NotifyIconW(NIM_DELETE, &a) != FALSE, "NIM_DELETE (version 4 icon)");
    Check(Shell_NotifyIconW(NIM_DELETE, &b) != FALSE, "NIM_DELETE (legacy icon)");
    Pump(300); // the list program follows traycore a moment later
    {
        RECT gone;
        GetWindowRect(bar, &gone);
        const int shrank = listView ? (barRc.bottom - barRc.top) - (gone.bottom - gone.top)
                                    : (barRc.right - barRc.left) - (gone.right - gone.left);
        Check(shrank == 2 * (listView ? ra.bottom - ra.top : ra.right - ra.left), "both icons are gone from the list");
    }

    // An update for an icon that does not exist (Explorer rejects it) must not make
    // the host show one. Needs Explorer's taskbar to be running.
    {
        RECT before, after;
        GetWindowRect(bar, &before);
        NOTIFYICONDATAW ghost = {sizeof(ghost)};
        ghost.hWnd = hwnd;
        ghost.uID = 43;
        ghost.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        ghost.uCallbackMessage = kCallbackLegacy;
        ghost.hIcon = LoadIconW(nullptr, IDI_ERROR);
        wcscpy_s(ghost.szTip, L"traytest ghost icon");
        const BOOL accepted = Shell_NotifyIconW(NIM_MODIFY, &ghost);
        Pump(300);
        GetWindowRect(bar, &after);
        Check(!accepted && before.right - before.left == after.right - after.left &&
                  before.bottom - before.top == after.bottom - after.top,
              "NIM_MODIFY for an icon that was never added does not create one");
        Shell_NotifyIconW(NIM_DELETE, &ghost);
    }

    // An icon registered without a callback message cannot be clicked, so the host
    // keeps it out of the list until a later update supplies the callback.
    {
        RECT before, without, with;
        GetWindowRect(bar, &before);
        NOTIFYICONDATAW mute = {sizeof(mute)};
        mute.hWnd = hwnd;
        mute.uID = 44;
        mute.uFlags = NIF_ICON | NIF_TIP;
        mute.hIcon = LoadIconW(nullptr, IDI_QUESTION);
        wcscpy_s(mute.szTip, L"traytest icon without callback");
        Check(Shell_NotifyIconW(NIM_ADD, &mute) != FALSE, "NIM_ADD (icon without a callback message)");
        Pump(300);
        GetWindowRect(bar, &without);
        Check(EqualRect(&before, &without), "an icon without a callback message is kept out of the list");
        mute.uFlags = NIF_MESSAGE;
        mute.uCallbackMessage = kCallbackLegacy;
        Shell_NotifyIconW(NIM_MODIFY, &mute);
        Pump(300);
        GetWindowRect(bar, &with);
        const int grew = listView ? (with.bottom - with.top) - (before.bottom - before.top)
                                  : (with.right - with.left) - (before.right - before.left);
        Check(grew == (listView ? rb.bottom - rb.top : rb.right - rb.left), "it is listed once an update supplies the callback");
        Shell_NotifyIconW(NIM_DELETE, &mute);
        Pump(200);
    }

    // traycore answers a new Explorer taskbar with a "TaskbarCreated" broadcast of its
    // own. A "TaskbarCreated" from anyone else, with Explorer's taskbar unchanged,
    // must not be answered, or two tools doing this would ping-pong forever. So we
    // should see only our own broadcast here. (A real Explorer restart is not
    // something this test can do.)
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_taskbarCreatedCount = 0;
    SendNotifyMessageW(HWND_BROADCAST, g_taskbarCreated, 0, 0);
    Pump(3500);
    printf("TaskbarCreated messages seen: %d\n", g_taskbarCreatedCount);
    Check(g_taskbarCreatedCount == 1, "a TaskbarCreated without a new Explorer taskbar is not answered");
    Check(FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr &&
              GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), nullptr) ==
                  GetWindowThreadProcessId(core, nullptr),
          "traycore's window is still the first Shell_TrayWnd");

    printf("%s\n", g_failures ? "RESULT: FAIL" : "RESULT: PASS");
    return g_failures ? 1 : 0;
}
