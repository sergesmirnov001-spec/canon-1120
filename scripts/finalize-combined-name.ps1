# Requires elevated PowerShell.
# Clears a stuck job, starts the service with the queue name it expects
# (Canon LBP-810), then renames the single queue to Canon LBP-810-1120.
# Installs a SYSTEM startup task that performs the same rename dance on boot.
param(
    [string]$ServicePath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$Queue810 = 'Canon LBP-810',
    [string]$QueueCombined = 'Canon LBP-810-1120'
)

$ErrorActionPreference = 'Stop'
$serviceName = 'CanonCAPTDriver'
$startupScript = 'C:\Program Files\CanonCAPTDriver\bin\startup-swap.ps1'
$taskName = 'CanonCAPT-CombinedName'

Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1
Restart-Service Spooler -Force
Start-Sleep -Seconds 5

# Normalize to the name the service expects.
$combined = Get-Printer -Name $QueueCombined -ErrorAction SilentlyContinue
$base = Get-Printer -Name $Queue810 -ErrorAction SilentlyContinue
if ($combined -and -not $base) {
    try { Rename-Printer -Name $QueueCombined -NewName $Queue810; Write-Host "Renamed $QueueCombined -> $Queue810" }
    catch { Write-Warning "Rename to 810 failed: $($_.Exception.Message)" }
}
Start-Sleep -Seconds 1

Set-Service $serviceName -StartupType Automatic
try { Start-Service $serviceName } catch { Write-Warning "Start service: $($_.Exception.Message)" }
for ($i = 0; $i -lt 30; $i++) {
    if (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue) { break }
    Start-Sleep -Seconds 1
}
Start-Sleep -Seconds 2

# Back to combined name while the service is already running.
if (Get-Printer -Name $Queue810 -ErrorAction SilentlyContinue) {
    try { Rename-Printer -Name $Queue810 -NewName $QueueCombined; Write-Host "Renamed $Queue810 -> $QueueCombined" }
    catch { Write-Warning "Rename to combined failed: $($_.Exception.Message)" }
}
try { Set-Printer -Name $QueueCombined -Comment 'Canon CAPT Driver - local USB printing' -Location 'LBP-810/1120 (IPP 127.0.0.1:18631)' -ErrorAction SilentlyContinue } catch {}
try { (New-Object -ComObject WScript.Network).SetDefaultPrinter($QueueCombined) } catch {}

# Startup task: prepare the 810 name, start the service, then rename to combined.
$startupBody = @"
Start-Sleep -Seconds 15
while ((Get-Service Spooler).Status -ne 'Running') { Start-Sleep -Seconds 2 }
`$log = 'C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log'
function L(`$m) { Add-Content `$log ("[`$(Get-Date -Format o)] " + `$m) -Encoding UTF8 }
try {
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
    if (Get-Printer -Name '$QueueCombined' -ErrorAction SilentlyContinue) {
        Rename-Printer -Name '$QueueCombined' -NewName '$Queue810'
        L 'renamed combined -> 810'
    }
    Start-Service $serviceName
    for (`$i = 0; `$i -lt 30; `$i++) {
        if (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue) { break }
        Start-Sleep -Seconds 1
    }
    Start-Sleep -Seconds 2
    if (Get-Printer -Name '$Queue810' -ErrorAction SilentlyContinue) {
        Rename-Printer -Name '$Queue810' -NewName '$QueueCombined'
        L 'renamed 810 -> combined'
    }
    (New-Object -ComObject WScript.Network).SetDefaultPrinter('$QueueCombined')
} catch { L ("FAILED: " + `$_.Exception.Message) }
"@
Set-Content -Path $startupScript -Value $startupBody -Encoding UTF8

$action = New-ScheduledTaskAction -Execute 'C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe' `
    -Argument ('-NoProfile -ExecutionPolicy Bypass -File "' + $startupScript + '"')
$trigger = New-ScheduledTaskTrigger -AtStartup
$trigger.Delay = 'PT20S'
$principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Principal $principal -Force | Out-Null
Write-Host "Startup task $taskName registered"

Get-Service $serviceName | Format-List Name, DisplayName, Status, StartType
Get-Printer -ErrorAction SilentlyContinue | Select-Object Name, DriverName, PortName, PrinterStatus | Format-Table -AutoSize
Get-PrintJob -PrinterName $QueueCombined -ErrorAction SilentlyContinue | Select-Object Id, JobStatus, PagesPrinted
