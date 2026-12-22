// ==WindhawkMod==
// @id              traycore-tap
// @name            TrayCore Tap
// @description     Passes a copy of every tray icon message and taskbar button call that Explorer gets to traycore (noexplorer)
// @version         0.1
// @author          JR
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lcomctl32 -lshlwapi
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# TrayCore Tap

For [noexplorer](https://github.com/joye-ramone/noexplorer)'s traycore, the
program that records the notification area's icons so that other programs can
show and click them.

Programs tell Explorer's taskbar about their tray icons, progress bars and
overlay icons. This mod watches Explorer's own taskbar window and passes a copy
of each of these messages to traycore, after Explorer has handled it. Explorer
gets every message as before, unchanged, and never waits for traycore: the copies
are sent from a thread of the mod's own.

The mod also keeps a list of the icons Explorer has. When traycore starts, or
starts again, it gets that list first, so it knows the icons of programs that
registered them before it ran.

Without traycore the mod does nothing but keep that list. Without this mod
traycore works on its own, the way it did before.
*/
// ==/WindhawkModReadme==

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <deque>
#include <vector>
#ifndef TAP_TEST
#include <windhawk_utils.h>
#endif

// ---------------------------------------------------------------------------
// Names and messages shared with traycore (traypop/traycore.h). Windhawk compiles
// the mod from this one file, so they are repeated here. The test program
// (taptest.cpp) gives other names, so it runs next to the real ones.
// ---------------------------------------------------------------------------

#ifndef TAP_SUFFIX
#define TAP_SUFFIX L""
#endif
#define TAP_TRAY_CLASS L"Shell_TrayWnd" TAP_SUFFIX // Explorer's taskbar window
#define TAP_BAND_PROP  L"TaskbandHWND" TAP_SUFFIX  // its property: the window that takes the taskbar button calls
#define TAP_CORE_CLASS L"TrayCore" TAP_SUFFIX      // traycore's command window
#define TAP_CLASS      L"TrayCoreTap" TAP_SUFFIX   // the mod's own window

static const UINT kTcTapReady = WM_APP + 7;   // to traycore, posted: wParam = the mod's window
static const UINT kTapHello = WM_APP + 1;     // from traycore, posted: wParam = traycore's window
static const DWORD kTapTray = 0x54415031;     // WM_COPYDATA dwData: TapTray + the tray message
static const DWORD kTapBand = 0x54415032;     // WM_COPYDATA dwData: TapBand

struct TapTray {
    UINT32 explorerResult; // what Explorer returned for the message
    UINT32 replay;         // 1: part of the list sent after kTapHello
};

struct TapBand {
    UINT32 msg;
    UINT32 hwnd;
    UINT64 value;
    WCHAR text[64];
};

// What shell32 sends to the taskbar for Shell_NotifyIcon (WM_COPYDATA, dwData 1).
// Handles are 32 bits wide here, for 32-bit and 64-bit senders alike.
struct WireNotifyIconData {
    DWORD cbSize;
    DWORD hWnd;
    UINT uID;
    UINT uFlags;
    UINT uCallbackMessage;
    DWORD hIcon;
    WCHAR szTip[128];
    DWORD dwState;
    DWORD dwStateMask;
    WCHAR szInfo[256];
    UINT uVersion;
    WCHAR szInfoTitle[64];
    DWORD dwInfoFlags;
    GUID guidItem;
    DWORD hBalloonIcon;
};
static_assert(sizeof(WireNotifyIconData) == 956, "unexpected NOTIFYICONDATA wire size");

struct WireTrayData {
    DWORD dwSignature;
    DWORD dwMessage;
    WireNotifyIconData nid;
};
static const DWORD kTraySignature = 0x34753423;

// The taskbar button calls of ITaskbarList3, as private messages to the window the
// taskbar names in TAP_BAND_PROP (see traycore.cpp). wParam is the program's window.
static const UINT kBandProgressValue = WM_USER + 64; // lParam = 0 .. 65535
static const UINT kBandProgressState = WM_USER + 65; // lParam = TBPF_*
static const UINT kBandOverlayIcon = WM_USER + 79;   // lParam = the sender's icon, alive during the call
static const UINT kBandOverlayText = WM_USER + 85;   // lParam = shared text, alive during the call

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct Icon { // one icon Explorer has, in the form of the NIM_ADD that would make it again
    WireNotifyIconData nid; // uFlags: every part ever given
    UINT version;           // NIM_SETVERSION; 0 = never given
    HICON icon;             // our copy, or null
};

struct Item { // one message waiting to be sent to traycore
    DWORD kind;      // kTapTray or kTapBand
    DWORD size;
    BYTE data[sizeof(TapTray) + sizeof(WireTrayData)];
    HICON icon;      // our copy of the icon named in data, destroyed once sent
};

static const size_t kMaxIcons = 256;
static const size_t kMaxQueue = 512;

static SRWLOCK g_lock = SRWLOCK_INIT; // guards everything down to g_lost
static std::vector<Icon> g_icons;
static std::deque<Item> g_queue;
static HWND g_core;  // traycore's window, once it said hello
static bool g_lost;  // messages were dropped: send the whole list again before anything else

static HWND g_tray, g_band;           // the subclassed windows of Explorer
static HWND g_tapWnd;                 // the mod's window, in its own thread
static HANDLE g_thread, g_wake, g_stop;

struct Locked {
    Locked() { AcquireSRWLockExclusive(&g_lock); }
    ~Locked() { ReleaseSRWLockExclusive(&g_lock); }
};

static HICON IconFromWire(DWORD h) { return (HICON)(LONG_PTR)(LONG)h; }
static DWORD IconToWire(HICON h) { return (DWORD)(ULONG_PTR)h; }
static HWND HandleFromWire(DWORD h) { return (HWND)(LONG_PTR)(LONG)h; }

// Call with g_lock held.
static void ClearQueue() {
    for (Item& item : g_queue)
        if (item.icon) DestroyIcon(item.icon);
    g_queue.clear();
}

// Call with g_lock held. Takes the icon (may be null).
static void Enqueue(DWORD kind, const void* data, DWORD size, HICON icon) {
    if (!g_core || g_lost) {
        if (icon) DestroyIcon(icon);
        return;
    }
    if (g_queue.size() >= kMaxQueue) { // traycore does not keep up: start again from the list
        ClearQueue();
        g_lost = true;
        if (icon) DestroyIcon(icon);
        return;
    }
    Item item;
    item.kind = kind;
    item.size = size;
    memcpy(item.data, data, size);
    item.icon = icon;
    g_queue.push_back(item);
    SetEvent(g_wake);
}

// ---------------------------------------------------------------------------
// In Explorer's thread: what the taskbar gets
// ---------------------------------------------------------------------------

static int FindIcon(const WireNotifyIconData& nid) {
    const bool byGuid = (nid.uFlags & NIF_GUID) != 0;
    for (size_t i = 0; i < g_icons.size(); ++i) {
        const WireNotifyIconData& have = g_icons[i].nid;
        if (byGuid) {
            if ((have.uFlags & NIF_GUID) && IsEqualGUID(have.guidItem, nid.guidItem)) return (int)i;
        } else if (!(have.uFlags & NIF_GUID) && have.hWnd == nid.hWnd && have.uID == nid.uID) {
            return (int)i;
        }
    }
    return -1;
}

// After Explorer handled the message: the sender is still waiting, so its icon exists.
static void OnTrayMessage(const WireTrayData& d, LRESULT explorerResult) {
    const WireNotifyIconData& nid = d.nid;
    Locked lock;
    int i = FindIcon(nid);
    switch (d.dwMessage) {
    case NIM_ADD:
    case NIM_MODIFY: {
        // A NIM_ADD that Explorer refused is kept too: Explorer refuses the second
        // add of an icon it has, which programs send after "TaskbarCreated". A
        // NIM_MODIFY it accepted for an icon we never saw is one from before the mod.
        if (i < 0) {
            if ((d.dwMessage == NIM_MODIFY && !explorerResult) || !IsWindow(HandleFromWire(nid.hWnd))) break;
            if (g_icons.size() >= kMaxIcons) break;
            Icon fresh = {};
            fresh.nid.cbSize = sizeof(WireNotifyIconData);
            fresh.nid.hWnd = nid.hWnd;
            fresh.nid.uID = nid.uID;
            g_icons.push_back(fresh);
            i = (int)g_icons.size() - 1;
        }
        Icon& e = g_icons[i];
        const UINT given = nid.uFlags;
        e.nid.uFlags |= given & (NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_STATE | NIF_GUID);
        if (given & NIF_MESSAGE) e.nid.uCallbackMessage = nid.uCallbackMessage;
        if (given & NIF_ICON) {
            if (e.icon) DestroyIcon(e.icon);
            const HICON src = IconFromWire(nid.hIcon);
            e.icon = src ? CopyIcon(src) : nullptr;
        }
        if (given & NIF_TIP) {
            memcpy(e.nid.szTip, nid.szTip, sizeof(e.nid.szTip));
            e.nid.szTip[ARRAYSIZE(e.nid.szTip) - 1] = 0;
            e.nid.uFlags = (given & NIF_SHOWTIP) ? (e.nid.uFlags | NIF_SHOWTIP) : (e.nid.uFlags & ~NIF_SHOWTIP);
        }
        if (given & NIF_STATE) {
            e.nid.dwState = (e.nid.dwState & ~nid.dwStateMask) | (nid.dwState & nid.dwStateMask);
            e.nid.dwStateMask |= nid.dwStateMask;
        }
        if (given & NIF_GUID) e.nid.guidItem = nid.guidItem;
        break;
    }
    case NIM_DELETE:
        if (i >= 0) {
            if (g_icons[i].icon) DestroyIcon(g_icons[i].icon);
            g_icons.erase(g_icons.begin() + i);
        }
        break;
    case NIM_SETVERSION:
        if (i >= 0) g_icons[i].version = nid.uVersion;
        break;
    }

    if (!g_core || g_lost) return;
    BYTE buf[sizeof(TapTray) + sizeof(WireTrayData)];
    TapTray head = {(UINT32)explorerResult, 0};
    WireTrayData copy = d;
    HICON icon = nullptr;
    if ((nid.uFlags & NIF_ICON) && nid.hIcon) {
        icon = CopyIcon(IconFromWire(nid.hIcon));
        copy.nid.hIcon = IconToWire(icon);
    }
    copy.nid.hBalloonIcon = 0;
    memcpy(buf, &head, sizeof(head));
    memcpy(buf + sizeof(head), &copy, sizeof(copy));
    Enqueue(kTapTray, buf, sizeof(buf), icon);
}

static LRESULT CALLBACK TraySubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, DWORD_PTR) {
    if (msg == WM_COPYDATA && lp) {
        const COPYDATASTRUCT* cds = (const COPYDATASTRUCT*)lp;
        if (cds->dwData == 1 && cds->lpData && cds->cbData >= sizeof(DWORD) * 2 + 24) {
            WireTrayData d = {};
            memcpy(&d, cds->lpData, cds->cbData < sizeof(d) ? cds->cbData : sizeof(d));
            const LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
            if (d.dwSignature == kTraySignature) OnTrayMessage(d, result);
            return result;
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// Before Explorer handles the call: its icon and text are still there.
static LRESULT CALLBACK BandSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, DWORD_PTR) {
    if (msg == kBandProgressValue || msg == kBandProgressState || msg == kBandOverlayIcon || msg == kBandOverlayText) {
        Locked lock;
        if (g_core && !g_lost) {
            TapBand call = {};
            call.msg = msg;
            call.hwnd = (UINT32)(ULONG_PTR)wp;
            call.value = (UINT64)lp;
            HICON icon = nullptr;
            if (msg == kBandOverlayIcon && lp) {
                icon = CopyIcon((HICON)lp);
                call.value = (UINT64)(ULONG_PTR)icon;
            } else if (msg == kBandOverlayText && lp) {
                if (void* text = SHLockShared((HANDLE)lp, GetCurrentProcessId())) {
                    lstrcpynW(call.text, (const WCHAR*)text, ARRAYSIZE(call.text));
                    SHUnlockShared(text);
                }
            }
            Enqueue(kTapBand, &call, sizeof(call), icon);
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Finding Explorer's windows
// ---------------------------------------------------------------------------

static bool IsOwnTray(HWND hwnd) {
    DWORD pid = 0;
    WCHAR cls[64];
    return hwnd && GetWindowThreadProcessId(hwnd, &pid) && pid == GetCurrentProcessId() &&
           GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) && wcscmp(cls, TAP_TRAY_CLASS) == 0;
}

static BOOL CALLBACK FindOwnTrayProc(HWND hwnd, LPARAM lp) {
    if (!IsOwnTray(hwnd)) return TRUE;
    *(HWND*)lp = hwnd;
    return FALSE;
}

static HWND FindOwnTray() {
    HWND found = nullptr;
    EnumWindows(FindOwnTrayProc, (LPARAM)&found);
    return found;
}

static void WatchTray(HWND tray) {
    if (!tray || tray == g_tray) return;
    if (!WindhawkUtils::SetWindowSubclassFromAnyThread(tray, TraySubclassProc, 0)) {
        Wh_Log(L"could not watch the taskbar window %p", tray);
        return;
    }
    g_tray = tray;
    Wh_Log(L"watching the taskbar window %p", tray);
}

// The taskbar names the window for the button calls some time after it is made.
// Called from the mod's thread.
static void WatchBand() {
    if (g_tray && !IsWindow(g_tray)) g_tray = nullptr;
    if (!g_tray) WatchTray(FindOwnTray()); // also a taskbar made again
    const HWND band = g_tray ? (HWND)GetPropW(g_tray, TAP_BAND_PROP) : nullptr;
    if (!band || band == g_band || !IsWindow(band)) return;
    if (g_band && IsWindow(g_band)) WindhawkUtils::RemoveWindowSubclassFromAnyThread(g_band, BandSubclassProc);
    g_band = nullptr;
    if (WindhawkUtils::SetWindowSubclassFromAnyThread(band, BandSubclassProc, 0)) {
        g_band = band;
        Wh_Log(L"watching the taskbar button window %p", band);
    }
}

// ---------------------------------------------------------------------------
// The mod's thread: sends to traycore
// ---------------------------------------------------------------------------

// False when traycore did not take it.
static bool Send(HWND core, const Item& item) {
    COPYDATASTRUCT cds = {item.kind, item.size, (void*)item.data};
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(core, WM_COPYDATA, (WPARAM)g_tapWnd, (LPARAM)&cds, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
                               2000, &result) != 0;
}

static void Failed(HWND core) {
    Locked lock;
    ClearQueue();
    if (g_core != core) return;
    if (IsWindow(core)) {
        g_lost = true; // try again with the whole list (timer)
    } else {
        g_core = nullptr; // traycore ended; a new one says hello
        g_lost = false;
    }
}

// Sends the whole list, then what changes. Messages from Explorer's thread are
// queued from the moment the list is taken, so nothing falls in between.
static void SendList(HWND core) {
    std::vector<Item> list;
    {
        Locked lock;
        ClearQueue();
        g_core = core;
        g_lost = false;
        for (const Icon& e : g_icons) {
            if (!IsWindow(HandleFromWire(e.nid.hWnd))) continue;
            Item item = {kTapTray, sizeof(TapTray) + sizeof(WireTrayData)};
            TapTray head = {1, 1};
            WireTrayData d = {kTraySignature, NIM_ADD, e.nid};
            item.icon = e.icon ? CopyIcon(e.icon) : nullptr;
            d.nid.hIcon = IconToWire(item.icon);
            if (!item.icon) d.nid.uFlags &= ~NIF_ICON;
            memcpy(item.data, &head, sizeof(head));
            memcpy(item.data + sizeof(head), &d, sizeof(d));
            list.push_back(item);
            if (e.version) {
                Item ver = item;
                ver.icon = nullptr;
                d.dwMessage = NIM_SETVERSION;
                d.nid.uFlags &= NIF_GUID;
                d.nid.hIcon = 0;
                d.nid.uVersion = e.version;
                memcpy(ver.data + sizeof(head), &d, sizeof(d));
                list.push_back(ver);
            }
        }
    }
    bool ok = true;
    for (const Item& item : list) {
        if (ok && !Send(core, item)) ok = false;
        if (item.icon) DestroyIcon(item.icon);
    }
    if (!ok) Failed(core);
    Wh_Log(L"sent the list of %u messages to traycore %p%s", (UINT)list.size(), core, ok ? L"" : L": it did not take them");
}

static void SendQueued() {
    for (;;) {
        Item item;
        HWND core;
        {
            Locked lock;
            if (g_queue.empty()) return;
            item = g_queue.front();
            g_queue.pop_front();
            core = g_core;
        }
        const bool ok = core && Send(core, item);
        if (item.icon) DestroyIcon(item.icon);
        if (!ok && core) {
            Failed(core);
            Wh_Log(L"traycore %p did not take a message: %s", core, IsWindow(core) ? L"it gets the whole list again" : L"it has ended");
            return;
        }
    }
}

static LRESULT CALLBACK TapWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kTapHello) {
        const HWND core = (HWND)wp;
        WCHAR cls[64];
        if (IsWindow(core) && GetClassNameW(core, cls, ARRAYSIZE(cls)) && wcscmp(cls, TAP_CORE_CLASS) == 0) SendList(core);
        return 0;
    }
    if (msg == WM_TIMER) {
        WatchBand();
        HWND retry = nullptr;
        {
            Locked lock;
            if (g_core && g_lost) retry = g_core;
        }
        if (retry) SendList(retry);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static DWORD WINAPI TapThread(void*) {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = TapWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = TAP_CLASS;
    RegisterClassW(&wc);
    g_tapWnd = CreateWindowExW(0, TAP_CLASS, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!g_tapWnd) {
        Wh_Log(L"could not make the mod's window");
        return 0;
    }
    SetTimer(g_tapWnd, 1, 1000, nullptr);
    if (HWND core = FindWindowW(TAP_CORE_CLASS, nullptr)) PostMessageW(core, kTcTapReady, (WPARAM)g_tapWnd, 0);

    const HANDLE events[] = {g_wake, g_stop};
    for (;;) {
        const DWORD wait = MsgWaitForMultipleObjects(2, events, FALSE, INFINITE, QS_ALLINPUT);
        if (wait == WAIT_OBJECT_0 + 1 || wait == WAIT_FAILED) break;
        if (wait == WAIT_OBJECT_0) SendQueued();
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    DestroyWindow(g_tapWnd);
    g_tapWnd = nullptr;
    UnregisterClassW(TAP_CLASS, wc.hInstance);
    return 0;
}

// ---------------------------------------------------------------------------
// The taskbar being made: watched from its first message on
// ---------------------------------------------------------------------------

static void OnWindowCreated(HWND hwnd) {
    if (!hwnd || (g_tray && IsWindow(g_tray)) || !IsOwnTray(hwnd)) return;
    g_tray = nullptr;
    WatchTray(hwnd);
}

using CreateWindowExW_t = decltype(&CreateWindowExW);
static CreateWindowExW_t CreateWindowExW_Original;
static HWND WINAPI CreateWindowExW_Hook(DWORD exStyle, LPCWSTR cls, LPCWSTR name, DWORD style, int x, int y, int w,
                                        int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    const HWND hwnd = CreateWindowExW_Original(exStyle, cls, name, style, x, y, w, h, parent, menu, inst, param);
    if (!parent) OnWindowCreated(hwnd);
    return hwnd;
}

using CreateWindowInBand_t = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE,
                                           LPVOID, DWORD);
static CreateWindowInBand_t CreateWindowInBand_Original;
static HWND WINAPI CreateWindowInBand_Hook(DWORD exStyle, LPCWSTR cls, LPCWSTR name, DWORD style, int x, int y, int w,
                                           int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param, DWORD band) {
    const HWND hwnd =
        CreateWindowInBand_Original(exStyle, cls, name, style, x, y, w, h, parent, menu, inst, param, band);
    if (!parent) OnWindowCreated(hwnd);
    return hwnd;
}

using CreateWindowInBandEx_t = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU,
                                             HINSTANCE, LPVOID, DWORD, DWORD);
static CreateWindowInBandEx_t CreateWindowInBandEx_Original;
static HWND WINAPI CreateWindowInBandEx_Hook(DWORD exStyle, LPCWSTR cls, LPCWSTR name, DWORD style, int x, int y,
                                             int w, int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param,
                                             DWORD band, DWORD typeFlags) {
    const HWND hwnd = CreateWindowInBandEx_Original(exStyle, cls, name, style, x, y, w, h, parent, menu, inst, param,
                                                    band, typeFlags);
    if (!parent) OnWindowCreated(hwnd);
    return hwnd;
}

// ---------------------------------------------------------------------------
// Windhawk
// ---------------------------------------------------------------------------

BOOL Wh_ModInit() {
    Wh_SetFunctionHook((void*)CreateWindowExW, (void*)CreateWindowExW_Hook, (void**)&CreateWindowExW_Original);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        if (void* f = (void*)GetProcAddress(user32, "CreateWindowInBand"))
            Wh_SetFunctionHook(f, (void*)CreateWindowInBand_Hook, (void**)&CreateWindowInBand_Original);
        if (void* f = (void*)GetProcAddress(user32, "CreateWindowInBandEx"))
            Wh_SetFunctionHook(f, (void*)CreateWindowInBandEx_Hook, (void**)&CreateWindowInBandEx_Original);
    }
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_wake || !g_stop) return FALSE;
    g_thread = CreateThread(nullptr, 0, TapThread, nullptr, 0, nullptr); // not waited for here
    return g_thread != nullptr;
}

// The taskbar may already be there: the mod was switched on in a running Explorer.
void Wh_ModAfterInit() {
    if (!g_tray) WatchTray(FindOwnTray());
}

void Wh_ModUninit() {
    if (g_band && IsWindow(g_band)) WindhawkUtils::RemoveWindowSubclassFromAnyThread(g_band, BandSubclassProc);
    if (g_tray && IsWindow(g_tray)) WindhawkUtils::RemoveWindowSubclassFromAnyThread(g_tray, TraySubclassProc);
    g_band = g_tray = nullptr;
    if (g_thread) {
        SetEvent(g_stop);
        // At most one message to traycore is under way (2 s). A thread still running
        // after that would run code that is about to be unloaded, so wait for it,
        // taking messages it sends to this thread meanwhile (subclassing a window).
        MSG m;
        while (MsgWaitForMultipleObjects(1, &g_thread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1)
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    Locked lock;
    ClearQueue();
    g_core = nullptr;
    for (Icon& e : g_icons)
        if (e.icon) DestroyIcon(e.icon);
    g_icons.clear();
    if (g_wake) CloseHandle(g_wake);
    if (g_stop) CloseHandle(g_stop);
    g_wake = g_stop = nullptr;
}
