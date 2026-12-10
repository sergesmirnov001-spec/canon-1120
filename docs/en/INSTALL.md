# Canon LBP-810/1120 on Windows 11 x64 — complete installation guide

Document revision: 2026-12-10.
Repository: `sergesmirnov001-spec/canon-810-1120` (private).
Tested on: Canon LASER SHOT LBP-1120, Windows 11 x64 (10.0.22631),
USB `VID_04A9&PID_262B`.

---

## 1. What this is

This is a **user-mode print bridge**, not an INF driver and not kernel-mode
code. Printing goes through our own local IPP service:

```
Application (WordCraft, Word, Notepad, ...)
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP  http://127.0.0.1:20631/ipp/print
  -> capt_ipp_server.exe        (service CanonCAPTIPP)
  -> embedded worker            (PWG Raster -> 1-bit -> SCoA -> CAPT v1)
  -> usbprint.sys
  -> Canon LBP-810/1120 (USB)
```

Components:

| Component | Location | Role |
|---|---|---|
| `capt_ipp_server.exe` | `C:\Program Files\CanonCAPTIPP` | IPP server, job queue, Windows service |
| worker | inside `capt_ipp_server.exe` | Extracted to `C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe` |
| `CanonCAPTIPP` | Windows service | Automatic start, LocalSystem, port 20631 |
| `Canon LBP-810-1120` | Windows queue | `Microsoft IPP Class Driver` |

TheLane (`CanonCAPTDriver`) is **no longer required**. The installer stops and
disables it but keeps the files, so the old path remains available as a
fallback.

### Why our own service

TheLane 0.0.59 provides an IPP layer, but its worker supports only the
LBP-810 and mishandles partial jobs, copies and page ranges. WordCraft and
other applications ended up with an `Error` state in the spooler.

Our server implements the IPP operations itself, counts pages and copies,
runs one worker pass per copy and reports a correct `job-state`.

### Single exe

The worker is embedded in `capt_ipp_server.exe` as an `RCDATA` resource. On
startup the service hashes the resource, extracts it to
`C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe` and runs it from
there.

The install and uninstall scripts are embedded too. One file,
`capt_ipp_server.exe`, can:

```powershell
.\capt_ipp_server.exe --install
.\capt_ipp_server.exe --uninstall
```

`--install` self-elevates through UAC, runs the embedded script, creates the
service and queue and prints a test page. A separate `capt_pwg_worker.exe` is
only for development (`--worker`).

### Queue and reliability

- Jobs are printed **one at a time**: one USB printer, one job; outputs never
  interleave.
- Copies, `page-ranges` and multi-document jobs (`Create-Job` + multiple
  `Send-Document`) are supported.
- Job state is persisted in `C:\ProgramData\CanonCAPTIPP\jobs\job-N.state`.
  After a service restart, an interrupted `printing` job is marked `aborted`
  and is **not reprinted blindly**.
- `printer-state`/`printer-state-reasons` reflect CAPT status:
  `media-empty`, `media-jam`, `door-open`, `offline`.
- `--fit` fits the page into the LBP-1120 printable area; without it the
  original geometry is used.
- `--status` reads CAPT/USB status, `--version` prints the version, and the
  worker `--dry-run` validates a PWG without printing.

### Status

- LBP-1120: physical printing confirmed, including the full IPP path.
- Direct `libcapt` test printed an A4 600 dpi page.
- IPP queue is created, `PrinterStatus=Normal`, `job-state=completed`,
  `PagesPrinted=1`.
- LBP-810 (`PID_260A`): expected to work (CAPT v1), not hardware-tested.
- CAPT v2 (LBP-2900/3000/3010/3100/6000) is **not supported**.

---

## 2. Requirements

### Mandatory

- Windows 11 x64, full installation (Print Spooler and
  `Microsoft IPP Class Driver` are required).
- Administrator rights.
- Canon LBP-810 or LBP-1120 connected over USB.
- `USB Printing Support` (`usbprint.sys`) in Device Manager.
- Running `Spooler` service.

### Baseline check

```powershell
Get-Service Spooler
Get-PrinterDriver -Name 'Microsoft IPP Class Driver'
Get-PnpDevice -Class USB | Where-Object { $_.InstanceId -like '*VID_04A9&PID_262B*' }
```

Expected:

- `Spooler` — `Running`;
- the `Microsoft IPP Class Driver` is present;
- `Canon LASER SHOT LBP-1120` — `OK`.

If the spooler is disabled:

```powershell
Set-Service Spooler -StartupType Automatic
Start-Service Spooler
```

---

## 3. Quick install

1. Download Release `v0.4.0` or build the project. A single
   `capt_ipp_server.exe` is enough: the worker and install/uninstall scripts
   are embedded.
2. Run it as Administrator:

   ```powershell
   .\capt_ipp_server.exe --install
   ```

3. The exe self-elevates through UAC (if needed) and:

   1. Stops and disables TheLane `CanonCAPTDriver`.
   2. Removes the old `CanonCAPTIPP` service, if present.
   3. Copies itself to `C:\Program Files\CanonCAPTIPP`.
   4. Creates the automatic `CanonCAPTIPP` service.
   5. Waits for `127.0.0.1:20631` to listen.
   6. Sends an IPP `Get-Printer-Attributes` request and verifies that
      `printer-uuid` is a valid UUID.
   7. Removes old Canon queues and their WSD ports.
   8. Creates the `Canon LBP-810-1120` queue via
      `Add-Printer -IppURL http://127.0.0.1:20631/ipp/print`.
   9. Sets it as the default printer.
   10. Prints a test page.

Install log: `%TEMP%\CanonCAPTIPP-install.log`.

Uninstall with the same file:

```powershell
.\capt_ipp_server.exe --uninstall
```

If documents are clipped at the edges, install with fitting:

```powershell
.\capt_ipp_server.exe --install --fit
```

`install-ipp-server.ps1` accepts the same options: `-FitPages`,
`-NoTestPage`, `-Port`.

The `scripts/install-ipp-server.ps1` and
`scripts/uninstall-ipp-server.ps1` scripts remain for automation and
diagnostics; a normal install does not need them.

### If the exe mode is unavailable

Use the manual steps below.

---

## 4. Manual install

### 4.1. Files and service

```powershell
New-Item -ItemType Directory -Force 'C:\Program Files\CanonCAPTIPP'
New-Item -ItemType Directory -Force 'C:\ProgramData\CanonCAPTIPP'
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\'

New-Service -Name CanonCAPTIPP `
  -BinaryPathName '"C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe" --service --port 20631 --workdir "C:\ProgramData\CanonCAPTIPP"' `
  -DisplayName 'Canon CAPT IPP Print Server (LBP-810/1120)' `
  -Description 'Local IPP bridge for Canon LBP-810/1120 CAPT printers' `
  -StartupType Automatic

Start-Service CanonCAPTIPP
```

`--worker` is not needed: the worker is embedded. To override it for
debugging, add `--worker "C:\path\capt_pwg_worker.exe"`.

### 4.2. Queue

```powershell
Add-Printer -IppURL 'http://127.0.0.1:20631/ipp/print'
```

Windows creates the queue from the IPP `printer-make-and-model` attribute:
`Canon LBP-810-1120`. The `LBP-810/1120` model string is shown in the queue
description/comment.

If a queue with that name already exists, Windows may create
`Canon LBP-810-1120 (copy 1)`. Remove old queues first:

```powershell
Get-Printer | Where-Object { $_.Name -like 'Canon LBP-810*' } |
  Remove-Printer -Confirm:$false
```

### 4.3. Default printer

```powershell
(New-Object -ComObject WScript.Network).SetDefaultPrinter('Canon LBP-810-1120')
```

---

## 5. Verification

### 5.1. Service and port

```powershell
Get-Service CanonCAPTIPP
Get-CimInstance Win32_Service -Filter "Name='CanonCAPTIPP'" | Select-Object State,PathName
Get-NetTCPConnection -LocalPort 20631 -State Listen
```

Expected:

- service `Running`, `StartType=Automatic`;
- `PathName` contains `--service --port 20631 --workdir ...` and **no**
  `--worker`;
- port `20631` listens on `127.0.0.1`.

### 5.2. IPP identity

The simplest check is to rerun `install-ipp-server.ps1`: it verifies
`printer-uuid` and prints it.

If `printer-uuid` is empty or not a UUID, Windows refuses to create the queue
with “WSD/IPP printer is not available”. That means an old or incorrect
`capt_ipp_server.exe` is installed.

### 5.3. Queue and test print

```powershell
Get-Printer -Name 'Canon LBP-810-1120'
"hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
Start-Sleep 20
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
```

Success:

- the page comes out;
- `Get-PrintJob` shows no job (it completed);
- `Get-Printer` shows `PrinterStatus=Normal`, `JobCount=0`.

### 5.4. Logs

```powershell
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 50
Get-ChildItem 'C:\ProgramData\CanonCAPTIPP' -Filter 'job-*.log' |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 3
```

`server.log` contains IPP requests, the extracted worker path, its output and
`CAPT_WORKER_*` lines.

### 5.5. CAPT status and version

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --version
```

`--status` prints `STATUS basic=... paper=... engine=... ready=...`. The IPP
`printer-state`/`printer-state-reasons` attributes are updated from it.

### 5.6. Job states

```powershell
Get-ChildItem 'C:\ProgramData\CanonCAPTIPP\jobs' -Filter '*.state' |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 5
```

`state=3` queued, `4` printing, `7` canceled, `8` failed, `9` completed.

---

## 6. Update

```powershell
Stop-Service CanonCAPTIPP
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\' -Force
Start-Service CanonCAPTIPP
```

The new worker is extracted from the new exe automatically. Old
`capt_pwg_worker_*.exe` files in `C:\ProgramData\CanonCAPTIPP` can be deleted
while the service is stopped.

Or just run the new `.\capt_ipp_server.exe --install`; it updates the service
and queue.

---

## 7. Uninstall

```powershell
.\capt_ipp_server.exe --uninstall
```

The embedded script:

- stops and deletes the `CanonCAPTIPP` service;
- removes Canon queues and WSD ports;
- removes `C:\Program Files\CanonCAPTIPP` and `C:\ProgramData\CanonCAPTIPP`.

TheLane is left untouched. To keep the files, use the PowerShell script:

```powershell
.\scripts\uninstall-ipp-server.ps1 -KeepFiles
```

---

## 8. Troubleshooting

### 8.1. `Add-Printer` fails with a WSD/IPP error

The message:

> The printer driver is not installed because the WSD or IPP printer is not
> available. Verify that the URL or UUID of the printer is correct and that
> the print service is available on the target device.

Causes and fixes:

1. **Service is not running** — `Get-Service CanonCAPTIPP`, `Start-Service`.
2. **Port is not listening** — `Get-NetTCPConnection -LocalPort 20631`.
3. **Empty `printer-uuid`** — an old exe is installed. Rebuild/download
   `v0.4.0`, where initialization also runs in service mode.
4. **Stale URL/port** — remove the old queue and WSD port:
   ```powershell
   Get-Printer | Where-Object { $_.Name -like 'Canon LBP-810*' } | Remove-Printer -Confirm:$false
   Get-PrinterPort | Where-Object { $_.Name -like 'WSD-*' } | Remove-PrinterPort
   Restart-Service Spooler
   ```
5. **Port 20631 is busy** — see 8.4.

### 8.2. Queue exists but jobs do not move

```powershell
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 80
```

Look for:

- `IPP op=2` or `op=6` — the job reached the server;
- `worker copy 1/1` — the worker started;
- `NATIVE_STREAM_COMPLETED pages=1` — the page was sent;
- `CAPT_WORKER_WAIT media-empty` — no paper;
- `MIS_PRINT` — a printer error/jam.

### 8.3. Job stays in `Printing`

This is normal while the worker waits for paper or the printer is busy.
Check the tray and indicators. After loading paper the worker continues by
itself; do not resend the job.

If it hangs without `media-empty`:

```powershell
Restart-Service CanonCAPTIPP
Restart-Service Spooler
```

### 8.4. Port 20631 is busy

```powershell
Get-NetTCPConnection -LocalPort 20631 -State Listen |
  Select-Object LocalAddress,LocalPort,OwningProcess
Get-Process -Id <OwningProcess>
```

If it is not `capt_ipp_server`, free the port or move the service:

```powershell
sc.exe config CanonCAPTIPP binPath= '"C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe" --service --port 20632 --workdir "C:\ProgramData\CanonCAPTIPP"'
Restart-Service CanonCAPTIPP
```

After changing the port, remove the old queue/port and create a queue for the
new URL.

### 8.5. `PrinterStatus=Error`

1. `Get-PrintJob` — remove the stuck job.
2. `Restart-Service Spooler`.
3. Check the event log:

   ```powershell
   Get-WinEvent -LogName 'Microsoft-Windows-PrintService/Admin' -MaxEvents 20
   ```

4. Check the printer: no paper, jam, `MIS_PRINT`.
5. Power-cycle the printer, then `Restart-Service CanonCAPTIPP`.

### 8.6. Printer outputs a black page

The server requests only `sgray_8` (8-bit). If a black page still appears,
make sure `v0.4.0` is installed and remove the old queue: it may have been
created when the server advertised `black_1`.

### 8.7. Need TheLane back

```powershell
Stop-Service CanonCAPTIPP
Set-Service CanonCAPTDriver -StartupType Automatic
Start-Service CanonCAPTDriver
```

Then create the TheLane queue (`Canon LBP-810`) with its installer. Both
services can run, but they cannot print to the same USB printer at the same
time: stop our service before using TheLane.

### 8.8. A job disappeared after a service restart

That is expected if the job was `printing`: the outcome is unknown (the page
may be partial). The server marks it `aborted` and does not reprint it to avoid
duplicates. Check `C:\ProgramData\CanonCAPTIPP\jobs\job-N.state` and
`server.log`; resend the job if needed.

### 8.9. `printer-state=5`, reason `media-empty`

This is not a server error: CAPT reports no paper. Load the tray; the worker
continues by itself if the job timeout allows it (`--job-timeout`, default
300 s). Otherwise the job becomes `aborted` and must be resent.

### 8.10. Validate a PWG without printing

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
& 'C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe' `
  --native-pwg-session-stream .\job.pwg --page-ranges 1-3 --dry-run
```

`--dry-run` decodes the PWG, applies page ranges and `--fit`, but does not
open USB.

---

## 9. Manual diagnostics

### CAPT status

```powershell
.\build\Release\getstatus_usb.exe
.\build\Release\rawstatus.exe
```

### Direct PBM print

```powershell
.\build\Release\printpbm_usb.exe .\test.pbm
```

### Console server

For debugging, run the server in console mode on a separate port:

```powershell
.\build\Release\capt_ipp_server.exe --console --port 18632 `
  --workdir "$env:TEMP\CanonCAPTIPP-test"
```

Create a test queue:

```powershell
Add-Printer -IppURL 'http://127.0.0.1:18632/ipp/print'
```

Remove the test queue and stop the console server afterwards.

---

## 10. How a job is processed

1. An application prints to `Canon LBP-810-1120`.
2. The spooler and `Microsoft IPP Class Driver` produce PWG Raster
   (`image/pwg-raster`, 8-bit sGray).
3. `capt_ipp_server.exe` accepts `Print-Job` or `Create-Job` +
   `Send-Document`, stores `job-N.pwg` and runs the worker.
4. The worker decodes PWG, converts it to 1-bit, builds SCoA, encodes CAPT v1
   and sends it over USBPRINT.
5. The server waits for each copy, updates `job-state` and
   `job-impressions-completed`.
6. On `media-empty` the worker waits; the job stays `printing`. After paper
   is loaded, printing continues.

Supported IPP operations:

- `Print-Job` (0x0002);
- `Validate-Job` (0x0004);
- `Create-Job` (0x0005);
- `Send-Document` (0x0006);
- `Cancel-Job` (0x0008);
- `Get-Job-Attributes` (0x0009);
- `Get-Jobs` (0x000A);
- `Get-Printer-Attributes` (0x000B).

---

## 11. Limitations and security

- CAPT v1: LBP-810/1120; likely 800/1210/3200, untested.
- A4/Letter, 600 dpi, 1-bit, simplex.
- `image/pwg-raster` only; XPS/PDF are not accepted directly.
- One printer per server instance.
- Binaries are unsigned. Authenticode signing and SHA-256 verification are
  required for distribution.
- The service runs as LocalSystem and listens on `127.0.0.1` only. Do not
  expose the port to the network.
- `C:\ProgramData\CanonCAPTIPP` is writable by SYSTEM and Administrators; do
  not weaken its ACL.
- Not affiliated with Canon. Use at your own risk.

---

## 12. Appendix: the legacy TheLane path

The old scripts (`patch-installer-0.0.59.ps1`, `finish-clean-install.ps1`,
`recover-queue.ps1`, `restore-and-test.ps1`) are kept for history and
recovery. They are not needed for a clean `v0.4.0` install.

If you use TheLane:

- its service is `CanonCAPTDriver`;
- its queue is usually `Canon LBP-810`;
- the TheLane worker supports only the LBP-810 and mishandles partial jobs;
- our install script disables it automatically.

For a clean install of our path, TheLane must be stopped and disabled; its
files can stay.
