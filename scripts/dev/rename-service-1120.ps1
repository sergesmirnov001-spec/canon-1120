$out = 'C:\Users\office\AppData\Local\Temp\opencode\rename-1120.txt'
Set-Content -Path $out -Value ("START " + (Get-Date -Format o)) -Encoding UTF8
function Log($m) { Add-Content -Path $out -Value ("[" + (Get-Date -Format 'HH:mm:ss') + "] " + $m) -Encoding UTF8 }

try { Stop-Service CanonCAPTDriver -Force -ErrorAction Stop; Log 'Service stopped' } catch { Log "Stop failed: $($_.Exception.Message)" }
Start-Sleep -Seconds 1

$installed = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe'
$backup = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe.lbp810-orig'
if (!(Test-Path $backup)) { Copy-Item $installed $backup -Force; Log 'Backed up original service binary' }
Copy-Item 'C:\Users\office\AppData\Local\Temp\opencode\capt-bin\capt_queue_service_1120.exe' $installed -Force
Log 'Installed patched service binary'

$q810 = Get-Printer -Name 'Canon LBP-810' -ErrorAction SilentlyContinue
$q1120 = Get-Printer -Name 'Canon LBP-1120' -ErrorAction SilentlyContinue
if ($q810 -and -not $q1120) {
    try { Rename-Printer -Name 'Canon LBP-810' -NewName 'Canon LBP-1120' -ErrorAction Stop; Log 'Renamed queue 810 -> 1120' }
    catch { Log "Rename failed: $($_.Exception.Message)" }
}
try {
    Set-Printer -Name 'Canon LBP-1120' -Location 'Local USB via CAPT (CanonCAPT_LBP1120; IPP 127.0.0.1:18631)' -ErrorAction Stop
    Log 'Updated queue location'
} catch { Log "Set location failed: $($_.Exception.Message)" }

try {
    Set-Service -Name CanonCAPTDriver -DisplayName 'Canon CAPT Driver (LBP-1120)' -ErrorAction Stop
    Log 'Updated service display name'
} catch { Log "Set display name failed: $($_.Exception.Message)" }

try { Start-Service CanonCAPTDriver -ErrorAction Stop; Log 'Service started' } catch { Log "Start failed: $($_.Exception.Message)" }
Start-Sleep -Seconds 3
Add-Content $out "`n== service" -Encoding UTF8
Get-Service CanonCAPTDriver | Format-List Name,DisplayName,Status,StartType | Out-String | Add-Content $out -Encoding UTF8
Get-CimInstance Win32_Service -Filter "Name='CanonCAPTDriver'" | Select-Object State,PathName,ProcessId | Format-List | Out-String | Add-Content $out -Encoding UTF8
Add-Content $out "`n== printer" -Encoding UTF8
Get-Printer -Name 'Canon LBP-1120' -ErrorAction SilentlyContinue | Format-List Name,DriverName,PortName,PrinterStatus,Comment,Location | Out-String | Add-Content $out -Encoding UTF8
Add-Content $out "`n== host.log" -Encoding UTF8
$dirs = Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance' -Directory -Filter 'run-*' -Force -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 2
foreach ($d in $dirs) { Add-Content $out "--- $($d.FullName)" -Encoding UTF8; Get-Content (Join-Path $d.FullName 'host.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Add-Content $out -Encoding UTF8 }
Add-Content $out 'DONE' -Encoding UTF8
