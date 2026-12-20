# Registers the scheduled task "TrayCore NVIDIA": after logon, once traycore records
# icons, it restarts NVIDIA's display service, so that its tray icon is recorded too.
#
# Why: the service adds its icon once, when Explorer's taskbar appears. traycore
# starts after that, and NVIDIA ignores the request to add the icon again.
#
# Run it once, as administrator (restarting a service needs that):
#   Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File <this file>'
# Remove it, also as administrator:
#   Unregister-ScheduledTask -TaskName 'TrayCore NVIDIA'
#
# The task has administrator rights. So all it runs is in the task itself, where
# only an administrator can change it, and not in a file in the programs' folder.

$ErrorActionPreference = 'Stop'

# Waits up to 3 minutes for traycore's records (traycore.h: coreWindow is at byte 20).
# Nothing to do when the icon is already among them.
$work = @'
$end = [DateTime]::UtcNow.AddMinutes(3)
while ([DateTime]::UtcNow -lt $end) {
    $map = $null
    try { $map = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting('Local\TrayCore.Data.1', 'Read') } catch {}
    if ($map) {
        $view = $map.CreateViewStream(0, 0, 'Read')
        $bytes = New-Object byte[] $view.Length
        [void]$view.Read($bytes, 0, $bytes.Length)
        $view.Dispose()
        $map.Dispose()
        if ([BitConverter]::ToUInt32($bytes, 20)) {
            if (-not [Text.Encoding]::Unicode.GetString($bytes).Contains('NVDisplay.Container.exe')) {
                Restart-Service NVDisplay.ContainerLocalSystem
            }
            exit
        }
    }
    Start-Sleep -Milliseconds 500
}
exit 1
'@

$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($work))
$system = "$env:SystemRoot\System32"
# conhost --headless: without it a console window flashes up.
$action = New-ScheduledTaskAction -Execute "$system\conhost.exe" `
    -Argument "--headless $system\WindowsPowerShell\v1.0\powershell.exe -NoProfile -NonInteractive -EncodedCommand $encoded"
$me = "$env:USERDOMAIN\$env:USERNAME"
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $me
$principal = New-ScheduledTaskPrincipal -UserId $me -LogonType Interactive -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit (New-TimeSpan -Minutes 5) -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName 'TrayCore NVIDIA' -Action $action -Trigger $trigger -Principal $principal -Settings $settings `
    -Description "Restarts NVIDIA's display service after logon, so that traycore records its tray icon." -Force
