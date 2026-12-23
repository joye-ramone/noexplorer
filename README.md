# noexplorer

[![Build noexplorer](https://github.com/joye-ramone/noexplorer/actions/workflows/build.yml/badge.svg)](https://github.com/joye-ramone/noexplorer/actions/workflows/build.yml)

Small tools for using Windows with Explorer's taskbar hidden. Each tool
replaces one thing the taskbar did, is opened with a hotkey, and is driven
with the keyboard. Plain Win32 C++, one source file per program (what the two
lists share is in [common/poplist.h](common/poplist.h)), no dependencies
(looking for [new versions](#updates) is done by a small module in
[third_party/ghupdate](third_party/ghupdate)).

**This is a collection of proofs of concept.** Each feature is tried out as its
own small program, to find out whether it can be rebuilt outside Explorer with
plain Win32. It is used on one machine (Windows 11, two monitors).

| Part | Replaces | Programs | Folder | State |
|---|---|---|---|---|
| Tray | The notification area ("system tray") | `traycore.exe`, `traypop.exe` | [traypop](traypop) | Works, see [Tray](#tray-traypop) |
| Tasks | The list of open windows on the taskbar | `taskpop.exe` | [taskpop](taskpop) | First version, see [Tasks](#tasks-taskpop) |
| Notices | The blinking taskbar button, the changed tray icon; also marks the monitor of the active window | `notepop.exe` | [notepop](notepop) | First version, see [Notices](#notices-notepop) |
| Volume | The volume and microphone icons, the window Windows shows on the volume keys | `volpop.exe` | [volpop](volpop) | First version, see [Volume](#volume-volpop) |
| File dialogs | Nothing: makes Open / Save As look the same every time | a Windhawk mod | [filedlg](filedlg) | Works, in daily use through Windhawk, see [File dialogs](#file-dialogs-file-dialog-fixed-view) |

Each part has its own folder with its own sources. One
[build](#build-everything) makes all programs. Commands in this file are run
from the repository's top folder.

The hotkeys, as they come:

| Hotkey | Program | What it does |
|---|---|---|
| Win+Shift+B | `traypop.exe` | Opens the list of tray icons |
| Win+Shift+Q | `taskpop.exe` | Opens the list of open windows |
| Win+Shift+G | `notepop.exe` | Chooses the newest notice |
| Win+F10 | `volpop.exe` | Opens the sound devices and microphones |
| Win+Shift+F10 | `volpop.exe` | Switches to the next sound output |
| Win+F9, Win+F11, Win+F12 | `volpop.exe` | Sound: mute, down, up; with Shift the microphone |

Each can be changed with the program's `--hotkey` option. Tab in either list
switches to the other one. All five programs go into one folder and start at
logon through scheduled tasks (see [Install](#install)).

## Download

Each release on the [Releases](https://github.com/joye-ramone/noexplorer/releases)
page has `noexplorer-windows-x64.zip`: the five programs, the two headers for
other tools (`traycore.h`, `notepop.h`), the Windhawk mod's source, [example
settings](#settings), this file and the license. Unpack it into a folder of your choice and follow
[Install](#install) from step 2. Releases after v0.3.0 also have the five
programs as files of their own. The programs are 64-bit and need Windows 10 or
11; they are not signed.

A release is made by pushing a tag that starts with `v` (for example
`v0.1.0`): the [build workflow](.github/workflows/build.yml) builds everything
with Visual Studio on GitHub's Windows runner, checks that each of the five
programs has the version of the tag, and attaches the zip and the programs.
Every push to `main` builds too, and keeps the programs as a workflow artifact.

## Updates

`notepop.exe` can look for a new version on GitHub, for all the programs in its
folder. At its first start a notice asks whether to do that every day; click it
to answer. While there is no answer it asks once at each start. `check=yes` or
`no` under `[update]` in `notepop.ini` changes it later.

- When the daily check finds a new version, a notice says so. A click on it asks
  whether to install it. Like every notice it goes away after 30 seconds; it
  comes again at the next day's check.
- **Check for updates** looks at any time, whatever the setting. It is in the
  menu of traypop's list (right-click) and of taskpop's title line; the same is
  `notepop.exe --update`. It needs a running `notepop.exe`.
- An update downloads the new programs, compares them with the checksums GitHub
  has for them, and replaces those of the five that are in the folder: all of
  them, or none. Nothing is installed without a "Yes". The running programs go
  on as they are; each runs the new version when it is started again
  ([below](#the-other-programs), or by signing out and in). The old files stay as
  `*.old` until `notepop.exe` is started again.
- The settings, the two headers and the Windhawk mod are not touched. The mod and
  the headers of the new version are in its zip.
- Where the folder cannot be written to, it offers the release's page instead.
- A check sends nothing but the request itself: GitHub sees the computer's address
  and the name `noexplorer`. Without a yes to the question, or "Check for
  updates", none of the programs uses the network.
- The programs are not signed. What protects an update is HTTPS and the checksum,
  both GitHub's; they do not help if the GitHub account itself is taken over.

## Build everything

Needs Visual Studio with the C++ desktop tools (x64) and its components "C++
Clang Compiler for Windows" and "C++ CMake tools for Windows" (which include
Ninja). No other dependencies.

```powershell
cmd /c ".\build.bat"
```

This puts all programs into `out`: the five above and the test programs
`traytest.exe`, `dlgtest.exe`, `taptest.exe` and `tapcore.exe` (a copy of
`traycore.exe` with other names, for `taptest.exe`). When Windhawk is installed
it also compiles both Windhawk mods, the [file dialog mod](#test-program) and
[traycore-tap](#the-windhawk-mod-traycore-tap), as a check. The build workflow runs the same file. The
work files are in `build`; both folders can be deleted at any time, but `out`
also has the settings (`.ini`) of programs that were run from there. A program
that is running *from `out`* cannot be replaced; close it first with `--exit`.

All programs have one version, shown in their Properties. It comes from git:
the newest tag, plus the number of commits since it, the commit, and `-dirty`
when files were changed (`0.3.0-1-g3a4af7a-dirty`). A build of a tagged commit
is just `0.3.0`, and `0.0.0` means that it is not known, as in a build from a
source zip. To give one yourself:

```powershell
cmd /c ".\build.bat -DNOEXPLORER_VERSION=1.2.3"
```

The parts are separate programs on purpose. While these are experiments, one
program per feature keeps each one small, clear, and replaceable without
touching the others. They may become one program later, once it is known which
features are worth keeping.

The tray part, [traypop](#tray-traypop), is described first, then the [task list](#tasks-taskpop), the
[notices](#notices-notepop), and what was found about the taskbar's
[button extras](#taskbar-button-extras-what-was-found) (progress, overlay
icons, badges).

# Tray: traypop

A replacement for the notification area. It shows the tray icons in its own
list, opened with a hotkey and driven with the keyboard.

The tray part is two programs, built from the [traypop](traypop) folder:
`traycore.exe`, the recorder, and `traypop.exe`, the list. Until v0.2.0 the list
was called `trayhost.exe`, with its settings in `trayhost.ini`; rename that
file to `traypop.ini` to keep them.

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
Explorer, not tray icons of a program; for the volume there is
[volpop](#volume-volpop)), balloon notifications, and replacing
the taskbar itself.

## How it works

Two programs:

| Program | What it does | When it runs |
|---|---|---|
| `traycore.exe` | Records the tray icons, and what programs put on their taskbar buttons. Shows nothing, has no settings. | From logon to logoff |
| `traypop.exe` | The list. Reads the records, draws them, passes clicks on. | Whenever wanted; can be closed and started again |

```
 any program                traycore.exe                      traypop.exe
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
2. **Start.** `traycore.exe` first waits until Explorer's taskbar is there and
   Explorer has been running for 10 seconds, but a minute at most. Only right
   after logon is there anything to wait for. Then it creates its window and
   broadcasts the `TaskbarCreated` message. Programs answer it by registering
   their icons again, which is how icons that existed before are learned.

   It waits because at two logons where its window was there about as early as
   Explorer's, full screen windows did not cover the taskbar. Without
   `traycore` at logon this did not happen. Restarting Explorer while
   `traycore`'s window was there did the same: Windows still sent its "full
   screen" message each time, but the taskbar stayed on top. Once broken, it
   stayed broken after `traycore` was ended and Explorer restarted. But one
   later restart did fix it without a new logon: Explorer was ended by force
   (`Stop-Process`), which also made `ShellExperienceHost`,
   `StartMenuExperienceHost` and `SearchHost` start anew with it (`ShellHost`
   and `sihost` kept running from the logon), and `traycore` had no window of
   that class then, because the [mod](#the-windhawk-mod-traycore-tap) was on.
   Which of these made the difference, and which program keeps the wrong
   state, is not known. If it happens again: note which of those programs
   start anew with Explorer.

   So when Explorer ends (`traycore` watches its process) or its taskbar is
   made anew, `traycore` takes its window away at once, and puts it back the
   same way as at logon: once the new taskbar has been there for 10 seconds,
   or after a minute without one. Meanwhile programs register their icons with
   Explorer only, and are asked again afterwards. The records stay, so the
   list shows the old icons until then.
3. **Clicking.** A tray icon is not a pointer into another program. It is four
   numbers: a window handle, a message number, an icon id and a version. A
   "click" means sending that message to that window with the mouse event in
   the parameters. The program then opens its own menu. `traypop.exe` asks
   `traycore.exe` to do this for the icon the user picked.
4. **Taskbar buttons.** Programs reach the taskbar's buttons the same way, to
   show a progress bar or a small overlay icon. `traycore.exe` records those
   too and passes them on to Explorer; `taskpop.exe` shows them. See
   [button extras](#taskbar-button-extras-what-was-found).
5. **With the Windhawk mod.** The optional mod
   [traycore-tap](#the-windhawk-mod-traycore-tap) runs inside Explorer and
   watches Explorer's own taskbar window. It passes a copy of every icon message
   and button call to `traycore.exe`, which records them as above. Then
   `traycore.exe` has no `Shell_TrayWnd` window of its own: the messages go to
   Explorer as if `traycore` were not there, and the waits of step 2 are not
   needed. While the mod is switched on in Windhawk, `traycore` never makes its
   own window, also not while the mod is not there yet: at logon, or while
   Explorer restarts, it waits for the mod instead. Only when the mod is
   switched off does `traycore` make its window again, the way it does after an
   Explorer restart.

```
 any program                Explorer                         traycore.exe
 Shell_NotifyIcon()  --->   its own taskbar window,     -->  records the icon,
                            watched by traycore-tap,         as above
                            which sends a copy (from
                            a thread of its own)
```

## Why it is done like this

**A hidden `Shell_TrayWnd` window, not reading Explorer.** The other ways to
get the icons all depend on Explorer's inside: reading its toolbar from another
process (gone in Windows 11), injecting a DLL into Explorer, or UI Automation
on the overflow window (which needs the taskbar and gives no clean way to
click). Catching the messages at the source needs none of that and gives the
exact data the program sent. Through Windhawk, code in Explorer became an
option after all: Windhawk loads it, keeps it apart from Explorer's own code,
and can switch it off at once. That is the [mod](#the-windhawk-mod-traycore-tap);
`traycore`'s own window stays for when the mod is not there.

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
it is in one header, [traycore.h](traypop/traycore.h). See [Using traycore from another
program](#using-traycore-from-another-program).

**Icons that cannot be clicked are left out.** An icon without a callback
message (Explorer's own volume icon, or an icon that was only seen through a
later update) can be drawn but does nothing. Those are kept out of the list and
named in the "Not listed" entry of the list's menu, for diagnosis. So are the
icons kept out with the `hide` setting.

**The list opens in the middle and closes by itself.** The workflow is: hotkey,
arrows, Enter, done. So the list appears centred on the monitor of the active
window and takes the keyboard. When the active window is the desktop, the
taskbar or a panel (a tool window, an always-on-top popup, or an always-on-top
window of the program clicked last, like the panel a tray icon just opened),
the list goes by the monitor of the mouse pointer instead. An ordinary window
kept on top (notes, a video) counts as the window you work in.
A keyboard click closes the list a moment
later, once the clicked program has the keyboard. The pointer stays where the
click put it, next to the menu. If the click opened a menu, the keyboard goes
back to the window you were in when that menu closes; a window the click
opened keeps the keyboard. (After a mouse click the list stays open over the
menu and takes the keyboard back afterwards.)

## Build

See [Build everything](#build-everything): `traycore.exe`, `traypop.exe` and
`traytest.exe` are in `out` afterwards.

## Install

The programs can live in any folder; the commands below use
`C:\Tools\noexplorer`, change `$dir` for another place. No administrator
rights are needed.

1. Copy the programs (with a release zip: unpack it into `$dir` instead). If
   an older copy is running, close it first, because a running program's file
   cannot be replaced:

   ```powershell
   $dir = 'C:\Tools\noexplorer'
   New-Item -ItemType Directory -Force $dir | Out-Null
   if (Test-Path "$dir\traypop.exe") { & "$dir\traypop.exe" --exit }
   if (Test-Path "$dir\traycore.exe") { & "$dir\traycore.exe" --exit }
   Start-Sleep -Seconds 1
   Copy-Item .\out\traycore.exe, .\out\traypop.exe, .\traypop\traycore.h $dir
   ```

2. Create the logon task for the recorder (once). A scheduled task is used
   because it starts earlier than the Startup folder or the `Run` registry key:

   ```powershell
   $dir = 'C:\Tools\noexplorer'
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

4. Start the list (for starting it at logon see [below](#start-at-logon)):

   ```powershell
   C:\Tools\noexplorer\traypop.exe
   ```

   Nothing appears: the list stays hidden until the hotkey (Win+Shift+B).
   `traypop` also looks after `traycore`: when that is gone without having been
   closed with `--exit`, or was never started, `traypop` starts it from its own
   folder after about five seconds, at most once a minute. `start=0` under
   `[core]` in `traypop.ini` turns this off.

After a rebuild, repeat step 1 and start both programs again (steps 3 and 4).

### The other programs

`taskpop.exe`, `notepop.exe` and `volpop.exe` go into the same folder, with
`notepop.h` for other tools that want to send notices. Close
running copies first, then copy and start them; notepop first, so that it is
there when the others have something to say:

```powershell
$dir = 'C:\Tools\noexplorer'
if (Test-Path "$dir\taskpop.exe") { & "$dir\taskpop.exe" --exit }
if (Test-Path "$dir\notepop.exe") { & "$dir\notepop.exe" --exit }
if (Test-Path "$dir\volpop.exe") { & "$dir\volpop.exe" --exit }
Start-Sleep -Seconds 1
Copy-Item .\out\taskpop.exe, .\out\notepop.exe, .\out\volpop.exe, .\notepop\notepop.h $dir
& "$dir\notepop.exe"
& "$dir\taskpop.exe"
& "$dir\volpop.exe"
```

Little appears besides volpop's microphone icon in the tray: the window list
waits for its hotkey (Win+Shift+Q), and notepop shows no notices yet, only the
[lines](#lines-the-active-monitor) on the active monitor.

### Settings

Each program works without a settings file. [examples](examples) has a complete one
for each, with every setting, its default and what it does:
[notepop.ini](examples/notepop.ini), [taskpop.ini](examples/taskpop.ini),
[traypop.ini](examples/traypop.ini) and [volpop.ini](examples/volpop.ini). Copy the
lines you want to change into the file of that name next to the program. Copying a
whole example over your own file would lose what is saved in it.

### Start at logon

Once, after the programs are in their folder. Each gets a scheduled task of its
own, like `traycore` above, so that it can also be started with
`Start-ScheduledTask`:

```powershell
$dir = 'C:\Tools\noexplorer'
$me = "$env:USERDOMAIN\$env:USERNAME"
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $me
$principal = New-ScheduledTaskPrincipal -UserId $me -LogonType Interactive -RunLevel Limited
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -Priority 4 -MultipleInstances IgnoreNew
foreach ($name in 'NotePop', 'TaskPop', 'TrayPop', 'VolPop') {
    $action = New-ScheduledTaskAction -Execute "$dir\$($name.ToLower()).exe" -WorkingDirectory $dir
    Register-ScheduledTask -TaskName $name -Action $action -Trigger $trigger `
        -Principal $principal -Settings $settings
}
```

### NVIDIA's tray icon

NVIDIA's display service adds its icon once, before `traycore` is ready, and does
not answer the request to add it again. Restarting the service brings the icon
in. [nvidiatask.ps1](traypop/nvidiatask.ps1) creates a task that does this after
each logon, as soon as `traycore` records icons, and only when the icon is
missing. Restarting a service needs administrator rights, so Windows asks once,
for creating the task.

With the [Windhawk mod](#the-windhawk-mod-traycore-tap) the task should not be
needed: the mod sees the icon when the service adds it to Explorer. At the one
logon so far with the mod, the icon was the 4th one recorded, and the system log
shows no restart of the service by the task. The task stays for logons without
the mod. To create it:

```powershell
Start-Process powershell -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$((Resolve-Path .\traypop\nvidiatask.ps1).Path)`""
```

(In a release zip the script is next to the programs.) After `traycore` was
restarted by hand, `Start-ScheduledTask 'TrayCore NVIDIA'` does the same. To
remove the task, run this as administrator:

```powershell
Unregister-ScheduledTask -TaskName 'TrayCore NVIDIA' -Confirm:$false
```

### The Windhawk mod traycore-tap

Optional. [traycore-tap.wh.cpp](traypop/traycore-tap.wh.cpp) is a
[Windhawk](https://windhawk.net) mod for Explorer only. It watches Explorer's
own taskbar window and passes a copy of every tray icon message and taskbar
button call to `traycore`, after Explorer has handled it. Explorer gets every
message unchanged and never waits for `traycore`: the copies are sent from a
thread of the mod's own, and when `traycore` does not take them, they are dropped
and the whole list is sent again later. The mod also keeps a list of the icons
Explorer has; `traycore` gets it when it starts. So with the mod:

- `traycore` has no window of the taskbar's class. Nothing can confuse it with
  Explorer's (see the full screen fault in [How it works](#how-it-works)).
- The order in which things start no longer matters. `traycore` reads in
  Windhawk's settings (`HKLM\SOFTWARE\Windhawk\Engine\Mods\local@traycore-tap`,
  `Disabled` = 0) that the mod is switched on, and then waits for it as long as
  it takes, without a window of its own. Whichever of the two comes second, the
  mod sends its list. If the mod comes into an Explorer that was already
  running, `traycore` asks programs to register their icons again, for the ones
  the mod missed.
- Icons registered before `traycore` started are known, as long as the mod was
  loaded when they were registered. Windhawk loads it when Explorer starts.
- Programs that ask where their icon is get Explorer's answer, not the place in
  the list. `traypop` moves menus that open far away anyway.

Without Windhawk, or with the mod switched off, `traycore` works on its own as
before. To add it (Windhawk has no command to load a mod from a file):

1. Open Windhawk and choose **Create a New Mod**.
2. Replace everything in the editor with the contents of
   `traypop\traycore-tap.wh.cpp`.
3. Choose **Compile Mod** (Ctrl+B). The mod is loaded into the running Explorer
   at once, and `traycore` drops its own window within a second.
4. **Exit Editing Mode**. The mod is now in Windhawk's list as a local mod.

`traycore`'s log (`--log FILE`) says "the Windhawk mod is there" when it uses
the mod, "the Windhawk mod is switched on: waiting for it" while it waits, and
"the Windhawk mod is gone" when the mod's window went. If the mod is switched on
but Windhawk does not load it (Windhawk not running), nothing is recorded; the
log says so after a minute. Switching the mod off brings `traycore`'s own window
back. For
the mod's own messages, enable logging for it in Windhawk.

### Check

```powershell
Get-Process traycore, traypop, taskpop, notepop, volpop | Select-Object Name, Id, Path
```

```powershell
Get-ScheduledTaskInfo -TaskName 'TrayCore'
```

### Remove

```powershell
C:\Tools\noexplorer\traypop.exe --exit
```

```powershell
C:\Tools\noexplorer\taskpop.exe --exit
```

```powershell
C:\Tools\noexplorer\notepop.exe --exit
```

```powershell
C:\Tools\noexplorer\volpop.exe --exit
```

```powershell
C:\Tools\noexplorer\traycore.exe --exit
```

```powershell
'TrayCore', 'NotePop', 'TaskPop', 'TrayPop', 'VolPop' | ForEach-Object { Unregister-ScheduledTask -TaskName $_ -Confirm:$false }
```

Then delete the folder. Nothing else is written anywhere: no registry
entries, and the only settings files are `traypop.ini`, `taskpop.ini`,
`notepop.ini` and `volpop.ini` next to the programs (each appears when its
program first saves a setting). One exception: when the daily
[look for updates](#updates) is on, the time of the last one is kept in
`%LOCALAPPDATA%\noexplorer`; delete that too.

## Use

| Key | Action |
|---|---|
| Win+Shift+B | Open the list on the active monitor; press again to close |
| Up / Down, Left / Right, Home / End | Select an icon |
| Enter or Space | Left click |
| Shift+Enter or the Menu key | Right click (the icon's menu) |
| Ctrl+Enter | Double click |
| Shift+Delete | Kill the icon's program, see [Killing a program](#killing-a-program) |
| Letters, digits | Find an icon, see [Finding a row by typing](#finding-a-row-by-typing) |
| Tab | Close the list and open the window list (`taskpop`) in its place; without `taskpop` running, select the next icon |
| Esc | Take the typed text away; without one, close the list and give the keyboard back |

A line under the list names these keys. `hints=0` under `[bar]` in the ini
hides it.

The icons are listed by program name (`Discord.exe`, `OneDrive.exe`, ...),
ignoring case, so an icon stays in its place when its program starts again.
Several icons of one program stay in the order they came; icons whose program
is not known come last.

### Finding a row by typing

This works the same in both lists. Typing selects the first row that has the
text in its title or program name, in any case; a row where the text begins a
word comes before one where it is inside a word. The rows stay where they are:
the found text gets a blue band, the rows without it are drawn darker, and Up /
Down, Home / End go from one found row to another. The bottom line shows what
was typed. A letter that would leave no row is not taken. Backspace takes the
last letter back, Esc all of them. Space is a space once something is typed;
before that it does the same as Enter.

In the window list the window you came from is chosen last, so in a browser
window the browser's name finds its other window.

The keys also count as what they type in the other installed keyboard layouts:
with a Russian layout switched on, the keys C H R O M E still find "Chrome".

### Killing a program

Shift+Delete in either list is for a program that hangs. The bottom line asks
first and names the program, and in the window list how many of its windows go
with it. Enter kills it, Esc does not. The program is not asked: it stops at
once and cannot save anything. The list stays open and the row goes away by
itself. Delete without Shift, in the window list, still closes one window the
ordinary way.

Only the process that owns the window or the icon is ended, not helpers it
started. A program that runs as administrator or as the system (the NVIDIA
icon) cannot be ended from here; the line says so. A service may start its
program again. For `explorer.exe` the line warns that it is also the desktop
and the taskbar.

Checked with a script that killed two test programs of its own, one from each
list: the question, Esc, Enter, the refusal for the NVIDIA icon, and the
warning for Explorer (answered with Esc). Not checked: a program that really
hangs, and a store app.

**Dead icons in Explorer's own tray.** The old problem, where the icon of a
killed program stays until the mouse passes over it, does not happen on
Windows 11 build 26300: Explorer removed the icon within 50 ms of the
kill, with nothing sent to it. One case is left: a program that destroys
its icon's window without removing the icon, and keeps running. Explorer keeps
that icon until the program ends (`traycore` drops it within half a second).
Sending Explorer the delete message for it does not help, it refuses it for a
window that is gone. So `traycore` does nothing about Explorer's dead icons.

### The look of the lists

Both lists are 960 pixels wide at 100 % scaling (less on a narrow monitor) and
use a fixed-width font: Cascadia Mono, or Consolas where that is missing. The
line at the top names the tool and shows the date and time, since the taskbar's
clock is gone with the taskbar. At its left end it counts: "3 / 14" is the third
of 14 rows, just "14" when no row is selected (traypop counts the icons it
lists, without the ones kept out). The mouse drags the list by it; the list stays
there until it closes and opens in the middle again the next time. A
right-click on it opens the tool's menu (`taskpop`: key hints on or off, Exit).

Checked with a script that posts the characters to both lists: the width, the
found rows, a refused letter, Esc, and the keys of "claude" typed with a
Cyrillic layout on. A second one dragged both lists by the title with the mouse and
opened their menus. Not checked: other scalings than 100 %, a narrow monitor,
and the row of icons (`view=bar`), where typing only moves the selection.

A keyboard click puts the mouse pointer on one fixed place, because many programs
open their menu at the pointer, unless that click was seen not to need it. The
place is the same for every icon, a little above and left of the middle of the
monitor the list is on. The list is gone by then, so the row's place would mean
nothing, and this way all menus open in the same spot: most open downwards and to
the right, so they end up around the middle. The click names that place as well,
for programs that go by it and not by the pointer. (The always visible bar still
clicks on the icon itself, and so does the mouse in the list.)

`traypop` learns this per icon and per kind of click: when nothing the click
opens is at the pointer, the click is marked under `[pointer]` in
`traypop.ini` (`pangpa.exe#132#0=0`) and leaves the pointer alone from then
on. That is a panel that opens far away and is moved, a main window of the
program, or a click that brings up nothing twice in a row (a switch like mute;
once could be a program too busy to show its menu in time). If such a click
later opens a menu at the pointer after all, its own or one shown by a helper
program, the mark is removed again. Icons whose program name `traycore` could
not read learn nothing, since they would share keys. The log says for each
click whether the pointer was moved and
what was learnt. GlobalProtect and OneDrive no longer move the pointer;
ShareX's and Bluetooth's menus, which open at the pointer, still do.

The list vanishes on the click itself: it turns fully transparent at once, but
keeps the keyboard until the clicked program takes it, which that program
needs to bring its menu or window to the front; keys pressed in that moment are
ignored. Until the program answers (a menu or panel shows, a window takes the
keyboard, or nothing came), the normal arrow is the "working in background"
arrow; then the arrow from before comes back, a copy of it kept at the click,
so an arrow that another program set (a script that hides or changes it) stays
too. At most 2 s. While the busy arrow shows, `traypop.ini` has
`[state] busy=1`; a `traypop` that ended in the middle of a click finds it when
it starts again and reloads your pointer scheme. With GlobalProtect,
OneDrive and ShareX the busy arrow showed for 15 to 45 ms.

The list then closes for real, about 0.2 s
after the click (at most 0.6 s when the program does not take the keyboard).
The icon's menu stays open and keeps the keyboard; when it closes, the
keyboard goes back to the window you were in. The pointer is not put back
after a click: it stays where the click put it, next to the menu. A window the
click (or a menu item) opened keeps the keyboard.

Some programs do not open their menu or panel at the pointer or at their icon,
but at the taskbar (hidden, at the bottom of the main monitor) or at a place of
their own. For 1.5 s after a keyboard click, `traypop` watches for a menu-like
window the clicked program shows (Windows reports each window it shows, so it
is moved within about 15 ms): a standard menu, or a borderless popup that
is not too big.

- Whatever opens at the click (within about 100 px) is left there: a menu at
  the pointer, standard or home-made (ShareX's opens 39 px below it).
- A standard menu that opened far from the click, also one at its icon's row, is
  moved so that a corner is at the click, inside the monitor, as if it had opened
  at the pointer.
- A panel (any other caught popup) that opened far away is moved to the middle
  of the monitor the list was on, where the list was. An always-on-top popup
  counts as a panel even when its style has title bar bits: GlobalProtect's
  panel is such a dialog, and it opens at the bottom right of the main monitor.

Only the first menu or panel of a click is caught: a submenu, or anything else
that opens from it, stays where its program puts it. (Before, ShareX's own
menu was centred and its Capture submenu was moved on top of it.) Each window
is moved once; if the program moves it again, it is left there.
The log (`--log`) names every window caught and what happened to it.
GlobalProtect's and OneDrive's panels now open in the middle of the monitor
and stay there (OneDrive then keeps that place by itself). Checked with five
test icons, three times each and on both monitors: a menu at the pointer, at the
place named in the click, at its icon's row and at the bottom right of the main
monitor all opened with the corner on the same point, and a panel in the middle.
Not checked: the fixed place with other scalings than 100 %. Explorer's
Bluetooth icon opens a standard menu at the pointer (about 0.6 s after the
click), which is left there. Not tried yet on a program running as
administrator (Windows does not let `traypop` move its windows).

GlobalProtect and OneDrive toggle their panel: a click on the icon while the
program counts the panel as open closes it. From the list, every second click
did nothing: GlobalProtect's panel was still open behind the list, and
OneDrive's had hidden itself while OneDrive still counted it as open. Now:

- A click that brings up nothing within 0.3 s, where the same click on the
  same icon opened something before (a window, panel or menu of that
  program), only closed it: `traypop` sends it once more, which opens it. Twice
  nothing in a row, and it stops expecting anything from that click. A click
  that only switches something (mute) never opened anything, so it is never
  sent twice. Which clicks open something is kept for every icon in
  `traypop.ini`, under `[opens]` (`onedrive.exe#501#0=1`: program, icon id,
  click 0 left / 1 right / 2 double), so switching between icons and restarting
  `traypop` forget nothing. GlobalProtect then OneDrive then GlobalProtect then
  OneDrive, each from a fresh list, opened every time, also right after a
  restart.
- A click that hid a main window of the program (one that was on screen
  before the click, not a menu or panel) is not repeated: that program shows and
  hides its window by the click, and the click did what you asked.
- After a click, `traypop` keeps watching while the panel it opened has the
  keyboard (not a main window: that is yours from then on). When the panel hides
  itself and leaves the keyboard on its hidden window, the keyboard goes back to
  the window you were in.

Checked with a test icon whose panel toggles by its own "open" flag: a panel
that hides itself after 0.8 s, one that stays open behind the list, and a
click that opens nothing. The log (`--log`) says "clicking again" each time a
click is repeated.

In the list, a row's title is the icon's tooltip, its lines joined with
" | " ("OneDrive - Personal | Backed up and synced"). An icon without a
tooltip is named by its program. So the list shows no tooltips, neither for
the selected row nor under the mouse (the single row of icons still does).
Selecting a row does not move the mouse pointer; only a click does.

Esc and the hotkey do not move the pointer.

The mouse works too. Right-click the title line for the list's own menu:
keyboard mode, the view, key hints on or off, "Show only on the hotkey",
"Reload icons", "Not listed", Exit.

### Icons that changed

A program that wants you often changes its tray icon (a red dot, another
colour). With the list closed nobody sees that, so `traypop` marks an icon
whose picture changed while the list was closed: an orange dot and an orange
title in the list, and the list opens with that icon selected. If
[notepop](#notices-notepop) is running, the icon also appears as a small
notice at the left end of the taskbar; choosing the notice opens the list.
Opening the list and closing it again clears all marks.

Programs send the same picture again and again, so the pixels are compared,
not the update itself. `changed=0` in the ini turns the marks off.

### Three modes for an icon

A mark only says something for an icon that changes now and then. So each
icon is in one of three modes:

| Mode | What you see | How an icon gets it |
|---|---|---|
| normal | Marked when it changes, as above | Every icon, unless one of the others applies |
| quiet | Never marked, only in the list | `quiet=a.exe` in the ini |
| live | Always in notepop's strip with its current picture. Not a notice: no mark, no orange line, and closing the list leaves it there | By itself when it changes often, or `live=a.exe` in the ini |

The live icons work as a small tray of the busiest icons. A click or a
right-click on one in the strip goes straight to the icon's program, as a
click on the real tray icon would; the list does not open.

An icon becomes live by itself after five changes within a minute (`often=5`;
`often=0` turns this off), and is an ordinary icon again when it has not
changed for ten minutes (`still=600`, in seconds). At most eight icons are live
this way at a time. `normal=a.exe` keeps a program's icons in normal mode
however often they change: use it for a program that blinks its icon to get
your attention, which would otherwise count as "changes often".

### Options

```
traypop.exe [--log FILE] [--pos RIGHT BOTTOM] [--keys]
             [--hotkey COMBO] [--view list|bar] [--popup on|off]
traypop.exe --exit              close the list (traycore keeps running)

traycore.exe [--log FILE] [--no-broadcast]
traycore.exe --exit              close the recorder
```

- `--hotkey` sets the hotkey and saves it, for example `Ctrl+Alt+T`, `Win+F12`
  or `none`. It also works while the list is running.
- `--view bar` shows a single row of icons instead of the list.
- `--popup off` keeps the list always visible at the place it was dragged to.
- `--log FILE` writes what the program sees and does; useful to find out why
  an icon is missing.

Settings are kept in `traypop.ini` next to `traypop.exe`:

```ini
[bar]
right=-1025
bottom=366
view=list
popup=1
[keys]
hotkey=Win+Shift+B
[marks]
changed=1
quiet=meter.exe,other.exe
live=vpn.exe
normal=chat.exe
hide=explorer.exe#100,other.exe
often=5
still=600
```

`right` / `bottom` are the position used when the list is always visible,
`view` is `list` or `bar`, and `popup=1` means "show only on the hotkey".
`hints=0` under `[bar]` hides the key hints under the list.
`[marks]` is optional: `changed=0` turns off the marks for changed icons;
`quiet`, `live` and `normal` list programs for the
[three modes](#three-modes-for-an-icon), and `often` and `still` say when an
icon becomes live by itself and when it stops. `hide` keeps icons out of the
list, and they are never marked or live: `other.exe` means all icons of a
program, `other.exe#7` the one it numbered 7 (the log names each icon with its
number). `explorer.exe#100` is Windows' own volume icon, which
[volpop](#volume-volpop) makes unnecessary. `[marks]` is read at start and
each time the list opens, so a changed list needs no restart. Do not put
comments after a value: they would be read as part of it.

## Using traycore from another program

Everything is in [traycore.h](traypop/traycore.h); include it and nothing else. The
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

// The program behind an icon: icon.pid, icon.exe (file name), and the full path
WCHAR path[MAX_PATH];
if (TrayCoreProgramPath(icon.pid, path, MAX_PATH)) { /* path of the .exe */ }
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
- The full path is looked up from the process id when asked; it is not stored
  in the records, so the recorder and its data did not have to change for it.

### Progress and overlay icons

A second block of shared memory holds what programs put on their taskbar
buttons, one record per window:

```cpp
HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, TRAYCORE_TASKS_MAPPING_NAME);
const TrayCoreTasks* shared = (const TrayCoreTasks*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
TrayCoreTasks copy;
if (TrayCoreReadTasks(shared, &copy)) {
    // copy.tasks[i] where used != 0: hwnd, pid, progressState, progressValue, overlay, overlayText
}
```

See [button extras](#taskbar-button-extras-what-was-found) for where this
comes from.

## Test

`traytest.exe` registers two tray icons of its own the normal way, clicks them
through the list and through `traycore.exe` directly, and checks that the
expected callbacks arrive. Both programs must be running.

```powershell
.\out\traytest.exe
```

- `--ui "ARGS"` also closes and restarts the list (with the arguments it is
  running with) to check that the icons survive.
- `--manual` keeps the test icons for 60 seconds, with a real menu to try by
  hand.

The test moves the mouse and sends the hotkey, so do not use the machine while
it runs. Another window taking the keyboard in the middle makes single checks
fail; run it again before trusting a failure.

`taptest.exe` checks the [Windhawk mod](#the-windhawk-mod-traycore-tap) without
Windhawk and without Explorer. It includes the mod file as it is, with small
stand-ins for Windhawk and "Test" added to every name the mod uses, and plays
Explorer: a hidden window of the class `Shell_TrayWndTest` gets the tray
messages the way shell32 sends them. `tapcore.exe` is `traycore` built with
other names (`TRAYCORE_TEST`), which takes the test program for Explorer. So it
runs next to the real programs without meeting them, and needs no mouse or
keyboard.

```powershell
.\out\taptest.exe
```

It checks: the list sent when `traycore` starts (icons by window and id and by
GUID, with tip, picture, version, callback and program), changed, removed and
new icons, progress and an overlay icon with its text, a `traycore` that hangs
for 5 s while an icon changes 600 times (Explorer's thread must not wait;
afterwards `traycore` must have the last state), `traycore` started again, and
the mod gone for 4 s while it is switched on, as while Explorer restarts
(`traycore` must make no window of its own, then use the mod again), `traycore`
started before the mod while it is switched on, as at logon (the same), and the
mod switched off (`traycore` makes its own window again). The test program
plays Windhawk's setting too, in `HKCU\Software\noexplorer\TapTest`, which
it deletes again.

## Status

Checked with the automated test, in all four combinations of view (list / bar)
and mode (hotkey only / always visible), and by restarting each program under
the other. That was before the marks for changed icons and the taskbar button
records were added. Those two were checked with scripts of their own, which
are not in the repository: a test icon that changes its picture (mark, notice,
selection, clearing), and a test window that sets progress and an overlay
icon. The automated test has one new check (the full path of an icon's
program) and has not been run since.

The three modes were checked with another script and a test icon: one change
gives a notice, many changes make the icon live, the live icon stays after the
list was closed, a click and a right-click on it in the strip reach the icon's
program, it leaves the strip when it has been still, `normal=`, `quiet=` and
`live=` do what they say, and a notepop started later gets the live icons. The
clicks in that test were posted messages and the test icon has no menu: whether
a real program's menu opens at the strip and closes properly has not been
tried.

A picture in the strip could go wrong when a program sent its new picture
twice in a row (a keyboard layout script does): `traycore` makes a new icon
handle for each one and destroys the one before, and `notepop` was given a
handle that was gone by the time it copied the picture. It then showed its
default picture, a blue "i". Now `traypop` hands over a copy of its own, and
`notepop` keeps the picture it has when a copy fails. A script that sends each
new picture twice lost 6 of 60 before and none of 180 after.

The keyboard additions were checked with short scripts that post key presses
to the list: Esc puts the pointer back only when the mouse was not moved
meanwhile, Tab goes over to `taskpop` and back with the keyboard
following, and the key hints are drawn under both lists. The real keyboard,
a held-down Tab and `hints=0` were not tried by a script.

`taptest.exe` passes all 28 checks. While `traycore` hung, the longest a
message to the fake taskbar took with the mod in it was under 2 ms.

The Windhawk mod on this machine (Windows 11 build 26300):

- Loaded into a running Explorer: `traycore` dropped its own window within a
  second and kept its 13 icons. A test program's icon (added, its tip changed,
  removed) and progress bar with overlay icon and text all arrived through the
  mod; Explorer answered the tip change in 0.33 ms. Explorer's own icons
  (volume, Bluetooth) now arrive with their callback message too, because
  Explorer registers them through its taskbar window.
- After an Explorer restart the mod was there again at once, `traycore` made no
  window, and the same test passed. Full screen, broken in that session by an
  earlier restart with `traycore`'s own window there, worked again on both
  monitors (see [How it works](#how-it-works) for what else was different).
- After a logon with the mod: all 15 icons, [NVIDIA's](#nvidias-tray-icon)
  among them, and no window of `traycore`'s. Then Explorer was restarted: the
  mod came back, the icons stayed, the test passed, and full screen windows
  covered the taskbar on both monitors.

Not checked yet:

- **Without the mod: a real logon with the wait for Explorer's taskbar,** and
  a real restart of Explorer. Both were checked with a stand-in for Explorer and a copy of
  `traycore` with other names: starting before it, after it, without it, and
  `--exit` while waiting. The stand-in killed and started again at once found no
  window of `traycore`; it came back 3 s later (the copy waited 3 s, not 10).
  Without a new stand-in it came back after the copy's limit. A stand-in that
  starts after that limit still finds it, as before. Programs that register before `traycore` is
  ready and do not answer `TaskbarCreated` are missing; on this machine only
  [NVIDIA](#nvidias-tray-icon).
- **Programs running as administrator.** Windows restricts messages from a
  normal program to an elevated one, so clicks on their icons may not arrive.

## Limits

- Depends on an undocumented mechanism: the `Shell_TrayWnd` class name and the
  layout of the `WM_COPYDATA` message. Both have been stable for many Windows
  versions, but nothing guarantees it.
- The clock, network, volume and battery icons are not covered. Volume has its
  own program, [volpop](#volume-volpop).
- Progress bars and overlay icons are recorded and passed on to Explorer; the
  taskbar's other button features (thumbnail buttons, thumbnail clipping) are
  passed on unread and are not checked. See
  [button extras](#taskbar-button-extras-what-was-found).
- Balloon notifications are not shown by the list. They are forwarded to
  Explorer, which shows them or not as it normally would.
- At most 128 icons.
- One recorder per logon session; it does not see other users' sessions.
- Without the [Windhawk mod](#the-windhawk-mod-traycore-tap), an icon that
  existed before `traycore.exe` started is known only if its program answers
  `TaskbarCreated`. At logon that is every program that is
  faster than the [wait for the taskbar](#how-it-works). (An Explorer restart is
  not a problem: the records are kept, and an icon is dropped only when its
  program's window is gone.)

## Files

| File | |
|---|---|
| [traycore.h](traypop/traycore.h) | The protocol: shared memory layout and commands |
| [traycore.cpp](traypop/traycore.cpp) | The recorder |
| [traypop.cpp](traypop/traypop.cpp) | The list |
| [traytest.cpp](traypop/traytest.cpp) | End-to-end test |
| [traycore-tap.wh.cpp](traypop/traycore-tap.wh.cpp) | The Windhawk mod for Explorer |
| [taptest.cpp](traypop/taptest.cpp) | Test of the mod, with `tapcore.exe` |

The other parts are one source file each: [taskpop.cpp](taskpop/taskpop.cpp),
[volpop.cpp](volpop/volpop.cpp), and [notepop.cpp](notepop/notepop.cpp) with
[notepop.h](notepop/notepop.h) (the protocol for senders). `traypop.cpp` and
`taskpop.cpp` include `notepop.h`, and `taskpop.cpp` includes `traycore.h`,
straight from the other folders.

Shared by all parts:

| File | |
|---|---|
| [build.bat](build.bat) | Finds Visual Studio, builds everything, checks the mods |
| [checkmod.bat](common/checkmod.bat) | Compiles a Windhawk mod with Windhawk's compiler, as a check |
| [examples](examples) | A complete settings file for each program, with the defaults |
| [CMakeLists.txt](CMakeLists.txt) | The programs, the compiler's options, the version |
| [version.rc](common/version.rc) | Name, description and version in each program's Properties |
| [version.h.in](common/version.h.in) | The version for the sources; CMake fills it in |
| [poplist.h](common/poplist.h) | The common look of the two lists; volpop uses its fonts |
| [third_party/ghupdate](third_party/ghupdate) | Finds, downloads and installs a release from GitHub (unmodified); compiled into notepop |

# Tasks: taskpop

A list of the open windows that pops up on a hotkey. It does what the row of
window buttons on the taskbar did: shows what is open, and switches to it.

This is a first version, made to try the idea. It is deliberately a separate
program from `traypop.exe`.

## How taskpop works

Nothing is recorded and nothing runs in the background besides the program
waiting for its hotkey. Unlike tray icons, the open windows can be listed at
any moment, so the list is made new each time it opens.

A window is listed when the taskbar would show a button for it: it is visible,
it is not hidden by Windows (another virtual desktop, a sleeping store app),
and it is not a tool window or a window owned by another window, unless it
asks for a button itself (`WS_EX_APPWINDOW`).

The order is the window order: the window in use first, then the one used
before it, and so on. Minimized windows come last.

## Why taskpop is done like this

**Most recently used first, not a fixed order.** The taskbar keeps buttons in
the order the programs were started, which suits the eye and the mouse. A
keyboard list is used to go *back* to something, so the most likely target
should be the nearest. The list opens with the second row selected: the hotkey
followed by Enter returns to the previous window.

**It closes by itself.** As soon as another window gets the keyboard, the list
is done and goes away. There is no state to clean up and no window to forget
on the screen.

**No recorder of its own.** The task list needs none, and it works whether or
not traypop is running. It only reads `traycore`'s records for the
progress and overlay icons of its rows; without `traycore` those are missing
and everything else is the same.

## Build and run taskpop

After the [build](#build-everything) `taskpop.exe` is in `out`. It can be run
from there, or copied to the folder with the other programs (see
[Install](#install)). It is one file; its settings are kept in `taskpop.ini`
next to it:

```ini
[keys]
hotkey=Win+Shift+Q
[list]
monitor=all
hints=1
```

`monitor=active` opens the list with only the windows of the monitor it is on,
`hints=0` hides the key hints.

```powershell
.\out\taskpop.exe
```

Nothing appears: it waits for the hotkey. To end it:

```powershell
.\out\taskpop.exe --exit
```

## Using taskpop

| Key | Action |
|---|---|
| Win+Shift+Q | Open the list on the active monitor; press again to close |
| Up / Down | Select a window (wraps around) |
| Home / End, PgUp / PgDn | First / last, one page |
| Letters, digits | Find a window, see [Finding a row by typing](#finding-a-row-by-typing) |
| Enter or Space | Switch to the window (restores it if it is minimized) |
| Ctrl+Enter | Switch to the window and bring it to the monitor the list is on |
| Left / Right | Only the windows of the left or the right monitor; the opposite key shows all again |
| Delete | Close the window; the list stays open |
| Shift+Delete | Kill the window's program, see [Killing a program](#killing-a-program) |
| Tab | Close the list and open the tray list (`traypop`) in its place; without `traypop` running, select the next window (Shift+Tab the one before) |
| Esc | Take the typed text away; without one, close the list and give the keyboard back |

A line under the list names these keys; `hints=0` under `[list]` in
`taskpop.ini` hides it.

A click on a row switches to that window. A minimized window has a grey title.
A blue mark shows the window that had the keyboard when the list opened.

**Monitors.** With more than one monitor, small boxes at the end of each row
show on which one the window is. Left and Right go through the monitors, with
"all" in the middle; the title line says what is listed. A text that is typed
is looked for on the chosen monitor first, then on all. With `monitor=active`
the list opens with only the windows of its own monitor, so the hotkey and
Enter go back to the previous window *there*; when a window on another monitor
wants attention, or this one has no windows, it opens with all. A window
brought over with Ctrl+Enter keeps its place and size in proportion, and stays
maximized if it was.

**Progress and overlay icons.** What a program puts on its taskbar button is
shown in its row: a thin bar under the title with the percentage (green while
it runs, yellow paused, red on an error, blue and full when the program is busy
without a percentage), and the program's small overlay icon on the corner of
the row's icon. This comes from `traycore`'s records, so it needs
`traycore.exe` running; without it the rows just do not have it. The list
re-reads the records while it is open.

**Windows that want attention.** A window that flashes (what made its taskbar
button blink) is remembered from its first flash until it is activated or
closed. Its row has an orange mark and an orange title, and the list opens
with that row selected. If [notepop](#notices-notepop) is running, the window
also appears as a notice at the left end of the taskbar; choosing the notice
switches to the window. A program that stops its own flashing without being
activated stays marked: Windows gives no reliable sign of that.

```
taskpop.exe [--log FILE] [--hotkey COMBO]
taskpop.exe                 while it is running: open the list
taskpop.exe --exit          close the running instance
taskpop.exe --list FILE     write the windows the list would show to FILE
```

- `--hotkey` sets the hotkey and saves it, for example `Ctrl+Alt+W`, `Win+F12`
  or `none`. It also works while the program is running. If the hotkey is in
  use by another program, a message says so at start.
- `--log FILE` writes every row of the list each time it opens, and what was
  selected, switched to or closed.
- `--list FILE` is for finding out why a window is or is not in the list. Each
  line has the window handle, open or minimized, the process id, the full path
  of the program, the window class, the title, the progress (`-`, or for
  example `normal 50%`) and the overlay icon (`-`, or `overlay` and its text).

## The program behind a window or an icon

Both parts know, for every row, the process id and the full path of the
program file. [Killing a program](#killing-a-program) uses the process id; the
rest is there for later features (for example showing a program's windows next
to its tray icon, or starting it again).

- **Tasks:** `taskpop` keeps both with each row and writes them to `--list`
  and to the log. For a store app it is the app's own process, not the
  `ApplicationFrameHost.exe` that owns the window frame.
- **Tray:** each record has the process id and the file name;
  `TrayCoreProgramPath()` in [traycore.h](traypop/traycore.h) gives the full path.
  A process of another account cannot be opened (the NVIDIA icon belongs to a
  helper that runs as SYSTEM in the user's session). For such a process
  traycore takes the file name from the system's process list, and the full
  path stays unknown.
- **Matching the two:** compare process ids. Where a program registers its tray
  icon from a helper process, the ids differ and the path is the fallback.

## Taskpop status and limits

Checked on this machine with a script that opens two test windows of its own:
the list's content, opening centred on the active monitor, switching, the
previous-window shortcut, Esc, restoring a minimized window, closing a window
with Delete, and the hotkey. A second script with a flashing test window
checked the attention mark, the notice, choosing the notice, and that a title
change does not clear the mark. A third, with a test window that sets progress
and an overlay icon, checked that the rows and `--list` show them. There is no
test program in the repository yet.

Not checked, or missing:

- **Store apps.** Their program name is looked up, but their icon may be the
  generic one. None was open during the checks.
- **Programs running as administrator.** Windows restricts messages from a
  normal program to an elevated one, so Delete will probably not close their
  windows.
- Only windows on the current virtual desktop are listed.
- No grouping by program, no minimize, no starting of programs.
- Three or more monitors: written for, but tried with two only.

# Notices: notepop

`notepop.exe` shows small notices at the left end of the taskbar: "something
wants you". It replaces what the taskbar did with a blinking button, for the time the
lists are closed. It only displays (and looks for [new
versions](#updates) of these programs). The program that sends a notice decides
when to show it, when to take it away, and what happens when it is chosen.

- A notice appears as a card (icon, title, text) on an orange-brown background
  for six seconds, then shrinks to its icon with an orange line under it.
  Nothing blinks.
- A notice goes away by itself after 30 seconds (`ttl` in the ini). The time
  begins with your first key press or mouse move after the notice came, so one
  that comes while you are away waits for you, as a card. It goes
  earlier when the sender takes it away, the sender ends, or it is dismissed
  with a right-click. The orange row in the sender's list stays until that list
  deals with it, so a missed notice can still be found there.
- A click on a notice, or the hotkey (Win+Shift+G, the newest notice), tells
  the sender, which then does what the notice is about.
- notepop never takes the keyboard. The strip is hidden while there is nothing
  to show.
- The strip lies on the taskbar, and goes to the monitor of the window you work
  in, chosen as the lists choose theirs: the active window's. When the desktop
  or the taskbar is active it goes by the mouse pointer; when the active window
  is a panel (a tool window or an always-on-top popup, like the lists or the
  Start menu) or minimized, it stays where it is. With a hidden taskbar it sits
  in the same place, at the bottom edge of the screen.
  The strip's window is *owned* by that taskbar, so Windows keeps it in front,
  also when the Start menu lifts the taskbar above all ordinary windows. Being
  always-on-top alone is not enough: the taskbar covers such a window each time
  it is used.
- While a full screen window covers the taskbar, the strip is hidden, and the
  time of the notices begins anew afterwards. notepop does this itself: Windows
  takes the taskbar out of the always-on-top windows then, but not the strip,
  and later puts the taskbar back in front of it.
- A program can also keep **live items** in the strip: icons that are not
  notices and stay until the program takes them away. They have no orange
  line and sit at the outer end of the strip, so they do not move when
  notices come and go. The hotkey passes them by, and both mouse buttons are
  passed to the sender.

notepop also shows [which monitor is active](#lines-the-active-monitor).

Who sends notices today: `taskpop` for a flashing window (a card), `traypop`
for a tray icon that changed its picture (icon only). `traypop` also keeps
tray icons that change often as live items
([three modes](#three-modes-for-an-icon)). Both work without notepop; the
marks in their lists do not depend on it.

After the [build](#build-everything) `notepop.exe` is in `out`:

```
notepop.exe [--log FILE] [--hotkey COMBO]
notepop.exe --show TITLE [TEXT]   show a notice from the command line
notepop.exe --update              look for a new version now
notepop.exe --exit                close the running instance
```

`notepop.ini` next to the program keeps the hotkey and the place:

```ini
[keys]
hotkey=Win+Shift+G
[place]
corner=taskbar-left
monitor=window
[notices]
ttl=30
[lines]
width=3
height=50
ms=3000
blink=300
bottom=100
bottom_width=2
color=#00D26A
[update]
check=yes
```

`corner` is `taskbar-left`, or `bottom-left`, `bottom-right`, `top-left` or
`top-right` for a corner of the screen next to the taskbar. `monitor` is
`window` (the monitor of the active window, see above), `mouse` or `primary`. The place is read again whenever the strip changes.
`ttl` is how many seconds a notice stays, 0 for no limit; it is read again for
each notice. Live items have no limit. `check` is the daily look for
[new versions](#updates), `yes` or `no`; while it is not there, notepop asks.
`[lines]` is explained in the next section.

## Lines: the active monitor

With two monitors it is hard to see in Windows 11 which window is active. notepop
shows it with green lines, with or without notices:

- A thin one along the bottom of the taskbar is always there, on the monitor the
  active window is on.
- Two at the left and right edge of that monitor blink for three seconds when it
  becomes the active one: a window there was made active, or moved there.

How they behave:

- The monitor is found as for the strip (above), whatever `monitor` says: a panel
  leaves the lines where they are, and on the desktop they go by the mouse pointer.
- Clicks go through the lines, so a scroll bar at the edge still works. A side
  line the mouse comes to is hidden until the mouse leaves it.
- The line on the taskbar is owned by the taskbar, like the strip, and so stays in
  front of it. With a hidden taskbar it is at the bottom edge of the screen.
- While a full screen window covers that monitor's taskbar the lines are hidden.
- `width` of the side lines is in pixels at 100% scaling, 0 for no lines at all.
  `height` is their length in percent of the monitor's height, `bottom` that of the
  line on the taskbar in percent of the monitor's width, `bottom_width` how thick
  it is. 0 percent is no such line; each is in the middle of its edge.
  `ms` is how many milliseconds the side lines show, 0 for always; `blink` is how many
  milliseconds they are on, and off, in turn, 0 for no blinking.
  `color` is red, green, blue.
  A change shows when another window becomes active; to get the lines back after
  `width=0`, start notepop again.

Checked with a script on two monitors at 100%, with pictures of the screen: a
window made active on the one and moved to the other, maximized, full screen, and
back; the blinking; the mouse on each line; the Start menu open; a point under a line belongs to
the window there. Not checked: mixed DPI, more than two monitors, unplugging one, a
hidden taskbar, a restart of Explorer.

## Sending a notice from another program

Include [notepop.h](notepop/notepop.h); it needs nothing else.

```cpp
#include "notepop.h"

NotePopShow(myWindow, key, L"Title", L"Second line", icon, 0);   // or NOTEPOP_QUIET: icon only
NotePopRemove(myWindow, key);                                    // the matter is settled
NotePopClear(myWindow);                                          // all of mine

UINT chosen = RegisterWindowMessageW(NOTEPOP_CHOSEN_MSG);
// myWindow receives "chosen" with wParam = key when the user picks the notice

NotePopShow(myWindow, key, L"Title", L"", icon, NOTEPOP_LIVE);   // a live item: stays, is not a notice
// "chosen" then has lParam = NOTEPOP_BUTTON_LEFT or NOTEPOP_BUTTON_RIGHT
```

`key` is the sender's own number for the notice; showing the same key again
updates it and starts its time again. `NotePopShow` returns false when notepop
is not running. Nothing is queued.

Checked with a script: a notice from the command line, the corner, the card
shrinking to an icon, right-click, and the notices of `taskpop` and `traypop`.
The time limit was checked too: 30 seconds without a setting, a notice shown
again, `ttl=0`, live items, and a window that flashes again after its notice is
gone.
Live items were checked through `traypop`. Also checked, on both monitors'
taskbars: following the mouse (about 0.05 s, at most 0.08 s), and staying
visible at a click on the taskbar, with the Start menu open, and when the mouse changes monitors while
it is open (screen pictures every 13 ms, the strip was in all of them). A strip
that was destroyed, as happens when Explorer restarts, came back after 0.25 s.
Not checked: a real restart of Explorer, the hotkey, the corners next to the
taskbar, a hidden taskbar, mixed DPI.

# Volume: volpop

`volpop.exe` sets the volume of the sound and the microphone with hotkeys. It
replaces three things: the volume icon, the window Windows shows on the volume
keys, and a separate microphone icon.

- A small **bar** shows each change for about a second, on the monitor of the
  active window: green, or red while muted. It never takes the keyboard, and
  clicks go through it. Bar and panel use the font of
  [the lists](#the-look-of-the-lists).
- The **panel** lists every output device and microphone, for use from the
  keyboard. The ones in use have a coloured mark and name, blue for the output and
  orange for the input. Below them are the programs that use the sound, each
  with its own volume, as in Windows' volume mixer.
- A **tray icon** shows the microphone, with a red line while it is muted.
  Click mutes it, right-click opens the panel, the wheel changes its level.
- The **wheel over the taskbar** changes the volume, for the times the taskbar
  is shown. Over the tray icons it is left to them.

| Hotkey | What it does |
|---|---|
| Win+F9 | Mute the sound, or switch it on again |
| Win+F11, Win+F12 | Sound down, up |
| Win+Shift+F9 | Mute the microphone, or switch it on again |
| Win+Shift+F11, Win+Shift+F12 | Microphone down, up |
| The keyboard's volume keys | Sound, with volpop's bar in place of Windows' own |
| Win+F10 | Open the panel, press again to close |
| Win+Shift+F10 | Make the next output device the default, for everything including calls |

| In the panel | What it does |
|---|---|
| Up, Down, Home, End | Choose a device or program |
| Left, Right | Volume down, up |
| PgDn, PgUp | Volume down, up by 10 |
| M or Space | Mute, or switch on again |
| Enter | Make it the default device, for everything including calls |
| Esc | Close |

The mouse works too: click the picture to mute, drag the level, or use the
wheel. The panel closes when another window gets the keyboard.

Changing the sound's volume switches it on again when it was muted. The
microphone is only switched on by making it louder, never by making it quieter.

After the [build](#build-everything) `volpop.exe` is in `out`:

```
volpop.exe [--log FILE] [--hotkey NAME COMBO]
volpop.exe --do NAME     do it in the running instance, for scripts
volpop.exe --exit        close the running instance
```

`NAME` is `mute`, `down`, `up`, `mic_mute`, `mic_down`, `mic_up`, `panel` or
`next_output`, for example `volpop.exe --hotkey panel Ctrl+Alt+V`. The combination can also
be `none`.

`volpop.ini` next to the program, with the defaults. Apart from a change made
with `--hotkey`, it is read when the program starts:

```ini
[keys]
mute=Win+F9
media=1          ; 0: leave the keyboard's volume keys to Windows
[volume]
step=2           ; percent per key press or wheel notch
wheel=1          ; 0: no wheel over the taskbar
[bar]
ms=1200          ; how long the bar stays; 0: no bar
[icon]
microphone=1     ; 0: no tray icon
[panel]
hints=1          ; 0: no key hints under the panel
```

## How volpop works

- **Volumes** are read and set with Windows' documented audio interfaces, and
  Windows reports every change made elsewhere, so the icon and the panel are
  always current. "The sound" is the default multimedia output, "the
  microphone" is the default for calls.
- **The default device** has no documented call. volpop uses the interface of
  Windows' own Sound window (`IPolicyConfig`), as other switchers do.
- **A hotkey somebody else has** is caught with a keyboard hook. Windows 11
  needs this for Win+F11, which turns on the Xbox full screen mode. Such a
  key is left alone while a program running as administrator has the keyboard,
  because Windows does not show volpop the keys then; Win+F11 then does what
  Windows does with it. Hotkeys that are free work everywhere.
- **The wheel** needs a mouse hook, with the same limit. Both hooks have a
  thread of their own that does nothing else.

Checked with a script that reads the levels back from Windows: every hotkey,
the volume keys, the wheel over the taskbar and over the microphone icon, and
in the panel the keys, the mute and switching the default output. Not checked:
the mouse in the panel, clicks on the microphone icon, plugging a device in or
out, mixed DPI, a light taskbar.

# Taskbar button extras: what was found

Programs put a progress bar or a small overlay icon on their taskbar button
through `ITaskbarList3`. Measured on this machine (Windows 11 build 26300):

1. The program's side finds the first window of class `Shell_TrayWnd` and reads
   its window property `TaskbandHWND`. That is the window the calls go to.
2. The calls arrive there as plain window messages, with the program's window
   in wParam:

| Message | Meaning | How | lParam |
|---|---|---|---|
| `WM_USER+64` (0x440) | Progress value | posted | 0 to 65535 (30 of 100 arrives as 0x4CCC) |
| `WM_USER+65` (0x441) | Progress state | posted | `TBPF_*` flags (0 none, 1 busy, 2 normal, 4 error, 8 paused) |
| `WM_USER+79` (0x44F) | Overlay icon | sent | icon handle, 0 to remove. It is the sender's: copy it during the call |
| `WM_USER+85` (0x455) | Overlay description | sent, after the icon | shared text |
| `WM_USER+80` (0x450) | Thumbnail tooltip | sent | shared text |

"Shared text" is a block the sender makes for the receiving process
(`SHAllocShared`), read with `SHLockShared`, and freed by the sender after the
call. These numbers are private to Windows and were only read off this build.

## What traycore does with it

`traycore`'s window is the first `Shell_TrayWnd`, so the calls come to it. (An
earlier version did not set the property: then the calls failed in the program
and Explorer's taskbar showed no progress or overlay icons.)

- It names a window of its own in `TaskbandHWND`, records progress and the
  overlay icon per window in a second block of shared memory
  (`TrayCoreTasks` in [traycore.h](traypop/traycore.h)), and passes every call on
  to the window Explorer's taskbar names. A shared text gets a handle of
  Explorer's own for the length of the call.
- `taskpop` reads the records and shows them in its rows.
- Calls it does not know (thumbnail buttons and the like) are passed on as
  they came. If they carry shared memory, Explorer cannot read it; with
  `--log` traycore writes down each such message, to learn what else arrives.

No code inside Explorer is involved.

Checked with a test program that sets progress, states, an overlay icon and a
tooltip on its own window: every call succeeds, `taskpop --list` and the open
list show the values, and Explorer's own taskbar button shows the overlay icon
and the progress line.

Limits:

- A program that looked up the taskbar before `traycore` started talks to
  Explorer directly; its progress is not recorded until it is started again.
  The same holds the other way round after `traycore` ends.
- At most 64 windows with extras at a time.
- There is no change notice for these records; a program that shows them
  compares the sequence number while it is on screen.

## What is still inside Explorer only

- Flashing needs nothing from Explorer (`taskpop` hears it itself).
- Badge counts of store apps (the number on Mail's button) exist only inside
  Explorer's taskbar buttons. Reading them needs code inside Explorer, for
  example a [Windhawk](https://windhawk.net) mod, and a taskbar that still
  builds its buttons while hidden. Not built.

# File dialogs: file-dialog-fixed-view

Not a taskbar replacement, but the same kind of small fix: the Open / Save As
dialog of every program should open **at the same large size, in Details view,
with the same columns**.

Windows does not do this. It remembers the dialog's size per program, and the
view (icons or details, which columns, how wide) per folder, so the dialog looks
different every time.

## The kinds of file dialog

| | Dialog | Who shows it | Covered |
|---|---|---|---|
| 1 | Modern Open / Save As | Most programs | Yes |
| 2 | The same in "pick a folder" form | Most programs | Yes |
| 3 | The older dialog with the places bar on the left | Programs that add their own controls to the dialog (AkelPad: code page and BOM) | Yes, can be switched off |
| 4 | "Browse For Folder" tree | Old programs, installers | No. The Windhawk mod "Modernize Folder Picker Dialog" turns it into kind 2 |
| 5 | The picker of store apps | Store apps; it is kind 1 shown by `PickerHost.exe` | Should be, not tried |
| 6 | A dialog the program draws by itself | Some cross-platform programs | No, nothing to hook |

Kinds 1, 2, 3 and 5 all list files with the same part of Windows (a window of
class `SHELLDLL_DefView`), which is why one piece of code covers them.

## How it works

It is a [Windhawk](https://windhawk.net) mod: one file,
[file-dialog-fixed-view.wh.cpp](filedlg/file-dialog-fixed-view.wh.cpp), that
Windhawk compiles and loads into every program.

1. The mod is told about every window the program creates (a hook on
   `CreateWindowExW`). It only looks at file list windows.
2. A moment later (a timer on the same thread, because the dialog is still
   being put together) it checks that the list sits in a file dialog: the top
   window is a dialog, and the list is where kind 1 or kind 3 keeps it. File
   Explorer windows and the desktop do not match.
3. It gives the dialog its size, once per dialog.
4. It asks the dialog for its file list (message `WM_USER + 7`, the same one
   File Explorer answers) and sets Details view, the columns and their widths,
   and the sort order, through the documented interfaces `IFolderView2` and
   `IColumnManager`.
5. Opening another folder in the dialog creates a new list window, so steps 2
   and 4 run again for it.

No private Windows function is hooked, so there is nothing that breaks with a
Windows update the way symbol hooks do.

## Settings

Set in Windhawk, on the mod's Settings tab.

| Setting | Default | |
|---|---|---|
| Dialog size | 1400 x 900, centred | In pixels at 100 % scaling, never larger than the monitor's work area. Centred on the monitor of the program that opened the dialog |
| Details view | on | |
| Columns | Name 420, Date modified 150, Type 180, Size 100 | Windows property names (`System.ItemNameDisplay`, `System.DateModified`, ...) and widths. Only for folders on a disk: This PC, Network, libraries and search results keep their own columns |
| Sort by | empty | A property name, for example `System.DateModified`; empty keeps the folder's order |
| Also the older dialog | on | Kind 3 |

## Try it

Windhawk has no command to load a mod from a file, so this is done by hand:

1. Open Windhawk and choose **Create a New Mod**.
2. Replace everything in the editor with the contents of
   `filedlg\file-dialog-fixed-view.wh.cpp`.
3. Choose **Compile Mod** (Ctrl+B). The mod is loaded at once, also into
   programs that are already running.
4. Open a file dialog in a few programs: Notepad (kind 1), AkelPad (kind 3), a
   store app (kind 5).
5. **Exit Editing Mode**. The mod is now in Windhawk's list as a local mod, with
   the settings above.

If a program misbehaves, switch the mod off in Windhawk: it is unloaded from all
programs at once. For the mod's messages, enable logging for the mod in
Windhawk; each dialog it handles writes one line.

## Test program

`dlgtest.exe` is the mod's code in a normal program: it includes the mod file as
it is, replaces Windhawk's functions with small stand-ins, shows one dialog,
lets the mod work on it, writes down what the dialog looks like, and closes it
after two seconds.

    cmd /c ".\build.bat"
    out\dlgtest.exe open report.txt
    out\dlgtest.exe old report.txt 2 size.width=1000 size.height=700

The first word is the dialog: `open`, `save`, `folder` (kinds 1 and 2), `old`,
`oldsave` (kind 3). `name=value` sets a setting of the mod; `test.folder=PATH`
is where the dialog starts, `test.go=PATH` sends it to another folder after a
second, `test.setmode=1` switches the view by hand after a second.

`build.bat` also runs `common\checkmod.bat`: it compiles the mod itself with
Windhawk's compiler, for 64-bit and 32-bit programs, as a check that Windhawk
will accept it. Without Windhawk this step is skipped.

## Status of the mod

Checked on Windows 11 build 26300 with `dlgtest.exe`:

- kinds 1, 2 and 3, open and save: size, Details view, columns and widths set
- a folder Windows remembered in icons view is switched to Details
- a remembered size is replaced by the fixed one
- after opening another folder in the dialog, the new folder is set up too
- sort order set when asked for
- This PC keeps its own columns
- with "Also the older dialog" off, kind 3 is left alone
- the mod file compiles with Windhawk's compiler (64-bit and 32-bit)

Then loaded through Windhawk (Create a New Mod, Compile) and in daily use:
Windhawk builds it for 64-bit and 32-bit programs, and AkelPad's own Open and
Save As dialogs (kind 3, 64-bit) open at the fixed size with the fixed
columns. It runs next to the Windhawk mod "Modernize Folder Picker Dialog".

Not checked:

- store apps, a real 32-bit program, a monitor with other scaling
- switching the mod off while a dialog is open

## Limits of the mod

- The dialog can be seen at its old size for a moment before it is resized.
- Changes made by hand in an open dialog (another view, a column width) last
  until the next folder.
- Windows still saves what it sees: the size per program, the view per folder.
  After the mod is switched off, dialogs keep the last look until changed.
- An older dialog (kind 3) that the program made with a fixed size is not
  resized, because its controls would not follow. It still gets the view.
- Kind 4 and kind 6 are not touched.

## Files of the mod

| File | |
|---|---|
| [file-dialog-fixed-view.wh.cpp](filedlg/file-dialog-fixed-view.wh.cpp) | The mod |
| [dlgtest.cpp](filedlg/dlgtest.cpp) | The test program |
| [checkmod.bat](common/checkmod.bat) | Compiles the mod with Windhawk's compiler, as a check |

# License

[MIT](LICENSE). ghupdate is under the MIT license too
([its text](third_party/ghupdate/LICENSE)).
