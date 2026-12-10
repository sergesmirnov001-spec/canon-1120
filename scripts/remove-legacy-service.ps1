#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Removes the legacy CanonCAPTDriver (TheLane) service and its leftovers.

.DESCRIPTION
    Stops and deletes the CanonCAPTDriver service, removes its program/data
    directories, installer temp directories and startup tasks. The current
    CanonCAPTIPP service and the Canon LBP-1120 queue are not touched.
#>

$ErrorActionPreference = 'Stop'
$serviceName = 'CanonCAPTDriver'
$logFile = Join-Path $env:TEMP 'CanonCAPTDriver-remove.log'

Start-Transcript -Path $logFile -Force | Out-Null
trap {
    Write-Host ("ERROR: " + $_.Exception.Message) -ForegroundColor Red
    try { Stop-Transcript | Out-Null } catch {}
    exit 1
}

Write-Host 'Stopping and deleting the legacy service' -ForegroundColor Cyan
$service = Get-Service -Name $serviceName -ErrorAction SilentlyContinue
if ($service) {
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
    & sc.exe delete $serviceName | Out-Null
    Start-Sleep -Seconds 2
}

$serviceKey = "HKLM:\SYSTEM\CurrentControlSet\Services\$serviceName"
if (Test-Path $serviceKey) {
    Remove-Item $serviceKey -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host 'Removing legacy directories' -ForegroundColor Cyan
foreach ($path in @(
    'C:\Program Files\CanonCAPTDriver',
    'C:\ProgramData\CanonCAPTDriver'
)) {
    if (Test-Path -LiteralPath $path) {
        Write-Host "Removing $path"
        Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Get-ChildItem 'C:\ProgramData' -Directory -Filter 'CanonCAPTSetup-*' -ErrorAction SilentlyContinue |
    ForEach-Object {
        Write-Host "Removing $($_.FullName)"
        Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue
    }

Write-Host 'Removing legacy scheduled tasks' -ForegroundColor Cyan
Get-ScheduledTask -ErrorAction SilentlyContinue |
    Where-Object { $_.TaskName -like 'CanonCAPT-*' } |
    ForEach-Object {
        Write-Host "Removing task $($_.TaskName)"
        Unregister-ScheduledTask -TaskName $_.TaskName -Confirm:$false -ErrorAction SilentlyContinue
    }

Write-Host 'Current state:' -ForegroundColor Cyan
Get-Service CanonCAPTDriver,CanonCAPTIPP -ErrorAction SilentlyContinue |
    Select-Object Name,DisplayName,Status,StartType |
    Format-Table -AutoSize
Get-ChildItem 'C:\ProgramData' -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -like 'CanonCAPT*' } |
    Select-Object FullName |
    Format-Table -AutoSize

Write-Host "Log: $logFile"
Stop-Transcript | Out-Null
