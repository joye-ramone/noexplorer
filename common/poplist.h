// poplist.h - what the two lists, traypop's and taskpop's, have in common: their
// width, their fonts, the title line, the line of key hints at the bottom, finding a row by
// typing, and ending the program behind a row. Both programs compile it in, so that the lists cannot drift apart.
// volpop uses the fonts and the line of key hints.
//
// FINDING BY TYPING
//   Letters typed into an open list select the first row that has them in its
//   title or program name, anywhere and in any case. A row where they begin a
//   word comes before one where they are inside a word. The other rows stay
//   where they are, drawn darker. A letter that would leave no row is not taken,
//   so the text always finds something.
//   The keys also count as what they type in the other installed keyboard
//   layouts: with a Russian layout switched on, the keys C H R O M E find
//   "Chrome" as well.

//
// ENDING A PROGRAM (Shift+Delete)
//   The bottom line asks first; Enter ends the program, Esc does not. The program
//   is not asked to close: it stops at once and cannot save anything. The process
//   is opened when the question is asked and held until the answer, so what is
//   ended is what the question named, also when that program ends meanwhile and
//   Windows gives its process id to another one.

#pragma once
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cwchar>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Size and fonts
// ---------------------------------------------------------------------------

// Width of the list window on a monitor with this much room.
static inline int PopListWidth(int areaWidth, UINT dpi) { return std::min(MulDiv(960, (int)dpi, 96), areaWidth * 9 / 10); }

struct PopListFonts {
    UINT dpi = 0; // what they were made for
    HFONT rows = nullptr, hints = nullptr;
    int rowsHeight = 0, hintsHeight = 0; // height of a line of text
};

// A fixed-width font: Cascadia Mono (part of Windows 11), else Consolas.
static inline HFONT PopListMakeFont(HDC dc, int pixels, int* height) {
    HFONT font = nullptr;
    for (const wchar_t* name : {L"Cascadia Mono", L"Consolas"}) {
        if (font) DeleteObject(font);
        font = CreateFontW(-pixels, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, name);
        HGDIOBJ old = SelectObject(dc, font);
        wchar_t face[LF_FACESIZE] = L"";
        GetTextFaceW(dc, ARRAYSIZE(face), face);
        TEXTMETRICW tm = {};
        GetTextMetricsW(dc, &tm);
        *height = tm.tmHeight;
        SelectObject(dc, old);
        if (_wcsicmp(face, name) == 0) break; // else Windows put another font in its place
    }
    return font;
}

static inline void PopListFreeFonts(PopListFonts* fonts) {
    if (fonts->rows) DeleteObject(fonts->rows);
    if (fonts->hints) DeleteObject(fonts->hints);
    *fonts = PopListFonts();
}

static inline void PopListEnsureFonts(PopListFonts* fonts, UINT dpi) {
    if (fonts->rows && fonts->dpi == dpi) return;
    PopListFreeFonts(fonts);
    HDC dc = GetDC(nullptr);
    fonts->rows = PopListMakeFont(dc, MulDiv(16, (int)dpi, 96), &fonts->rowsHeight);
    fonts->hints = PopListMakeFont(dc, MulDiv(13, (int)dpi, 96), &fonts->hintsHeight);
    ReleaseDC(nullptr, dc);
    fonts->dpi = dpi;
}

static inline int PopListTextWidth(HDC dc, const wchar_t* text, size_t length) {
    SIZE size = {};
    GetTextExtentPoint32W(dc, text, (int)length, &size);
    return size.cx;
}

// ---------------------------------------------------------------------------
// Finding by typing
// ---------------------------------------------------------------------------

struct PopListFind {
    struct Reading { // the typed keys, read in one keyboard layout
        HKL layout;
        std::wstring text;
    };
    std::vector<Reading> readings; // the first is what was really typed; empty: nothing typed

    bool active() const { return !readings.empty(); }
    void clear() { readings.clear(); }
};

struct PopListMatch {
    int at = -1; // where the text begins, -1: not there
    int length = 0;
    bool wordStart = false;
    size_t reading = 0; // which reading was found
};

// Where the typed text is in "text", the beginning of a word before any other place.
static inline PopListMatch PopListFindIn(const PopListFind& find, const std::wstring& text) {
    PopListMatch best;
    for (size_t r = 0; r < find.readings.size(); ++r) {
        const std::wstring& what = find.readings[r].text;
        int from = 0;
        while (from < (int)text.size()) {
            const int found = FindStringOrdinal(FIND_FROMSTART, text.c_str() + from, (int)text.size() - from, what.c_str(),
                                                (int)what.size(), TRUE);
            if (found < 0) break;
            const int at = from + found;
            const bool wordStart = at == 0 || !IsCharAlphaNumericW(text[at - 1]);
            if (best.at < 0 || wordStart) best = {at, (int)what.size(), wordStart, r};
            if (wordStart) return best;
            from = at + 1;
        }
    }
    return best;
}

// How well a row fits: 0 the text begins a word, 1 it is inside a word, -1 it is
// not there. With nothing typed every row fits.
static inline int PopListRank(const PopListFind& find, const std::wstring& title, const std::wstring& exe) {
    if (!find.active()) return 0;
    const PopListMatch a = PopListFindIn(find, title), b = PopListFindIn(find, exe);
    if (a.at < 0 && b.at < 0) return -1;
    return a.wordStart || b.wordStart ? 0 : 1;
}

// Adds a typed character (WM_CHAR with its lParam). False when it is not one to search for.
static inline bool PopListTyped(PopListFind* find, wchar_t ch, LPARAM lp) {
    if (ch < L' ' || ch == 0x7F) return false;      // Enter, Esc, Ctrl+letter
    if (ch == L' ' && !find->active()) return false; // Space alone is a key of the list
    if (!find->active()) {
        HKL layouts[16];
        const int count = GetKeyboardLayoutList(ARRAYSIZE(layouts), layouts);
        const HKL now = GetKeyboardLayout(0);
        find->readings.push_back({now, L""});
        for (int i = 0; i < count; ++i)
            if (layouts[i] != now) find->readings.push_back({layouts[i], L""});
    }
    const UINT scan = (UINT)(lp >> 16) & 0xFF;
    BYTE keys[256] = {};
    if (GetKeyState(VK_SHIFT) < 0) keys[VK_SHIFT] = 0x80;
    for (size_t i = 0; i < find->readings.size(); ++i) {
        PopListFind::Reading& reading = find->readings[i];
        wchar_t other[8] = {};
        const UINT vk = i && scan ? MapVirtualKeyExW(scan, MAPVK_VSC_TO_VK, reading.layout) : 0;
        // 4: leave the state of the keyboard (dead keys) alone
        const bool one = vk && ToUnicodeEx(vk, scan, keys, other, ARRAYSIZE(other), 4, reading.layout) == 1;
        reading.text += one && other[0] >= L' ' ? other[0] : ch;
    }
    return true;
}

// Takes the last character away.
static inline void PopListBackspace(PopListFind* find) {
    for (PopListFind::Reading& reading : find->readings)
        if (!reading.text.empty()) reading.text.pop_back();
    if (find->active() && find->readings[0].text.empty()) find->clear();
}

// The text as it was found in the row (its title, else its program).
static inline std::wstring PopListFoundText(const PopListFind& find, const std::wstring& title, const std::wstring& exe) {
    if (!find.active()) return L"";
    PopListMatch match = PopListFindIn(find, title);
    if (match.at < 0) match = PopListFindIn(find, exe);
    return find.readings[match.at < 0 ? 0 : match.reading].text;
}

// Draws a cell of a row on one line, cut with "..." when it is too long, with a
// blue band behind the typed text. The row font is selected into "dc".
static inline void PopListDrawCell(HDC dc, const PopListFonts& fonts, const PopListFind& find, const std::wstring& text,
                                   RECT rc) {
    const PopListMatch match = PopListFindIn(find, text);
    if (match.at >= 0) {
        const int middle = (rc.top + rc.bottom) / 2, half = fonts.rowsHeight / 2 + 1;
        RECT band = {rc.left + PopListTextWidth(dc, text.c_str(), match.at), middle - half,
                     rc.left + PopListTextWidth(dc, text.c_str(), match.at + match.length), middle + half};
        band.right = std::min(band.right, rc.right);
        if (band.left < band.right) {
            HBRUSH brush = CreateSolidBrush(RGB(30, 84, 140));
            FillRect(dc, &band, brush);
            DeleteObject(brush);
        }
    }
    DrawTextW(dc, text.c_str(), (int)text.size(), &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

// ---------------------------------------------------------------------------
// Ending a program
// ---------------------------------------------------------------------------

struct PopListKill {
    HANDLE process = nullptr; // what the question is about; null when "text" only tells why it cannot be done
    DWORD pid = 0;
    std::wstring exe;
    std::wstring text; // the question, or the message; empty: nothing on show

    bool active() const { return !text.empty(); }
    void clear() {
        if (process) CloseHandle(process);
        *this = PopListKill();
    }
};

// Asks whether to end the program "exe" with this process id. "windows": how many
// of its windows are listed, 0 when the list is not about windows.
static inline void PopListAskKill(PopListKill* kill, DWORD pid, const std::wstring& exe, int windows) {
    kill->clear();
    kill->pid = pid;
    kill->exe = exe.empty() ? L"this program" : exe;
    kill->process = pid ? OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid) : nullptr;
    if (!kill->process) {
        kill->text = GetLastError() == ERROR_INVALID_PARAMETER ? kill->exe + L" has ended already."
                                                               : L"Windows does not let this tool end " + kill->exe + L" (administrator or system).";
        return;
    }
    wchar_t path[MAX_PATH * 2];
    DWORD length = ARRAYSIZE(path);
    const bool named = QueryFullProcessImageNameW(kill->process, 0, path, &length) != FALSE;
    const wchar_t* slash = named ? wcsrchr(path, L'\\') : nullptr;
    const std::wstring name = !named ? L"" : slash ? slash + 1 : path;
    if (WaitForSingleObject(kill->process, 0) != WAIT_TIMEOUT || (named && !exe.empty() && _wcsicmp(name.c_str(), exe.c_str()) != 0)) {
        CloseHandle(kill->process); // it ended, and the id may belong to another program by now
        kill->process = nullptr;
        kill->text = kill->exe + L" has ended already.";
        return;
    }
    if (named) kill->exe = name;
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    kill->text = L"Kill " + kill->exe;
    if (windows > 1) kill->text += L" and its " + std::to_wstring(windows) + L" windows";
    kill->text += pid == shell ? L"? It is also the desktop and the taskbar." : L"? Unsaved work is lost.";
}

// The answer was yes. Leaves a message on show when it did not work.
static inline bool PopListDoKill(PopListKill* kill) {
    const bool ok = kill->process && TerminateProcess(kill->process, 1);
    if (ok) {
        kill->clear();
        return true;
    }
    const std::wstring message = L"Windows refused to end " + kill->exe + L".";
    kill->clear();
    kill->text = message;
    return false;
}

// ---------------------------------------------------------------------------
// The title line at the top: the mouse drags the list by it, and a right-click on
// it opens the program's menu
// ---------------------------------------------------------------------------

static inline int PopListTitleHeight(const PopListFonts& fonts) { return fonts.hintsHeight + MulDiv(7, (int)fonts.dpi, 96); }

// The day, date and time, written as Windows' settings say: the taskbar's clock is
// gone with the taskbar.
static inline std::wstring PopListClock() {
    wchar_t day[32] = L"", date[64] = L"", time[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, nullptr, L"ddd", day, ARRAYSIZE(day), nullptr);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, ARRAYSIZE(date), nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, ARRAYSIZE(time));
    return std::wstring(day) + L" " + date + L"  " + time;
}

// Where the selection is, for the left end of the title line: "3 / 14", or "14"
// when no row is selected (selected < 0).
static inline std::wstring PopListCount(int selected, int total) {
    return selected >= 0 && selected < total ? std::to_wstring(selected + 1) + L" / " + std::to_wstring(total)
                                             : std::to_wstring(total);
}

// "name": the program, "what": what it lists. In the middle of "rc", above a thin
// rule; "count" (PopListCount) at the left end, "clock" (PopListClock) at the right.
static inline void PopListDrawTitle(HDC dc, const PopListFonts& fonts, const RECT& rc, const wchar_t* name, const wchar_t* what,
                                    const std::wstring& count, const std::wstring& clock) {
    HBRUSH back = CreateSolidBrush(RGB(42, 42, 42)), rule = CreateSolidBrush(RGB(84, 84, 84));
    FillRect(dc, &rc, back);
    const RECT line = {rc.left, rc.bottom - 1, rc.right, rc.bottom};
    FillRect(dc, &line, rule);
    DeleteObject(back);
    DeleteObject(rule);
    HGDIOBJ old = SelectObject(dc, fonts.hints);
    const int nameWidth = PopListTextWidth(dc, name, wcslen(name)), gap = PopListTextWidth(dc, L" ", 1);
    const int x = rc.left + (rc.right - rc.left - nameWidth - gap - PopListTextWidth(dc, what, wcslen(what))) / 2;
    const int y = rc.top + (rc.bottom - 1 - rc.top - fonts.hintsHeight) / 2;
    SetTextColor(dc, RGB(206, 206, 206));
    TextOutW(dc, x, y, name, (int)wcslen(name));
    SetTextColor(dc, RGB(134, 134, 134));
    const int nameEnd = x + nameWidth + gap + PopListTextWidth(dc, what, wcslen(what));
    TextOutW(dc, x + nameWidth + gap, y, what, (int)wcslen(what));
    const int edge = MulDiv(12, (int)fonts.dpi, 96);
    const int clockLeft = rc.right - edge - PopListTextWidth(dc, clock.c_str(), clock.size());
    SetTextColor(dc, RGB(206, 206, 206));
    if (clockLeft > nameEnd + gap) TextOutW(dc, clockLeft, y, clock.c_str(), (int)clock.size()); // else no room for it
    if (rc.left + edge + PopListTextWidth(dc, count.c_str(), count.size()) + gap < x)
        TextOutW(dc, rc.left + edge, y, count.c_str(), (int)count.size()); // else no room for it
    SelectObject(dc, old);
}

// ---------------------------------------------------------------------------
// The line of key hints at the bottom
// ---------------------------------------------------------------------------

struct PopListHint {
    const wchar_t* keys; // "Del"
    const wchar_t* what; // "close window"
};

static inline int PopListHintsHeight(const PopListFonts& fonts) { return fonts.hintsHeight + MulDiv(13, (int)fonts.dpi, 96); }

// Draws the hints on one line in the middle of "rc", under a thin rule. On a
// monitor too narrow for all of them the first ones are left out. While
// something is typed ("typed"), it is shown at the left and the hints at the
// right. The question of "kill" takes the place of it all.
static inline void PopListDrawHints(HDC dc, const PopListFonts& fonts, const RECT& rc, std::vector<PopListHint> hints,
                                    const std::wstring& typed, const PopListKill& kill) {
    const int pad = MulDiv(12, (int)fonts.dpi, 96);
    HBRUSH rule = CreateSolidBrush(RGB(84, 84, 84));
    const RECT line = {rc.left, rc.top, rc.right, rc.top + 1};
    FillRect(dc, &line, rule);
    DeleteObject(rule);

    HGDIOBJ old = SelectObject(dc, fonts.hints);
    const int keyGap = PopListTextWidth(dc, L" ", 1);
    int between = keyGap * 3;
    const int y = rc.top + (rc.bottom - rc.top - fonts.hintsHeight) / 2;
    int left = rc.left + pad;
    const int right = rc.right - pad;
    if (kill.active()) {
        hints.clear();
        if (kill.process) hints = {{L"Enter", L"kill"}, {L"Esc", L"cancel"}};
        else hints = {{L"Esc", L"back"}};
        SetTextColor(dc, kill.process ? RGB(255, 120, 110) : RGB(230, 190, 60));
        TextOutW(dc, left, y, kill.text.c_str(), (int)kill.text.size());
        left += PopListTextWidth(dc, kill.text.c_str(), kill.text.size()) + between;
    } else if (!typed.empty()) {
        const std::wstring shown = (typed.size() > 24 ? L"..." + typed.substr(typed.size() - 24) : typed) + L"_";
        SetTextColor(dc, RGB(134, 134, 134));
        TextOutW(dc, left, y, L"Find", 4);
        left += PopListTextWidth(dc, L"Find ", 5);
        SetTextColor(dc, RGB(130, 190, 255));
        TextOutW(dc, left, y, shown.c_str(), (int)shown.size());
        left += PopListTextWidth(dc, shown.c_str(), shown.size()) + between;
    }
    auto widthOf = [&](const PopListHint& h) {
        return PopListTextWidth(dc, h.keys, wcslen(h.keys)) + keyGap + PopListTextWidth(dc, h.what, wcslen(h.what));
    };
    auto widthOfAll = [&] {
        int all = -between;
        for (const PopListHint& h : hints) all += widthOf(h) + between;
        return all;
    };
    int width = widthOfAll();
    if (width > right - left) { // closer together first
        between = keyGap * 2;
        width = widthOfAll();
    }
    while (!hints.empty() && width > right - left) {
        width -= widthOf(hints.front()) + between;
        hints.erase(hints.begin());
    }
    int x = typed.empty() && !kill.active() ? left + (right - left - width) / 2 : right - width;
    for (const PopListHint& h : hints) {
        SetTextColor(dc, RGB(206, 206, 206));
        TextOutW(dc, x, y, h.keys, (int)wcslen(h.keys));
        x += PopListTextWidth(dc, h.keys, wcslen(h.keys)) + keyGap;
        SetTextColor(dc, RGB(134, 134, 134));
        TextOutW(dc, x, y, h.what, (int)wcslen(h.what));
        x += PopListTextWidth(dc, h.what, wcslen(h.what)) + between;
    }
    SelectObject(dc, old);
}
