// traycore.h - how a program talks to traycore.exe, the tray icon recorder.
//
// traycore.exe runs hidden from logon on. It receives what every program sends
// to the taskbar's notification area (Shell_NotifyIcon), keeps one record per
// icon, and passes everything on to Explorer. It shows nothing and has no
// settings. Any program of the same user can read the records and act on them.
//
// READING THE ICONS
//   The records are one block of shared memory, laid out as TrayCoreData:
//
//       HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_MAPPING_NAME);
//       const TrayCoreData* shared = (const TrayCoreData*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
//       TrayCoreData copy;
//       if (TrayCoreRead(shared, &copy)) { /* use copy.icons[] where used != 0 */ }
//
//   It is read-only for everyone but traycore. "sequence" changes with every
//   update and is odd while an update is being written; TrayCoreRead() takes a
//   copy that is not torn by an update. Show the icons in ascending "order".
//   "hicon" is an icon handle owned by traycore: draw it with DrawIconEx, never
//   destroy it. It is replaced whenever the program changes its icon.
//
// BEING TOLD ABOUT CHANGES
//   Either compare "sequence" from time to time, or subscribe a window:
//
//       HWND core = FindWindowW(TRAYCORE_WINDOW_CLASS, NULL);
//       UINT changed = RegisterWindowMessageW(TRAYCORE_CHANGED_MSG);
//       SendMessageW(core, TC_SUBSCRIBE, (WPARAM)myWindow, 1);
//       // myWindow now receives "changed" (wParam = sequence) after every update
//
// CLICKING AN ICON
//   An icon is named by its slot (index into icons[]) and that slot's generation,
//   so a click meant for an icon that has just gone never reaches its successor:
//
//       AllowSetForegroundWindow(icon.pid);  // lets the program's menu take the keyboard
//       SendMessageW(core, TC_CLICK, TrayCoreIconParam(slot, icon.generation, 0), TC_CLICK_RIGHT);
//
//   The program is told the mouse pointer's position, and most programs open their
//   menu there, so put the pointer where the menu should appear first. An icon
//   whose callbackMsg is 0 cannot be clicked (traycore never learned how).
//
// THE PROGRAM BEHIND AN ICON
//   Each record has "pid", the process that owns the icon's window, and "exe",
//   that program's file name. For the full path:
//
//       WCHAR path[MAX_PATH];
//       if (TrayCoreProgramPath(icon.pid, path, MAX_PATH)) { /* path of the .exe */ }
//
//   The process is the one that registered the icon. Some programs do that from
//   a helper process, which is then not the one that owns their main window.
//
// TASKBAR BUTTON EXTRAS: PROGRESS AND OVERLAY ICON
//   Programs put a progress bar or a small overlay icon on their taskbar button
//   (ITaskbarList3). traycore receives those calls too, passes them on to
//   Explorer, and keeps one record per window in a second block of shared
//   memory, laid out as TrayCoreTasks:
//
//       HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_TASKS_MAPPING_NAME);
//       const TrayCoreTasks* shared = (const TrayCoreTasks*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
//       TrayCoreTasks copy;
//       if (TrayCoreReadTasks(shared, &copy)) { /* use copy.tasks[] where used != 0 */ }
//
//   A record exists while its window has a progress state or an overlay icon.
//   "hwnd" is the window the program named, usually its main window. "overlay"
//   is an icon handle owned by traycore, like "hicon": draw it, never destroy it.
//   There is no change notice for this block (progress changes many times a
//   second): compare "sequence" while you display it.
//
// The remaining commands are for a program that displays the icons itself.

#pragma once
#include <windows.h>

// A copy built with TRAYCORE_TEST (tapcore.exe, for taptest.exe) uses other names
// throughout, so it runs next to the real traycore without either one noticing.
#ifdef TRAYCORE_TEST
#define TRAYCORE_TEST_SUFFIX L"Test"
#else
#define TRAYCORE_TEST_SUFFIX L""
#endif

#define TRAYCORE_WINDOW_CLASS L"TrayCore" TRAYCORE_TEST_SUFFIX                  // class of traycore's command window
#define TRAYCORE_MAPPING_NAME L"Local\\TrayCore" TRAYCORE_TEST_SUFFIX L".Data.1" // name of the shared memory
#define TRAYCORE_CHANGED_MSG  L"TrayCore" TRAYCORE_TEST_SUFFIX L".Changed"       // registered message sent to subscribers
#define TRAYCORE_MAGIC   0x43595254u                    // "TRYC"
#define TRAYCORE_VERSION 1u
#define TRAYCORE_SLOTS   128u

// TrayCoreIcon::flags
#define TRAYCORE_HIDDEN  1u // the program asked for the icon not to be shown (NIS_HIDDEN)
#define TRAYCORE_SHOWTIP 2u // a version-4 icon that still wants the standard tooltip
#define TRAYCORE_HASGUID 4u // the icon is identified by "guid" instead of hwnd + id

struct TrayCoreIcon {
    UINT32 used;        // 0: the slot is free and the other fields mean nothing
    UINT32 generation;  // changes each time the slot is given to another icon
    UINT32 order;       // registration order: show icons by ascending order
    UINT32 hwnd;        // the program's window (window handles fit in 32 bits)
    UINT32 id;          // the program's own number for this icon
    UINT32 callbackMsg; // message the program wants for input; 0 = cannot be clicked
    UINT32 version;     // 0 (legacy), 3 or 4: decides the form of the callback
    UINT32 flags;       // TRAYCORE_HIDDEN, TRAYCORE_SHOWTIP, TRAYCORE_HASGUID
    UINT32 pid;         // process that owns hwnd
    UINT32 hicon;       // icon handle owned by traycore, 0 if none
    GUID guid;
    WCHAR tip[128];     // tooltip, may hold several lines
    WCHAR exe[64];      // file name of the owning program, "" if unknown
};

struct TrayCoreData {
    UINT32 magic;      // TRAYCORE_MAGIC
    UINT32 version;    // TRAYCORE_VERSION
    UINT32 size;       // sizeof(TrayCoreData)
    UINT32 slotCount;  // TRAYCORE_SLOTS
    volatile LONG sequence; // odd while traycore is writing; changes with every update
    UINT32 coreWindow; // traycore's command window, 0 when traycore is not running
    UINT32 corePid;
    UINT32 reserved;
    TrayCoreIcon icons[TRAYCORE_SLOTS];
};

#define TRAYCORE_TASKS_MAPPING_NAME L"Local\\TrayCore" TRAYCORE_TEST_SUFFIX L".Tasks.1" // name of the second block of shared memory
#define TRAYCORE_TASKS_MAGIC 0x4B535443u                       // "CTSK"
#define TRAYCORE_TASK_SLOTS  64u

// TrayCoreTask::progressState: the TBPF_* values of ITaskbarList3::SetProgressState
#define TRAYCORE_PROGRESS_NONE          0u
#define TRAYCORE_PROGRESS_INDETERMINATE 1u // busy, no percentage
#define TRAYCORE_PROGRESS_NORMAL        2u
#define TRAYCORE_PROGRESS_ERROR         4u
#define TRAYCORE_PROGRESS_PAUSED        8u
#define TRAYCORE_PROGRESS_FULL          65535u // progressValue of 100 %

struct TrayCoreTask {
    UINT32 used;           // 0: the slot is free and the other fields mean nothing
    UINT32 hwnd;           // the window the program named
    UINT32 pid;            // process that owns hwnd
    UINT32 progressState;  // TRAYCORE_PROGRESS_*
    UINT32 progressValue;  // 0 .. TRAYCORE_PROGRESS_FULL; means nothing without a state that shows a percentage
    UINT32 overlay;        // overlay icon handle owned by traycore, 0 if none
    WCHAR overlayText[64]; // what the overlay icon means, in the program's words; often ""
};

struct TrayCoreTasks {
    UINT32 magic;      // TRAYCORE_TASKS_MAGIC
    UINT32 version;    // TRAYCORE_VERSION
    UINT32 size;       // sizeof(TrayCoreTasks)
    UINT32 slotCount;  // TRAYCORE_TASK_SLOTS
    volatile LONG sequence; // odd while traycore is writing; changes with every update
    UINT32 reserved[3];
    TrayCoreTask tasks[TRAYCORE_TASK_SLOTS];
};

// Commands: messages for traycore's command window. Each returns 1 when done, 0
// when the icon named no longer exists (or cannot be clicked).
//
// TC_SUBSCRIBE  wParam = window, lParam = 1 to subscribe, 0 to unsubscribe.
// TC_CLICK      wParam = TrayCoreIconParam(slot, generation, 0), lParam = TC_CLICK_*.
//               A whole click at the mouse pointer's position.
// TC_EVENT      wParam = TrayCoreIconParam(slot, generation, point), lParam = MAKELPARAM(event, havePoint).
//               One input event on the icon, the way the taskbar reports it: a mouse
//               message (WM_MOUSEMOVE, WM_LBUTTONDOWN, ...) or NIN_POPUPOPEN / NIN_POPUPCLOSE.
//               traycore adds what the taskbar adds: NIN_SELECT after WM_LBUTTONUP and
//               WM_CONTEXTMENU after WM_RBUTTONUP, for icons of version 3 and up.
//               point = MAKELONG(x, y) in screen coordinates; with havePoint = 0 the
//               mouse pointer's position is used.
// TC_SETRECT    wParam = TrayCoreIconParam(slot, generation, MAKELONG(left, top)),
//               lParam = 1 if the icon is displayed there, 0 if it is not displayed.
// TC_SETSIZE    lParam = MAKELPARAM(width, height) of a displayed icon.
//               These two let traycore answer a program that asks where its icon is
//               (Shell_NotifyIconGetRect). Without them Explorer's answer is given.
//               They are forgotten once no subscriber is left, so subscribe first.
// TC_RELOAD     Asks every running program to register its icons again.
// WM_CLOSE      Ends traycore.
//
// THE WINDHAWK MOD "traycore-tap"
//   Loaded into Explorer, the mod watches Explorer's own taskbar window and passes
//   a copy of every tray icon message and taskbar button call to traycore. While
//   its window exists, traycore has no window of the taskbar's class of its own.
//   These are only for the mod (traypop/traycore-tap.wh.cpp keeps its own copy of
//   these numbers, since Windhawk compiles the mod from one file):
//
// TRAYCORE_TAP_CLASS  class of the mod's message-only window in Explorer
// TC_TAPREADY         mod -> traycore, posted: wParam = the mod's window. It has just started.
// TAP_HELLO           traycore -> mod, posted to the mod's window: wParam = traycore's
//                     command window. Send everything Explorer has now, then what changes.
// WM_COPYDATA to traycore's command window, wParam = the mod's window:
//   dwData TRAYCORE_TAP_TRAY  lpData = TrayCoreTapTray followed by the bytes Explorer got
//                             (the WM_COPYDATA of Shell_NotifyIcon, "dwData 1"). The icon
//                             handle in it belongs to the mod and lives for the call.
//   dwData TRAYCORE_TAP_BAND  lpData = TrayCoreTapBand: one taskbar button call.
#define TC_SUBSCRIBE (WM_APP + 1)
#define TC_CLICK     (WM_APP + 2)
#define TC_EVENT     (WM_APP + 3)
#define TC_SETRECT   (WM_APP + 4)
#define TC_SETSIZE   (WM_APP + 5)
#define TC_RELOAD    (WM_APP + 6)
#define TC_TAPREADY  (WM_APP + 7)

#define TRAYCORE_TAP_CLASS L"TrayCoreTap" TRAYCORE_TEST_SUFFIX
#define TAP_HELLO          (WM_APP + 1)
#define TRAYCORE_TAP_TRAY  0x54415031u
#define TRAYCORE_TAP_BAND  0x54415032u

struct TrayCoreTapTray {
    UINT32 explorerResult; // what Explorer returned for this message
    UINT32 replay;         // 1: part of the list sent after TAP_HELLO, not a new message
};

struct TrayCoreTapBand {
    UINT32 msg;      // the call's message number (traycore.cpp: kBandProgressValue ...)
    UINT32 hwnd;     // the program's window (the call's wParam)
    UINT64 value;    // the call's lParam; for the overlay icon an icon handle of the mod's, alive for the call
    WCHAR text[64];  // the overlay text, already read
};

#define TC_CLICK_LEFT   0
#define TC_CLICK_RIGHT  1
#define TC_CLICK_DOUBLE 2

// Names an icon in a command: slot in bits 0-15, the low half of its generation in
// bits 16-31, and 32 bits that depend on the command above that.
static_assert(sizeof(WPARAM) == 8, "traycore's commands need a 64-bit program");
inline WPARAM TrayCoreIconParam(UINT slot, UINT generation, UINT extra) {
    return (WPARAM)(((unsigned __int64)extra << 32) | ((unsigned __int64)(generation & 0xFFFF) << 16) | (slot & 0xFFFF));
}

// The full path of a process's program file, for TrayCoreIcon::pid. Returns its
// length, or 0 (and an empty string) when the process is gone or cannot be asked.
// It is looked up when asked and not kept in the records: the process id is all
// that is needed, and an icon only exists while its process does.
inline DWORD TrayCoreProgramPath(DWORD pid, WCHAR* path, DWORD capacity) {
    DWORD length = 0;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        length = capacity;
        if (!QueryFullProcessImageNameW(process, 0, path, &length)) length = 0;
        CloseHandle(process);
    }
    if (!length && capacity) path[0] = 0;
    return length;
}

// True when "size" bytes from "p" are mapped: a block of the right name that
// somebody else made smaller must not be read past its end.
inline bool TrayCoreMapped(const void* p, SIZE_T size) {
    MEMORY_BASIC_INFORMATION mbi;
    return p && VirtualQuery(p, &mbi, sizeof(mbi)) &&
           (const BYTE*)mbi.BaseAddress + mbi.RegionSize >= (const BYTE*)p + size;
}

// Copies the shared records. Returns false when the memory is not traycore's, or
// when no clean copy could be taken (traycore was writing the whole time).
inline bool TrayCoreRead(const TrayCoreData* shared, TrayCoreData* copy) {
    if (!TrayCoreMapped(shared, sizeof(TrayCoreData))) return false;
    if (!shared || shared->magic != TRAYCORE_MAGIC || shared->version != TRAYCORE_VERSION ||
        shared->size != sizeof(TrayCoreData))
        return false;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const LONG before = shared->sequence;
        if (!(before & 1)) {
            memcpy(copy, shared, sizeof(TrayCoreData));
            MemoryBarrier();
            if (shared->sequence == before) {
                copy->sequence = before;
                return true;
            }
        }
        Sleep(0);
    }
    return false;
}

// The same for the taskbar button extras.
inline bool TrayCoreReadTasks(const TrayCoreTasks* shared, TrayCoreTasks* copy) {
    if (!TrayCoreMapped(shared, sizeof(TrayCoreTasks))) return false;
    if (!shared || shared->magic != TRAYCORE_TASKS_MAGIC || shared->version != TRAYCORE_VERSION ||
        shared->size != sizeof(TrayCoreTasks))
        return false;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const LONG before = shared->sequence;
        if (!(before & 1)) {
            memcpy(copy, shared, sizeof(TrayCoreTasks));
            MemoryBarrier();
            if (shared->sequence == before) {
                copy->sequence = before;
                return true;
            }
        }
        Sleep(0);
    }
    return false;
}
