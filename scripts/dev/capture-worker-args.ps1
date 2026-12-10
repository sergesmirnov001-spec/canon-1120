$out = 'C:\Users\office\AppData\Local\Temp\opencode\worker-args-capture3.txt'
Set-Content -Path $out -Value ("START " + (Get-Date -Format o)) -Encoding UTF8
function Log($m) { Add-Content -Path $out -Value ("[" + (Get-Date -Format 'HH:mm:ss') + "] " + $m) -Encoding UTF8 }

try { Stop-Service CanonCAPTDriver -Force -ErrorAction Stop; Log 'Service stopped' } catch { Log "Stop failed: $($_.Exception.Message)" }
Start-Sleep -Seconds 1

$q1120 = Get-Printer -Name 'Canon LBP-1120' -ErrorAction SilentlyContinue
$q810 = Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue
if ($q1120 -and -not $q810) { try { Rename-Printer -Name 'Canon LBP-1120' -NewName 'Canon LBP-810' -ErrorAction Stop; Log 'Renamed 1120 -> 810' } catch { Log "Rename failed: $($_.Exception.Message)" } }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
foreach ($name in @('native-queue-v2','offline-queue-v2')) {
    $p = Join-Path 'C:\ProgramData\CanonCAPTDriver\acceptance' $name
    if (Test-Path $p) {
        try { Move-Item $p "$p.old-$stamp" -Force -ErrorAction Stop; Log "Moved $name to backup" } catch { Log "Move $name failed: $($_.Exception.Message)" }
    }
}

$bin = 'C:\Program Files\CanonCAPTDriver\bin'
$worker = Join-Path $bin 'capt_usb_worker.exe'
$backup = Join-Path $bin 'capt_usb_worker.libcapt-test-backup'
$logger = 'C:\Users\office\AppData\Local\Temp\opencode\libcapt-build\examples\Release\worker_logger.exe'
$log = 'C:\ProgramData\CanonCAPTDriver\acceptance\worker-invocation.log'
if (Test-Path $log) { Remove-Item $log -Force -ErrorAction SilentlyContinue }
Copy-Item $logger $worker -Force
Log 'Logger installed'

try { Start-Service CanonCAPTDriver -ErrorAction Stop; Log 'Service started' } catch { Log "Start failed: $($_.Exception.Message)" }
Start-Sleep -Seconds 2
Get-PrintJob -PrinterName 'Canon LBP-810' -ErrorAction SilentlyContinue | ForEach-Object { try { Remove-PrintJob -PrinterName 'Canon LBP-810' -Id $_.Id -ErrorAction Stop } catch {} }
"worker argument capture`r`n$(Get-Date -Format o)`r`n" | Out-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue
Log 'Test job submitted'
Start-Sleep -Seconds 15

Add-Content $out "`n== invocation log" -Encoding UTF8
if (Test-Path $log) { Get-Content $log -Encoding UTF8 | Add-Content $out -Encoding UTF8 } else { Add-Content $out 'No invocation log' -Encoding UTF8 }
Add-Content $out "`n== job state" -Encoding UTF8
Get-PrintJob -PrinterName 'Canon LBP-810' -ErrorAction SilentlyContinue | Select-Object Id,JobStatus,PagesPrinted,TotalPages | Format-List | Out-String | Add-Content $out -Encoding UTF8
Add-Content $out "`n== files" -Encoding UTF8
Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance' -Recurse -File -Force -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt (Get-Date).AddMinutes(-5) } | Select-Object FullName,Length,LastWriteTime | Format-Table -AutoSize | Out-String -Width 240 | Add-Content $out -Encoding UTF8
Add-Content $out "`n== host.log" -Encoding UTF8
$dirs = Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance' -Directory -Filter 'run-*' -Force -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 2
foreach ($d in $dirs) { Add-Content $out "--- $($d.FullName)" -Encoding UTF8; Get-Content (Join-Path $d.FullName 'host.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Add-Content $out -Encoding UTF8 }

try { Stop-Service CanonCAPTDriver -Force -ErrorAction Stop; Log 'Service stopped for restore' } catch { Log "Stop failed: $($_.Exception.Message)" }
Copy-Item $backup $worker -Force
Log 'Worker restored'
Get-PrintJob -PrinterName 'Canon LBP-810' -ErrorAction SilentlyContinue | ForEach-Object { try { Remove-PrintJob -PrinterName 'Canon LBP-810' -Id $_.Id -ErrorAction Stop } catch {} }
if (Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue) { try { Rename-Printer -Name 'Canon LBP-810' -NewName 'Canon LBP-1120' -ErrorAction Stop; Log 'Renamed back to 1120' } catch { Log "Rename back failed: $($_.Exception.Message)" } }
Add-Content $out 'DONE' -Encoding UTF8
