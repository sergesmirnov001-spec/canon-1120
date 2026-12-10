#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Installs the standalone Canon CAPT IPP print server for LBP-810/1120.

.DESCRIPTION
    Copies capt_ipp_server.exe and capt_pwg_worker.exe, registers the
    CanonCAPTIPP service on a loopback IPP port, removes old Canon queues,
    creates a Microsoft IPP Class Driver queue and (optionally) prints a
    test page. The legacy TheLane service is stopped and disabled.

.PARAMETER ServerPath
    Path to capt_ipp_server.exe (default: ..\build\Release).

.PARAMETER WorkerPath
    Optional path to capt_pwg_worker.exe. The server has the worker embedded,
    so a single capt_ipp_server.exe is enough. Pass this only to override the
    embedded worker during development.

.PARAMETER Port
    Loopback IPP port. Default: 20631.

.PARAMETER NoTestPage
    Skip the test page.

.EXAMPLE
    .\scripts\install-ipp-server.ps1
#>
param(
    [string]$ServerPath = (Join-Path $PSScriptRoot '..\build\Release\capt_ipp_server.exe'),
    [string]$WorkerPath = '',
    [int]$Port = 20631,
    [switch]$FitPages,
    [switch]$NoTestPage
)

$ErrorActionPreference = 'Stop'
$serviceName = 'CanonCAPTIPP'
$installDir = Join-Path $env:ProgramFiles 'CanonCAPTIPP'
$workDir = Join-Path $env:ProgramData 'CanonCAPTIPP'
$logFile = Join-Path $env:TEMP 'CanonCAPTIPP-install.log'
$ippUrl = "http://127.0.0.1:$Port/ipp/print"

function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host "== $Text" -ForegroundColor Cyan
}

function Wait-ListenPort([int]$PortNumber, [int]$TimeoutSeconds = 20) {
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    do {
        if (Get-NetTCPConnection -LocalPort $PortNumber -State Listen -ErrorAction SilentlyContinue) {
            return $true
        }
        Start-Sleep -Milliseconds 500
    } while ((Get-Date) -lt $deadline)
    return $false
}

function Invoke-IppProbe([int]$PortNumber) {
    # Minimal IPP Get-Printer-Attributes request (charset, language, printer-uri).
    $bytes = New-Object System.Collections.Generic.List[byte]
    function Add-Bytes([byte[]]$Data) { $bytes.AddRange($Data) }
    function Add-U16([int]$Value) {
        Add-Bytes @([byte](($Value -shr 8) -band 0xFF), [byte]($Value -band 0xFF))
    }
    function Add-Text([string]$Text) {
        Add-Bytes ([Text.Encoding]::ASCII.GetBytes($Text))
    }

    Add-Bytes @(0x01, 0x01)          # IPP 1.1
    Add-U16 0x000B                   # Get-Printer-Attributes
    Add-Bytes @(0x00, 0x00, 0x00, 0x01)
    Add-Bytes @(0x01)                # operation-attributes-tag
    Add-Bytes @(0x47); Add-U16 18; Add-Text 'attributes-charset'; Add-U16 5; Add-Text 'utf-8'
    Add-Bytes @(0x48); Add-U16 27; Add-Text 'attributes-natural-language'; Add-U16 5; Add-Text 'en-us'
    Add-Bytes @(0x45); Add-U16 11; Add-Text 'printer-uri'
    $uri = "http://127.0.0.1:$PortNumber/ipp/print"
    Add-U16 $uri.Length; Add-Text $uri
    Add-Bytes @(0x03)                # end-of-attributes-tag

    Add-Type -AssemblyName System.Net.Http -ErrorAction SilentlyContinue
    $client = New-Object System.Net.Http.HttpClient
    $client.Timeout = [TimeSpan]::FromSeconds(15)
    try {
        $content = New-Object System.Net.Http.ByteArrayContent(, $bytes.ToArray())
        $content.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse('application/ipp')
        $response = $client.PostAsync($uri, $content).Result
        $response.EnsureSuccessStatusCode() | Out-Null
        $body = $response.Content.ReadAsByteArrayAsync().Result
        $text = [Text.Encoding]::ASCII.GetString($body)
        $match = [regex]::Match($text, 'urn:uuid:([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})')
        if ($match.Success) { return $match.Groups[1].Value }
        return $null
    } finally {
        $client.Dispose()
    }
}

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

if (!(Test-Path $ServerPath)) { throw "Server not found: $ServerPath" }
$useExternalWorker = $WorkerPath -and (Test-Path $WorkerPath)
if (!$useExternalWorker) {
    Write-Host 'Worker not supplied: using the copy embedded in capt_ipp_server.exe'
}

Write-Step 'Stopping legacy TheLane service'
try {
    Stop-Service CanonCAPTDriver -Force -ErrorAction SilentlyContinue
    Set-Service CanonCAPTDriver -StartupType Disabled -ErrorAction SilentlyContinue
} catch {}
try { Unregister-ScheduledTask -TaskName 'CanonCAPT-CombinedName' -Confirm:$false -ErrorAction SilentlyContinue } catch {}

Write-Step 'Stopping the existing CanonCAPTIPP service'
$existing = Get-Service -Name $serviceName -ErrorAction SilentlyContinue
if ($existing) {
    Stop-Service $serviceName -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
    & sc.exe delete $serviceName | Out-Null
    Start-Sleep -Seconds 2
}

Write-Step 'Installing binaries'
New-Item -ItemType Directory -Force -Path $installDir, $workDir | Out-Null
$destServer = Join-Path $installDir 'capt_ipp_server.exe'
$srcFull = [IO.Path]::GetFullPath($ServerPath)
$dstFull = [IO.Path]::GetFullPath($destServer)
if ($srcFull -ne $dstFull) {
    Copy-Item $ServerPath $destServer -Force
} else {
    Write-Host 'Source is already the installed server; copy skipped'
}
if ($useExternalWorker) {
    $destWorker = Join-Path $installDir 'capt_pwg_worker.exe'
    if ([IO.Path]::GetFullPath($WorkerPath) -ne [IO.Path]::GetFullPath($destWorker)) {
        Copy-Item $WorkerPath $destWorker -Force
    }
}

Write-Step 'Registering and starting the service'
$serverExe = Join-Path $installDir 'capt_ipp_server.exe'
$binPath = '"' + $serverExe + '" --service --port ' + $Port
if ($useExternalWorker) {
    $workerExe = Join-Path $installDir 'capt_pwg_worker.exe'
    $binPath += ' --worker "' + $workerExe + '"'
}
if ($FitPages) {
    $binPath += ' --fit'
}
$binPath += ' --workdir "' + $workDir + '"'
New-Service -Name $serviceName -BinaryPathName $binPath `
    -DisplayName 'Canon CAPT IPP Print Server (LBP-810/1120)' `
    -Description 'Local IPP bridge for Canon LBP-810/1120 CAPT printers' `
    -StartupType Automatic | Out-Null
Start-Service $serviceName

# Restart the service automatically after a crash.
& sc.exe failure $serviceName reset= 86400 actions= restart/5000/restart/15000/restart/60000 | Out-Null

if (!(Wait-ListenPort -PortNumber $Port)) {
    throw "IPP server did not listen on 127.0.0.1:$Port"
}

Write-Step 'Checking IPP identity (printer-uuid)'
$uuid = Invoke-IppProbe -PortNumber $Port
if (-not $uuid) {
    throw "IPP server returned no printer-uuid. Rebuild/install capt_ipp_server.exe from this repository."
}
Write-Host "printer-uuid: $uuid"

Write-Step 'Removing old Canon queues and WSD ports'
Remove-CanonQueues

Write-Step 'Creating the IPP queue'
$before = @(Get-Printer | ForEach-Object { $_.Name })
try {
    Add-Printer -IppURL $ippUrl -ErrorAction Stop
} catch {
    Write-Warning ("Add-Printer failed: " + $_.Exception.Message)
    Write-Host 'Restarting the spooler and retrying once...'
    Restart-Service Spooler -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 5
    Add-Printer -IppURL $ippUrl -ErrorAction Stop
}
Start-Sleep -Seconds 3

$printer = @(Get-Printer | Where-Object { $_.Name -notin $before -and $_.Name -like 'Canon*' } | Select-Object -First 1)
if (-not $printer) {
    $printer = @(Get-Printer | Where-Object { $_.Name -like 'Canon*' -and $_.PortName -like 'WSD-*' } | Select-Object -First 1)
}
if (-not $printer) { throw 'The IPP queue was not created' }

try { (New-Object -ComObject WScript.Network).SetDefaultPrinter($printer.Name) } catch {}
Write-Host "Queue: $($printer.Name) [$($printer.PortName)]"

Write-Step 'Service and queue state'
Get-Service $serviceName | Format-List Name, DisplayName, Status, StartType
Get-Printer -ErrorAction SilentlyContinue |
    Select-Object Name, DriverName, PortName, PrinterStatus, JobCount |
    Format-Table -AutoSize

if (!$NoTestPage) {
    Write-Step 'Printing a test page'
    Get-PrintJob -PrinterName $printer.Name -ErrorAction SilentlyContinue |
        Remove-PrintJob -ErrorAction SilentlyContinue
    "Canon LBP-810/1120 standalone IPP test`r`n$(Get-Date -Format o)`r`n" |
        Out-Printer -Name $printer.Name

    $deadline = (Get-Date).AddSeconds(90)
    do {
        Start-Sleep -Seconds 3
        $jobs = @(Get-PrintJob -PrinterName $printer.Name -ErrorAction SilentlyContinue)
    } while ($jobs.Count -gt 0 -and (Get-Date) -lt $deadline)

    $jobs = @(Get-PrintJob -PrinterName $printer.Name -ErrorAction SilentlyContinue)
    if ($jobs.Count -eq 0) {
        Write-Host 'Test job left the queue. Check the printer output.' -ForegroundColor Green
    } else {
        $jobs | Select-Object Id, JobStatus, PagesPrinted, TotalPages | Format-List
    }
}

Write-Host ''
Write-Host 'Done. Queue: ' -NoNewline
Write-Host $printer.Name -ForegroundColor Green
Write-Host "IPP endpoint: $ippUrl"
Write-Host "Log file: $logFile"
Stop-Transcript | Out-Null
