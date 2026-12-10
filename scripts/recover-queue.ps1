# Requires an elevated PowerShell.
# Restores the service's required queue through the SCM-started offline mode,
# installs the libcapt worker, starts the native service, and creates a visible
# combined-name queue LBP-810-1120 on the same WSD port.
param(
    [string]$WorkerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_pwg_worker.exe'),
    [string]$ServicePath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$OriginalServiceBackup = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe.lbp810-orig'
)

$ErrorActionPreference = 'Stop'
$bin = Split-Path $ServicePath -Parent
$worker = Join-Path $bin 'capt_usb_worker.exe'
$serviceName = 'CanonCAPTDriver'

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

if (Test-Path $OriginalServiceBackup) {
    Copy-Item $OriginalServiceBackup $ServicePath -Force
} else {
    Write-Warning 'Original service backup not found; assuming the installed service is the stock one.'
}

# Remove only queues created during experiments.
foreach ($name in @('Canon LBP-1120', 'LBP-810-1120', 'LBP-810/1120', 'Canon LBP-810')) {
    $printer = Get-Printer -Name $name -ErrorAction SilentlyContinue
    if ($printer) { Remove-Printer -Name $name -Confirm:$false -ErrorAction SilentlyContinue }
}

# Start the service in offline mode through the SCM. The binary refuses to run
# as a plain console process; the installer also used SCM offline mode.
Set-ServicePath ('"' + $ServicePath + '" --cpp-offline-acceptance')
try {
    Start-Service $serviceName
} catch {
    throw "Cannot start offline service: $($_.Exception.Message). Host log: $(Get-LatestHostLog)"
}
Start-Sleep -Seconds 4

if (-not (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue)) {
    $log = Get-LatestHostLog
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    throw "Offline IPP endpoint did not start. Host log: $log"
}

# Add-Printer -IppURL asks the offline IPP endpoint for attributes and creates
# the queue name from printer-name ("Canon LBP-810"). Do not pass -Name: the
# Add-Printer parameter sets are mutually exclusive.
try {
    Add-Printer -IppURL 'http://127.0.0.1:18631/ipp/print' -ErrorAction Stop
} catch {
    Write-Warning "Add-Printer -IppURL: $($_.Exception.Message)"
}

$queue = Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue
if (-not $queue) {
    # Fallback if the IPP queue name differs: create a port explicitly.
    try {
        Add-PrinterPort -Name 'http://127.0.0.1:18631/ipp/print' -ErrorAction SilentlyContinue | Out-Null
    } catch {
        Write-Warning "Add-PrinterPort: $($_.Exception.Message)"
    }
    Add-Printer -Name 'Canon LBP-810' -DriverName 'Microsoft IPP Class Driver' `
        -PortName 'http://127.0.0.1:18631/ipp/print' `
        -Comment 'Canon CAPT Driver - local USB printing' `
        -Location 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)'
} else {
    try {
        Set-Printer -Name 'Canon LBP-810' -Comment 'Canon CAPT Driver - local USB printing' `
            -Location 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)' -ErrorAction Stop
    } catch {}
}

Stop-Service $serviceName -Force
Start-Sleep -Seconds 2

if (!(Test-Path $WorkerPath)) { throw "Worker not found: $WorkerPath" }
Copy-Item $WorkerPath $worker -Force

Set-ServicePath ('"' + $ServicePath + '" --cpp-native-acceptance')
Set-Service $serviceName -StartupType Automatic
Start-Service $serviceName
Start-Sleep -Seconds 3

$base = Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue
if ($base) {
    Get-Printer -Name 'LBP-810-1120' -ErrorAction SilentlyContinue |
        ForEach-Object { Remove-Printer -Name 'LBP-810-1120' -Confirm:$false -ErrorAction SilentlyContinue }
    try {
        Add-Printer -Name 'LBP-810-1120' -DriverName 'Microsoft IPP Class Driver' `
            -PortName $base.PortName `
            -Comment 'Canon LBP-810/1120 - local USB via CAPT' `
            -Location 'LBP-810/1120 (IPP 127.0.0.1:18631)'
        try { (New-Object -ComObject WScript.Network).SetDefaultPrinter('LBP-810-1120') } catch {}
    } catch {
        Write-Warning "Alias queue: $($_.Exception.Message)"
    }
}

Get-Service $serviceName | Format-List Name, DisplayName, Status, StartType
Get-Printer -ErrorAction SilentlyContinue |
    Select-Object Name, DriverName, PortName, PrinterStatus |
    Format-Table -AutoSize
