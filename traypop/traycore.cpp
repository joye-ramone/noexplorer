// traycore.cpp - the tray icon recorder. traycore.h says how other programs use it.
//
// How it works
//   Shell_NotifyIcon() in every program looks up the taskbar with
//   FindWindow("Shell_TrayWnd") and sends it WM_COPYDATA. This program creates a
//   hidden window of that class, keeps it first in the z-order so it is the one
//   that gets found, records every icon in shared memory, and forwards each
//   message to the real Explorer taskbar so Explorer stays in sync.
//
//   Programs reach the taskbar's buttons the same way (ITaskbarList3: progress
//   bars, overlay icons). Those calls are recorded and passed on too; see
//   "Taskbar button extras" below.
//
//   It shows nothing and has no settings. It is meant to start at logon and run
//   until logoff, so that the records are complete; programs that display the
//   icons (traypop.exe) can come and go.
//
// Usage
//   traycore.exe [--log FILE] [--no-broadcast]
//   traycore.exe --exit        close the running instance
//
//   Right after logon it waits until Explorer's taskbar has been there for some
//   seconds (see WaitForTaskbar). Then it asks every running program to register
//   its icons again ("TaskbarCreated"); --no-broadcast leaves that out.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "traycore.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

// ---------------------------------------------------------------------------
// Wire format of the WM_COPYDATA payloads sent by shell32. Handles are always
// 32 bits wide here, for 32-bit and 64-bit senders alike.
// ---------------------------------------------------------------------------

struct WireNotifyIconData {
    DWORD cbSize;
    DWORD hWnd;
    UINT  uID;
    UINT  uFlags;
    UINT  uCallbackMessage;
    DWORD hIcon;
    WCHAR szTip[128];
    DWORD dwState;
    DWORD dwStateMask;
    WCHAR szInfo[256];
    UINT  uVersion; // union with uTimeout
    WCHAR szInfoTitle[64];
    DWORD dwInfoFlags;
    GUID  guidItem;
    DWORD hBalloonIcon;
};
static_assert(sizeof(WireNotifyIconData) == 956, "unexpected NOTIFYICONDATA wire size");

struct WireTrayData { // COPYDATASTRUCT::dwData == 1
    DWORD dwSignature; // kTraySignature
    DWORD dwMessage;   // NIM_*
    WireNotifyIconData nid;
};

struct WireIconIdentifier { // COPYDATASTRUCT::dwData == 3 (Shell_NotifyIconGetRect)
    DWORD dwSignature;
    DWORD dwMessage; // 1 = asks for the top-left corner, 2 = asks for the size
    DWORD cbSize;
    DWORD dwPadding;
    DWORD hWnd;
    UINT  uID;
    GUID  guidItem;
};

static const DWORD kTraySignature = 0x34753423;
static const wchar_t kSpyClass[] = L"Shell_TrayWnd";
static const wchar_t kNotifyClass[] = L"TrayNotifyWnd";
static const wchar_t kBandClass[] = L"TrayCoreBand";
static const wchar_t kBandProp[] = L"TaskbandHWND"; // window property of the taskbar: where ITaskbarList3 sends its calls
enum { kTimerHousekeeping = 1, kTimerRebroadcast = 2 };
static const ULONGLONG kExplorerAgeMs = 10000; // how old Explorer must be before our window of its taskbar's class may exist
static const ULONGLONG kWaitMs = 60000;        // how long that is waited for at most: there may be no Explorer

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct Display { // where a display program draws an icon (TC_SETRECT)
    bool displayed;
    POINT at;
};

static HWND g_spy, g_cmd;         // the fake taskbar, and the window that takes the TC_* commands
static HWND g_band;               // the window our taskbar names for the taskbar button calls
static HANDLE g_mapping, g_tasksMapping;
static TrayCoreData* g_data;      // the shared records; this program is the only writer
static TrayCoreTasks* g_tasks;    // the shared taskbar button extras; same rule
static Display g_display[TRAYCORE_SLOTS];
static SIZE g_displaySize;        // TC_SETSIZE
static std::vector<HWND> g_subscribers;
static UINT g_order;              // registration counter
static UINT g_msgTaskbarCreated, g_msgChanged;
static HWND g_realTray;      // Explorer's taskbar window, cached by FindRealTray()
static HWND g_announcedTray; // the Explorer taskbar we last asked programs to re-register for
static bool g_broadcast = true;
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

static HWND HandleFromWire(DWORD h) { return (HWND)(LONG_PTR)(LONG)h; }
static HICON IconFromWire(DWORD h) { return (HICON)(LONG_PTR)(LONG)h; }

// Copies text that may lack its terminator into a fixed field that always has one.
template <size_t N, size_t M> static void CopyBounded(WCHAR (&to)[N], const WCHAR (&from)[M]) {
    size_t n = 0;
    while (n < M && n < N - 1 && from[n]) {
        to[n] = from[n];
        ++n;
    }
    for (; n < N; ++n) to[n] = 0;
}

// ---------------------------------------------------------------------------
// The shared records
// ---------------------------------------------------------------------------

static void ForgetDisplay() {
    ZeroMemory(g_display, sizeof(g_display));
    g_displaySize = {};
}

// Drops subscribers whose window is gone. What the last display program told us
// about its layout goes with it.
static bool HaveSubscribers() {
    if (g_subscribers.empty()) return false;
    for (size_t i = g_subscribers.size(); i-- > 0;)
        if (!IsWindow(g_subscribers[i])) g_subscribers.erase(g_subscribers.begin() + i);
    if (g_subscribers.empty()) ForgetDisplay();
    return !g_subscribers.empty();
}

// Every change to *g_data happens between these two. Readers see an odd sequence
// while it is going on and try again; afterwards the subscribers are told.
static void BeginWrite() { InterlockedIncrement(&g_data->sequence); }
static void EndWrite() {
    const LONG sequence = InterlockedIncrement(&g_data->sequence);
    if (HaveSubscribers())
        for (HWND subscriber : g_subscribers) PostMessageW(subscriber, g_msgChanged, (WPARAM)sequence, 0);
}

static int FindSlot(DWORD hwnd, UINT id, const GUID* guid) {
    for (UINT i = 0; i < TRAYCORE_SLOTS; ++i) {
        const TrayCoreIcon& ic = g_data->icons[i];
        if (!ic.used) continue;
        if (guid) {
            if ((ic.flags & TRAYCORE_HASGUID) && IsEqualGUID(ic.guid, *guid)) return (int)i;
        } else if (!(ic.flags & TRAYCORE_HASGUID) && ic.hwnd == hwnd && ic.id == id) {
            return (int)i;
        }
    }
    return -1;
}

// Call between BeginWrite() and EndWrite().
static void FreeSlot(int slot) {
    TrayCoreIcon& ic = g_data->icons[slot];
    const HICON icon = IconFromWire(ic.hicon);
    ic.used = 0;
    ic.hicon = 0;
    if (icon) DestroyIcon(icon);
    g_display[slot] = {};
}

static ULONGLONG g_nameTried[TRAYCORE_SLOTS]; // per slot: when its program name was last looked for in vain

// Process id and file name ("ShareX.exe") of the program that owns a window.
static void OwnerOf(HWND hwnd, TrayCoreIcon* ic) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    ic->pid = pid;
    ic->exe[0] = 0;
    if (!pid) return;
    if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH];
        DWORD len = ARRAYSIZE(path);
        if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
            const wchar_t* slash = wcsrchr(path, L'\\');
            wcsncpy_s(ic->exe, slash ? slash + 1 : path, _TRUNCATE);
        }
        CloseHandle(proc);
    }
    if (ic->exe[0]) return;
    // A process of another account (a service's helper that runs as SYSTEM in the
    // user's session) cannot be opened. The system's process list still has its
    // file name, and reading that list needs no access to the process.
    const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry = {sizeof(entry)};
    for (BOOL more = Process32FirstW(list, &entry); more; more = Process32NextW(list, &entry)) {
        if (entry.th32ProcessID == pid) {
            wcsncpy_s(ic->exe, entry.szExeFile, _TRUNCATE);
            break;
        }
    }
    CloseHandle(list);
}

// Returns TRUE when the message was accepted, like the real tray does.
// explorerHasIt: Explorer accepted this same message, or there is no Explorer tray.
static BOOL OnTrayMessage(DWORD msg, const WireNotifyIconData& nid, bool explorerHasIt) {
    const HWND hwnd = HandleFromWire(nid.hWnd);
    const GUID* guid = (nid.uFlags & NIF_GUID) ? &nid.guidItem : nullptr;
    int slot = FindSlot(nid.hWnd, nid.uID, guid);

    switch (msg) {
    case NIM_ADD:
    case NIM_MODIFY: {
        // NIM_MODIFY for an icon we never saw being added is treated as an add. That
        // picks up icons of programs that were already running and that do not
        // re-register when "TaskbarCreated" is broadcast. Explorer knows whether the
        // icon really exists: when it rejects the modify, there is nothing to pick up.
        TrayCoreIcon ic = {};
        const bool isNew = slot < 0;
        if (isNew) {
            if (!IsWindow(hwnd)) return FALSE;
            if (msg == NIM_MODIFY) {
                if (!explorerHasIt) return FALSE;
                Log(L"picked up an icon that was never re-registered (hwnd=%p id=%u)", hwnd, nid.uID);
            }
            for (slot = 0; slot < (int)TRAYCORE_SLOTS && g_data->icons[slot].used; ++slot) {}
            if (slot == (int)TRAYCORE_SLOTS) {
                Log(L"all %u slots are in use, icon not recorded (hwnd=%p id=%u)", TRAYCORE_SLOTS, hwnd, nid.uID);
                return FALSE;
            }
            ic.used = 1;
            ic.generation = g_data->icons[slot].generation + 1;
            ic.order = ++g_order;
        } else {
            ic = g_data->icons[slot];
        }
        // A program name that could not be found is looked for again now and then,
        // not on every update: a meter icon updates several times a second.
        const ULONGLONG now = GetTickCount64();
        if (isNew || ic.hwnd != nid.hWnd || (!ic.exe[0] && now - g_nameTried[slot] > 10000)) {
            OwnerOf(hwnd, &ic);
            g_nameTried[slot] = ic.exe[0] ? 0 : now;
        }
        ic.hwnd = nid.hWnd;
        ic.id = nid.uID;
        if (guid) {
            ic.guid = *guid;
            ic.flags |= TRAYCORE_HASGUID;
        }
        if (nid.uFlags & NIF_MESSAGE) ic.callbackMsg = nid.uCallbackMessage;
        HICON replaced = nullptr;
        if (nid.uFlags & NIF_ICON) {
            // The sender may destroy its icon as soon as Shell_NotifyIcon returns, so copy it now.
            const HICON src = IconFromWire(nid.hIcon);
            replaced = IconFromWire(ic.hicon);
            ic.hicon = (UINT32)(ULONG_PTR)(src ? CopyIcon(src) : nullptr);
        }
        if (nid.uFlags & NIF_TIP) {
            CopyBounded(ic.tip, nid.szTip);
            ic.flags = (nid.uFlags & NIF_SHOWTIP) ? (ic.flags | TRAYCORE_SHOWTIP) : (ic.flags & ~TRAYCORE_SHOWTIP);
        }
        if ((nid.uFlags & NIF_STATE) && (nid.dwStateMask & NIS_HIDDEN))
            ic.flags = (nid.dwState & NIS_HIDDEN) ? (ic.flags | TRAYCORE_HIDDEN) : (ic.flags & ~TRAYCORE_HIDDEN);

        if (isNew) g_display[slot] = {};
        BeginWrite();
        g_data->icons[slot] = ic;
        EndWrite();
        if (replaced) DestroyIcon(replaced); // after the new handle is published
        if (isNew && !ic.callbackMsg)
            Log(L"slot %d has no callback message yet: it cannot be clicked (hwnd=%p id=%u %s)", slot, hwnd, nid.uID, ic.exe);
        return TRUE;
    }
    case NIM_DELETE:
        if (slot < 0) return FALSE;
        BeginWrite();
        FreeSlot(slot);
        EndWrite();
        return TRUE;
    case NIM_SETVERSION:
        if (slot < 0) return FALSE;
        BeginWrite();
        g_data->icons[slot].version = nid.uVersion;
        EndWrite();
        return TRUE;
    case NIM_SETFOCUS:
        return TRUE;
    }
    return FALSE;
}

// A program that ends without removing its icon leaves a record behind.
static void PruneDeadIcons() {
    bool writing = false;
    for (int slot = 0; slot < (int)TRAYCORE_SLOTS; ++slot) {
        const TrayCoreIcon& ic = g_data->icons[slot];
        if (!ic.used || IsWindow(HandleFromWire(ic.hwnd))) continue;
        Log(L"prune dead icon slot=%d hwnd=%08X id=%u", slot, ic.hwnd, ic.id);
        if (!writing) BeginWrite();
        writing = true;
        FreeSlot(slot);
    }
    if (writing) EndWrite();
}

// ---------------------------------------------------------------------------
// Sending side: tell the owning program about input on its icon
// ---------------------------------------------------------------------------

static bool Notify(const TrayCoreIcon& ic, UINT event, POINT screenPt) {
    const HWND hwnd = HandleFromWire(ic.hwnd);
    if (!ic.callbackMsg || !IsWindow(hwnd)) return false;
    WPARAM wp;
    LPARAM lp;
    if (ic.version >= NOTIFYICON_VERSION_4) {
        wp = MAKEWPARAM(screenPt.x, screenPt.y);
        lp = MAKELPARAM(event, ic.id);
    } else {
        wp = ic.id;
        lp = event;
    }
    SendNotifyMessageW(hwnd, ic.callbackMsg, wp, lp);
    return true;
}

// One input event, plus what the taskbar adds to it for newer icons.
static bool SendEvent(const TrayCoreIcon& ic, UINT event, POINT screenPt) {
    if (!Notify(ic, event, screenPt)) return false;
    if (ic.version >= NOTIFYICON_VERSION) {
        if (event == WM_LBUTTONUP) Notify(ic, NIN_SELECT, screenPt);
        if (event == WM_RBUTTONUP) Notify(ic, WM_CONTEXTMENU, screenPt);
    }
    return true;
}

// The icon a command names (see TrayCoreIconParam), or -1 when it no longer exists.
static int SlotFromParam(WPARAM wp) {
    const UINT slot = (UINT)(wp & 0xFFFF), generation = (UINT)((wp >> 16) & 0xFFFF);
    if (slot >= TRAYCORE_SLOTS) return -1;
    const TrayCoreIcon& ic = g_data->icons[slot];
    return ic.used && (ic.generation & 0xFFFF) == generation ? (int)slot : -1;
}

static LRESULT OnClick(WPARAM wp, LPARAM kind) {
    const int slot = SlotFromParam(wp);
    if (slot < 0) return 0;
    const TrayCoreIcon ic = g_data->icons[slot];
    POINT pt;
    GetCursorPos(&pt);
    Log(L"click %d -> slot %d hwnd=%08X id=%u ver=%u \"%s\"", (int)kind, slot, ic.hwnd, ic.id, ic.version, ic.tip);
    switch (kind) {
    case TC_CLICK_LEFT:
        return SendEvent(ic, WM_LBUTTONDOWN, pt) && SendEvent(ic, WM_LBUTTONUP, pt);
    case TC_CLICK_RIGHT:
        return SendEvent(ic, WM_RBUTTONDOWN, pt) && SendEvent(ic, WM_RBUTTONUP, pt);
    case TC_CLICK_DOUBLE:
        return SendEvent(ic, WM_LBUTTONDOWN, pt) && SendEvent(ic, WM_LBUTTONUP, pt) &&
               SendEvent(ic, WM_LBUTTONDBLCLK, pt) && SendEvent(ic, WM_LBUTTONUP, pt);
    }
    return 0;
}

static LRESULT OnEvent(WPARAM wp, LPARAM lp) {
    const int slot = SlotFromParam(wp);
    if (slot < 0) return 0;
    const TrayCoreIcon ic = g_data->icons[slot];
    const UINT event = LOWORD(lp);
    POINT pt;
    if (HIWORD(lp)) pt = {(short)LOWORD(wp >> 32), (short)HIWORD(wp >> 32)};
    else GetCursorPos(&pt);
    if (event != WM_MOUSEMOVE)
        Log(L"event 0x%04X -> slot %d hwnd=%08X id=%u ver=%u \"%s\"", event, slot, ic.hwnd, ic.id, ic.version, ic.tip);
    return SendEvent(ic, event, pt);
}

// ---------------------------------------------------------------------------
// Spy window: the fake Shell_TrayWnd
// ---------------------------------------------------------------------------

static bool IsExplorerWindow(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid || pid == GetCurrentProcessId()) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    wchar_t path[MAX_PATH];
    DWORD len = ARRAYSIZE(path);
    bool isExplorer = false;
    if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
        const wchar_t* slash = wcsrchr(path, L'\\');
        isExplorer = _wcsicmp(slash ? slash + 1 : path, L"explorer.exe") == 0;
    }
    CloseHandle(proc);
    return isExplorer;
}

// Explorer's own taskbar window. Other tray replacements create a Shell_TrayWnd
// too; forwarding to one of those would bounce the message straight back to us.
static HWND FindRealTray() {
    wchar_t cls[32];
    if (g_realTray && IsWindow(g_realTray) && GetClassNameW(g_realTray, cls, ARRAYSIZE(cls)) &&
        wcscmp(cls, kSpyClass) == 0)
        return g_realTray;
    g_realTray = nullptr;
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, kSpyClass, nullptr)) != nullptr) {
        if (h != g_spy && IsExplorerWindow(h)) {
            g_realTray = h;
            break;
        }
    }
    return g_realTray;
}

// Is Explorer's taskbar there, and has Explorer been running for a while?
static bool TaskbarSettled() {
    const HWND tray = FindRealTray();
    DWORD pid = 0;
    if (!tray || !GetWindowThreadProcessId(tray, &pid)) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    FILETIME created, exited, kernel, user, now;
    const BOOL known = GetProcessTimes(proc, &created, &exited, &kernel, &user);
    CloseHandle(proc);
    GetSystemTimeAsFileTime(&now);
    auto ms = [](const FILETIME& t) { return (((ULONGLONG)t.dwHighDateTime << 32) | t.dwLowDateTime) / 10000; };
    return known && ms(now) >= ms(created) + kExplorerAgeMs;
}

// Waits for Explorer's taskbar. At a logon where our window of the same class was
// there first, full screen windows did not cover the taskbar until the next logon,
// as if Windows had taken ours for the taskbar. Programs that register their icons
// meanwhile are asked again afterwards. Returns false when told to exit.
static bool WaitForTaskbar() {
    const ULONGLONG start = GetTickCount64();
    bool settled;
    while (!(settled = TaskbarSettled()) && GetTickCount64() - start < kWaitMs) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) return false;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    Log(L"waited %llu ms for Explorer's taskbar%s", GetTickCount64() - start, settled ? L"" : L", in vain");
    return true;
}

static bool ForwardToRealTray(UINT msg, WPARAM wp, LPARAM lp, LRESULT* result) {
    HWND real = FindRealTray();
    if (!real) return false;
    DWORD_PTR res = 0;
    if (!SendMessageTimeoutW(real, msg, wp, lp, SMTO_ABORTIFHUNG, 3000, &res)) return false;
    *result = (LRESULT)res;
    return true;
}

// ---------------------------------------------------------------------------
// Taskbar button extras: progress and overlay icons
// ---------------------------------------------------------------------------
//
// ITaskbarList3 in a program finds the taskbar the way Shell_NotifyIcon does,
// reads the window property "TaskbandHWND" from it, and sends its calls to the
// window named there, as private messages. Our taskbar window names g_band.
// Each message is recorded (the ones we know) and passed on to the window that
// Explorer's taskbar names, so Explorer's own buttons stay in step.
//
// The message numbers are private to Windows; these were read off Windows 11
// build 26300. Text travels as a block of shared memory that the sender makes
// for the receiving process (SHAllocShared) and frees after the call.
static const UINT kBandProgressValue = WM_USER + 64; // posted. lParam = 0 .. 65535
static const UINT kBandProgressState = WM_USER + 65; // posted. lParam = TBPF_*
static const UINT kBandOverlayIcon = WM_USER + 79;   // sent. lParam = icon, the sender's own: copy it during the call
static const UINT kBandThumbTooltip = WM_USER + 80;  // sent. lParam = shared text (not recorded)
static const UINT kBandOverlayText = WM_USER + 85;   // sent, after the icon. lParam = shared text
// In all of them wParam is the program's window.

static void BeginTaskWrite() { InterlockedIncrement(&g_tasks->sequence); }
static void EndTaskWrite() { InterlockedIncrement(&g_tasks->sequence); }

static void FreeTask(TrayCoreTask* task) {
    if (task->overlay) DestroyIcon(IconFromWire(task->overlay));
    *task = {};
}

static void ReadSharedText(LPARAM block, WCHAR* to, int capacity) {
    to[0] = 0;
    if (!block) return;
    if (void* text = SHLockShared((HANDLE)block, GetCurrentProcessId())) {
        lstrcpynW(to, (const WCHAR*)text, capacity);
        SHUnlockShared(text);
    }
}

// Records one of the known calls. A record lives while its window has a
// progress state or an overlay icon.
static void RecordTaskCall(UINT msg, HWND hwnd, LPARAM lp) {
    const UINT32 wire = (UINT32)(ULONG_PTR)hwnd;
    TrayCoreTask* task = nullptr;
    TrayCoreTask* unused = nullptr;
    for (TrayCoreTask& t : g_tasks->tasks) {
        if (t.used && t.hwnd == wire) task = &t;
        else if (!t.used && !unused) unused = &t;
    }
    const bool gives = msg == kBandProgressValue || (lp != 0 && (msg == kBandProgressState || msg == kBandOverlayIcon));
    if (!task && (!gives || !IsWindow(hwnd))) return; // nothing recorded, and nothing to record
    if (!task && !unused) {
        Log(L"task extras: no free record for window %p", hwnd);
        return;
    }

    // Everything slow happens before the records are opened for writing.
    HICON icon = nullptr;
    WCHAR text[ARRAYSIZE(task->overlayText)] = L"";
    if (msg == kBandOverlayIcon && lp) icon = CopyIcon((HICON)lp);
    if (msg == kBandOverlayText) ReadSharedText(lp, text, ARRAYSIZE(text));

    BeginTaskWrite();
    if (!task) {
        task = unused;
        *task = {};
        task->used = 1;
        task->hwnd = wire;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        task->pid = pid;
    }
    if (msg == kBandProgressState) {
        if (task->progressState != (UINT32)lp) Log(L"task extras: window %p progress state %u", hwnd, (UINT)lp);
        task->progressState = (UINT32)lp;
        if (!lp) task->progressValue = 0;
    } else if (msg == kBandProgressValue) {
        task->progressValue = (UINT32)std::min<LPARAM>(std::max<LPARAM>(lp, 0), TRAYCORE_PROGRESS_FULL);
        // As on the taskbar: a value shows as normal progress unless the program said paused or error.
        if (task->progressState == TRAYCORE_PROGRESS_NONE || task->progressState == TRAYCORE_PROGRESS_INDETERMINATE) {
            task->progressState = TRAYCORE_PROGRESS_NORMAL;
            Log(L"task extras: window %p progress started", hwnd);
        }
    } else if (msg == kBandOverlayIcon) {
        if (task->overlay) DestroyIcon(IconFromWire(task->overlay));
        task->overlay = (UINT32)(ULONG_PTR)icon;
        task->overlayText[0] = 0;
        Log(L"task extras: window %p overlay icon %s", hwnd, icon ? L"set" : L"removed");
    } else if (msg == kBandOverlayText && task->overlay) {
        CopyBounded(task->overlayText, text);
    }
    if (!task->progressState && !task->overlay) FreeTask(task);
    EndTaskWrite();
}

// A program that ends takes its window along, and leaves a record behind.
static void PruneDeadTasks() {
    bool writing = false;
    for (TrayCoreTask& task : g_tasks->tasks) {
        if (!task.used || IsWindow(HandleFromWire(task.hwnd))) continue;
        if (!writing) BeginTaskWrite();
        writing = true;
        FreeTask(&task);
    }
    if (writing) EndTaskWrite();
}

// The window Explorer's taskbar names for these calls.
static HWND RealBand() {
    const HWND tray = FindRealTray();
    const HWND band = tray ? (HWND)GetPropW(tray, kBandProp) : nullptr;
    return band && band != g_band && IsWindow(band) ? band : nullptr;
}

// Passes a call on to Explorer the way it came: posted or sent. A shared text
// block was made for our process, so Explorer gets its own handle to it for
// the length of the call.
static LRESULT ForwardToBand(UINT msg, WPARAM wp, LPARAM lp, bool sharedBlock) {
    const HWND band = RealBand();
    if (!band) return 0;
    if (!InSendMessage()) {
        PostMessageW(band, msg, wp, lp);
        return 0;
    }
    HANDLE explorer = nullptr, theirs = nullptr;
    if (sharedBlock && lp) {
        DWORD pid = 0;
        GetWindowThreadProcessId(band, &pid);
        explorer = OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid);
        if (!explorer || !DuplicateHandle(GetCurrentProcess(), (HANDLE)lp, explorer, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS))
            theirs = nullptr;
        lp = theirs ? (LPARAM)theirs | (lp & 3) : 0; // without a handle of its own Explorer gets "no text"
    }
    DWORD_PTR result = 0;
    SendMessageTimeoutW(band, msg, wp, lp, SMTO_ABORTIFHUNG, 2000, &result);
    if (theirs) DuplicateHandle(explorer, theirs, nullptr, nullptr, 0, FALSE, DUPLICATE_CLOSE_SOURCE);
    if (explorer) CloseHandle(explorer);
    return (LRESULT)result;
}

static LRESULT CALLBACK BandProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg < WM_USER || msg >= 0xC000) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == kBandProgressValue || msg == kBandProgressState || msg == kBandOverlayIcon || msg == kBandOverlayText)
        RecordTaskCall(msg, (HWND)wp, lp);
    else if (msg != kBandThumbTooltip)
        Log(L"task extras: message 0x%04X (wParam %llX, lParam %llX) passed on unread", msg, (UINT64)wp, (UINT64)lp);
    return ForwardToBand(msg, wp, lp, msg == kBandOverlayText || msg == kBandThumbTooltip);
}

static void KeepSpyFirst() {
    if (FindWindowW(kSpyClass, nullptr) != g_spy)
        SetWindowPos(g_spy, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// Explorer puts its taskbar back in front whenever the taskbar is used. Reacting to
// the z-order change at once (instead of waiting for the housekeeping timer) keeps
// the time in which icon messages bypass us as short as possible.
static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_spy) KeepSpyFirst();
}

// Programs that ask "where is the taskbar" find the spy window. Give it the place
// where the icons are displayed, or Explorer's taskbar when nobody displays them.
static void PlaceSpy() {
    RECT want = {};
    if (HaveSubscribers() && g_displaySize.cx > 0) {
        for (UINT i = 0; i < TRAYCORE_SLOTS; ++i) {
            if (!g_data->icons[i].used || !g_display[i].displayed) continue;
            const POINT at = g_display[i].at;
            const RECT cell = {at.x, at.y, at.x + g_displaySize.cx, at.y + g_displaySize.cy};
            RECT both;
            UnionRect(&both, &want, &cell);
            want = both;
        }
    }
    if (IsRectEmpty(&want)) {
        const HWND real = FindRealTray();
        if (!real || !GetWindowRect(real, &want)) return;
    }
    RECT now;
    if (GetWindowRect(g_spy, &now) && !EqualRect(&now, &want))
        SetWindowPos(g_spy, nullptr, want.left, want.top, want.right - want.left, want.bottom - want.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
}

static void BroadcastTaskbarCreated() {
    // Asks every running program to register its tray icons again.
    SendNotifyMessageW(HWND_BROADCAST, g_msgTaskbarCreated, 0, 0);
    Log(L"broadcast TaskbarCreated");
}

// Explorer started after us, or restarted: its new taskbar window sits in front of
// ours and programs register with it directly. Get back in front, then ask them to
// register once more. Going by the window itself (not by who sent "TaskbarCreated"
// or when) means our own broadcast, or another tool's, never triggers this.
static void CheckRealTray() {
    const HWND now = FindRealTray();
    if (now == g_announcedTray) return;
    g_announcedTray = now;
    if (!now) {
        Log(L"Explorer's taskbar is gone");
        return;
    }
    Log(L"new Explorer taskbar %p", now);
    KeepSpyFirst();
    SetTimer(g_cmd, kTimerRebroadcast, 1500, nullptr);
}

static LRESULT OnCopyData(WPARAM wp, LPARAM lp) {
    const COPYDATASTRUCT* cds = (const COPYDATASTRUCT*)lp;
    if (!cds || !cds->lpData) return 0;
    LRESULT fwd = 0;

    if (cds->dwData == 1 && cds->cbData >= sizeof(DWORD) * 2 + 24) {
        WireTrayData data = {};
        memcpy(&data, cds->lpData, std::min<size_t>(cds->cbData, sizeof(data)));
        if (data.dwSignature == kTraySignature) {
            const bool forwarded = ForwardToRealTray(WM_COPYDATA, wp, lp, &fwd);
            const BOOL ours = OnTrayMessage(data.dwMessage, data.nid, !forwarded || fwd != 0);
            WCHAR tip[128];
            CopyBounded(tip, data.nid.szTip);
            Log(L"NIM %u hwnd=%08X id=%u flags=%04X ver=%u cb=%u tip=\"%s\" -> ours=%d explorer=%d", data.dwMessage,
                data.nid.hWnd, data.nid.uID, data.nid.uFlags, data.nid.uVersion, cds->cbData, tip, ours,
                forwarded ? (int)fwd : -1);
            // Explorer rejects NIM_ADD for an icon it already has (the re-add after
            // our broadcast); report success so the sender does not keep retrying.
            if (data.dwMessage == NIM_ADD) return ours || (forwarded && fwd);
            return forwarded ? fwd : ours;
        }
    } else if (cds->dwData == 3 && cds->cbData >= sizeof(WireIconIdentifier)) {
        // "Where is my icon?" A display program told us; otherwise Explorer answers.
        WireIconIdentifier ident;
        memcpy(&ident, cds->lpData, sizeof(ident));
        static const GUID nullGuid = {};
        const bool byGuid = !IsEqualGUID(ident.guidItem, nullGuid);
        const int slot = FindSlot(ident.hWnd, ident.uID, byGuid ? &ident.guidItem : nullptr);
        if (slot >= 0 && HaveSubscribers() && g_display[slot].displayed && g_displaySize.cx > 0) {
            if (ident.dwMessage == 1) return MAKELPARAM(g_display[slot].at.x, g_display[slot].at.y);
            if (ident.dwMessage == 2) return MAKELPARAM(g_displaySize.cx, g_displaySize.cy);
        }
    }
    // Appbar messages (dwData 0) and anything unrecognised belong to the real taskbar.
    ForwardToRealTray(WM_COPYDATA, wp, lp, &fwd);
    return fwd;
}

static LRESULT CALLBACK SpyProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COPYDATA) return OnCopyData(wp, lp);
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        // Explorer announces a new taskbar this way. Our own broadcast arrives here
        // as well; CheckRealTray() only reacts when the taskbar window really changed.
        CheckRealTray();
        return 0;
    }
    // Programs also talk to the taskbar with private messages (for example
    // WM_COMMAND 419 "minimize all"); pass those on. Registered messages are
    // broadcasts that Explorer receives by itself.
    if (msg == WM_COMMAND || (msg >= WM_USER && msg < 0xC000)) {
        LRESULT res = 0;
        if (ForwardToRealTray(msg, wp, lp, &res)) return res;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Command window: what other programs ask of us (traycore.h)
// ---------------------------------------------------------------------------

static LRESULT CALLBACK CommandProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_data && msg >= TC_SUBSCRIBE && msg <= TC_RELOAD) return 0; // still waiting for Explorer's taskbar
    switch (msg) {
    case TC_SUBSCRIBE: {
        const HWND who = (HWND)wp;
        g_subscribers.erase(std::remove(g_subscribers.begin(), g_subscribers.end(), who), g_subscribers.end());
        if (lp && IsWindow(who)) g_subscribers.push_back(who);
        Log(L"%s %p, %u subscribed", lp ? L"subscribe" : L"unsubscribe", who, (UINT)g_subscribers.size());
        HaveSubscribers();
        if (g_subscribers.empty()) ForgetDisplay();
        return 1;
    }
    case TC_CLICK:
        return OnClick(wp, lp);
    case TC_EVENT:
        return OnEvent(wp, lp);
    case TC_SETRECT: {
        const int slot = SlotFromParam(wp);
        if (slot < 0) return 0;
        g_display[slot].displayed = lp != 0;
        g_display[slot].at = {(short)LOWORD(wp >> 32), (short)HIWORD(wp >> 32)};
        return 1;
    }
    case TC_SETSIZE:
        g_displaySize = {LOWORD(lp), HIWORD(lp)};
        return 1;
    case TC_RELOAD:
        BroadcastTaskbarCreated();
        return 1;

    case WM_TIMER:
        if (wp == kTimerHousekeeping) {
            PruneDeadIcons();
            PruneDeadTasks();
            CheckRealTray();
            KeepSpyFirst();
            PlaceSpy();
        } else if (wp == kTimerRebroadcast) {
            KillTimer(hwnd, kTimerRebroadcast);
            KeepSpyFirst();
            if (g_broadcast) BroadcastTaskbarCreated();
        }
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

// Creates the shared records and the windows, and runs until asked to close.
// Everything acquired here is released again on every way out.
static int Run(HINSTANCE inst, const std::wstring& logPath) {
    HWINEVENTHOOK hookForeground = nullptr, hookReorder = nullptr;
    auto cleanup = [&] {
        if (hookForeground) UnhookWinEvent(hookForeground);
        if (hookReorder) UnhookWinEvent(hookReorder);
        if (g_data) {
            // Leave empty records behind: a display program may keep the memory open.
            BeginWrite();
            for (int slot = 0; slot < (int)TRAYCORE_SLOTS; ++slot)
                if (g_data->icons[slot].used) FreeSlot(slot);
            g_data->coreWindow = 0;
            g_data->corePid = 0;
            EndWrite();
            UnmapViewOfFile(g_data);
        }
        if (g_mapping) CloseHandle(g_mapping);
        if (g_spy) RemovePropW(g_spy, kBandProp); // from here on programs' taskbar button calls fail, as with no taskbar
        if (g_tasks) {
            BeginTaskWrite();
            for (TrayCoreTask& task : g_tasks->tasks)
                if (task.used) FreeTask(&task);
            EndTaskWrite();
            UnmapViewOfFile(g_tasks);
        }
        if (g_tasksMapping) CloseHandle(g_tasksMapping);
        if (g_cmd && IsWindow(g_cmd)) DestroyWindow(g_cmd);
        if (g_band) DestroyWindow(g_band);
        if (g_spy) DestroyWindow(g_spy);
        g_data = nullptr;
        g_tasks = nullptr;
        g_mapping = g_tasksMapping = nullptr;
        g_spy = g_cmd = g_band = nullptr;
        Log(L"exit");
        if (g_log) fclose(g_log);
        g_log = nullptr;
    };

    if (!logPath.empty()) _wfopen_s(&g_log, logPath.c_str(), L"w, ccs=UTF-8");
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgChanged = RegisterWindowMessageW(TRAYCORE_CHANGED_MSG);

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.hInstance = inst;
    wc.lpfnWndProc = SpyProc;
    wc.lpszClassName = kSpyClass;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = kNotifyClass;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = CommandProc;
    wc.lpszClassName = TRAYCORE_WINDOW_CLASS;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = BandProc;
    wc.lpszClassName = kBandClass;
    RegisterClassExW(&wc);

    // First the window that --exit closes, because the rest can take a while. Other
    // programs see traycore once the shared memory names this window.
    g_cmd = CreateWindowExW(WS_EX_TOOLWINDOW, TRAYCORE_WINDOW_CLASS, L"Tray core", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            inst, nullptr);
    if (!g_cmd) {
        cleanup();
        return 2;
    }
    if (!WaitForTaskbar()) {
        cleanup();
        return 0;
    }

    g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(TrayCoreData), TRAYCORE_MAPPING_NAME);
    if (g_mapping) g_data = (TrayCoreData*)MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    g_tasksMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(TrayCoreTasks),
                                        TRAYCORE_TASKS_MAPPING_NAME);
    if (g_tasksMapping) g_tasks = (TrayCoreTasks*)MapViewOfFile(g_tasksMapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!g_data || !g_tasks) {
        Log(L"cannot create the shared memory, error %lu", GetLastError());
        cleanup();
        return 2;
    }

    // The windows stay hidden. A TrayNotifyWnd child is there for programs that look for one.
    g_spy = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kSpyClass, nullptr, WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0,
                            nullptr, nullptr, inst, nullptr);
    g_band = CreateWindowExW(0, kBandClass, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    if (!g_spy || !g_band) {
        cleanup();
        return 2;
    }
    CreateWindowExW(0, kNotifyClass, nullptr, WS_CHILD, 0, 0, 0, 0, g_spy, nullptr, inst, nullptr);

    // The same start for the taskbar button extras; a reader may hold icon handles
    // of an earlier run, which are gone with that run.
    InterlockedExchange(&g_tasks->sequence, g_tasks->sequence | 1);
    g_tasks->magic = TRAYCORE_TASKS_MAGIC;
    g_tasks->version = TRAYCORE_VERSION;
    g_tasks->size = sizeof(TrayCoreTasks);
    g_tasks->slotCount = TRAYCORE_TASK_SLOTS;
    for (TrayCoreTask& task : g_tasks->tasks) task = {};
    InterlockedIncrement(&g_tasks->sequence);

    // The memory can be left over from an earlier run (a display program kept it
    // open): start from empty records, but keep counting the sequence and the slot
    // generations, so that nothing a reader still holds can match by accident.
    InterlockedExchange(&g_data->sequence, g_data->sequence | 1);
    g_data->magic = TRAYCORE_MAGIC;
    g_data->version = TRAYCORE_VERSION;
    g_data->size = sizeof(TrayCoreData);
    g_data->slotCount = TRAYCORE_SLOTS;
    g_data->reserved = 0;
    for (TrayCoreIcon& ic : g_data->icons) {
        const UINT32 generation = ic.generation;
        ic = {};
        ic.generation = generation;
    }
    g_data->coreWindow = (UINT32)(ULONG_PTR)g_cmd;
    g_data->corePid = GetCurrentProcessId();
    InterlockedIncrement(&g_data->sequence);

    SetPropW(g_spy, kBandProp, g_band); // from here on programs' taskbar button calls come to g_band
    KeepSpyFirst();
    g_announcedTray = FindRealTray(); // the broadcast below covers the taskbar that exists now
    PlaceSpy();
    SetTimer(g_cmd, kTimerHousekeeping, 500, nullptr);
    const DWORD hookFlags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    hookForeground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnWinEvent, 0, 0, hookFlags);
    hookReorder = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr, OnWinEvent, 0, 0, hookFlags);
    Log(L"started spy=%p commands=%p band=%p realTray=%p realBand=%p", g_spy, g_cmd, g_band, g_announcedTray, RealBand());

    if (g_broadcast) BroadcastTaskbarCreated();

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

    bool exit = false;
    std::wstring logPath;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--exit") exit = true;
        else if (a == L"--no-broadcast") g_broadcast = false;
        else if (a == L"--log" && i + 1 < argc) logPath = argv[++i];
    }
    if (argv) LocalFree(argv);

    if (exit) {
        if (HWND running = FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr)) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }

    // One instance. An instance that was just told to exit may still be on its way
    // out, so give it a moment before concluding that one is running.
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\TrayCore.SingleInstance");
    if (!mutex) return 1;
    const DWORD wait = WaitForSingleObject(mutex, 2000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return 0;
    }

    const int result = Run(inst, logPath);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
