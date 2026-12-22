// taptest.cpp - runs the Windhawk mod traycore-tap.wh.cpp against a test copy of
// traycore (tapcore.exe), without Windhawk and without Explorer.
//
// The mod is compiled into this program as it is, with "Test" added to every name
// it uses. This program plays Explorer: it makes a hidden window of the class
// "Shell_TrayWndTest", lets the mod watch it, and sends it tray icon messages the
// way shell32 does. tapcore.exe is traycore built with TRAYCORE_TEST: the same
// names with "Test" added, and this program as its Explorer. So neither one meets
// the real traycore, the real Explorer or the programs' real icons.
//
//   taptest.exe [LOG]     prints PASS/FAIL per check, exit code 0 when all pass;
//                         tapcore's logs are LOG.1 and LOG.2 (default LOG: tapcore.log next to it)
//
// Checked: the list sent when traycore starts; new, changed and removed icons;
// progress and overlay icons; a traycore that hangs (Explorer's thread does not
// wait, the list is sent again afterwards); traycore started again; the mod gone
// while it is switched on, and traycore started before it (traycore waits for it
// and makes no window of its own); the mod switched off (traycore makes its own
// window again). "Switched on" is Windhawk's registry value Disabled = 0, which
// tapcore.exe reads from HKCU\Software\noexplorer\TapTest instead.

#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "advapi32.lib")

// ---------------------------------------------------------------------------
// Stand-ins for Windhawk
// ---------------------------------------------------------------------------

#define TAP_TEST
#define TAP_SUFFIX L"Test"
#define Wh_Log(format, ...) (wprintf(L"    [mod] " format L"\n", ##__VA_ARGS__), fflush(stdout))

static BOOL Wh_SetFunctionHook(void*, void*, void** original) { // nothing is hooked: the fake taskbar exists first
    *original = nullptr;
    return TRUE;
}

// Windows of another thread are subclassed by that thread, on this message
// (wParam 1, lParam = SubclassRequest*); wParam 0, lParam = the procedure removes it.
static const UINT g_subclassMsg = RegisterWindowMessageW(L"TapTest.Subclass");

namespace WindhawkUtils {
using WH_SUBCLASSPROC = LRESULT(CALLBACK*)(HWND, UINT, WPARAM, LPARAM, DWORD_PTR);

static LRESULT CALLBACK Wrapper(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY || (msg == g_subclassMsg && !wp && (UINT_PTR)lp == id))
        RemoveWindowSubclass(hwnd, Wrapper, id);
    return ((WH_SUBCLASSPROC)id)(hwnd, msg, wp, lp, ref);
}

struct SubclassRequest {
    WH_SUBCLASSPROC proc;
    DWORD_PTR ref;
    BOOL result;
};

static BOOL SetWindowSubclassFromAnyThread(HWND hwnd, WH_SUBCLASSPROC proc, DWORD_PTR ref) {
    if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId())
        return SetWindowSubclass(hwnd, Wrapper, (UINT_PTR)proc, ref);
    SubclassRequest request = {proc, ref, FALSE};
    SendMessageW(hwnd, g_subclassMsg, 1, (LPARAM)&request);
    return request.result;
}

static void RemoveWindowSubclassFromAnyThread(HWND hwnd, WH_SUBCLASSPROC proc) {
    SendMessageW(hwnd, g_subclassMsg, 0, (LPARAM)proc);
}
} // namespace WindhawkUtils

#include "traycore-tap.wh.cpp"

#define TRAYCORE_TEST
#include "traycore.h"

// ---------------------------------------------------------------------------
// Explorer, played by this program
// ---------------------------------------------------------------------------

struct Known {
    DWORD hwnd;
    UINT id;
    GUID guid;
    bool byGuid;
};
static std::vector<Known> g_explorerIcons; // what the fake taskbar accepted, as Explorer would
static HWND g_fakeTray, g_fakeBand, g_owner;
static int g_failed;
static double g_slowestMs; // the longest a message to the fake taskbar took, with the mod in it

static void Check(bool ok, const wchar_t* what) {
    wprintf(L"  %s  %s\n", ok ? L"PASS" : L"FAIL", what);
    fflush(stdout);
    if (!ok) ++g_failed;
}

static LRESULT HandleSubclassRequest(HWND hwnd, WPARAM wp, LPARAM lp) {
    if (wp) {
        auto* request = (WindhawkUtils::SubclassRequest*)lp;
        request->result = SetWindowSubclass(hwnd, WindhawkUtils::Wrapper, (UINT_PTR)request->proc, request->ref);
    }
    return 0;
}

static LRESULT CALLBACK FakeTrayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_subclassMsg) return HandleSubclassRequest(hwnd, wp, lp);
    if (msg == WM_COPYDATA) {
        const COPYDATASTRUCT* cds = (const COPYDATASTRUCT*)lp;
        if (cds->dwData != 1 || cds->cbData < sizeof(WireTrayData)) return 0;
        const WireTrayData* d = (const WireTrayData*)cds->lpData;
        const bool byGuid = (d->nid.uFlags & NIF_GUID) != 0;
        size_t i = 0;
        for (; i < g_explorerIcons.size(); ++i) {
            const Known& k = g_explorerIcons[i];
            if (k.byGuid == byGuid && (byGuid ? IsEqualGUID(k.guid, d->nid.guidItem) : k.hwnd == d->nid.hWnd && k.id == d->nid.uID)) break;
        }
        const bool have = i < g_explorerIcons.size();
        switch (d->dwMessage) {
        case NIM_ADD:
            if (have) return FALSE;
            g_explorerIcons.push_back({d->nid.hWnd, d->nid.uID, d->nid.guidItem, byGuid});
            return TRUE;
        case NIM_DELETE:
            if (have) g_explorerIcons.erase(g_explorerIcons.begin() + i);
            return have;
        default:
            return have;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK FakeBandProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_subclassMsg) return HandleSubclassRequest(hwnd, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Runs this thread's messages for a while: the mod's thread subclasses windows of
// this thread, and traycore sends to the fake taskbar.
static void Pump(DWORD ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        const ULONGLONG now = GetTickCount64();
        if (now >= end) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)(end - now), QS_ALLINPUT);
    }
}

static HICON MakeIcon(COLORREF color) {
    const int size = 16;
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP colorBmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    for (int i = 0; i < size * size; ++i)
        ((DWORD*)bits)[i] = 0xFF000000 | (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii = {TRUE, 0, 0, mask, colorBmp};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(mask);
    return icon;
}

static const GUID kGuidGamma = {0x7a1c0e55, 0x3b2d, 0x4f61, {0x9a, 0x10, 0x5e, 0x2b, 0x44, 0x71, 0x0c, 0xd3}};

// One Shell_NotifyIcon message to the fake taskbar, as shell32 sends it.
static LRESULT Notify(DWORD message, UINT id, UINT flags, const wchar_t* tip = nullptr, HICON icon = nullptr,
                      UINT version = 0, const GUID* guid = nullptr) {
    WireTrayData d = {};
    d.dwSignature = kTraySignature;
    d.dwMessage = message;
    d.nid.cbSize = sizeof(d.nid);
    d.nid.hWnd = (DWORD)(ULONG_PTR)g_owner;
    d.nid.uID = id;
    d.nid.uFlags = flags | (guid ? NIF_GUID : 0);
    d.nid.uCallbackMessage = WM_APP + 50;
    d.nid.hIcon = (DWORD)(ULONG_PTR)icon;
    if (tip) lstrcpynW(d.nid.szTip, tip, ARRAYSIZE(d.nid.szTip));
    d.nid.uVersion = version;
    if (guid) d.nid.guidItem = *guid;
    COPYDATASTRUCT cds = {1, sizeof(d), &d};
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    const LRESULT r = SendMessageW(g_fakeTray, WM_COPYDATA, (WPARAM)g_owner, (LPARAM)&cds);
    QueryPerformanceCounter(&b);
    const double ms = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart;
    if (ms > g_slowestMs) g_slowestMs = ms;
    return r;
}

// ---------------------------------------------------------------------------
// tapcore.exe and its records
// ---------------------------------------------------------------------------

static std::wstring g_dir, g_logBase, g_log; // g_log: the log of the current run, "LOG.N"; readable once it has ended
static int g_run;
static PROCESS_INFORMATION g_proc;

static bool StartCore() {
    g_log = g_logBase + L"." + std::to_wstring(++g_run);
    std::wstring cmd = L"\"" + g_dir + L"tapcore.exe\" --no-broadcast --log \"" + g_log + L"\"";
    STARTUPINFOW si = {sizeof(si)};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &g_proc)) return false;
    for (int i = 0; i < 100 && !FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr); ++i) Pump(50);
    return FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr) != nullptr;
}

static bool StopCore() {
    if (!g_proc.hProcess) return true;
    if (HWND cmd = FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr)) PostMessageW(cmd, WM_CLOSE, 0, 0);
    bool ended = false;
    for (int i = 0; i < 100 && !ended; ++i) {
        ended = WaitForSingleObject(g_proc.hProcess, 0) == WAIT_OBJECT_0;
        if (!ended) Pump(50);
    }
    if (!ended) TerminateProcess(g_proc.hProcess, 1); // our own test copy
    CloseHandle(g_proc.hProcess);
    CloseHandle(g_proc.hThread);
    g_proc = {};
    return ended;
}

static void SuspendCore(bool suspend) {
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 t = {sizeof(t)};
    for (BOOL more = Thread32First(list, &t); more; more = Thread32Next(list, &t)) {
        if (t.th32OwnerProcessID != g_proc.dwProcessId) continue;
        if (HANDLE th = OpenThread(THREAD_SUSPEND_RESUME, FALSE, t.th32ThreadID)) {
            if (suspend) SuspendThread(th);
            else ResumeThread(th);
            CloseHandle(th);
        }
    }
    CloseHandle(list);
}

static bool ReadIcons(TrayCoreData* copy) {
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_MAPPING_NAME);
    if (!map) return false;
    const TrayCoreData* shared = (const TrayCoreData*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
    const bool ok = shared && TrayCoreRead(shared, copy);
    if (shared) UnmapViewOfFile(shared);
    CloseHandle(map);
    return ok;
}

static const TrayCoreIcon* FindRecord(const TrayCoreData& data, UINT id) {
    for (const TrayCoreIcon& ic : data.icons)
        if (ic.used && ic.hwnd == (UINT32)(ULONG_PTR)g_owner && ic.id == id) return &ic;
    return nullptr;
}

static int CountRecords(const TrayCoreData& data) {
    int n = 0;
    for (const TrayCoreIcon& ic : data.icons) n += ic.used && ic.pid == GetCurrentProcessId();
    return n;
}

// Waits until the records show what is expected, or 4 s have gone by.
template <class F> static bool WaitFor(F expected) {
    static TrayCoreData data; // large
    for (int i = 0; i < 80; ++i) {
        if (ReadIcons(&data) && expected(data)) return true;
        Pump(50);
    }
    return false;
}

static bool TipIs(const TrayCoreData& data, UINT id, const wchar_t* tip) {
    const TrayCoreIcon* ic = FindRecord(data, id);
    return ic && wcscmp(ic->tip, tip) == 0;
}

static bool ReadTask(TrayCoreTask* out) {
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_TASKS_MAPPING_NAME);
    if (!map) return false;
    const TrayCoreTasks* shared = (const TrayCoreTasks*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
    static TrayCoreTasks copy;
    bool found = false;
    if (shared && TrayCoreReadTasks(shared, &copy))
        for (const TrayCoreTask& t : copy.tasks)
            if (t.used && t.hwnd == (UINT32)(ULONG_PTR)g_owner) {
                *out = t;
                found = true;
            }
    if (shared) UnmapViewOfFile(shared);
    CloseHandle(map);
    return found;
}

static bool LogHas(const wchar_t* text) { // traycore keeps its log to itself while it runs
    FILE* f = _wfopen(g_log.c_str(), L"rb");
    if (!f) return false;
    std::string bytes;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) bytes.append(buf, n);
    fclose(f);
    std::wstring wide(bytes.size(), L'\0');
    wide.resize(MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), wide.data(), (int)wide.size()));
    return wide.find(text) != std::wstring::npos;
}

static const wchar_t kTestKey[] = L"Software\\noexplorer\\TapTest";

// As Windhawk does when the mod is switched on (0) or off (1).
static void SwitchMod(DWORD disabled) {
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\noexplorer\\TapTest\\Mods\\local@traycore-tap", L"Disabled", REG_DWORD,
                    &disabled, sizeof(disabled));
}

static DWORD CorePidOfWindow(const wchar_t* cls) {
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, cls, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == g_proc.dwProcessId) return pid;
    }
    return 0;
}

// ---------------------------------------------------------------------------

int wmain(int argc, wchar_t** argv) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    g_dir = self;
    g_dir.resize(g_dir.find_last_of(L'\\') + 1);
    g_logBase = argc > 1 ? argv[1] : g_dir + L"tapcore.log";

    if (FindWindowW(TRAYCORE_WINDOW_CLASS, nullptr) || FindWindowExW(HWND_MESSAGE, nullptr, TAP_CLASS, nullptr)) {
        wprintf(L"FAIL: a tapcore.exe or another taptest.exe is already running\n");
        return 1;
    }

    RegDeleteTreeW(HKEY_CURRENT_USER, kTestKey); // the mod counts as not installed
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc = {};
    wc.hInstance = inst;
    wc.lpfnWndProc = FakeTrayProc;
    wc.lpszClassName = TAP_TRAY_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = FakeBandProc;
    wc.lpszClassName = L"TapTestBand";
    RegisterClassW(&wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"TapTestIcons";
    RegisterClassW(&wc);
    g_fakeTray = CreateWindowExW(WS_EX_TOOLWINDOW, TAP_TRAY_CLASS, nullptr, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    g_fakeBand = CreateWindowExW(0, L"TapTestBand", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    g_owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"TapTestIcons", nullptr, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    HICON red = MakeIcon(RGB(220, 40, 40)), green = MakeIcon(RGB(40, 200, 60)), blue = MakeIcon(RGB(40, 80, 230));

    wprintf(L"Mod loaded, before traycore runs\n");
    Wh_ModInit();
    Wh_ModAfterInit();
    Check(g_fakeTray != nullptr && g_tray == g_fakeTray, L"the mod watches the fake taskbar window");
    Notify(NIM_ADD, 1, NIF_MESSAGE | NIF_ICON | NIF_TIP, L"Alpha", red);
    Notify(NIM_SETVERSION, 1, 0, nullptr, nullptr, 4);
    Notify(NIM_ADD, 2, NIF_MESSAGE | NIF_ICON | NIF_TIP, L"Beta", green);
    Notify(NIM_ADD, 3, NIF_MESSAGE | NIF_ICON | NIF_TIP, L"Gamma", blue, 0, &kGuidGamma);
    Notify(NIM_MODIFY, 2, NIF_TIP, L"Beta 2");
    Check(g_explorerIcons.size() == 3, L"Explorer (the fake taskbar) got the icons through the mod");

    wprintf(L"traycore starts: it gets the list\n");
    Check(StartCore(), L"tapcore.exe started");
    Check(WaitFor([](const TrayCoreData& d) {
              const TrayCoreIcon* a = FindRecord(d, 1);
              return CountRecords(d) == 3 && TipIs(d, 1, L"Alpha") && TipIs(d, 2, L"Beta 2") && a->version == 4 &&
                     a->hicon && a->callbackMsg == WM_APP + 50 && _wcsicmp(a->exe, L"taptest.exe") == 0;
          }),
          L"all three icons recorded, with tip, icon, version, callback and program");
    Check(WaitFor([](const TrayCoreData& d) {
              for (const TrayCoreIcon& ic : d.icons)
                  if (ic.used && (ic.flags & TRAYCORE_HASGUID) && IsEqualGUID(ic.guid, kGuidGamma)) return wcscmp(ic.tip, L"Gamma") == 0;
              return false;
          }),
          L"the icon named by a GUID is recorded with its GUID");
    Check(CorePidOfWindow(TAP_TRAY_CLASS) == 0, L"traycore made no taskbar window of its own");

    wprintf(L"Changes while both run\n");
    Notify(NIM_MODIFY, 1, NIF_TIP | NIF_ICON, L"Alpha 2", green);
    Notify(NIM_DELETE, 2, 0);
    Notify(NIM_ADD, 4, NIF_MESSAGE | NIF_ICON | NIF_TIP, L"Delta", red);
    Check(WaitFor([](const TrayCoreData& d) {
              return CountRecords(d) == 3 && TipIs(d, 1, L"Alpha 2") && !FindRecord(d, 2) && TipIs(d, 4, L"Delta");
          }),
          L"a change, a removal and a new icon arrive");

    wprintf(L"Taskbar button calls\n");
    SetPropW(g_fakeTray, TAP_BAND_PROP, g_fakeBand);
    Pump(1500); // the mod looks for the button window once a second
    Check(g_band == g_fakeBand, L"the mod watches the taskbar button window");
    PostMessageW(g_fakeBand, kBandProgressState, (WPARAM)g_owner, 2 /* TBPF_NORMAL */);
    PostMessageW(g_fakeBand, kBandProgressValue, (WPARAM)g_owner, 32768);
    SendMessageW(g_fakeBand, kBandOverlayIcon, (WPARAM)g_owner, (LPARAM)blue);
    const wchar_t text[] = L"Busy";
    HANDLE shared = SHAllocShared(text, sizeof(text), GetCurrentProcessId());
    SendMessageW(g_fakeBand, kBandOverlayText, (WPARAM)g_owner, (LPARAM)shared);
    SHFreeShared(shared, GetCurrentProcessId());
    TrayCoreTask task = {};
    bool gotTask = false;
    for (int i = 0; i < 80 && !gotTask; ++i) {
        gotTask = ReadTask(&task) && task.progressValue == 32768 && task.overlay && wcscmp(task.overlayText, L"Busy") == 0;
        if (!gotTask) Pump(50);
    }
    Check(gotTask && task.progressState == TRAYCORE_PROGRESS_NORMAL, L"progress, overlay icon and its text recorded");

    wprintf(L"traycore hangs for 5 s while an icon changes 600 times\n");
    g_slowestMs = 0;
    SuspendCore(true);
    wchar_t tip[32] = L"";
    for (int i = 1; i <= 600; ++i) {
        swprintf(tip, ARRAYSIZE(tip), L"Alpha %d", i);
        Notify(NIM_MODIFY, 1, NIF_TIP | NIF_ICON, tip, (i & 1) ? red : green);
        if (i % 120 == 0) Pump(1000);
    }
    wprintf(L"    the longest message took %.2f ms\n", g_slowestMs);
    Check(g_slowestMs < 20, L"Explorer's thread did not wait for traycore");
    SuspendCore(false);
    Check(WaitFor([](const TrayCoreData& d) { return TipIs(d, 1, L"Alpha 600"); }),
          L"afterwards traycore has the last state (the list was sent again)");

    wprintf(L"traycore ends and starts again\n");
    Check(StopCore(), L"tapcore.exe ended");
    Check(LogHas(L"the Windhawk mod is there"), L"traycore's log says the mod is there");
    Notify(NIM_MODIFY, 1, NIF_TIP, L"Alpha after");
    Notify(NIM_DELETE, 4, 0);
    Check(StartCore(), L"tapcore.exe started again");
    Check(WaitFor([](const TrayCoreData& d) {
              return CountRecords(d) == 2 && TipIs(d, 1, L"Alpha after") && !FindRecord(d, 4) && FindRecord(d, 1)->version == 4;
          }),
          L"it got the list as it is now");

    wprintf(L"The mod is switched on but gone for 4 s (Explorer restarting)\n");
    SwitchMod(0);
    Wh_ModUninit();
    Pump(4000);
    Check(CorePidOfWindow(TAP_TRAY_CLASS) == 0, L"traycore made no taskbar window of its own meanwhile");
    Wh_ModInit();
    Wh_ModAfterInit();
    Pump(1000);
    Notify(NIM_MODIFY, 1, NIF_TIP, L"Alpha back");
    Check(WaitFor([](const TrayCoreData& d) { return TipIs(d, 1, L"Alpha back"); }), L"traycore uses the mod again");

    wprintf(L"The mod is switched off\n");
    SwitchMod(1);
    Wh_ModUninit();
    bool own = false;
    for (int i = 0; i < 100 && !own; ++i) {
        own = CorePidOfWindow(TAP_TRAY_CLASS) != 0;
        if (!own) Pump(100);
    }
    Check(own, L"traycore made its own taskbar window again");
    Notify(NIM_MODIFY, 1, NIF_TIP, L"Alpha unwatched");
    Pump(500);
    Check(WaitFor([](const TrayCoreData& d) { return TipIs(d, 1, L"Alpha back"); }),
          L"the fake taskbar's messages no longer reach traycore");

    Check(StopCore(), L"tapcore.exe ended");
    Check(LogHas(L"waiting for it, with no taskbar window of our own"), L"traycore's log says it waited for the switched-on mod");
    Check(LogHas(L"the Windhawk mod is gone"), L"traycore's log says the mod is gone");

    wprintf(L"traycore starts while the mod is switched on but not there yet (logon)\n");
    SwitchMod(0);
    Check(StartCore(), L"tapcore.exe started");
    Pump(4000);
    Check(CorePidOfWindow(TAP_TRAY_CLASS) == 0, L"traycore made no taskbar window of its own while waiting");
    Wh_ModInit();
    Wh_ModAfterInit();
    Pump(1000);
    Notify(NIM_ADD, 5, NIF_MESSAGE | NIF_ICON | NIF_TIP, L"Epsilon", blue);
    Notify(NIM_MODIFY, 1, NIF_TIP, L"Alpha seen"); // an icon from before the mod was loaded
    Check(WaitFor([](const TrayCoreData& d) { return TipIs(d, 5, L"Epsilon") && TipIs(d, 1, L"Alpha seen"); }),
          L"once the mod is there, traycore gets new icons and ones from before the mod");
    Check(CorePidOfWindow(TAP_TRAY_CLASS) == 0, L"and still has no taskbar window of its own");
    Check(StopCore(), L"tapcore.exe ended");
    Check(LogHas(L"waited") && LogHas(L"for the Windhawk mod"), L"traycore's log says it waited for the mod at the start");
    Wh_ModUninit();
    RegDeleteTreeW(HKEY_CURRENT_USER, kTestKey);
    DestroyWindow(g_owner);
    DestroyWindow(g_fakeBand);
    DestroyWindow(g_fakeTray);
    DestroyIcon(red);
    DestroyIcon(green);
    DestroyIcon(blue);
    wprintf(g_failed ? L"FAIL: %d check(s) failed\n" : L"PASS\n", g_failed);
    return g_failed ? 1 : 0;
}
