#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Removes the standalone Canon CAPT IPP server and its print queue.

.DESCRIPTION
    Stops and deletes the CanonCAPTIPP service, removes Canon IPP queues and
    their WSD ports and optionally deletes the installed files. The printer
    hardware and the legacy TheLane service are left untouched.

.PARAMETER KeepFiles
    Keep C:\Program Files\CanonCAPTIPP and C:\ProgramData\CanonCAPTIPP.

.EXAMPLE
    .\scripts\uninstall-ipp-server.ps1
#>
param(
    [switch]$KeepFiles
)

$ErrorActionPreference = 'Stop'
$serviceName = 'CanonCAPTIPP'
$installDir = Join-Path $env:ProgramFiles 'CanonCAPTIPP'
$workDir = Join-Path $env:ProgramData 'CanonCAPTIPP'
$logFile = Join-Path $env:TEMP 'CanonCAPTIPP-uninstall.log'

function Remove-CanonQueues {
    $targets = @(Get-Printer | Where-Object {
        $_.Name -like 'Canon LBP-810*' -or
        $_.Name -like 'Canon LBP-1120*' -or
        $_.Name -like 'Canon LBP-810-1120*'
    })
    $ports = @()
    foreach ($printer in $targets) {
        $ports += $printer.PortName
        Write-Host "Removing queue: $($printer.Name) [$($printer.PortName)]"
        Remove-Printer -Name $printer.Name -Confirm:$false -ErrorAction SilentlyContinue
    }
    Start-Sleep -Seconds 2
    foreach ($wsdPort in ($ports | Select-Object -Unique)) {
        if ($wsdPort -like 'WSD-*') {
            Remove-PrinterPort -Name $wsdPort -ErrorAction SilentlyContinue
        }
    }
}

Start-Transcript -Path $logFile -Force | Out-Null
trap {
    Write-Host ("ERROR: " + $_.Exception.Message) -ForegroundColor Red
    try { Stop-Transcript | Out-Null } catch {}
    exit 1
}

Write-Host 'Stopping and deleting the service' -ForegroundColor Cyan
$service = Get-Service -Name $serviceName -ErrorAction SilentlyContinue
if ($service) {
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
    & sc.exe delete $serviceName | Out-Null
    Start-Sleep -Seconds 2
}

Write-Host 'Removing Canon queues and WSD ports' -ForegroundColor Cyan
Remove-CanonQueues

if (!$KeepFiles) {
    Write-Host 'Removing installed files' -ForegroundColor Cyan
    Remove-Item $installDir -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item $workDir -Recurse -Force -ErrorAction SilentlyContinue
} else {
    Write-Host "Files kept: $installDir, $workDir"
}

Write-Host 'Remaining printers:' -ForegroundColor Cyan
Get-Printer | Select-Object Name, DriverName, PortName, PrinterStatus | Format-Table -AutoSize
Write-Host "Log file: $logFile"
Write-Host 'The legacy CanonCAPTDriver (TheLane) service was not changed.'
Stop-Transcript | Out-Null
