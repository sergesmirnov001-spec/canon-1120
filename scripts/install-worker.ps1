# Requires an elevated PowerShell.
# Replaces the TheLane worker with the libcapt PWG worker and sends a test job.
param(
    [string]$WorkerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_pwg_worker.exe'),
    [string]$QueueName = 'Canon LBP-810'
)

$ErrorActionPreference = 'Stop'
$bin = 'C:\Program Files\CanonCAPTDriver\bin'
$worker = Join-Path $bin 'capt_usb_worker.exe'
$backup = Join-Path $bin 'capt_usb_worker.before-libcapt.exe'

if (!(Test-Path $WorkerPath)) { throw "Worker not found: $WorkerPath" }
if (!(Test-Path $bin)) { throw "TheLane service is not installed: $bin" }

Stop-Service CanonCAPTDriver -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1
if (!(Test-Path $backup)) { Copy-Item $worker $backup -Force }
Copy-Item $WorkerPath $worker -Force
Start-Service CanonCAPTDriver

Start-Sleep -Seconds 2
Get-PrintJob -PrinterName $QueueName -ErrorAction SilentlyContinue |
    ForEach-Object { Remove-PrintJob -PrinterName $QueueName -Id $_.Id -ErrorAction SilentlyContinue }

"Canon LBP-810/1120 libcapt worker test`r`n$(Get-Date -Format o)`r`n" |
    Out-Printer -Name $QueueName

Start-Sleep -Seconds 20
Get-PrintJob -PrinterName $QueueName -ErrorAction SilentlyContinue |
    Select-Object Id, JobStatus, PagesPrinted, TotalPages |
    Format-List
