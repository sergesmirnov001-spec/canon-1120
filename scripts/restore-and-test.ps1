# Requires elevated PowerShell.
# Restores the known-working Canon LBP-810 queue, installs the libcapt worker,
# verifies a test print, then tries a single renamed queue LBP-810-1120.
# If the renamed queue does not dispatch, it renames back to Canon LBP-810.
param(
    [string]$WorkerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_pwg_worker.exe'),
    [string]$ServicePath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$OriginalServiceBackup = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe.lbp810-orig'
)

$ErrorActionPreference = 'Stop'
$serviceName = 'CanonCAPTDriver'
$bin = Split-Path $ServicePath -Parent
$worker = Join-Path $bin 'capt_usb_worker.exe'
$combined = 'Canon LBP-810-1120'

function Set-ServicePath([string]$path) {
    $cim = Get-CimInstance Win32_Service -Filter "Name='$serviceName'"
    $r = Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{ PathName = $path }
    if ($r.ReturnValue -ne 0) { throw "ChangeServiceConfig failed: $($r.ReturnValue)" }
}
function LatestHostLog {
    $d = Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance' -Directory -Filter 'run-*' -Force -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($d) { return (Get-Content (Join-Path $d.FullName 'host.log') -Encoding UTF8 -ErrorAction SilentlyContinue) -join "`n" }
    return ''
}
function Wait-Job([string]$queue, [int]$seconds) {
    for ($i = 0; $i -lt $seconds; $i += 2) {
        Start-Sleep -Seconds 2
        $j = Get-PrintJob -PrinterName $queue -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($j -and $j.JobStatus -notmatch 'Printing|Pending|Spooling') { return $j }
    }
    return (Get-PrintJob -PrinterName $queue -ErrorAction SilentlyContinue | Select-Object -First 1)
}

Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1
Restart-Service Spooler -Force
Start-Sleep -Seconds 5

foreach ($name in @('Canon LBP-810-1120','LBP-810-1120','LBP-810/1120','Canon LBP-810','Canon LBP-1120')) {
    $p = Get-Printer -Name $name -ErrorAction SilentlyContinue
    if ($p) { Remove-Printer -Name $name -Confirm:$false -ErrorAction SilentlyContinue }
}
Start-Sleep -Seconds 2
Get-PrinterPort -ErrorAction SilentlyContinue | Where-Object { $_.Name -like 'WSD-*' } |
    ForEach-Object { Remove-PrinterPort -Name $_.Name -ErrorAction SilentlyContinue }

Copy-Item $OriginalServiceBackup $ServicePath -Force
Set-ServicePath ('"' + $ServicePath + '" --cpp-offline-acceptance')
Start-Service $serviceName
Start-Sleep -Seconds 4
if (-not (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue)) {
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    throw "Offline endpoint did not start. $(LatestHostLog)"
}

Add-Printer -IppURL 'http://127.0.0.1:18631/ipp/print'
Start-Sleep -Seconds 3
$base = Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue
if (-not $base) { Stop-Service $serviceName -Force; throw "Queue Canon LBP-810 was not created. $((Get-Printer).Name -join ', ')" }
Set-Printer -Name 'Canon LBP-810' -Comment 'Canon CAPT Driver - local USB printing' -Location 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)' -ErrorAction SilentlyContinue

Stop-Service $serviceName -Force
Start-Sleep -Seconds 2
Copy-Item $WorkerPath $worker -Force
Set-ServicePath ('"' + $ServicePath + '" --cpp-native-acceptance')
Set-Service $serviceName -StartupType Automatic
Start-Service $serviceName
Start-Sleep -Seconds 3
if ((LatestHostLog) -match 'SCM_FAILED') { throw "Native service failed. $(LatestHostLog)" }

# First test: known-working 810 queue.
Get-PrintJob -PrinterName 'Canon LBP-810' -ErrorAction SilentlyContinue | ForEach-Object { Remove-PrintJob -PrinterName 'Canon LBP-810' -Id $_.Id -ErrorAction SilentlyContinue }
"Canon LBP-810 verification`r`n$(Get-Date -Format o)`r`n" | Out-Printer -Name 'Canon LBP-810'
$job810 = Wait-Job 'Canon LBP-810' 20
"810 job: $($job810.JobStatus), pages=$($job810.PagesPrinted)/$($job810.TotalPages)" | Write-Host

# Try single renamed queue.
Rename-Printer -Name 'Canon LBP-810' -NewName $combined
try { Set-Printer -Name $combined -Location 'LBP-810/1120 (IPP 127.0.0.1:18631)' -ErrorAction SilentlyContinue } catch {}
Get-PrintJob -PrinterName $combined -ErrorAction SilentlyContinue | ForEach-Object { Remove-PrintJob -PrinterName $combined -Id $_.Id -ErrorAction SilentlyContinue }
"Canon LBP-810/1120 verification`r`n$(Get-Date -Format o)`r`n" | Out-Printer -Name $combined
$jobCombined = Wait-Job $combined 25
"combined job: $($jobCombined.JobStatus), pages=$($jobCombined.PagesPrinted)/$($jobCombined.TotalPages)" | Write-Host
"host.log: $(LatestHostLog)" | Write-Host

$ok = $jobCombined -and ($jobCombined.PagesPrinted -ge 1) -and ($jobCombined.JobStatus -match 'Complete|Printed|Retained')
if ($ok) {
    try { (New-Object -ComObject WScript.Network).SetDefaultPrinter($combined) } catch {}
    "KEPT combined queue: $combined" | Write-Host
} else {
    Rename-Printer -Name $combined -NewName 'Canon LBP-810'
    try { (New-Object -ComObject WScript.Network).SetDefaultPrinter('Canon LBP-810') } catch {}
    "REVERTED to Canon LBP-810 (combined did not dispatch)" | Write-Host
}

Get-Service $serviceName | Format-List Name, DisplayName, Status, StartType
Get-Printer -ErrorAction SilentlyContinue | Select-Object Name, DriverName, PortName, PrinterStatus | Format-Table -AutoSize
