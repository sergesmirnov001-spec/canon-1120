# Requires elevated PowerShell.
# Recreates a single queue named LBP-810-1120 (both model numbers, dash because
# Windows printer names cannot contain a slash) using the offline SCM mode of a
# patched service. This avoids the alias queue that does not dispatch jobs.
param(
    [string]$WorkerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_pwg_worker.exe'),
    [string]$ServicePath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$OriginalServiceBackup = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe.lbp810-orig',
    [string]$NewName = 'LBP-810-1120'
)

$ErrorActionPreference = 'Stop'
$bin = Split-Path $ServicePath -Parent
$worker = Join-Path $bin 'capt_usb_worker.exe'
$serviceName = 'CanonCAPTDriver'
$patchScript = Join-Path $PSScriptRoot 'patch-service-name.ps1'
$tempPatched = Join-Path $env:TEMP 'capt_queue_service_810_1120.exe'

function Set-ServicePath([string]$path) {
    $cim = Get-CimInstance Win32_Service -Filter "Name='$serviceName'"
    $r = Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{ PathName = $path }
    if ($r.ReturnValue -ne 0) { throw "ChangeServiceConfig failed: $($r.ReturnValue)" }
}
function Get-LatestHostLog {
    $d = Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance' -Directory -Filter 'run-*' -Force -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($d) { return (Get-Content (Join-Path $d.FullName 'host.log') -Encoding UTF8 -ErrorAction SilentlyContinue) -join "`n" }
    return '(no host.log)'
}

Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2

if (!(Test-Path $OriginalServiceBackup)) { throw "Original service backup not found: $OriginalServiceBackup" }
Copy-Item $OriginalServiceBackup $tempPatched -Force
& $patchScript -InputPath $tempPatched -OutputPath $tempPatched -NewName $NewName
Copy-Item $tempPatched $ServicePath -Force

foreach ($name in @('Canon LBP-1120', 'LBP-810-1120', 'LBP-810/1120', 'Canon LBP-810')) {
    $printer = Get-Printer -Name $name -ErrorAction SilentlyContinue
    if ($printer) { Remove-Printer -Name $name -Confirm:$false -ErrorAction SilentlyContinue }
}
Get-PrinterPort -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -like 'WSD-*' } |
    ForEach-Object { Remove-PrinterPort -Name $_.Name -ErrorAction SilentlyContinue }

Set-ServicePath ('"' + $ServicePath + '" --cpp-offline-acceptance')
Start-Service $serviceName
Start-Sleep -Seconds 4
if (-not (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue)) {
    $log = Get-LatestHostLog
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    throw "Offline IPP endpoint did not start. Host log: $log"
}

try {
    Add-Printer -IppURL 'http://127.0.0.1:18631/ipp/print' -ErrorAction Stop
} catch {
    throw "Add-Printer -IppURL failed: $($_.Exception.Message)"
}

$queue = Get-Printer -Name $NewName -ErrorAction SilentlyContinue
if (-not $queue) {
    $names = (Get-Printer | Select-Object -ExpandProperty Name) -join ', '
    throw "Expected queue '$NewName' was not created. Queues: $names"
}

Stop-Service $serviceName -Force
Start-Sleep -Seconds 2
if (!(Test-Path $WorkerPath)) { throw "Worker not found: $WorkerPath" }
Copy-Item $WorkerPath $worker -Force

Set-ServicePath ('"' + $ServicePath + '" --cpp-native-acceptance')
Set-Service $serviceName -StartupType Automatic
Start-Service $serviceName
Start-Sleep -Seconds 3
$hostLog = Get-LatestHostLog
if ($hostLog -match 'SCM_FAILED') { throw "Service did not start natively: $hostLog" }

try {
    Set-Printer -Name $NewName -Comment 'Canon CAPT Driver - local USB printing' `
        -Location 'LBP-810/1120 (IPP 127.0.0.1:18631)' -ErrorAction Stop
} catch {}
try { (New-Object -ComObject WScript.Network).SetDefaultPrinter($NewName) } catch {}

Get-Service $serviceName | Format-List Name, DisplayName, Status, StartType
Get-Printer -Name $NewName | Format-List Name, DriverName, PortName, PrinterStatus, Comment, Location
