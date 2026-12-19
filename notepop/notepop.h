// notepop.h - how a program shows a notice through notepop.exe.
//
// notepop.exe shows small notices at the left end of the taskbar: "something wants
// your attention". It only displays. It does not know what a notice is about;
// the program that sends a notice decides when to show it, when to take it
// away, and what happens when the user chooses it.
//
// A notice appears as a card (icon, title, text) for a few seconds and then
// shrinks to its icon. The icon stays until the sender removes the notice, or
// until its time is over (30 seconds from the user's next key press or mouse move;
// [notices] ttl in notepop.ini).
// notepop never takes the keyboard.
//
// SHOWING A NOTICE
//       NotePopShow(myWindow, key, L"Discord", L"Wants attention", icon, 0);
//
//   "key" is the sender's own number for the notice; (myWindow, key) names it.
//   Showing the same key again updates the notice in place and starts its time
//   again; one that was gone already appears as a new one. The sender is not told
//   when the time is over. The icon is copied at once, so the sender may destroy
//   its icon afterwards. Returns false when notepop.exe is not running: nothing
//   is queued, try again later if it matters.
//
// TAKING IT AWAY
//       NotePopRemove(myWindow, key);   // one notice
//       NotePopClear(myWindow);         // all of this sender's notices
//
//   Notices of a sender whose window no longer exists are removed by notepop.
//
// WHEN THE USER CHOOSES A NOTICE (a click on it, or notepop's hotkey)
//       UINT chosen = RegisterWindowMessageW(NOTEPOP_CHOSEN_MSG);
//       // myWindow receives "chosen" with wParam = key, lParam = NOTEPOP_BUTTON_LEFT
//
//   The sender then does what the notice is about (switch to a window, open a
//   list) and removes the notice when the matter is settled. notepop lets the
//   sender take the keyboard for this (AllowSetForegroundWindow).
//   A notice sent with no window (sender = NULL) is removed when it is chosen.
//   A right-click on a notice removes it without telling anybody.
//
// LIVE ITEMS
//       NotePopShow(myWindow, key, L"Network", L"", icon, NOTEPOP_LIVE);
//
//   A live item is not a notice. It is an icon the sender wants on screen all
//   the time, such as a tray icon that changes often. It is never a card, has
//   no orange line, sits at the outer end of the strip, and the hotkey passes
//   it by. Showing the same key again replaces the picture. Both mouse buttons
//   are passed to the sender: "chosen" arrives with wParam = key and
//   lParam = NOTEPOP_BUTTON_LEFT or NOTEPOP_BUTTON_RIGHT. Only the sender takes
//   a live item away. Showing a key again with other flags turns a notice into
//   a live item or back.
//
// NEW VERSIONS
//   notepop also looks for new versions of these programs. NotePopCheckUpdates()
//   makes it look now; "Check for updates" in the lists' menus does this.

#pragma once
#include <windows.h>

#define NOTEPOP_WINDOW_CLASS L"NotePop"        // class of notepop's window
#define NOTEPOP_CHOSEN_MSG   L"NotePop.Chosen" // registered message sent to the sender
#define NOTEPOP_SHOW         0x4E504F50u       // COPYDATASTRUCT::dwData of a notice ("NPOP")

// NotePopNotice::flags
#define NOTEPOP_QUIET 1u // no card: the notice appears as an icon straight away
#define NOTEPOP_LIVE  2u // not a notice: an icon that stays, see LIVE ITEMS

// lParam of the "chosen" message
#define NOTEPOP_BUTTON_LEFT  0 // a click, or the hotkey
#define NOTEPOP_BUTTON_RIGHT 1 // a right-click, live items only

struct NotePopNotice {
    UINT32 size;      // sizeof(NotePopNotice)
    UINT32 flags;     // NOTEPOP_QUIET, NOTEPOP_LIVE
    UINT64 key;       // the sender's own number for this notice
    UINT32 sender;    // window told when the notice is chosen (handles fit in 32 bits), 0 = none
    UINT32 icon;      // icon handle to show, copied on receipt, 0 = a bell
    WCHAR title[64];  // first line of the card
    WCHAR text[128];  // second line of the card
};

// Commands: messages for notepop's window. A notice itself arrives as WM_COPYDATA
// with dwData = NOTEPOP_SHOW and a NotePopNotice; the answer is 1 when it was taken.
#define NP_REMOVE (WM_APP + 1) // wParam = sender window, lParam = key
#define NP_CLEAR  (WM_APP + 2) // wParam = sender window
#define NP_UPDATE (WM_APP + 3) // look for a new version now, and say what came of it

static_assert(sizeof(LPARAM) == 8, "notepop's commands need a 64-bit program");

inline bool NotePopShow(HWND sender, UINT64 key, const WCHAR* title, const WCHAR* text, HICON icon, UINT32 flags) {
    const HWND pop = FindWindowW(NOTEPOP_WINDOW_CLASS, NULL);
    if (!pop) return false;
    NotePopNotice notice = {};
    notice.size = sizeof(notice);
    notice.flags = flags;
    notice.key = key;
    notice.sender = (UINT32)(UINT_PTR)sender;
    notice.icon = (UINT32)(UINT_PTR)icon;
    lstrcpynW(notice.title, title ? title : L"", ARRAYSIZE(notice.title));
    lstrcpynW(notice.text, text ? text : L"", ARRAYSIZE(notice.text));
    COPYDATASTRUCT data = {NOTEPOP_SHOW, sizeof(notice), &notice};
    DWORD_PTR taken = 0;
    return SendMessageTimeoutW(pop, WM_COPYDATA, (WPARAM)sender, (LPARAM)&data, SMTO_ABORTIFHUNG, 1000, &taken) && taken == 1;
}

inline void NotePopRemove(HWND sender, UINT64 key) {
    if (const HWND pop = FindWindowW(NOTEPOP_WINDOW_CLASS, NULL)) PostMessageW(pop, NP_REMOVE, (WPARAM)sender, (LPARAM)key);
}

inline void NotePopClear(HWND sender) {
    if (const HWND pop = FindWindowW(NOTEPOP_WINDOW_CLASS, NULL)) PostMessageW(pop, NP_CLEAR, (WPARAM)sender, 0);
}

inline void NotePopCheckUpdates() {
    const HWND pop = FindWindowW(NOTEPOP_WINDOW_CLASS, NULL);
    if (!pop) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(pop, &pid);
    AllowSetForegroundWindow(pid); // its answer is a message box
    PostMessageW(pop, NP_UPDATE, 0, 0);
}
