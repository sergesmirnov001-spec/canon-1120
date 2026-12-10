# Requires an elevated PowerShell.
# Restores the service's required queue through the offline IPP endpoint,
# installs the libcapt worker, starts the service, and creates a visible
# combined-name queue LBP-810-1120 on the same WSD port.
param(
    [string]$WorkerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_pwg_worker.exe'),
    [string]$ServicePath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$OriginalServiceBackup = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe.lbp810-orig'
)

$ErrorActionPreference = 'Stop'
$bin = Split-Path $ServicePath -Parent
$worker = Join-Path $bin 'capt_usb_worker.exe'

Stop-Service CanonCAPTDriver -Force -ErrorAction SilentlyContinue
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

$offline = Start-Process -FilePath $ServicePath -ArgumentList '--cpp-offline-acceptance' -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 3

if (-not (Get-NetTCPConnection -LocalPort 18631 -State Listen -ErrorAction SilentlyContinue)) {
    if (-not $offline.HasExited) { Stop-Process -Id $offline.Id -Force }
    throw 'Offline IPP endpoint did not start on 127.0.0.1:18631.'
}

try {
    $class = Get-CimClass -Namespace root/StandardCimv2 -ClassName MSFT_Printer
    Invoke-CimMethod -InputObject $class -MethodName AddByAdaptivePort -Arguments @{
        Name = 'Canon LBP-810'
        IppUrl = 'http://127.0.0.1:18631/ipp/print'
        Location = 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)'
        Comment = 'Canon CAPT Driver - local USB printing'
        Shared = $false
    } | Out-Null
} catch {
    Write-Warning "AddByAdaptivePort: $($_.Exception.Message)"
}

if (-not (Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue)) {
    Add-Printer -Name 'Canon LBP-810' -DriverName 'Microsoft IPP Class Driver' `
        -PortName 'http://127.0.0.1:18631/ipp/print' `
        -Comment 'Canon CAPT Driver - local USB printing' `
        -Location 'Local USB via CAPT (CanonCAPT_LBP810; IPP 127.0.0.1:18631)'
}

if (-not $offline.HasExited) { Stop-Process -Id $offline.Id -Force }
Start-Sleep -Seconds 1

if (!(Test-Path $WorkerPath)) { throw "Worker not found: $WorkerPath" }
Copy-Item $WorkerPath $worker -Force

Start-Service CanonCAPTDriver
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

Get-Printer -ErrorAction SilentlyContinue |
    Select-Object Name, DriverName, PortName, PrinterStatus |
    Format-Table -AutoSize
