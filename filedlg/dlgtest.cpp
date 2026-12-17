// dlgtest.cpp - runs the mod's code against real file dialogs, without Windhawk.
//
// The mod (file-dialog-fixed-view.wh.cpp) is compiled into this program as it
// is. Windhawk's functions are replaced by small stand-ins, and a hook of this
// program's own tells the mod about new windows. The program shows one dialog,
// lets the mod work on it, writes down what the dialog looks like, and closes it.
//
//   dlgtest.exe KIND REPORT [SECONDS] [name=value ...]
//     KIND      open | save | folder    the modern dialog
//               old | oldsave           the older dialog (the program adds a hook, as old programs do)
//     REPORT    file to write
//     SECONDS   how long the dialog stays open (default 2)
//     name=value  a setting of the mod, for example details=0 or size.width=1000,
//                 or columns[0].property=System.Size. Two more are for the test:
//                 test.folder=PATH  the folder the dialog starts in (default: the Windows folder)
//                 test.go=PATH      a folder the modern dialog is sent to after a second
//                 test.setmode=N    after a second, switch the view by hand (1 = icons, 3 = list, 4 = details)
//                 A path may also be a shell place such as ::{20D04FE0-3AEA-1069-A2D8-08002B30309D} (This PC).

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propsys.h>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "propsys.lib")

// ---------------------------------------------------------------------------
// Stand-ins for Windhawk
// ---------------------------------------------------------------------------

static FILE* g_out;
static std::map<std::wstring, std::wstring> g_values = {
    {L"size.enabled", L"1"},   {L"size.width", L"1400"},  {L"size.height", L"900"}, {L"size.center", L"1"},
    {L"details", L"1"},        {L"old_dialogs", L"1"},    {L"sort_property", L""},  {L"sort_descending", L"0"},
    {L"columns[0].property", L"System.ItemNameDisplay"},  {L"columns[0].width", L"420"},
    {L"columns[1].property", L"System.DateModified"},     {L"columns[1].width", L"150"},
    {L"columns[2].property", L"System.ItemTypeText"},     {L"columns[2].width", L"180"},
    {L"columns[3].property", L"System.Size"},             {L"columns[3].width", L"100"},
};

#define Wh_Log(format, ...) (fwprintf(g_out, L"[mod] " format L"\n", ##__VA_ARGS__), fflush(g_out))

static std::wstring SettingValue(PCWSTR name, va_list args) {
    WCHAR full[128];
    _vsnwprintf(full, ARRAYSIZE(full) - 1, name, args);
    full[ARRAYSIZE(full) - 1] = 0;
    const auto found = g_values.find(full);
    return found == g_values.end() ? L"" : found->second;
}
static int Wh_GetIntSetting(PCWSTR name, ...) {
    va_list args;
    va_start(args, name);
    const std::wstring value = SettingValue(name, args);
    va_end(args);
    return _wtoi(value.c_str());
}
static PCWSTR Wh_GetStringSetting(PCWSTR name, ...) {
    va_list args;
    va_start(args, name);
    const std::wstring value = SettingValue(name, args);
    va_end(args);
    return _wcsdup(value.c_str());
}
static void Wh_FreeStringSetting(PCWSTR text) { free((void*)text); }
static BOOL Wh_SetFunctionHook(void* target, void*, void** original) { // nothing is hooked here: see CbtProc
    *original = target;
    return TRUE;
}

#include "file-dialog-fixed-view.wh.cpp"

// ---------------------------------------------------------------------------
// The test
// ---------------------------------------------------------------------------

static HWND g_dialog; // the dialog under test: the first top-level dialog this thread creates
static HHOOK g_cbt;
static IFileDialog* g_modern; // the modern dialog while it is shown

// test.go: sends the open dialog to another folder, as a user would.
static void CALLBACK OnGo(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    if (!g_values[L"test.setmode"].empty() && g_dialog) { // what a user does with the "change your view" button
        IShellBrowser* browser = (IShellBrowser*)SendMessageW(g_dialog, WM_USER + 7, 0, 0);
        IShellView* shellView = nullptr;
        IFolderView2* folderView = nullptr;
        if (browser && SUCCEEDED(browser->QueryActiveShellView(&shellView)) && shellView) {
            if (SUCCEEDED(shellView->QueryInterface(IID_PPV_ARGS(&folderView)))) {
                const HRESULT hr = folderView->SetCurrentViewMode((UINT)_wtoi(g_values[L"test.setmode"].c_str()));
                fwprintf(g_out, L"view switched by hand to mode %s: 0x%08lX\n", g_values[L"test.setmode"].c_str(), hr);
                folderView->Release();
            }
            shellView->Release();
        }
    }
    IShellItem* to = nullptr;
    if (g_values[L"test.go"].empty()) return;
    if (!g_modern || FAILED(SHCreateItemFromParsingName(g_values[L"test.go"].c_str(), nullptr, IID_PPV_ARGS(&to)))) return;
    const HRESULT hr = g_modern->SetFolder(to);
    fwprintf(g_out, L"sent to %s: 0x%08lX\n", g_values[L"test.go"].c_str(), hr);
    to->Release();
}

// Stands in for the mod's hook of CreateWindowExW.
static LRESULT CALLBACK CbtProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HCBT_CREATEWND) {
        const HWND hwnd = (HWND)wp;
        const CREATESTRUCTW* cs = ((const CBT_CREATEWNDW*)lp)->lpcs;
        if (!g_dialog && !(cs->style & WS_CHILD) && HasClass(hwnd, L"#32770")) g_dialog = hwnd;
        OnWindowCreated(hwnd);
    }
    return CallNextHookEx(g_cbt, code, wp, lp);
}

static void PrintTree(HWND parent, int depth) {
    for (HWND h = GetWindow(parent, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        WCHAR cls[64] = L"";
        GetClassNameW(h, cls, ARRAYSIZE(cls));
        RECT r;
        GetWindowRect(h, &r);
        fwprintf(g_out, L"  %*s%s id=0x%X %s%ldx%ld\n", depth * 2, L"", cls, GetDlgCtrlID(h), IsWindowVisible(h) ? L"" : L"(hidden) ",
                 r.right - r.left, r.bottom - r.top);
        if (depth < 6) PrintTree(h, depth + 1);
    }
}

static HWND FindView(HWND parent) { // the visible file list window
    for (HWND h = GetWindow(parent, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (HasClass(h, L"SHELLDLL_DefView") && IsWindowVisible(h)) return h;
        if (const HWND inside = FindView(h)) return inside;
    }
    return nullptr;
}

// What the dialog looks like now, asked the same way the mod asks.
static void Report() {
    RECT r = {};
    GetWindowRect(g_dialog, &r);
    WCHAR title[128] = L"";
    GetWindowTextW(g_dialog, title, ARRAYSIZE(title));
    const HWND view = FindView(g_dialog);
    const DialogKind kind = view ? KindOfDialog(g_dialog, view) : DialogKind::None;
    fwprintf(g_out, L"dialog %p \"%s\" size %ld x %ld at %ld,%ld sizing border %d\n", g_dialog, title, r.right - r.left,
             r.bottom - r.top, r.left, r.top, (GetWindowLongPtrW(g_dialog, GWL_STYLE) & WS_THICKFRAME) != 0);
    fwprintf(g_out, L"kind %s\n", kind == DialogKind::Modern ? L"modern" : kind == DialogKind::Old ? L"old" : L"none");

    IShellBrowser* browser = (IShellBrowser*)SendMessageW(g_dialog, WM_USER + 7, 0, 0);
    fwprintf(g_out, L"shell browser from the dialog: %s\n", browser ? L"yes" : L"no");
    IShellView* shellView = nullptr;
    if (browser && SUCCEEDED(browser->QueryActiveShellView(&shellView)) && shellView) {
        IFolderView2* folderView = nullptr;
        if (SUCCEEDED(shellView->QueryInterface(IID_PPV_ARGS(&folderView)))) {
            UINT mode = 0;
            folderView->GetCurrentViewMode(&mode);
            int count = 0;
            folderView->ItemCount(SVGIO_ALLVIEW, &count);
            fwprintf(g_out, L"view mode %u (%s), %d items, folder on disk %d\n", mode, mode == FVM_DETAILS ? L"details" : L"not details",
                     count, IsFolderOnDisk(folderView));
            int sortCount = 0;
            SORTCOLUMN sort = {};
            if (SUCCEEDED(folderView->GetSortColumnCount(&sortCount)) && sortCount > 0 && SUCCEEDED(folderView->GetSortColumns(&sort, 1))) {
                PWSTR name = nullptr;
                PSGetNameFromPropertyKey(sort.propkey, &name);
                fwprintf(g_out, L"sort %s %s\n", name ? name : L"?", sort.direction == SORT_DESCENDING ? L"descending" : L"ascending");
                CoTaskMemFree(name);
            }
            folderView->Release();
        }
        IColumnManager* columns = nullptr;
        if (SUCCEEDED(shellView->QueryInterface(IID_PPV_ARGS(&columns)))) {
            UINT n = 0;
            PROPERTYKEY keys[32];
            columns->GetColumnCount(CM_ENUM_VISIBLE, &n);
            if (n > 32) n = 32;
            if (SUCCEEDED(columns->GetColumns(CM_ENUM_VISIBLE, keys, n))) {
                for (UINT i = 0; i < n; ++i) {
                    CM_COLUMNINFO info = {};
                    info.cbSize = sizeof(info);
                    info.dwMask = CM_MASK_WIDTH | CM_MASK_NAME;
                    columns->GetColumnInfo(keys[i], &info);
                    PWSTR name = nullptr;
                    PSGetNameFromPropertyKey(keys[i], &name);
                    fwprintf(g_out, L"column %u: %s \"%s\" width %u\n", i, name ? name : L"?", info.wszName, info.uWidth);
                    CoTaskMemFree(name);
                }
            }
            columns->Release();
        }
        shellView->Release();
    }
    fwprintf(g_out, L"windows:\n");
    PrintTree(g_dialog, 0);
    fflush(g_out);
}

static void CALLBACK OnEnd(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    if (!g_dialog || !IsWindow(g_dialog)) return;
    Report();
    PostMessageW(g_dialog, WM_COMMAND, IDCANCEL, 0);
}

static UINT_PTR CALLBACK OldDialogHook(HWND, UINT, WPARAM, LPARAM) { return 0; } // only there to get the older dialog

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) return 1;
    const std::wstring kind = argv[1];
    g_out = _wfopen(argv[2], L"w, ccs=UTF-8");
    if (!g_out) return 1;
    int seconds = 2;
    for (int i = 3; i < argc; ++i) {
        const wchar_t* eq = wcschr(argv[i], L'=');
        if (eq) g_values[std::wstring(argv[i], eq - argv[i])] = eq + 1;
        else seconds = _wtoi(argv[i]);
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Wh_ModInit();
    g_cbt = SetWindowsHookExW(WH_CBT, CbtProc, nullptr, GetCurrentThreadId());
    SetTimer(nullptr, 0, (UINT)seconds * 1000, OnEnd);

    WCHAR folder[MAX_PATH];
    GetWindowsDirectoryW(folder, MAX_PATH);
    if (!g_values[L"test.folder"].empty()) lstrcpynW(folder, g_values[L"test.folder"].c_str(), MAX_PATH);
    if (!g_values[L"test.go"].empty() || !g_values[L"test.setmode"].empty()) SetTimer(nullptr, 0, 1000, OnGo);
    if (kind == L"old" || kind == L"oldsave") {
        WCHAR file[MAX_PATH] = L"";
        OPENFILENAMEW ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrInitialDir = folder;
        ofn.lpstrFilter = L"All files\0*.*\0";
        ofn.lpstrTitle = L"dlgtest older dialog";
        ofn.Flags = OFN_EXPLORER | OFN_ENABLEHOOK | OFN_ENABLESIZING | OFN_HIDEREADONLY;
        ofn.lpfnHook = OldDialogHook;
        const BOOL ok = kind == L"old" ? GetOpenFileNameW(&ofn) : GetSaveFileNameW(&ofn);
        fwprintf(g_out, L"dialog returned %d (error %lu)\n", ok, CommDlgExtendedError());
    } else {
        IFileDialog* dialog = nullptr;
        HRESULT hr = CoCreateInstance(kind == L"save" ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&dialog));
        if (SUCCEEDED(hr)) {
            if (kind == L"folder") {
                DWORD options = 0;
                dialog->GetOptions(&options);
                dialog->SetOptions(options | FOS_PICKFOLDERS);
            }
            IShellItem* start = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(folder, nullptr, IID_PPV_ARGS(&start)))) {
                dialog->SetFolder(start);
                start->Release();
            }
            dialog->SetTitle(L"dlgtest modern dialog");
            g_modern = dialog;
            hr = dialog->Show(nullptr);
            g_modern = nullptr;
            dialog->Release();
        }
        fwprintf(g_out, L"dialog returned 0x%08lX\n", hr);
    }
    UnhookWindowsHookEx(g_cbt);
    Wh_ModUninit();
    fclose(g_out);
    CoUninitialize();
    return 0;
}
