# Requires elevated PowerShell.
# Finishes a clean install after the patched TheLane 0.0.59 installer has run.
# It ensures the Canon LBP-810 queue exists, installs the libcapt PWG worker,
# switches the service to native mode, and optionally renames the queue to
# Canon LBP-810-1120 with a startup task.
param(
    [string]$WorkerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_pwg_worker.exe'),
    [string]$ServicePath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$QueueName = 'Canon LBP-810',
    [string]$CombinedName = 'Canon LBP-810-1120',
    [switch]$SkipCombinedName
)

$ErrorActionPreference = 'Stop'
$serviceName = 'CanonCAPTDriver'
$bin = Split-Path $ServicePath -Parent
$worker = Join-Path $bin 'capt_usb_worker.exe'
$backup = Join-Path $bin 'capt_queue_service.exe.lbp810-orig'

if (!(Test-Path $ServicePath)) { throw "TheLane service binary not found: $ServicePath. Did the installer get past service creation?" }
if (!(Test-Path $WorkerPath)) { throw "Worker not found: $WorkerPath. Build it first (cmake --build build --config Release --target capt_pwg_worker)." }

function Set-ServicePath([string]$path) {
    $cim = Get-CimInstance Win32_Service -Filter "Name='$serviceName'"
    if (-not $cim) { throw "Service $serviceName not found." }
    $r = Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{ PathName = $path }
    if ($r.ReturnValue -ne 0) { throw "ChangeServiceConfig failed: $($r.ReturnValue)" }
}
function LatestHostLog {
    $d = Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance' -Directory -Filter 'run-*' -Force -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($d) { return (Get-Content (Join-Path $d.FullName 'host.log') -Encoding UTF8 -ErrorAction SilentlyContinue) -join "`n" }
    return ''
}

Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1

if (!(Test-Path $backup)) {
    Copy-Item $ServicePath $backup -Force
    Write-Host "Backed up service binary: $backup"
}

# Normalize name if a previous experiment left the combined name.
$combined = Get-Printer -Name $CombinedName -ErrorAction SilentlyContinue
$base = Get-Printer -Name $QueueName -ErrorAction SilentlyContinue
if ($combined -and -not $base) {
    Rename-Printer -Name $CombinedName -NewName $QueueName
    Write-Host "Renamed $CombinedName -> $QueueName"
    Start-Sleep -Seconds 1
    $base = Get-Printer -Name $QueueName -ErrorAction SilentlyContinue
}

if (-not $base) {
    Write-Host 'Queue missing; starting offline service to create it.'
    Set-ServicePath ('"' + $ServicePath + '" --cpp-offline-acceptance')
    Start-Service $serviceName
    Start-Sleep -Seconds 4
    if (-not (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue)) {
        throw "Offline IPP endpoint did not start. Host log: $(LatestHostLog)"
    }
    try {
        Add-Printer -IppURL 'http://127.0.0.1:18631/ipp/print'
    } catch {
        Add-PrinterPort -Name 'http://127.0.0.1:18631/ipp/print' -ErrorAction SilentlyContinue | Out-Null
        Add-Printer -Name $QueueName -DriverName 'Microsoft IPP Class Driver' `
            -PortName 'http://127.0.0.1:18631/ipp/print' `
            -Comment 'Canon CAPT Driver - local USB printing' `
            -Location 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)'
    }
    Start-Sleep -Seconds 3
    if (-not (Get-Printer -Name $QueueName -ErrorAction SilentlyContinue)) {
        throw "Queue $QueueName was not created. Queues: $((Get-Printer).Name -join ', ')"
    }
    Stop-Service $serviceName -Force
    Start-Sleep -Seconds 2
    $base = Get-Printer -Name $QueueName -ErrorAction SilentlyContinue
}

Copy-Item $WorkerPath $worker -Force
Write-Host "Installed worker: $worker"

$migration = Join-Path $bin '..\migration.json'
$migration = [System.IO.Path]::GetFullPath($migration)
if (!(Test-Path $migration)) {
    '{"priorTaskDisabled":false,"mode":"cpp-native-acceptance","version":"0.0.59"}' |
        Set-Content -Path $migration -Encoding UTF8 -NoNewline
}

Set-ServicePath ('"' + $ServicePath + '" --cpp-native-acceptance')
Set-Service $serviceName -StartupType Automatic
Start-Service $serviceName
Start-Sleep -Seconds 3
$log = LatestHostLog
if ($log -match 'SCM_FAILED') { throw "Native service failed: $log" }
if (-not (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue)) {
    throw "Native service is not listening. Host log: $log"
}

try { Set-Printer -Name $QueueName -Comment 'Canon CAPT Driver - local USB printing' -Location 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)' -ErrorAction SilentlyContinue } catch {}

if (-not $SkipCombinedName) {
    $finalize = Join-Path $PSScriptRoot 'finalize-combined-name.ps1'
    if (Test-Path $finalize) {
        & $finalize -Queue810 $QueueName -QueueCombined $CombinedName
    } else {
        Write-Warning "finalize-combined-name.ps1 not found; queue remains $QueueName"
    }
}

Get-Service $serviceName | Format-List Name, DisplayName, Status, StartType
Get-Printer -ErrorAction SilentlyContinue | Select-Object Name, DriverName, PortName, PrinterStatus | Format-Table -AutoSize
"Test print: `"hello`" | Out-Printer -Name '$QueueName'" | Write-Host
