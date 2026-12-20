// volpop.cpp - sound and microphone volume from the keyboard, for Windows 10/11
// with the taskbar hidden. It stands in for the volume and microphone icons and
// for the volume window that Windows shows on the volume keys.
//
// How it works
//   Hotkeys change the volume of the default output device and the default
//   microphone. A small bar shows the result for a moment; it never takes the
//   keyboard and clicks go through it. Another hotkey opens a panel with every
//   output device and microphone, where the keyboard sets each one's volume
//   and chooses the default. Below them are the programs that use the sound, each
//   with its own volume (a part of the device's, as in Windows' volume mixer).
//
//   A hotkey another program (or Windows itself: Win+F11) already has is caught
//   with a keyboard hook instead. That works in every window except those of
//   programs running as administrator.
//
//   The wheel over the taskbar changes the volume too, for the times the
//   taskbar is shown, and a tray icon shows the microphone: click mutes it,
//   right-click opens the panel, the wheel changes its level.
//
//   "Default" is the device Windows uses for multimedia (outputs) and for
//   communications (microphones).
//
// Use
//     Win+F9, Win+F11, Win+F12            sound: mute, down, up
//     Win+Shift+F9, +F11, +F12            microphone: mute, down, up
//     the keyboard's volume keys          sound
//     Win+F10                             open or close the panel
//     Win+Shift+F10                       make the next output device the default
//   In the panel: Up/Down choose a row, Left/Right its volume, PgUp/PgDn in
//   steps of ten, M mutes, Enter makes it the default, Esc closes.
//
// Usage
//   volpop.exe [--log FILE] [--hotkey NAME COMBO]
//   volpop.exe --do NAME     do it in the running instance (for scripts)
//   volpop.exe --exit        close the running instance
//
//   NAME is mute, down, up, mic_mute, mic_down, mic_up, panel or next_output.
//   --hotkey sets that one's hotkey and remembers it in volpop.ini, for example
//   "Ctrl+Alt+V", "Win+F8" or "none". It also works while the program is
//   running: the running one switches over.
//
//   volpop.ini, next to the program:
//     [keys]
//     mute=Win+F9              and so on, one line per NAME
//     media=1                  0: leave the keyboard's volume keys to Windows
//     [volume]
//     step=2                   percent per key press or wheel notch
//     wheel=1                  0: no wheel over the taskbar
//     [bar]
//     ms=1200                  how long the bar stays, 0: no bar
//     [icon]
//     microphone=1             0: no tray icon
//     [panel]
//     hints=1                  0: no key hints under the panel

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <initguid.h>
#include <windows.h>
#include <windowsx.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h> // after mmdeviceapi.h, which it needs
#include <shellapi.h>
#include <shellscalingapi.h>
#include <share.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../common/poplist.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "version.lib")
// Message boxes and other Windows controls with the current look (Common Controls version 6).
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' " \
                        "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const wchar_t kWindowClass[] = L"VolPopWindow"; // the panel; also the program's main window
static const wchar_t kBarClass[] = L"VolPopBar";
static const wchar_t kOverflowClass[] = L"TopLevelWindowForOverflowXamlIsland"; // Windows 11's flyout of hidden tray icons

enum Action { kMute, kDown, kUp, kMicMute, kMicDown, kMicUp, kPanel, kNextOutput, kActionCount };
struct ActionInfo {
    const wchar_t* name; // in the ini file and on the command line
    const wchar_t* hotkey;
    bool repeats; // holding the key down does it again and again
};
static const ActionInfo kActions[kActionCount] = {
    {L"mute", L"Win+F9", false},           {L"down", L"Win+F11", true},           {L"up", L"Win+F12", true},
    {L"mic_mute", L"Win+Shift+F9", false}, {L"mic_down", L"Win+Shift+F11", true}, {L"mic_up", L"Win+Shift+F12", true},
    {L"panel", L"Win+F10", false},         {L"next_output", L"Win+Shift+F10", false},
};
enum { kHotkeyCount = kActionCount + 3 }; // and the keyboard's three volume keys

enum { kTimerBar = 1, kTimerDevices = 2, kTimerPrograms = 3 };
enum : UINT {
    kMsgVolume = WM_APP + 1, // a device's volume changed
    kMsgDevices,             // devices came, went, or another one is the default
    kMsgTray,                // the tray icon
    kMsgAction,              // wParam: Action
    kMsgWheel,               // wParam: notches, lParam: the pointer's place (over a taskbar)
    kMsgReload,              // read the ini file again
};
enum { kTrayIconId = 1 };

struct Device { // or a program that uses the sound
    std::wstring id, name, detail; // "Headphones", "KT USB Audio"
    bool mic = false;
    bool isDefault = false;
    IAudioEndpointVolume* volume = nullptr;
    bool program = false; // then "sessions" in place of "volume"
    std::vector<ISimpleAudioVolume*> sessions; // a program can have several; they are set together
    int percent = 0;
    bool muted = false;
};

static HWND g_wnd, g_barWnd;
static std::vector<Device> g_devices; // outputs first, then microphones; while the panel is open also programs
static IMMDeviceEnumerator* g_enumerator;
static UINT g_msgTaskbarCreated;
static int g_step = 2, g_barMs = 1200;
static bool g_wheel = true, g_hints = true, g_wantIcon = true;
static std::wstring g_iniPath;
static FILE* g_log;

static void Log(const wchar_t* fmt, ...) { // main thread only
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

template <typename T>
static void Release(T** p) {
    if (*p) (*p)->Release();
    *p = nullptr;
}

// ---------------------------------------------------------------------------
// Audio devices
// ---------------------------------------------------------------------------

// Both listeners are called on Windows' audio threads: they only post a message.
// The objects live as long as the program, so the reference count is not used.
static std::atomic<bool> g_volumePosted;

class VolumeListener : public IAudioEndpointVolumeCallback {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (riid != __uuidof(IUnknown) && riid != __uuidof(IAudioEndpointVolumeCallback)) return E_NOINTERFACE;
        *out = this;
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
        if (!g_volumePosted.exchange(true) && !PostMessageW(g_wnd, kMsgVolume, 0, 0)) g_volumePosted = false;
        return S_OK;
    }
};

class DeviceListener : public IMMNotificationClient {
    static HRESULT Post() {
        PostMessageW(g_wnd, kMsgDevices, 0, 0);
        return S_OK;
    }

public:
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (riid != __uuidof(IUnknown) && riid != __uuidof(IMMNotificationClient)) return E_NOINTERFACE;
        *out = this;
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return Post(); }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return Post(); }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return Post(); }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return Post(); }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

static VolumeListener g_volumeListener;
static DeviceListener g_deviceListener;

static std::wstring DeviceId(IMMDevice* device) {
    LPWSTR id = nullptr;
    if (!device || FAILED(device->GetId(&id)) || !id) return L"";
    const std::wstring result = id;
    CoTaskMemFree(id);
    return result;
}

static std::wstring DefaultId(EDataFlow flow) {
    IMMDevice* device = nullptr;
    g_enumerator->GetDefaultAudioEndpoint(flow, flow == eRender ? eMultimedia : eCommunications, &device);
    const std::wstring id = DeviceId(device);
    Release(&device);
    return id;
}

static std::wstring DeviceText(IPropertyStore* store, const PROPERTYKEY& key) {
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring text;
    if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal) text = value.pwszVal;
    PropVariantClear(&value);
    return text;
}

static bool ReadVolume(Device* d) {
    float level = 0;
    BOOL muted = FALSE;
    if (d->program) {
        if (d->sessions.empty() || FAILED(d->sessions[0]->GetMasterVolume(&level)) || FAILED(d->sessions[0]->GetMute(&muted)))
            return false;
    } else if (!d->volume || FAILED(d->volume->GetMasterVolumeLevelScalar(&level)) || FAILED(d->volume->GetMute(&muted))) {
        return false;
    }
    d->percent = std::min(std::max((int)(level * 100 + 0.5f), 0), 100);
    d->muted = muted != FALSE;
    return true;
}

static void FreeDevice(Device* d) {
    if (d->volume) d->volume->UnregisterControlChangeNotify(&g_volumeListener);
    Release(&d->volume);
    for (ISimpleAudioVolume*& session : d->sessions) Release(&session);
    d->sessions.clear();
}

static void FreeDevices() {
    for (Device& d : g_devices) FreeDevice(&d);
    g_devices.clear();
}

static void LoadDevices() {
    FreeDevices();
    if (!g_enumerator) return;
    for (const EDataFlow flow : {eRender, eCapture}) {
        const std::wstring defaultId = DefaultId(flow);
        IMMDeviceCollection* all = nullptr;
        if (FAILED(g_enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &all))) continue;
        UINT count = 0;
        all->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(all->Item(i, &device))) continue;
            Device d;
            d.id = DeviceId(device);
            d.mic = flow == eCapture;
            d.isDefault = !d.id.empty() && d.id == defaultId;
            IPropertyStore* store = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store))) {
                d.name = DeviceText(store, PKEY_Device_DeviceDesc);
                d.detail = DeviceText(store, PKEY_DeviceInterface_FriendlyName);
                if (d.name.empty()) d.name = DeviceText(store, PKEY_Device_FriendlyName);
                Release(&store);
            }
            if (d.name.empty()) d.name = d.mic ? L"Microphone" : L"Output device";
            device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&d.volume);
            Release(&device);
            if (!ReadVolume(&d)) { // it went away in the meantime, or has no volume control
                Release(&d.volume);
                continue;
            }
            d.volume->RegisterControlChangeNotify(&g_volumeListener);
            Log(L"device %s%s \"%s\" (%s) %d%%%s", d.mic ? L"microphone" : L"output", d.isDefault ? L", default" : L"",
                d.name.c_str(), d.detail.c_str(), d.percent, d.muted ? L", muted" : L"");
            g_devices.push_back(d);
        }
        Release(&all);
    }
}

// What a program calls itself ("Google Chrome"), or its file name.
static std::wstring ProgramName(const std::wstring& path, const std::wstring& file) {
    static std::map<std::wstring, std::wstring> known;
    const auto found = known.find(path);
    if (found != known.end()) return found->second;
    std::wstring name;
    DWORD unused = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &unused);
    std::vector<BYTE> info(size);
    if (size && GetFileVersionInfoW(path.c_str(), 0, size, info.data())) {
        struct {
            WORD language, codepage;
        }* languages = nullptr;
        UINT bytes = 0;
        if (VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", (void**)&languages, &bytes) && bytes >= sizeof(*languages)) {
            wchar_t query[64];
            swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileDescription", languages->language, languages->codepage);
            wchar_t* text = nullptr;
            UINT length = 0;
            if (VerQueryValueW(info.data(), query, (void**)&text, &length) && text && length) name.assign(text, wcsnlen(text, length));
        }
    }
    while (!name.empty() && name.back() == L' ') name.pop_back();
    if (name.empty()) name = file;
    known[path] = name;
    return name;
}

// The programs that use an output device now or did a while ago, by name: what
// Windows' volume mixer lists. All sessions of one program make one row.
static std::vector<Device> FindPrograms() {
    std::vector<Device> programs;
    for (const Device& output : g_devices) {
        if (output.mic || output.program) continue;
        IMMDevice* device = nullptr;
        IAudioSessionManager2* manager = nullptr;
        IAudioSessionEnumerator* all = nullptr;
        int count = 0;
        if (SUCCEEDED(g_enumerator->GetDevice(output.id.c_str(), &device)) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&manager)) &&
            SUCCEEDED(manager->GetSessionEnumerator(&all)))
            all->GetCount(&count);
        for (int i = 0; i < count; ++i) {
            IAudioSessionControl* control = nullptr;
            IAudioSessionControl2* more = nullptr;
            ISimpleAudioVolume* volume = nullptr;
            AudioSessionState state = AudioSessionStateExpired;
            if (SUCCEEDED(all->GetSession(i, &control)) && SUCCEEDED(control->GetState(&state)) && state != AudioSessionStateExpired &&
                SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&more)) &&
                SUCCEEDED(control->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&volume))) {
                Device p;
                p.program = true;
                DWORD pid = 0;
                more->GetProcessId(&pid);
                if (more->IsSystemSoundsSession() == S_OK) {
                    p.id = L"program:system sounds";
                    p.name = L"System sounds";
                } else if (HANDLE process = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr) {
                    wchar_t path[MAX_PATH * 2];
                    DWORD length = ARRAYSIZE(path);
                    if (QueryFullProcessImageNameW(process, 0, path, &length)) {
                        const wchar_t* slash = wcsrchr(path, L'\\');
                        p.detail = slash ? slash + 1 : path;
                        p.id = std::wstring(L"program:") + path;
                        p.name = ProgramName(path, p.detail);
                        if (p.name == p.detail) p.detail.clear();
                    }
                    CloseHandle(process);
                }
                if (!p.id.empty()) { // else it has ended, or runs as another user
                    auto row = std::find_if(programs.begin(), programs.end(), [&](const Device& d) { return d.id == p.id; });
                    if (row == programs.end()) row = programs.insert(programs.end(), p);
                    row->sessions.push_back(volume);
                    volume = nullptr; // the row has it now
                }
            }
            Release(&volume);
            Release(&more);
            Release(&control);
        }
        Release(&all);
        Release(&manager);
        Release(&device);
    }
    for (size_t i = programs.size(); i-- > 0;) {
        if (ReadVolume(&programs[i])) continue;
        FreeDevice(&programs[i]);
        programs.erase(programs.begin() + i);
    }
    std::sort(programs.begin(), programs.end(), [](const Device& a, const Device& b) {
        const int order = _wcsicmp(a.name.c_str(), b.name.c_str());
        return order ? order < 0 : a.id < b.id;
    });
    return programs;
}

// Puts the programs of this moment after the devices, at most "room" of them.
// Returns true when they are not the same ones as before.
static bool LoadPrograms(size_t room) {
    std::vector<Device> now;
    if (room) now = FindPrograms();
    for (; now.size() > room; now.pop_back()) {
        Log(L"no room in the panel for \"%s\"", now.back().name.c_str());
        FreeDevice(&now.back());
    }
    std::vector<std::wstring> before, after;
    for (size_t i = 0; i < g_devices.size();) {
        if (!g_devices[i].program) {
            ++i;
            continue;
        }
        before.push_back(g_devices[i].id);
        FreeDevice(&g_devices[i]);
        g_devices.erase(g_devices.begin() + i);
    }
    for (Device& p : now) {
        after.push_back(p.id);
        g_devices.push_back(std::move(p));
    }
    return before != after;
}

static Device* DefaultDevice(bool mic) {
    for (Device& d : g_devices)
        if (d.mic == mic && d.isDefault) return &d;
    return nullptr;
}

static void SetPercent(Device* d, int percent) {
    percent = std::min(std::max(percent, 0), 100);
    for (ISimpleAudioVolume* session : d->sessions) session->SetMasterVolume(percent / 100.0f, nullptr);
    if (d->volume) d->volume->SetMasterVolumeLevelScalar(percent / 100.0f, nullptr);
    ReadVolume(d);
}

static void SetMuted(Device* d, bool muted) {
    for (ISimpleAudioVolume* session : d->sessions) session->SetMute(muted, nullptr);
    if (d->volume) d->volume->SetMute(muted, nullptr);
    ReadVolume(d);
}

// One step up or down. A change of the sound's volume always makes it audible
// again; a microphone is only switched on by making it louder.
static void StepVolume(Device* d, int delta) {
    SetPercent(d, d->percent + delta);
    if (d->muted && (delta > 0 || !d->mic)) SetMuted(d, false);
}

// Windows has no public call to choose the default device. This is the interface
// its own Sound window uses, unchanged since Windows 7; only one call is needed.
struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, INT64*, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR deviceId, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
static const CLSID kPolicyConfigClass = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};
static const IID kPolicyConfigId = {0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}};

static void MakeDefault(const Device& d) { // the change comes back through DeviceListener
    IPolicyConfig* policy = nullptr;
    HRESULT hr = CoCreateInstance(kPolicyConfigClass, nullptr, CLSCTX_ALL, kPolicyConfigId, (void**)&policy);
    for (const ERole role : {eConsole, eMultimedia, eCommunications})
        if (SUCCEEDED(hr)) hr = policy->SetDefaultEndpoint(d.id.c_str(), role);
    Release(&policy);
    Log(L"make default \"%s\" (%s): 0x%08lX", d.name.c_str(), d.detail.c_str(), hr);
}

// ---------------------------------------------------------------------------
// Drawing, shared by the bar and the panel
// ---------------------------------------------------------------------------

static const COLORREF kBack = RGB(32, 32, 32), kBorder = RGB(84, 84, 84), kSelected = RGB(68, 68, 68),
                      kAccent = RGB(96, 165, 250), kTrack = RGB(16, 16, 16), kTrackEdge = RGB(140, 140, 140),
                      kLevel = RGB(64, 220, 110),
                      kMuted = RGB(232, 82, 82), kText = RGB(236, 236, 236), kDim = RGB(150, 150, 150),
                      kGroupLine = RGB(120, 120, 120);
static const COLORREF kOutput = kAccent, kInput = RGB(250, 176, 80); // the mark and the name of the device in use
static const UINT kTextFlags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;

struct Look { // sizes and fonts for one monitor scaling; the bar and the panel can be on different monitors
    UINT dpi = 0;
    PopListFonts fonts; // those of traypop's and taskpop's lists
    HFONT glyphs = nullptr;
    int Scale(int v) const { return MulDiv(v, (int)dpi, 96); }
};
static Look g_panelLook, g_barLook;

static HFONT GlyphFont(int height) { // Windows 11's icon font, or Windows 10's; both have the same characters
    HFONT font = nullptr;
    for (const wchar_t* face : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
        if (font) DeleteObject(font);
        font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
        HDC dc = GetDC(nullptr);
        HGDIOBJ old = SelectObject(dc, font);
        wchar_t got[LF_FACESIZE] = L"";
        GetTextFaceW(dc, ARRAYSIZE(got), got);
        SelectObject(dc, old);
        ReleaseDC(nullptr, dc);
        if (_wcsicmp(got, face) == 0) break;
    }
    return font;
}

static void FreeLook(Look* look) {
    PopListFreeFonts(&look->fonts);
    if (look->glyphs) DeleteObject(look->glyphs);
    *look = Look();
}

static void EnsureLook(Look* look, UINT dpi) {
    if (look->dpi == dpi) return;
    FreeLook(look);
    look->dpi = dpi;
    PopListEnsureFonts(&look->fonts, dpi);
    look->glyphs = GlyphFont(look->Scale(26));
}

static void Fill(HDC dc, const RECT& rc, COLORREF colour) {
    SetDCBrushColor(dc, colour);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void Frame(HDC dc, const RECT& rc, COLORREF colour) {
    SetDCBrushColor(dc, colour);
    FrameRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void Text(HDC dc, const std::wstring& text, RECT rc, COLORREF colour, UINT flags = 0) {
    SetTextColor(dc, colour);
    DrawTextW(dc, text.c_str(), (int)text.size(), &rc, kTextFlags | flags);
}

static wchar_t Glyph(bool mic, bool muted, int percent) {
    if (mic) return muted ? 0xEC54 : 0xE720;
    if (muted) return 0xE74F;
    return percent == 0 ? 0xE992 : percent < 34 ? 0xE993 : percent < 67 ? 0xE994 : 0xE995; // no, one, two, three waves
}

static std::wstring PercentText(const Device& d) { return d.muted ? L"Muted" : std::to_wstring(d.percent) + L"%"; }

static void DrawGlyph(HDC dc, const Look& look, const RECT& rc, const Device& d) {
    HGDIOBJ old = SelectObject(dc, look.glyphs);
    Text(dc, std::wstring(1, Glyph(d.mic, d.muted, d.percent)), rc, d.muted ? kMuted : kText, DT_CENTER);
    SelectObject(dc, old);
}

// The edge keeps the empty part visible on every background, also on the chosen row.
static void DrawLevel(HDC dc, const RECT& rc, const Device& d) {
    Fill(dc, rc, kTrack);
    Frame(dc, rc, kTrackEdge);
    RECT part = {rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1};
    part.right = part.left + MulDiv(part.right - part.left, d.percent, 100);
    Fill(dc, part, d.muted ? kMuted : kLevel);
}

// Draws a window's contents off screen and copies them over, so nothing flickers.
template <typename Draw>
static void PaintBuffered(HWND hwnd, const Look& look, Draw draw) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(mem, bmp), oldFont = SelectObject(mem, look.fonts.rows);
    SetBkMode(mem, TRANSPARENT);
    Fill(mem, rc, kBack);
    draw(mem, rc);
    Frame(mem, rc, kBorder);
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldFont);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

// The monitor the user works on is the one of the active window. The desktop and
// the taskbar are active when nothing else is; then, and for the mouse wheel, go
// by the pointer.
static HMONITOR WorkMonitor(bool byPointer, RECT* area, UINT* dpi) {
    HMONITOR mon = nullptr;
    const HWND fg = GetForegroundWindow();
    if (!byPointer && fg && IsWindowVisible(fg) && !IsIconic(fg)) {
        wchar_t cls[64] = L"";
        GetClassNameW(fg, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0 && wcscmp(cls, L"Shell_TrayWnd") != 0 &&
            wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0)
            mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    }
    if (!mon) {
        POINT pt = {};
        GetCursorPos(&pt);
        mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(mon, &mi)) *area = mi.rcWork;
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    *dpi = dpiX;
    return mon;
}

// ---------------------------------------------------------------------------
// The bar
// ---------------------------------------------------------------------------

static bool g_barMic;  // what it shows
static bool g_barShown;

static void ShowBar(bool mic, bool byPointer) {
    if (g_barMs <= 0) return;
    RECT area = {};
    UINT dpi = 96;
    WorkMonitor(byPointer, &area, &dpi);
    EnsureLook(&g_barLook, dpi);
    g_barMic = mic;
    g_barShown = true;
    const int width = g_barLook.Scale(520), height = g_barLook.Scale(76);
    SetWindowPos(g_barWnd, HWND_TOPMOST, area.left + (area.right - area.left - width) / 2,
                 area.bottom - height - g_barLook.Scale(60), width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_barWnd, nullptr, FALSE);
    UpdateWindow(g_barWnd);
    SetTimer(g_wnd, kTimerBar, (UINT)g_barMs, nullptr);
}

static void HideBar() {
    KillTimer(g_wnd, kTimerBar);
    g_barShown = false;
    ShowWindow(g_barWnd, SW_HIDE);
}

static void PaintBar(HWND hwnd) {
    const Look& look = g_barLook;
    PaintBuffered(hwnd, look, [&](HDC dc, const RECT& rc) {
        const Device* found = DefaultDevice(g_barMic);
        Device none;
        none.mic = g_barMic;
        none.muted = true;
        none.name = g_barMic ? L"No microphone" : L"No output device";
        const Device& d = found ? *found : none;
        const int left = look.Scale(64), right = rc.right - look.Scale(20), middle = look.Scale(40);
        DrawGlyph(dc, look, {0, 0, left, rc.bottom}, d);
        SIZE widest = {};
        GetTextExtentPoint32W(dc, L"Muted", 5, &widest);
        const std::wstring name = d.detail.empty() ? d.name : d.name + L" (" + d.detail + L")";
        Text(dc, name, {left, look.Scale(8), right - widest.cx - look.Scale(10), middle}, kText);
        if (!found) return;
        Text(dc, PercentText(d), {right - widest.cx, look.Scale(8), right, middle}, d.muted ? kMuted : kText, DT_RIGHT);
        DrawLevel(dc, {left, look.Scale(45), right, look.Scale(63)}, d);
    });
}

static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintBar(hwnd); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------

static const PopListHint kHints[] = {
    {L"\u2191\u2193", L"select"}, {L"\u2190\u2192", L"volume"}, {L"M", L"mute"}, {L"Enter", L"make default"}, {L"Esc", L"close"},
};

static bool g_shown;
static bool g_opening;       // taking the keyboard: losing it for a moment does not close the panel
static HWND g_prev;          // the window that had the keyboard when the panel opened
static RECT g_area;          // work area of the monitor the panel is on
static std::wstring g_selId; // the selected device; its id, because devices come and go
static int g_nameWidth, g_drag = -1;

static int RowHeight() { return g_panelLook.Scale(60); }
static int Margin() { return g_panelLook.Scale(4); }
static int NameLeft() { return g_panelLook.Scale(64); }     // in a row: the picture is to the left of it
static int PercentWidth() { return g_panelLook.Scale(84); } // at a row's right end
static int HintsHeight() { return g_hints ? PopListHintsHeight(g_panelLook.fonts) : 0; }

static int Selected() {
    for (size_t i = 0; i < g_devices.size(); ++i)
        if (g_devices[i].id == g_selId) return (int)i;
    return -1;
}

// The rows are in three groups, each under a line with its name.
enum Group { kOutputs, kInputs, kPrograms };
static Group GroupOf(const Device& d) { return d.program ? kPrograms : d.mic ? kInputs : kOutputs; }
static bool BeginsGroup(int index) { return !index || GroupOf(g_devices[index]) != GroupOf(g_devices[index - 1]); }
static int GroupHeight() { return g_panelLook.fonts.hintsHeight + g_panelLook.Scale(10); }

static int RowTop(int index) { // with the number of rows: where the last one ends
    int top = Margin() + index * RowHeight();
    for (int i = 0; i <= index && i < (int)g_devices.size(); ++i)
        if (BeginsGroup(i)) top += GroupHeight();
    return top;
}

static RECT RowRect(int index) {
    RECT client;
    GetClientRect(g_wnd, &client);
    const int top = RowTop(index);
    return {Margin(), top, client.right - Margin(), top + RowHeight()};
}

static RECT LevelRect(const RECT& row) { // the volume bar in a row
    const Look& look = g_panelLook;
    const int left = row.left + NameLeft() + g_nameWidth + look.Scale(20), middle = (row.top + row.bottom) / 2;
    return {left, middle - look.Scale(9), row.right - PercentWidth(), middle + look.Scale(9)};
}

static void LayoutPanel() {
    const Look& look = g_panelLook;
    HDC dc = GetDC(g_wnd);
    HGDIOBJ old = SelectObject(dc, look.fonts.rows);
    int widest = look.Scale(160);
    for (const Device& d : g_devices) widest = std::max(widest, PopListTextWidth(dc, d.name.c_str(), d.name.size()));
    SelectObject(dc, look.fonts.hints);
    for (const Device& d : g_devices) {
        const std::wstring second = d.detail + L", default";
        widest = std::max(widest, PopListTextWidth(dc, second.c_str(), second.size()));
    }
    const int letter = PopListTextWidth(dc, L" ", 1);
    int hints = look.Scale(26); // the line as PopListDrawHints() draws it
    for (const PopListHint& h : kHints) hints += (int)(wcslen(h.keys) + 1 + wcslen(h.what) + 3) * letter;
    SelectObject(dc, old);
    ReleaseDC(g_wnd, dc);
    g_nameWidth = std::min(widest, look.Scale(420));
    int width = 2 * Margin() + NameLeft() + g_nameWidth + look.Scale(20) + look.Scale(300) + PercentWidth();
    if (g_hints) width = std::max(width, hints);
    const int height = (g_devices.empty() ? Margin() + RowHeight() : RowTop((int)g_devices.size())) + Margin() + HintsHeight();
    SetWindowPos(g_wnd, HWND_TOPMOST, g_area.left + (g_area.right - g_area.left - width) / 2,
                 g_area.top + (g_area.bottom - g_area.top - height) / 2, width, height,
                 SWP_NOACTIVATE | (g_shown ? SWP_SHOWWINDOW : 0));
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static void DrawGroup(HDC dc, const Look& look, const RECT& rc, Group group) {
    static const wchar_t* const names[] = {L"Output", L"Input", L"Programs"};
    static const COLORREF colours[] = {kOutput, kInput, RGB(206, 206, 206)};
    const std::wstring name = names[group];
    HGDIOBJ old = SelectObject(dc, look.fonts.hints);
    const int half = PopListTextWidth(dc, name.c_str(), name.size()) / 2 + look.Scale(12);
    const int centre = (rc.left + rc.right) / 2, top = (rc.top + rc.bottom) / 2 - look.Scale(1);
    Fill(dc, {rc.left, top, centre - half, top + look.Scale(2)}, kGroupLine);
    Fill(dc, {centre + half, top, rc.right, top + look.Scale(2)}, kGroupLine);
    Text(dc, name, rc, colours[group], DT_CENTER);
    SelectObject(dc, old);
}

static void PaintPanel(HWND hwnd) {
    const Look& look = g_panelLook;
    PaintBuffered(hwnd, look, [&](HDC dc, const RECT& rc) {
        const int selected = Selected();
        for (int i = 0; i < (int)g_devices.size(); ++i) {
            const Device& d = g_devices[i];
            const RECT r = RowRect(i);
            if (BeginsGroup(i)) DrawGroup(dc, look, {r.left + look.Scale(8), r.top - GroupHeight(), r.right - look.Scale(8), r.top}, GroupOf(d));
            if (i == selected) {
                Fill(dc, r, kSelected);
                Frame(dc, r, kAccent);
            }
            const COLORREF inUse = d.mic ? kInput : kOutput;
            if (d.isDefault) // the mark: this one is in use
                Fill(dc, {r.left + look.Scale(4), r.top + look.Scale(8), r.left + look.Scale(7), r.bottom - look.Scale(8)}, inUse);
            DrawGlyph(dc, look, {r.left + look.Scale(10), r.top, r.left + look.Scale(60), r.bottom}, d);
            const int left = r.left + NameLeft(), right = left + g_nameWidth;
            std::wstring second = d.detail;
            if (d.isDefault) second += second.empty() ? L"default" : L", default";
            if (second.empty()) {
                Text(dc, d.name, {left, r.top, right, r.bottom}, d.isDefault ? inUse : kText);
            } else {
                const int top = r.top + (r.bottom - r.top - look.fonts.rowsHeight - look.fonts.hintsHeight) / 2;
                const int middle = top + look.fonts.rowsHeight;
                Text(dc, d.name, {left, top, right, middle}, d.isDefault ? inUse : kText);
                HGDIOBJ old = SelectObject(dc, look.fonts.hints);
                Text(dc, second, {left, middle, right, middle + look.fonts.hintsHeight}, kDim);
                SelectObject(dc, old);
            }
            DrawLevel(dc, LevelRect(r), d);
            Text(dc, PercentText(d), {r.right - PercentWidth(), r.top, r.right - look.Scale(14), r.bottom},
                 d.muted ? kMuted : kText, DT_RIGHT);
        }
        if (g_devices.empty()) Text(dc, L"No sound devices", {0, Margin(), rc.right, Margin() + RowHeight()}, kDim, DT_CENTER);
        if (g_hints)
            PopListDrawHints(dc, look.fonts, {1, rc.bottom - HintsHeight(), rc.right - 1, rc.bottom - 1},
                             {std::begin(kHints), std::end(kHints)}, L"", PopListKill());
    });
}

// Makes the panel the foreground window, also when this process was not the one
// the user last worked in (taskpop does the same).
static bool TakeKeyboard() {
    if (GetForegroundWindow() == g_wnd) return true;
    if (SetForegroundWindow(g_wnd) && GetForegroundWindow() == g_wnd) return true;
    const HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    if (fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE)) {
        SetForegroundWindow(g_wnd);
        AttachThreadInput(me, fgThread, FALSE);
    }
    if (GetForegroundWindow() == g_wnd) return true;
    INPUT in[2] = {}; // last resort: input injected by this process counts as the user's own
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetForegroundWindow(g_wnd);
    return GetForegroundWindow() == g_wnd;
}

static void HidePanel(bool giveBack) {
    if (!g_shown) return;
    g_shown = false; // first: hiding makes the panel lose the keyboard, which comes back here
    if (GetCapture() == g_wnd) ReleaseCapture();
    g_drag = -1;
    if (giveBack && GetForegroundWindow() == g_wnd && IsWindow(g_prev) && IsWindowVisible(g_prev) && !IsIconic(g_prev))
        SetForegroundWindow(g_prev);
    ShowWindow(g_wnd, SW_HIDE);
    KillTimer(g_wnd, kTimerPrograms);
    LoadPrograms(0);
    Log(L"panel closed, keyboard %s", giveBack ? L"given back" : L"left where it is");
}

// How many programs fit into the panel below the devices.
static size_t RoomForPrograms() {
    const int rows = ((g_area.bottom - g_area.top) * 9 / 10 - 2 * Margin() - 3 * GroupHeight() - HintsHeight()) / std::max(1, RowHeight());
    const int devices = (int)std::count_if(g_devices.begin(), g_devices.end(), [](const Device& d) { return !d.program; });
    return (size_t)std::max(0, rows - devices);
}

static void ShowPanel() {
    if (g_shown) {
        TakeKeyboard();
        return;
    }
    HideBar(); // the panel shows the same
    g_prev = GetForegroundWindow();
    UINT dpi = 96;
    WorkMonitor(false, &g_area, &dpi);
    EnsureLook(&g_panelLook, dpi);
    const Device* d = DefaultDevice(false);
    if (!d && !g_devices.empty()) d = &g_devices[0];
    g_selId = d ? d->id : L"";
    LoadPrograms(RoomForPrograms()); // "d" is not valid from here on
    SetTimer(g_wnd, kTimerPrograms, 1000, nullptr);
    g_shown = true;
    g_opening = true;
    LayoutPanel();
    const bool gotKeyboard = TakeKeyboard();
    g_opening = false;
    if (!gotKeyboard) { // a panel nobody can type into is of no use
        Log(L"could not take the keyboard");
        HidePanel(false);
        return;
    }
    SetFocus(g_wnd);
    Log(L"panel opened with %u rows on monitor %ld,%ld-%ld,%ld", (UINT)g_devices.size(), g_area.left, g_area.top,
        g_area.right, g_area.bottom);
}

static void Select(int index) {
    const int count = (int)g_devices.size();
    if (!count) return;
    g_selId = g_devices[(index + count) % count].id;
    InvalidateRect(g_wnd, nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// The tray icon: the microphone, with a red line through it while muted
// ---------------------------------------------------------------------------

static bool g_iconAdded;
static HICON g_icon;
static POINT g_overIcon = {-100000, -100000}; // where the pointer was when it last moved over the icon

static HICON MakeMicIcon(bool muted) {
    const int size = std::max(GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem()), 16) * 2; // Windows scales it down
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size; // top row first
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    DWORD* pixels = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP colour = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    HICON icon = nullptr;
    if (dc && colour && mask && pixels) {
        HFONT font = GlyphFont(size * 9 / 10);
        HGDIOBJ oldBmp = SelectObject(dc, colour), oldFont = SelectObject(dc, font);
        ZeroMemory(pixels, size * size * sizeof(DWORD));
        SetBkMode(dc, TRANSPARENT);
        Text(dc, L"\uE720", {0, 0, size, size}, RGB(255, 255, 255), DT_CENTER);
        GdiFlush();
        DWORD light = 0, bytes = sizeof(light); // the taskbar's colour, not the programs'
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
        for (int i = 0; i < size * size; ++i) { // white on black gives the opacity; icons want plain colour and alpha
            const DWORD alpha = pixels[i] & 0xFF;
            pixels[i] = alpha ? (alpha << 24) | (light ? 0x000000 : 0xFFFFFF) : 0;
        }
        if (muted)
            for (int y = size / 8; y < size - size / 8; ++y)
                for (int x = size - 1 - y - size / 16; x <= size - 1 - y + size / 16; ++x)
                    if (x >= 0 && x < size) pixels[y * size + x] = 0xFFFF3C3C;
        SelectObject(dc, oldFont);
        SelectObject(dc, oldBmp);
        DeleteObject(font);
        ICONINFO info = {TRUE, 0, 0, mask, colour};
        icon = CreateIconIndirect(&info);
    }
    if (colour) DeleteObject(colour);
    if (mask) DeleteObject(mask);
    if (dc) DeleteDC(dc);
    return icon;
}

// Makes the tray icon agree with the default microphone. "again" when the
// taskbar (or traycore) has started anew and knows nothing of it, or when the
// colours changed.
static void UpdateIcon(bool again = false) {
    static int drawn = -1; // what the icon shows: 0 on, 1 muted
    static std::wstring tip;
    NOTIFYICONDATAW nid = {sizeof(nid)};
    nid.hWnd = g_wnd;
    nid.uID = kTrayIconId;
    const Device* mic = g_wantIcon ? DefaultDevice(true) : nullptr;
    if (!mic) {
        if (g_iconAdded) Shell_NotifyIconW(NIM_DELETE, &nid);
        g_iconAdded = false;
        return;
    }
    const std::wstring text = mic->name + (mic->detail.empty() ? L"" : L" (" + mic->detail + L")") + L": " +
                              (mic->muted ? L"muted" : std::to_wstring(mic->percent) + L"%");
    if (g_iconAdded && !again && drawn == (int)mic->muted && text == tip) return;
    if (!g_icon || again || drawn != (int)mic->muted) {
        if (g_icon) DestroyIcon(g_icon);
        g_icon = MakeMicIcon(mic->muted);
        drawn = mic->muted;
        nid.uFlags |= NIF_ICON;
    }
    tip = text;
    nid.uFlags |= NIF_TIP | NIF_MESSAGE;
    nid.uCallbackMessage = kMsgTray;
    nid.hIcon = g_icon;
    wcsncpy_s(nid.szTip, text.c_str(), _TRUNCATE);
    if (g_iconAdded && Shell_NotifyIconW(NIM_MODIFY, &nid)) return;
    nid.uFlags |= NIF_ICON;
    g_iconAdded = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    if (!g_iconAdded) Log(L"no taskbar took the tray icon");
}

// ---------------------------------------------------------------------------
// Doing things
// ---------------------------------------------------------------------------

static void Refresh() { // after any change of volume
    UpdateIcon();
    if (g_shown) InvalidateRect(g_wnd, nullptr, FALSE);
    if (g_barShown) InvalidateRect(g_barWnd, nullptr, FALSE);
}

// Devices came or went, or another one is the default.
static void ReloadDevices() {
    if (GetCapture() == g_wnd) ReleaseCapture();
    g_drag = -1;
    LoadDevices();
    if (g_shown) LoadPrograms(RoomForPrograms());
    if (Selected() < 0 && !g_devices.empty()) g_selId = g_devices[0].id;
    Refresh();
    if (g_shown) LayoutPanel();
}

static void Do(Action action, int times, bool byPointer) {
    if (action == kPanel) {
        if (g_shown) HidePanel(true);
        else ShowPanel();
        return;
    }
    const bool mic = action >= kMicMute && action <= kMicUp;
    Device* d = DefaultDevice(mic);
    if (action == kNextOutput) {
        std::vector<const Device*> outputs;
        for (const Device& output : g_devices)
            if (!output.mic && !output.program) outputs.push_back(&output);
        const auto now = std::find(outputs.begin(), outputs.end(), d);
        const size_t next = now == outputs.end() ? 0 : (size_t)(now - outputs.begin() + 1) % outputs.size();
        if (!outputs.empty() && outputs[next] != d) {
            MakeDefault(*outputs[next]);
            ReloadDevices(); // now, not when Windows reports it: the bar shows the new one
        }
    } else if (d) {
        if (action == kMute || action == kMicMute) SetMuted(d, !d->muted);
        else StepVolume(d, (action == kUp || action == kMicUp ? g_step : -g_step) * times);
        Log(L"%s: \"%s\" %d%%%s", kActions[action].name, d->name.c_str(), d->percent, d->muted ? L", muted" : L"");
    } else {
        Log(L"%s: no device", kActions[action].name);
    }
    if (!g_shown) ShowBar(mic, byPointer);
    Refresh();
}

static void OnWheel(int notches, POINT pt) {
    if (!notches) return;
    // Windows tells an icon about every move of the pointer over it. Asking for the
    // icon's place is no use: with traycore running, that is its place in traypop's list.
    const int slack = GetSystemMetrics(SM_CXSMICON) / 4;
    const bool mic = g_iconAdded && abs(pt.x - g_overIcon.x) <= slack && abs(pt.y - g_overIcon.y) <= slack;
    Log(L"wheel %d at %ld,%ld, last over the tray icon at %ld,%ld", notches, pt.x, pt.y, g_overIcon.x, g_overIcon.y);
    if (!mic) { // elsewhere between the tray icons the wheel belongs to them
        const HWND bar = GetAncestor(WindowFromPoint(pt), GA_ROOT);
        wchar_t cls[64] = L"";
        GetClassNameW(bar, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, kOverflowClass) == 0) return;
        const HWND tray = bar ? FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr) : nullptr;
        RECT rc = {};
        if (tray && GetWindowRect(tray, &rc) && PtInRect(&rc, pt)) return;
    }
    Do(notches > 0 ? (mic ? kMicUp : kUp) : (mic ? kMicDown : kDown), abs(notches), true);
}

static void OnKeyDown(WPARAM vk, LPARAM lp) {
    const int selected = Selected();
    const bool held = (lp & (1 << 30)) != 0;
    if (vk == VK_ESCAPE) return HidePanel(true);
    if (vk == VK_UP) return Select(selected < 0 ? 0 : selected - 1);
    if (vk == VK_DOWN) return Select(selected + 1);
    if (vk == VK_HOME) return Select(0);
    if (vk == VK_END) return Select((int)g_devices.size() - 1);
    if (selected < 0) return;
    Device* d = &g_devices[selected];
    switch (vk) {
    case VK_LEFT: StepVolume(d, -g_step); break;
    case VK_RIGHT: StepVolume(d, g_step); break;
    case VK_NEXT: StepVolume(d, -10); break;
    case VK_PRIOR: StepVolume(d, 10); break;
    case 'M':
    case VK_SPACE:
        if (held) return;
        SetMuted(d, !d->muted);
        break;
    case VK_RETURN:
        if (!held && !d->isDefault && !d->program) MakeDefault(*d);
        return;
    default: return;
    }
    Log(L"panel: \"%s\" %d%%%s", d->name.c_str(), d->percent, d->muted ? L", muted" : L"");
    Refresh();
}

static int RowAt(POINT pt) {
    for (int i = 0; i < (int)g_devices.size(); ++i) {
        const RECT rc = RowRect(i);
        if (PtInRect(&rc, pt)) return i;
    }
    return -1;
}

static void DragTo(int index, int x) {
    if (index < 0 || index >= (int)g_devices.size()) return;
    const RECT level = LevelRect(RowRect(index));
    SetPercent(&g_devices[index], MulDiv(x - level.left, 100, std::max<int>(1, level.right - level.left)));
    Refresh();
}

static void OnMouseDown(POINT pt) {
    const int index = RowAt(pt);
    if (index < 0) return;
    Select(index);
    const RECT row = RowRect(index);
    RECT level = LevelRect(row);
    if (pt.x < row.left + g_panelLook.Scale(60)) { // the picture
        SetMuted(&g_devices[index], !g_devices[index].muted);
        Refresh();
    } else if (pt.x >= level.left - g_panelLook.Scale(6) && pt.x < level.right + g_panelLook.Scale(6)) {
        g_drag = index;
        SetCapture(g_wnd);
        DragTo(index, pt.x);
    }
}

// ---------------------------------------------------------------------------
// Hotkeys and hooks
// ---------------------------------------------------------------------------

struct Hotkey {
    Action action;
    UINT mods, vk; // vk 0: none
    bool repeats;
    bool registered, hooked;
};
static Hotkey g_hotkeys[kHotkeyCount];

// Parses "Ctrl+Alt+V", "Win+Shift+F9", "Win+F12"... Returns false for text it
// does not understand. "none" (or "off") is valid and yields *vk == 0.
static bool ParseHotkey(const std::wstring& text, UINT* mods, UINT* vk) {
    static const struct {
        const wchar_t* name;
        UINT vk;
    } named[] = {
        {L"space", VK_SPACE}, {L"tab", VK_TAB},       {L"enter", VK_RETURN},  {L"esc", VK_ESCAPE}, {L"home", VK_HOME},
        {L"end", VK_END},     {L"insert", VK_INSERT}, {L"delete", VK_DELETE}, {L"pgup", VK_PRIOR}, {L"pgdn", VK_NEXT},
        {L"left", VK_LEFT},   {L"right", VK_RIGHT},   {L"up", VK_UP},         {L"down", VK_DOWN},  {L"pause", VK_PAUSE},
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
    return functionKey || (*mods & (MOD_CONTROL | MOD_ALT | MOD_WIN));
}

// The hooks run on a thread of their own that does nothing else: Windows makes
// every key press and mouse move wait for them.
static HANDLE g_hookThread;
static DWORD g_hookThreadId;
static bool g_hookKeys, g_hookWheel; // fixed while the thread runs, like g_hotkeys

static LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp) {
    static UINT swallowed; // the key whose press we kept for ourselves; its release is ours too
    if (code != HC_ACTION) return CallNextHookEx(nullptr, code, wp, lp);
    const KBDLLHOOKSTRUCT& key = *(const KBDLLHOOKSTRUCT*)lp;
    if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
        if (swallowed && key.vkCode == swallowed) {
            swallowed = 0;
            return 1;
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }
    for (const Hotkey& h : g_hotkeys) {
        if (!h.hooked || h.vk != key.vkCode) continue;
        auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
        const UINT mods = (down(VK_CONTROL) ? MOD_CONTROL : 0) | (down(VK_MENU) ? MOD_ALT : 0) |
                          (down(VK_SHIFT) ? MOD_SHIFT : 0) | (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0);
        if (mods != h.mods) continue;
        if (swallowed != key.vkCode || h.repeats) PostMessageW(g_wnd, kMsgAction, h.action, 0);
        if (swallowed != key.vkCode && (mods & (MOD_WIN | MOD_ALT))) {
            // Windows does not see this key. Win or Alt would look pressed alone and
            // open the Start menu or a menu; a key that means nothing prevents it.
            INPUT in[2] = {};
            in[0].type = in[1].type = INPUT_KEYBOARD;
            in[0].ki.wVk = in[1].ki.wVk = 0xE8; // not assigned to any key
            in[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(INPUT));
        }
        swallowed = key.vkCode;
        return 1;
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static LRESULT CALLBACK MouseHook(int code, WPARAM wp, LPARAM lp) {
    if (code != HC_ACTION || wp != WM_MOUSEWHEEL) return CallNextHookEx(nullptr, code, wp, lp);
    const MSLLHOOKSTRUCT& mouse = *(const MSLLHOOKSTRUCT*)lp;
    static int rest; // touchpads send parts of a notch
    wchar_t cls[64] = L"";
    GetClassNameW(GetAncestor(WindowFromPoint(mouse.pt), GA_ROOT), cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0 && wcscmp(cls, kOverflowClass) != 0) {
        rest = 0;
        return CallNextHookEx(nullptr, code, wp, lp);
    }
    const int delta = (short)HIWORD(mouse.mouseData);
    if ((delta > 0) != (rest > 0)) rest = 0; // turned around
    rest += delta;
    const int notches = rest / WHEEL_DELTA;
    rest %= WHEEL_DELTA;
    if (notches) PostMessageW(g_wnd, kMsgWheel, (WPARAM)notches, MAKELPARAM(mouse.pt.x, mouse.pt.y));
    return 1;
}

static DWORD WINAPI HookThread(void* ready) {
    MSG m;
    PeekMessageW(&m, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // makes the queue StopHooks() posts to
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    HHOOK keys = g_hookKeys ? SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, inst, 0) : nullptr;
    HHOOK mouse = g_hookWheel ? SetWindowsHookExW(WH_MOUSE_LL, MouseHook, inst, 0) : nullptr;
    SetEvent((HANDLE)ready);
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    if (keys) UnhookWindowsHookEx(keys);
    if (mouse) UnhookWindowsHookEx(mouse);
    return 0;
}

static void StopHooks() {
    if (!g_hookThread) return;
    PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
    WaitForSingleObject(g_hookThread, INFINITE);
    CloseHandle(g_hookThread);
    g_hookThread = nullptr;
}

static void StartHooks() {
    if (!g_hookKeys && !g_hookWheel) return;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    g_hookThread = CreateThread(nullptr, 0, HookThread, ready, 0, &g_hookThreadId);
    if (g_hookThread) {
        SetThreadPriority(g_hookThread, THREAD_PRIORITY_HIGHEST);
        WaitForSingleObject(ready, INFINITE);
    }
    CloseHandle(ready);
}

static void ReleaseHotkeys() {
    StopHooks();
    for (int i = 0; i < kHotkeyCount; ++i) {
        if (g_hotkeys[i].registered) UnregisterHotKey(g_wnd, i + 1);
        g_hotkeys[i].registered = g_hotkeys[i].hooked = false;
    }
}

static std::wstring IniText(const wchar_t* section, const wchar_t* key, const wchar_t* fallback) {
    wchar_t buf[128];
    GetPrivateProfileStringW(section, key, fallback, buf, ARRAYSIZE(buf), g_iniPath.c_str());
    return buf;
}
static int IniNumber(const wchar_t* section, const wchar_t* key, int fallback) {
    return (int)GetPrivateProfileIntW(section, key, fallback, g_iniPath.c_str());
}

static void ApplySettings() {
    ReleaseHotkeys();
    g_step = std::min(std::max(IniNumber(L"volume", L"step", 2), 1), 50);
    g_wheel = IniNumber(L"volume", L"wheel", 1) != 0;
    g_barMs = std::min(IniNumber(L"bar", L"ms", 1200), 60000);
    g_hints = IniNumber(L"panel", L"hints", 1) != 0;
    g_wantIcon = IniNumber(L"icon", L"microphone", 1) != 0;

    static const UINT mediaKeys[] = {VK_VOLUME_MUTE, VK_VOLUME_DOWN, VK_VOLUME_UP}; // in the order of Action
    const bool media = IniNumber(L"keys", L"media", 1) != 0;
    g_hookKeys = false;
    for (int i = 0; i < kHotkeyCount; ++i) {
        const bool isMedia = i >= kActionCount;
        const Action action = (Action)(isMedia ? i - kActionCount : i);
        const ActionInfo& info = kActions[action];
        Hotkey& h = g_hotkeys[i];
        h = {action, 0, 0, info.repeats, false, false};
        std::wstring text = L"volume key";
        if (isMedia) {
            h.vk = media ? mediaKeys[action] : 0;
        } else {
            text = IniText(L"keys", info.name, info.hotkey);
            if (!ParseHotkey(text, &h.mods, &h.vk)) { // a hand-edited ini can hold anything
                Log(L"hotkey \"%s\" for %s not understood, using the default", text.c_str(), info.name);
                text = info.hotkey;
                ParseHotkey(text, &h.mods, &h.vk);
            }
        }
        if (!h.vk) continue;
        h.registered = RegisterHotKey(g_wnd, i + 1, h.mods | (h.repeats ? 0 : MOD_NOREPEAT), h.vk) != FALSE;
        h.hooked = !h.registered;
        g_hookKeys |= h.hooked;
        Log(L"hotkey %s for %s: %s", text.c_str(), info.name, h.registered ? L"registered" : L"in use elsewhere, caught with a hook");
    }
    g_hookWheel = g_wheel;
    StartHooks();
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        g_iconAdded = false;
        UpdateIcon(true);
        return 0;
    }
    const POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; // for the mouse messages
    switch (msg) {
    case WM_HOTKEY:
        if (wp >= 1 && wp <= kHotkeyCount) Do(g_hotkeys[wp - 1].action, 1, false);
        return 0;
    case kMsgAction:
        if (wp < kActionCount) Do((Action)wp, 1, false);
        return 0;
    case kMsgWheel:
        OnWheel((int)wp, pt);
        return 0;
    case kMsgReload:
        ApplySettings();
        UpdateIcon();
        if (g_shown) LayoutPanel();
        return 0;
    case kMsgVolume:
        g_volumePosted = false; // before reading: a change after this sends a new message
        for (Device& d : g_devices) ReadVolume(&d);
        Refresh();
        return 0;
    case kMsgDevices:
        SetTimer(hwnd, kTimerDevices, 100, nullptr); // one change sends several: act on the last
        return 0;
    case WM_TIMER:
        if (wp == kTimerPrograms) { // programs come and go while the panel is open
            if (!g_shown || g_drag >= 0) return 0;
            const bool others = LoadPrograms(RoomForPrograms());
            if (Selected() < 0 && !g_devices.empty()) g_selId = g_devices[0].id;
            if (others) LayoutPanel();
            else InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        KillTimer(hwnd, wp);
        if (wp == kTimerBar) HideBar();
        if (wp == kTimerDevices) ReloadDevices();
        return 0;
    case kMsgTray:
        if (lp == WM_MOUSEMOVE) GetCursorPos(&g_overIcon);
        if (lp == WM_LBUTTONUP) Do(kMicMute, 1, true);
        if (lp == WM_RBUTTONUP) ShowPanel();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_shown && !g_opening) HidePanel(false); // the user went elsewhere
        return 0;
    case WM_KEYDOWN:
        OnKeyDown(wp, lp);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        OnMouseDown(pt);
        return 0;
    case WM_MOUSEMOVE:
        if (g_drag >= 0) DragTo(g_drag, pt.x);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_drag = -1;
        return 0;
    case WM_MOUSEWHEEL: {
        POINT at = pt;
        ScreenToClient(hwnd, &at);
        const int index = RowAt(at), notches = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
        if (index < 0 || !notches) return 0;
        StepVolume(&g_devices[index], notches * g_step);
        Refresh();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && wcscmp((const wchar_t*)lp, L"ImmersiveColorSet") == 0) UpdateIcon(true); // light or dark taskbar
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        PaintPanel(hwnd);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_shown = false;
        ReleaseHotkeys();
        g_wantIcon = false;
        UpdateIcon(); // takes it away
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
    std::wstring hotkeyName, hotkey, action, logPath;
    bool hasHotkey = false;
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
        } else if (a == L"--hotkey" && i + 2 < argc) {
            opt.hotkeyName = argv[++i];
            opt.hotkey = argv[++i];
            opt.hasHotkey = true;
        } else if (a == L"--do" && i + 1 < argc) {
            opt.action = argv[++i];
        } else if (a == L"--log" && i + 1 < argc) {
            opt.logPath = argv[++i];
        }
    }
    LocalFree(argv);
    return opt;
}

static int FindAction(const std::wstring& name) {
    for (int i = 0; i < kActionCount; ++i)
        if (_wcsicmp(name.c_str(), kActions[i].name) == 0) return i;
    return -1;
}

// Creates the windows and runs until closed. Everything acquired here is
// released again on every way out.
static int Run(HINSTANCE inst, const Options& opt) {
    if (!opt.logPath.empty()) g_log = _wfsopen(opt.logPath.c_str(), L"w, ccs=UTF-8", _SH_DENYWR); // others may read it
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.style = CS_DBLCLKS;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = BarProc;
    wc.lpszClassName = kBarClass;
    RegisterClassExW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kWindowClass, L"volpop", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            inst, nullptr);
    // Clicks go through the bar: layered and transparent.
    g_barWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, kBarClass,
                               L"volpop bar", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    int result = 2;
    if (g_wnd && g_barWnd &&
        SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                   (void**)&g_enumerator))) {
        SetLayeredWindowAttributes(g_barWnd, 0, 255, LWA_ALPHA);
        // A taskbar running as administrator, or traycore, may announce itself.
        ChangeWindowMessageFilterEx(g_wnd, g_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);
        g_enumerator->RegisterEndpointNotificationCallback(&g_deviceListener);
        LoadDevices();
        ApplySettings();
        UpdateIcon();
        Log(L"started window=%p", g_wnd);
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        result = 0;
    }

    if (g_enumerator) g_enumerator->UnregisterEndpointNotificationCallback(&g_deviceListener);
    FreeDevices();
    Release(&g_enumerator);
    if (g_barWnd) DestroyWindow(g_barWnd);
    if (g_wnd && IsWindow(g_wnd)) DestroyWindow(g_wnd);
    if (g_icon) DestroyIcon(g_icon);
    FreeLook(&g_panelLook);
    FreeLook(&g_barLook);
    if (com) CoUninitialize();
    Log(L"exit");
    if (g_log) fclose(g_log);
    g_log = nullptr;
    return result;
}

static void Complain(const std::wstring& text) { MessageBoxW(nullptr, text.c_str(), L"volpop", MB_OK | MB_ICONWARNING); }

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    g_iniPath = exePath;
    const size_t dotPos = g_iniPath.find_last_of(L'.');
    if (dotPos != std::wstring::npos) g_iniPath.resize(dotPos);
    g_iniPath += L".ini";

    const Options opt = ParseCommandLine();
    const HWND running = FindWindowW(kWindowClass, nullptr);
    if (opt.exit) {
        if (running) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }
    if (!opt.action.empty()) {
        const int action = FindAction(opt.action);
        if (action < 0 || !running) return 1;
        DWORD pid = 0;
        GetWindowThreadProcessId(running, &pid);
        AllowSetForegroundWindow(pid); // it may open the panel
        return PostMessageW(running, kMsgAction, (WPARAM)action, 0) ? 0 : 1;
    }
    if (opt.hasHotkey) { // saved in the ini; whichever instance is (or becomes) the running one reads it there
        UINT mods, vk;
        const int action = FindAction(opt.hotkeyName);
        if (action >= 0 && ParseHotkey(opt.hotkey, &mods, &vk))
            WritePrivateProfileStringW(L"keys", kActions[action].name, opt.hotkey.c_str(), g_iniPath.c_str());
        else
            Complain(L"\"" + opt.hotkeyName + L" " + opt.hotkey +
                     L"\" was not understood, so no hotkey was changed.\n\n"
                     L"Example: volpop.exe --hotkey mute Ctrl+Alt+M\n\n"
                     L"The names are mute, down, up, mic_mute, mic_down, mic_up, panel and next_output.\n"
                     L"The key can also be \"none\". Keys other than F1-F24 need Ctrl, Alt or Win.");
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\VolPop.SingleInstance");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (opt.hasHotkey && running) PostMessageW(running, kMsgReload, 0, 0);
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    const int result = Run(inst, opt);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
