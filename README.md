# noexplorer

Small tools for using Windows with Explorer's taskbar hidden. Each tool
replaces one thing the taskbar did, is opened with a hotkey, and is driven
with the keyboard.

**This is a collection of proofs of concept.** Each feature is tried out as its
own small program, to find out whether it can be rebuilt outside Explorer with
plain Win32. It is used on one machine (Windows 11, two monitors).

| Part | Replaces | Programs | Folder | State |
|---|---|---|---|---|
| Tray | The notification area ("system tray") | `traycore.exe`, `trayhost.exe` | [tray](tray) | Works, see below |
| Tasks | The list of open windows on the taskbar | `taskpop.exe` | | Planned, not started |

Each part has its own folder with its own sources and `build.bat`. Commands in
this file are run from the repository's top folder.

The parts are separate programs on purpose. While these are experiments, one
program per feature keeps each one small, clear, and replaceable without
touching the others. They may become one program later, once it is known which
features are worth keeping.

The rest of this file describes the tray part.

# Tray: traycore + trayhost

A replacement for the notification area. It shows the tray icons in its own
list, opened with a hotkey and driven with the keyboard.

It relies on an undocumented Windows mechanism, so a Windows update can break
it. See [Status](#status) and [Limits](#limits).

## Goal

With the taskbar hidden, the tray icons are out of reach: no way to open a
program's tray menu, and no way to see what is running there. The goal is to
get that back without showing the taskbar:

- see every tray icon, with its title and the name of its program,
- left click, right click and double click an icon, so that the program shows
  its own menu or window, exactly as it would from the real tray,
- do all of it from the keyboard: press a hotkey, pick an icon, press Enter,
  and the list goes away again.

Not goals: the clock, network, volume and battery icons (those are part of
Explorer, not tray icons of a program), balloon notifications, and replacing
the taskbar itself.

## How it works

Two programs:

| Program | What it does | When it runs |
|---|---|---|
| `traycore.exe` | Records the tray icons. Shows nothing, has no settings. | From logon to logoff |
| `trayhost.exe` | The list. Reads the records, draws them, passes clicks on. | Whenever wanted; can be closed and started again |

```
 any program                traycore.exe                      trayhost.exe
 Shell_NotifyIcon()  --->   hidden "Shell_TrayWnd" window     the list
                            records the icon in shared   -->  reads the records
                            memory, then forwards the         and draws them
                            message to Explorer
 program's window    <---   sends the callback message   <--  "click icon N"
 shows its menu
```

1. **Recording.** When a program calls `Shell_NotifyIcon()`, Windows looks up
   the taskbar with `FindWindow("Shell_TrayWnd")` and sends it a `WM_COPYDATA`
   message that describes the icon. `traycore.exe` creates a hidden window of
   that class and keeps it first in the window order, so it is the one that
   gets found. It writes each icon into a block of shared memory and then
   forwards the message to Explorer's real taskbar, so Explorer stays in sync.
2. **Start.** On start `traycore.exe` broadcasts the `TaskbarCreated` message.
   Programs answer it by registering their icons again, which is how icons
   that existed before it started are learned.
3. **Clicking.** A tray icon is not a pointer into another program. It is four
   numbers: a window handle, a message number, an icon id and a version. A
   "click" means sending that message to that window with the mouse event in
   the parameters. The program then opens its own menu. `trayhost.exe` asks
   `traycore.exe` to do this for the icon the user picked.

## Why it is done like this

**A hidden `Shell_TrayWnd` window, not reading Explorer.** The other ways to
get the icons all depend on Explorer's inside: reading its toolbar from another
process (gone in Windows 11), injecting a DLL into Explorer, or UI Automation
on the overflow window (which needs the taskbar and gives no clean way to
click). Catching the messages at the source needs none of that and gives the
exact data the program sent.

**Messages are forwarded to Explorer.** Explorer keeps working as before. If
the taskbar is shown again, its tray is complete, and anything Explorer does
for an icon (balloons, for example) still happens.

**Two programs instead of one.** An icon is announced once, when its program
starts. A program that starts later than that never hears about it, and asking
everybody again (`TaskbarCreated`) is not answered by every program. So the
part that listens must start early and never stop. The part that draws a list
is the part that changes, crashes and gets restarted. Splitting them means the
list can be rebuilt and restarted at any time without losing one icon.

**The recorder stays minimal.** No window, no settings, no hotkey, no drawing.
The less it does, the less reason there is ever to restart it. Everything a
user can see or configure is in the list program, including the hotkey.

**A plain program, not a Windows service.** Services run in a different
session and cannot see the desktop's windows, so a service cannot own a
`Shell_TrayWnd` window. `traycore.exe` is a normal hidden program started by a
scheduled task at logon.

**A simple protocol, usable by other tools.** Shared memory for reading and
window messages for commands; no pipes, no sockets, no serializing. Any 64-bit
program can open the block and read the icons with a few lines of code. All of
it is in one header, [traycore.h](tray/traycore.h). See [Using traycore from another
program](#using-traycore-from-another-program).

**Icons that cannot be clicked are left out.** An icon without a callback
message (Explorer's own volume icon, or an icon that was only seen through a
later update) can be drawn but does nothing. Those are kept out of the list and
named in the "Not usable" entry of the list's menu, for diagnosis.

**The list opens in the middle and closes by itself.** The workflow is: hotkey,
arrows, Enter, done. So the list appears centred on the monitor of the active
window, takes the keyboard, and puts the mouse pointer back where it was when
it closes. If a click opens a menu, the list waits and takes the keyboard back
after the menu. If a click opens a real window, the list closes.

## Build

Needs Visual Studio with the C++ desktop tools (x64). No other dependencies.

```powershell
cmd /c ".\tray\build.bat"
```

This makes `traycore.exe`, `trayhost.exe` and `traytest.exe` in the `tray` folder.
If `traycore.exe` is running *from that folder*, the build cannot replace it;
close it first with `.\tray\traycore.exe --exit`.

## Install

The programs can live in any folder. This machine uses `F:\tools\trayhost`;
change `$dir` below for another place. No administrator rights are needed.

1. Copy the programs. If an older copy is running, close it first, because a
   running program's file cannot be replaced:

   ```powershell
   $dir = 'F:\tools\trayhost'
   New-Item -ItemType Directory -Force $dir | Out-Null
   if (Test-Path "$dir\trayhost.exe") { & "$dir\trayhost.exe" --exit }
   if (Test-Path "$dir\traycore.exe") { & "$dir\traycore.exe" --exit }
   Start-Sleep -Seconds 1
   Copy-Item .\tray\traycore.exe, .\tray\trayhost.exe, .\tray\traycore.h $dir
   ```

2. Create the logon task for the recorder (once). A scheduled task is used
   because it starts earlier than the Startup folder or the `Run` registry
   key, and the recorder should be there before the other tray programs:

   ```powershell
   $dir = 'F:\tools\trayhost'
   $me = "$env:USERDOMAIN\$env:USERNAME"
   $action = New-ScheduledTaskAction -Execute "$dir\traycore.exe" -WorkingDirectory $dir
   $trigger = New-ScheduledTaskTrigger -AtLogOn -User $me
   $principal = New-ScheduledTaskPrincipal -UserId $me -LogonType Interactive -RunLevel Limited
   $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
       -ExecutionTimeLimit ([TimeSpan]::Zero) -Priority 4 -MultipleInstances IgnoreNew
   Register-ScheduledTask -TaskName 'TrayCore' -Action $action -Trigger $trigger `
       -Principal $principal -Settings $settings
   ```

   The settings matter: no time limit (the default stops a task after three
   days), allowed on battery, and priority 4 (the default for tasks is lower
   than a normal program).

3. Start the recorder now, without signing out:

   ```powershell
   Start-ScheduledTask -TaskName 'TrayCore'
   ```

4. Start the list. It is **not** started at logon; start it by hand, or add
   your own shortcut:

   ```powershell
   F:\tools\trayhost\trayhost.exe
   ```

   Nothing appears: the list stays hidden until the hotkey (Win+Shift+B).

After a rebuild, repeat step 1 and start both programs again (steps 3 and 4).

### Check

```powershell
Get-Process traycore, trayhost | Select-Object Name, Id, Path
```

```powershell
Get-ScheduledTaskInfo -TaskName 'TrayCore'
```

### Remove

```powershell
F:\tools\trayhost\trayhost.exe --exit
```

```powershell
F:\tools\trayhost\traycore.exe --exit
```

```powershell
Unregister-ScheduledTask -TaskName 'TrayCore' -Confirm:$false
```

Then delete the folder. Nothing else is written anywhere: no registry
entries, and the only settings file is `trayhost.ini` next to the programs.

## Use

| Key | Action |
|---|---|
| Win+Shift+B | Open the list on the active monitor; press again to close |
| Up / Down, Left / Right, Home / End | Select an icon |
| Enter or Space | Left click |
| Shift+Enter or the Menu key | Right click (the icon's menu) |
| Ctrl+Enter | Double click |
| Esc | Close the list, give the keyboard back, restore the mouse pointer |

A keyboard click moves the mouse pointer onto the icon, because many programs
open their menu at the pointer. The pointer goes back when the list closes.

The mouse works too. Right-click the grip (the dotted strip above the list)
for the list's own menu: keyboard mode, the view, "Show only on the hotkey",
"Reload icons", "Not usable", Exit.

### Options

```
trayhost.exe [--log FILE] [--pos RIGHT BOTTOM] [--keys]
             [--hotkey COMBO] [--view list|bar] [--popup on|off]
trayhost.exe --exit              close the list (traycore keeps running)

traycore.exe [--log FILE] [--no-broadcast]
traycore.exe --exit              close the recorder
```

- `--hotkey` sets the hotkey and saves it, for example `Ctrl+Alt+T`, `Win+F12`
  or `none`. It also works while the list is running.
- `--view bar` shows a single row of icons instead of the list.
- `--popup off` keeps the list always visible at the place it was dragged to.
- `--log FILE` writes what the program sees and does; useful to find out why
  an icon is missing.

Settings are kept in `trayhost.ini` next to `trayhost.exe`:

```ini
[bar]
right=-1025
bottom=366
view=list
popup=1
[keys]
hotkey=Win+Shift+B
```

`right` / `bottom` are the position used when the list is always visible,
`view` is `list` or `bar`, and `popup=1` means "show only on the hotkey". Do
not put comments after a value: they would be read as part of it.

## Using traycore from another program

Everything is in [traycore.h](tray/traycore.h); include it and nothing else. The
program must be 64-bit.

```cpp
// Read the icons
HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_MAPPING_NAME);
const TrayCoreData* shared = (const TrayCoreData*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
TrayCoreData copy;
if (TrayCoreRead(shared, &copy)) { /* use copy.icons[i] where used != 0 */ }

// Be told about changes
HWND core = FindWindowW(TRAYCORE_WINDOW_CLASS, NULL);
UINT changed = RegisterWindowMessageW(TRAYCORE_CHANGED_MSG);
SendMessageW(core, TC_SUBSCRIBE, (WPARAM)myWindow, 1);

// Right-click an icon at the mouse pointer
AllowSetForegroundWindow(icon.pid);
SendMessageW(core, TC_CLICK, TrayCoreIconParam(slot, icon.generation, 0), TC_CLICK_RIGHT);
```

- Reading needs no lock: `TrayCoreRead()` takes a copy and repeats if
  `traycore.exe` was writing at that moment.
- A command names an icon by slot and generation, so a command for an icon
  that has since been removed is refused (returns 0) instead of reaching
  whatever took its slot.
- Icon handles (`hicon`) belong to `traycore.exe`; draw them with
  `DrawIconEx`, do not destroy them.
- `AllowSetForegroundWindow` must be called by the program the user is
  working in. Without it the icon's menu opens but does not get the keyboard.

## Test

`traytest.exe` registers two tray icons of its own the normal way, clicks them
through the list and through `traycore.exe` directly, and checks that the
expected callbacks arrive. Both programs must be running.

```powershell
.\tray\traytest.exe
```

- `--ui "ARGS"` also closes and restarts the list (with the arguments it is
  running with) to check that the icons survive.
- `--manual` keeps the test icons for 60 seconds, with a real menu to try by
  hand.

The test moves the mouse and sends the hotkey, so do not use the machine while
it runs. Another window taking the keyboard in the middle makes single checks
fail; run it again before trusting a failure.

## Status

Checked with the automated test, in all four combinations of view (list / bar)
and mode (hotkey only / always visible), and by restarting each program under
the other.

Not checked yet:

- **A real logon.** Whether the task starts the recorder early enough to hear
  every program register its icon. Programs that register earlier and do not
  answer `TaskbarCreated` end up under "Not usable" (on this machine: Windows
  Security) or are missing (NVIDIA).
- **Programs running as administrator.** Windows restricts messages from a
  normal program to an elevated one, so clicks on their icons may not arrive.

## Limits

- Depends on an undocumented mechanism: the `Shell_TrayWnd` class name and the
  layout of the `WM_COPYDATA` message. Both have been stable for many Windows
  versions, but nothing guarantees it.
- The clock, network, volume and battery icons are not covered.
- Balloon notifications are not shown by the list. They are forwarded to
  Explorer, which shows them or not as it normally would.
- At most 128 icons.
- One recorder per logon session; it does not see other users' sessions.
- An icon that existed before `traycore.exe` started is known only if its
  program answers `TaskbarCreated`. This is why the recorder has to start
  first. (An Explorer restart is not a problem: the records are kept, and an
  icon is dropped only when its program's window is gone.)

## Files

| File | |
|---|---|
| [traycore.h](tray/traycore.h) | The protocol: shared memory layout and commands |
| [traycore.cpp](tray/traycore.cpp) | The recorder |
| [trayhost.cpp](tray/trayhost.cpp) | The list |
| [traytest.cpp](tray/traytest.cpp) | End-to-end test |
| [build.bat](tray/build.bat) | Builds all three programs |
