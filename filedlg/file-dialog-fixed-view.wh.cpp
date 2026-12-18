// ==WindhawkMod==
// @id              file-dialog-fixed-view
// @name            File Dialog Fixed View
// @description     Opens the Open, Save As and folder dialogs of every program at one size, in Details view, with a fixed set of columns
// @version         0.2
// @author          JR
// @include         *
// @compilerOptions -lole32 -lshell32 -lpropsys -luuid
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# File Dialog Fixed View

Windows remembers the size of the Open / Save As dialog per program, and its
view (icons, details, columns) per folder. So the dialog looks different every
time. This mod makes it the same every time:

- **One size.** The dialog opens at the size set below, centred on the monitor
  of the program that opened it.
- **Details view.** Every folder is shown in Details view.
- **Fixed columns.** Folders on a disk get the columns listed below, in that
  order, with those widths, and optionally a fixed sort order.

It works on:

- the modern Open / Save As dialog, also in its "pick a folder" form,
- the older dialog with the places bar on the left, which some programs still
  show because they add their own controls to it (optional).

It does not touch dialogs that a program draws by itself, the "Browse For
Folder" tree, or File Explorer windows.

Changes made by hand in an open dialog last until the next folder: each folder
that is opened gets the fixed view again.

## Columns

Each column is a Windows property name and a width in pixels (at 100 % scaling).
Common names:

- `System.ItemNameDisplay` - Name
- `System.DateModified` - Date modified
- `System.ItemTypeText` - Type
- `System.Size` - Size
- `System.DateCreated` - Date created
- `System.FileAttributes` - Attributes

A name Windows does not know is skipped. Places that are not folders on a disk
(This PC, Network, libraries, search results) keep their own columns.

## How it works

The mod notices when a program creates the window that lists the files. If that
window sits in a file dialog, it asks the dialog for its file list and sets the
view through the same Windows interfaces File Explorer uses. No private Windows
functions are hooked.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- size:
  - enabled: true
    $name: Set the size
  - width: 1400
    $name: Width
    $description: In pixels at 100 % scaling. Never larger than the monitor's work area.
  - height: 900
    $name: Height
  - center: true
    $name: Centre on the monitor
    $description: The monitor of the program that opened the dialog. When off, the dialog keeps its place.
  $name: Dialog size
- details: true
  $name: Details view
  $description: Show every folder in Details view.
- columns:
  - - property: System.ItemNameDisplay
      $name: Property name
    - width: 420
      $name: Width
      $description: In pixels at 100 % scaling. 0 keeps the width Windows gives the column.
  - - property: System.DateModified
    - width: 150
  - - property: System.ItemTypeText
    - width: 180
  - - property: System.Size
    - width: 100
  $name: Columns
  $description: Columns of folders on a disk, in this order. Leave the first property name empty to keep Windows' columns.
- sort_property: ""
  $name: Sort by
  $description: Property name to sort by, for example System.DateModified. Empty keeps the sort order of the folder.
- sort_descending: false
  $name: Sort descending
- old_dialogs: true
  $name: Also the older dialog
  $description: The dialog with the places bar on the left, shown by programs that add their own controls to it.
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propsys.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <map>
#include <vector>

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

struct Column {
    PROPERTYKEY key;
    int width; // pixels at 96 DPI, 0 = leave it
};

struct Settings {
    bool size = true;
    int width = 1400, height = 900; // pixels at 96 DPI
    bool center = true;
    bool details = true;
    std::vector<Column> columns;
    bool sort = false;
    PROPERTYKEY sortKey = {};
    bool sortDescending = false;
    bool oldDialogs = true;
};

static std::mutex g_settingsMutex;
static std::shared_ptr<const Settings> g_settings;

static std::shared_ptr<const Settings> GetSettings() {
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    return g_settings;
}

static void LoadSettings() {
    auto s = std::make_shared<Settings>();
    s->size = Wh_GetIntSetting(L"size.enabled") != 0;
    s->width = Wh_GetIntSetting(L"size.width");
    s->height = Wh_GetIntSetting(L"size.height");
    s->center = Wh_GetIntSetting(L"size.center") != 0;
    s->details = Wh_GetIntSetting(L"details") != 0;
    s->oldDialogs = Wh_GetIntSetting(L"old_dialogs") != 0;
    s->sortDescending = Wh_GetIntSetting(L"sort_descending") != 0;

    for (int i = 0; i < 32; ++i) {
        PCWSTR name = Wh_GetStringSetting(L"columns[%d].property", i);
        const bool last = !name || !*name;
        Column column = {};
        const bool known = !last && SUCCEEDED(PSGetPropertyKeyFromName(name, &column.key));
        if (!last && !known) Wh_Log(L"column \"%s\" is not a property Windows knows: skipped", name);
        Wh_FreeStringSetting(name);
        if (last) break;
        if (!known) continue;
        column.width = Wh_GetIntSetting(L"columns[%d].width", i);
        bool twice = false;
        for (const Column& have : s->columns) twice = twice || IsEqualPropertyKey(have.key, column.key);
        if (!twice) s->columns.push_back(column);
    }

    PCWSTR sortName = Wh_GetStringSetting(L"sort_property");
    s->sort = sortName && *sortName && SUCCEEDED(PSGetPropertyKeyFromName(sortName, &s->sortKey));
    Wh_FreeStringSetting(sortName);

    Wh_Log(L"settings: size %d (%d x %d, centre %d), details %d, %d columns, sort %d, old dialogs %d", (int)s->size, s->width,
           s->height, (int)s->center, (int)s->details, (int)s->columns.size(), (int)s->sort, (int)s->oldDialogs);
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    g_settings = s;
}

// ---------------------------------------------------------------------------
// Which dialog is it
// ---------------------------------------------------------------------------

enum class DialogKind { None, Modern, Old };

static bool HasClass(HWND hwnd, PCWSTR name) {
    WCHAR cls[64];
    return GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) && wcscmp(cls, name) == 0;
}

// "view" is a window of class SHELLDLL_DefView: the part of the shell that
// lists a folder's items. It sits in a file dialog when its top window is a
// dialog and it is where those dialogs keep it:
//   modern dialog  somewhere below a DUIViewWndClassName window
//   older dialog   a direct child of the dialog with the control id "lst2"
// Anything else (File Explorer, the desktop, a program's own browser) is not ours.
static DialogKind KindOfDialog(HWND dialog, HWND view) {
    if (!dialog || dialog == view || !HasClass(dialog, L"#32770")) return DialogKind::None;
    // The dialog answers with a pointer (see ApplyToView), which only means something
    // on its own thread. A file dialog and its list always share one thread.
    if (GetWindowThreadProcessId(dialog, nullptr) != GetCurrentThreadId()) return DialogKind::None;
    for (HWND h = GetParent(view); h && h != dialog; h = GetParent(h))
        if (HasClass(h, L"DUIViewWndClassName")) return DialogKind::Modern;
    const int fileListId = 0x0461; // "lst2" in the dialog templates of Windows
    if (GetParent(view) == dialog && GetDlgCtrlID(view) == fileListId) return DialogKind::Old;
    return DialogKind::None;
}

// ---------------------------------------------------------------------------
// Size
// ---------------------------------------------------------------------------

static int Smaller(int a, int b) { return a < b ? a : b; } // windows.h may or may not define min and max
static int Larger(int a, int b) { return a > b ? a : b; }

static std::mutex g_sizedMutex;
static std::vector<HWND> g_sized; // dialogs that have been given their size

// Gives a dialog the fixed size, once. Later folders in the same dialog leave
// it alone, so the user can still resize it by hand.
static void SizeDialogOnce(HWND dialog, const Settings& s) {
    if (!s.size || s.width <= 0 || s.height <= 0) return;
    {
        std::lock_guard<std::mutex> lock(g_sizedMutex);
        for (size_t i = g_sized.size(); i-- > 0;) {
            if (g_sized[i] == dialog) return;
            if (!IsWindow(g_sized[i])) g_sized.erase(g_sized.begin() + i);
        }
        g_sized.push_back(dialog);
    }
    // A dialog without a sizing border does not move its controls when resized.
    if (!(GetWindowLongPtrW(dialog, GWL_STYLE) & WS_THICKFRAME) || IsZoomed(dialog) || IsIconic(dialog)) return;

    const HWND owner = GetWindow(dialog, GW_OWNER);
    const HMONITOR monitor = MonitorFromWindow(owner && IsWindowVisible(owner) && !IsIconic(owner) ? owner : dialog,
                                               MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    RECT now;
    if (!GetMonitorInfoW(monitor, &mi) || !GetWindowRect(dialog, &now)) return;
    const int dpi = (int)GetDpiForWindow(dialog);
    const int areaW = mi.rcWork.right - mi.rcWork.left, areaH = mi.rcWork.bottom - mi.rcWork.top;
    const int w = Smaller(MulDiv(s.width, dpi ? dpi : 96, 96), areaW), h = Smaller(MulDiv(s.height, dpi ? dpi : 96, 96), areaH);
    int x = now.left, y = now.top;
    if (s.center) {
        x = mi.rcWork.left + (areaW - w) / 2;
        y = mi.rcWork.top + (areaH - h) / 2;
    } else { // keep the place, but stay on the monitor
        x = Larger(mi.rcWork.left, Smaller(x, mi.rcWork.right - w));
        y = Larger(mi.rcWork.top, Smaller(y, mi.rcWork.bottom - h));
    }
    SetWindowPos(dialog, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    Wh_Log(L"dialog %p sized to %d x %d at %d,%d", dialog, w, h, x, y);
}

// ---------------------------------------------------------------------------
// View, columns, sort order
// ---------------------------------------------------------------------------

template <typename T> struct Com { // releases the interface when it goes out of scope
    T* p = nullptr;
    ~Com() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
};

// Folders on a disk have the usual file columns. Other places (This PC, Network,
// libraries, search results) have columns of their own that fit them better.
static bool IsFolderOnDisk(IFolderView2* folderView) {
    Com<IPersistFolder2> folder;
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(folderView->GetFolder(IID_PPV_ARGS(&folder.p))) || FAILED(folder->GetCurFolder(&pidl)) || !pidl) return false;
    WCHAR path[MAX_PATH];
    const bool onDisk = SHGetPathFromIDListW(pidl, path) != FALSE;
    CoTaskMemFree(pidl);
    return onDisk;
}

// Sets up the folder that "view" shows. Returns false when the dialog is not
// ready for it yet (worth another try a little later).
static bool ApplyToView(HWND dialog, HWND view, const Settings& s) {
    // File dialogs answer this message with their IShellBrowser, which is not
    // counted for the caller. It is the same message File Explorer answers.
    const UINT getShellBrowser = WM_USER + 7;
    IShellBrowser* borrowed = (IShellBrowser*)SendMessageW(dialog, getShellBrowser, 0, 0);
    if (!borrowed) return false;
    Com<IShellBrowser> browser;
    browser.p = borrowed;
    browser.p->AddRef();

    Com<IShellView> shellView;
    HWND active = nullptr;
    if (FAILED(browser->QueryActiveShellView(&shellView.p)) || !shellView.p || FAILED(shellView->GetWindow(&active))) return false;
    if (active != view) return false; // the dialog is still on its way to this folder

    Com<IFolderView2> folderView;
    if (FAILED(shellView->QueryInterface(IID_PPV_ARGS(&folderView.p)))) return true; // not a view we can set up

    if (s.details) {
        UINT mode = 0;
        if (SUCCEEDED(folderView->GetCurrentViewMode(&mode)) && mode != FVM_DETAILS) folderView->SetCurrentViewMode(FVM_DETAILS);
    }

    if (!IsFolderOnDisk(folderView.p)) return true;

    Com<IColumnManager> columns;
    if (!s.columns.empty() && SUCCEEDED(shellView->QueryInterface(IID_PPV_ARGS(&columns.p)))) {
        std::vector<PROPERTYKEY> keys;
        for (const Column& column : s.columns) keys.push_back(column.key);
        const HRESULT hr = columns->SetColumns(keys.data(), (UINT)keys.size());
        if (FAILED(hr)) Wh_Log(L"SetColumns failed: 0x%08X", (unsigned)hr);
        const int dpi = (int)GetDpiForWindow(view);
        for (const Column& column : s.columns) {
            if (column.width <= 0) continue;
            CM_COLUMNINFO info = {};
            info.cbSize = sizeof(info);
            info.dwMask = CM_MASK_WIDTH;
            info.uWidth = (UINT)MulDiv(column.width, dpi ? dpi : 96, 96);
            columns->SetColumnInfo(column.key, &info);
        }
    }

    if (s.sort) {
        SORTCOLUMN sort = {};
        sort.propkey = s.sortKey;
        sort.direction = s.sortDescending ? SORT_DESCENDING : SORT_ASCENDING;
        folderView->SetSortColumns(&sort, 1);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Noticing a new file list
// ---------------------------------------------------------------------------
//
// The file list window is created while the dialog is still being put together
// (and again for every folder the user opens), so the work is done a moment
// later, from a timer on the same thread. Every thread that shows a dialog
// runs a message loop, which is what drives the timer.

struct Pending {
    HWND view;
    int tries;
};

static std::mutex g_pendingMutex;
static std::map<std::pair<DWORD, UINT_PTR>, Pending> g_pending; // by thread and timer id
static std::atomic<int> g_pendingCount;                 // timers that have not fired for the last time
static std::atomic<bool> g_unloading;

static void CALLBACK OnTimer(HWND, UINT, UINT_PTR id, DWORD);

static void Schedule(HWND view, int tries, UINT delayMs) {
    ++g_pendingCount; // first, so that Wh_ModUninit cannot miss a timer about to be made
    if (g_unloading) {
        --g_pendingCount;
        return;
    }
    std::lock_guard<std::mutex> lock(g_pendingMutex); // held until the entry exists: the timer cannot fire before
    const UINT_PTR id = SetTimer(nullptr, 0, delayMs, OnTimer);
    if (!id) {
        --g_pendingCount;
        return;
    }
    g_pending[{GetCurrentThreadId(), id}] = {view, tries};
}

static void CALLBACK OnTimer(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    Pending pending = {};
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        const auto found = g_pending.find({GetCurrentThreadId(), id});
        if (found == g_pending.end()) return; // a timer of somebody else on this thread
        pending = found->second;
        g_pending.erase(found);
    }
    const auto settings = GetSettings();
    bool again = false;
    if (!g_unloading && settings && IsWindow(pending.view)) {
        const HWND dialog = GetAncestor(pending.view, GA_ROOT);
        const DialogKind kind = KindOfDialog(dialog, pending.view);
        if (kind == DialogKind::None) {
            again = pending.tries < 2; // the window may not be in its final place yet
        } else if (kind == DialogKind::Modern || settings->oldDialogs) {
            SizeDialogOnce(dialog, *settings);
            again = !ApplyToView(dialog, pending.view, *settings) && pending.tries < 20;
            if (!again) Wh_Log(L"%s dialog %p, view %p: done after %d tries", kind == DialogKind::Modern ? L"modern" : L"older",
                               dialog, pending.view, pending.tries + 1);
        }
    }
    if (again) Schedule(pending.view, pending.tries + 1, 60);
    --g_pendingCount;
}

// Called for every window this process creates.
static void OnWindowCreated(HWND hwnd) {
    if (g_unloading || !HasClass(hwnd, L"SHELLDLL_DefView")) return;
    Schedule(hwnd, 0, 30);
}

using CreateWindowExW_t = decltype(&CreateWindowExW);
static CreateWindowExW_t CreateWindowExW_Original;

static HWND WINAPI CreateWindowExW_Hook(DWORD exStyle, LPCWSTR className, LPCWSTR windowName, DWORD style, int x, int y, int width,
                                        int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID param) {
    const HWND hwnd = CreateWindowExW_Original(exStyle, className, windowName, style, x, y, width, height, parent, menu, instance,
                                               param);
    if (hwnd) OnWindowCreated(hwnd);
    return hwnd;
}

// ---------------------------------------------------------------------------
// Windhawk entry points
// ---------------------------------------------------------------------------

BOOL Wh_ModInit() {
    LoadSettings();
    if (!Wh_SetFunctionHook((void*)CreateWindowExW, (void*)CreateWindowExW_Hook, (void**)&CreateWindowExW_Original)) {
        Wh_Log(L"cannot hook CreateWindowExW");
        return FALSE;
    }
    return TRUE;
}

void Wh_ModSettingsChanged() {
    LoadSettings();
}

// A timer that fires after the mod's code is gone would crash the program, so
// wait for the last one. They live for a second or two at most, unless their
// thread is stuck (a dialog waiting for a network folder). Then the mod's code
// is kept in the program instead: a little memory, and no crash.
void Wh_ModUninit() {
    g_unloading = true;
    for (int i = 0; i < 100 && g_pendingCount > 0; ++i) Sleep(50);
    if (g_pendingCount > 0) {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)(void*)&OnTimer, &self);
        Wh_Log(L"%d timers still pending: the mod stays loaded in this program", (int)g_pendingCount);
    }
}
