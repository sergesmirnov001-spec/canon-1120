# Canon LBP-810/1120 on Windows 11 x64 — complete installation guide

Document revision: 2026-12-10. Repository: `sergesmirnov001-spec/canon-810-1120` (private).
Tested on: Canon LASER SHOT LBP-1120, Windows 11 x64 (10.0.22631), USB `VID_04A9&PID_262B`.

---

## 1. What this is

This is a **user-mode print bridge**, not a conventional INF driver:

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP endpoint 127.0.0.1:18631 (TheLane service)
  -> capt_pwg_worker.exe (our code)
  -> libcapt: SCoA + CAPT v1
  -> usbprint.sys
  -> Canon LBP-810/1120
```

Components:

- **TheLane Canon CAPT Driver 0.0.59** — third-party closed-source service that
  creates the IPP port/queue and receives jobs from Windows. Not included here.
- **Our `capt_pwg_worker.exe`** — replaces the closed LBP-810-only worker:
  - decodes PWG Raster from Microsoft IPP Class Driver;
  - converts 8-bit `sgray_8` to 1-bit;
  - compresses with SCoA via `libcapt`;
  - sends CAPT v1 over USBPRINT.
- **Scripts** — install, recovery, combined queue name, startup task.

Why this design: Microsoft is retiring classic v3/v4 printer drivers; the inbox
`Microsoft IPP Class Driver` requires no driver package or signing. TheLane
already provides the IPP server and Windows queue; we replace only its
LBP-810-only worker.

### Status

- LBP-1120: physical printing confirmed.
- Direct `libcapt` PBM test printed an A4 600 dpi page.
- Full IPP service path: job `state=9 blocked=0`, `PagesPrinted=1`, page printed.
- LBP-810: expected to work (CAPT v1), not separately hardware-tested.
- LBP-2900/3000/3010/3100/6000 (CAPT v2) are **not supported** — different
  protocol and Hi-SCoA; see `mounaiban/captdriver`.

---

## 2. Requirements

### Required

- Windows 11 x64, **full** installation (Print Spooler, Microsoft IPP Class
  Driver, directed IPP discovery provider must be present).
- Administrator rights.
- Canon LBP-810 or LBP-1120 connected over USB.
- `USB Printing Support` (`usbprint.sys`) device in Device Manager.
- `Spooler` service running.
- TheLane 0.0.59-r4 installer:
  - file `CanonCAPTDriver-Setup-x64.exe`;
  - SHA-256 `0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D`.
- Our `capt_pwg_worker.exe`:
  - from GitHub Release `v0.1.0`, or
  - built from source (Visual Studio Build Tools + CMake).

### Not required

- A signed Canon driver.
- Disabling driver signature enforcement.
- Node.js, internet-installed PowerShell modules, or a VC++ redistributable.
- Internet access on the target after files are downloaded.

### Hardware check

```powershell
Get-PnpDevice -PresentOnly |
  Where-Object { $_.InstanceId -like '*VID_04A9*' } |
  Select-Object Class, FriendlyName, Status, InstanceId
```

Expected: `USB\VID_04A9&PID_260A` (LBP-810) or
`USB\VID_04A9&PID_262B` (LBP-1120), `Status = OK`.

---

## 3. Pre-install checklist

1. Printer powered on, paper loaded, cover closed.
2. USB cable connected directly (no VM/USB-over-IP).
3. Device Manager shows `USB Printing Support`, no warning icon.
4. `Spooler` is `Running`.
5. Downloaded:
   - official TheLane installer;
   - our worker (release or build);
   - this repository/scripts.
6. Installer SHA-256 verified.
7. **Elevated PowerShell** open.

---

## 4. Quick start

```powershell
# 1. Spooler
Set-Service Spooler -StartupType Automatic
Start-Service Spooler

# 2. Patch installer (normal PowerShell)
cd C:\path\to\canon-810-1120
.\scripts\patch-installer-0.0.59.ps1 `
  -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe

# 3. Run CanonCAPTDriver-Setup-x64.patched.exe AS ADMINISTRATOR.
#    Expected: it fails at "Missing provider return code" after creating the queue.

# 4. Elevated PowerShell:
.\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe

# 5. Test
"hello" | Out-Printer -Name 'Canon LBP-810-1120'
```

---

## 5. Detailed installation

### 5.1. Enable the spooler

On clean Windows 11 the spooler is normally enabled. If an image/optimizer
disabled it:

```powershell
Set-Service Spooler -StartupType Automatic
Start-Service Spooler
Get-Service Spooler
```

It must be `Running`. Otherwise the installer fails with:

```
Windows Spooler not running
```

### 5.2. Verify USBPRINT

```powershell
Get-PnpDevice -PresentOnly |
  Where-Object { $_.InstanceId -like '*VID_04A9*' } |
  Format-List Class, FriendlyName, Status, InstanceId
```

If absent:

- check cable/port;
- `USB Printing Support` should bind automatically (USB class 07);
- do not install WinUSB/libusb for this device — `usbprint.sys` is required.

### 5.3. Download the TheLane installer

```powershell
$url = 'https://github.com/TheLane/Canon-LBP-810-Windows-10-11-x64-Driver/releases/download/v0.0.59-r4/CanonCAPTDriver-Setup-x64.exe'
Invoke-WebRequest $url -OutFile "$env:USERPROFILE\Downloads\CanonCAPTDriver-Setup-x64.exe"
Get-FileHash "$env:USERPROFILE\Downloads\CanonCAPTDriver-Setup-x64.exe" -Algorithm SHA256
```

Expected hash:

```
0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D
```

If it differs, this is another version; the patch script will refuse to run.

### 5.4. Patch the installer

Installer 0.0.59 crashes on a clean machine in `AssertNoLegacyTask()`:
`Schedule.Service.GetFolder("\")` / `GetTask("CanonCAPTDriver-Queue")` returns
`0x80070002`; .NET Dynamic COM throws `FileNotFoundException`, while the code
catches only `COMException`. Preflight aborts.

Fix: replace the 5-byte `AssertNoLegacyTask()` call with `nop`.

```powershell
cd C:\path\to\canon-810-1120
.\scripts\patch-installer-0.0.59.ps1 `
  -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe
```

The script:

- verifies SHA-256;
- checks bytes at offset `0xBD4` (`28 59 00 00 06`);
- replaces them with `00 00 00 00 00`;
- writes `CanonCAPTDriver-Setup-x64.patched.exe`.

The original file is not modified.

### 5.5. Run the patched installer

Run **as administrator**:

```
CanonCAPTDriver-Setup-x64.patched.exe
```

Confirm installation.

Expected sequence on Windows 11:

1. `Verify embedded package` — OK.
2. `Windows inbox IPP provider preflight` — OK.
3. `Register/reuse Microsoft IPP Class Driver` — usually OK.
4. `Create protected code directories` — OK.
5. `Extract verified package` — OK.
6. `Create virtual-account SCM service` — OK.
7. `Start offline discovery service` — OK.
8. `Create directed IPP printer` — **FAIL**:

   ```
   Missing provider return code
   ```

   This is a Windows 11 `MSFT_Printer.AddByAdaptivePort` bug: the queue is
   created, but WMI does not return `ReturnValue`.

9. `Guarded rollback` may fail with `Unknown queue may have been created;
   preserve state`. Service/queue remain.

**Do not run the installer again** over a partial installation.

Check state:

```powershell
Get-Service CanonCAPTDriver
Get-Printer
Test-Path 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe'
Test-Path 'C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe'
```

Typical result: service `Stopped` or running with `--cpp-offline-acceptance`,
queue `Canon LBP-810` exists.

If the installer failed earlier and there is no service/binary, see
“Installer did not create the service” in Troubleshooting.

### 5.6. Obtain the worker

Option A — release:

```
https://github.com/sergesmirnov001-spec/canon-810-1120/releases/tag/v0.1.0
```

Download `capt_pwg_worker.exe`.

Option B — build:

```powershell
cd C:\path\to\canon-810-1120
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target capt_pwg_worker
```

Output: `build\Release\capt_pwg_worker.exe`.

### 5.7. Finish installation

In elevated PowerShell:

```powershell
cd C:\path\to\canon-810-1120
.\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe
```

If the release worker is in the current directory:

```powershell
.\scripts\finish-clean-install.ps1 -WorkerPath .\capt_pwg_worker.exe
```

What the script does:

1. Stops the service.
2. Backs up `capt_queue_service.exe.lbp810-orig` (if absent).
3. If `Canon LBP-810` queue is missing:
   - temporarily sets service path to `--cpp-offline-acceptance`;
   - starts it through SCM;
   - waits for `127.0.0.1:18631`;
   - creates the queue via `Add-Printer -IppURL`;
   - stops the service.
4. Copies our worker to `capt_usb_worker.exe`.
5. Writes `migration.json` (if missing).
6. Sets `--cpp-native-acceptance`, `Automatic`, starts the service.
7. Verifies listener and checks `host.log` for `SCM_FAILED`.
8. Creates combined queue `Canon LBP-810-1120` and startup task
   `CanonCAPT-CombinedName` (unless `-SkipCombinedName`).

If the combined queue is not wanted:

```powershell
.\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe -SkipCombinedName
```

The queue remains `Canon LBP-810`.

### 5.8. Combined name and reboot

The TheLane service expects the queue name `Canon LBP-810` at startup. Leaving
the queue as `Canon LBP-810-1120` causes `CAPT IPP route not verified` on the
next service start.

`finish-clean-install.ps1` (and `finalize-combined-name.ps1`) register task
`CanonCAPT-CombinedName`, which at boot:

1. waits for the spooler;
2. stops the service;
3. renames `Canon LBP-810-1120` → `Canon LBP-810`;
4. starts the service;
5. waits for the listener;
6. renames `Canon LBP-810` → `Canon LBP-810-1120`;
7. sets the queue as default.

The task runs as SYSTEM at startup with a 20-second delay. Log:

```
C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log
```

Check:

```powershell
Get-ScheduledTask -TaskName 'CanonCAPT-CombinedName'
```

### 5.9. Test print

```powershell
"Canon LBP-810/1120 test $(Get-Date -Format o)" |
  Out-Printer -Name 'Canon LBP-810-1120'
```

Check:

```powershell
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
Get-Printer -Name 'Canon LBP-810-1120'
```

Without paper, the worker logs `CAPT_WORKER_WAIT media-empty` and waits up to
5 minutes. Load a sheet.

The spooler may show:

```
JobStatus : Error, Printing, Retained
PagesPrinted : 1
TotalPages : 0
```

The page still prints; this is a cosmetic IPP/spooler issue. Remove the job:

```powershell
Get-PrintJob -PrinterName 'Canon LBP-810-1120' | Remove-PrintJob
```

If it hangs in `Deleting`:

```powershell
Restart-Service Spooler
```

### 5.10. Post-reboot check

1. Reboot Windows.
2. Check:

   ```powershell
   Get-Service CanonCAPTDriver
   Get-Printer
   Get-ScheduledTask -TaskName 'CanonCAPT-CombinedName'
   ```

3. Print a test page.

If the service did not start, inspect `host.log` and `startup-swap.log`.

---

## 6. Manual installation without `finish-clean-install.ps1`

Elevated PowerShell:

```powershell
$service = 'CanonCAPTDriver'
$exe = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe'
$worker = 'C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe'

# 0. Backup
Copy-Item $exe "$exe.lbp810-orig" -ErrorAction SilentlyContinue

# 1. If the queue is missing — offline mode
Stop-Service $service -Force
$cim = Get-CimInstance Win32_Service -Filter "Name='$service'"
Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{
  PathName = '"' + $exe + '" --cpp-offline-acceptance'
}
Start-Service $service
Start-Sleep 4
Add-Printer -IppURL 'http://127.0.0.1:18631/ipp/print'
Stop-Service $service -Force

# 2. Worker
Copy-Item 'C:\path\to\capt_pwg_worker.exe' $worker -Force

# 3. Native
$cim = Get-CimInstance Win32_Service -Filter "Name='$service'"
Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{
  PathName = '"' + $exe + '" --cpp-native-acceptance'
}
Set-Service $service -StartupType Automatic
Start-Service $service
```

Check:

```powershell
Get-NetTCPConnection -LocalPort 18631 -State Listen
Get-Service CanonCAPTDriver
```

---

## 7. Diagnostics

### 7.1. Log locations

| What | Path |
|---|---|
| Installer | `C:\ProgramData\CanonCAPTSetup-<guid>\setup.log` |
| Service startup | `C:\ProgramData\CanonCAPTDriver\acceptance\run-<pid>-<id>\host.log` |
| Queue/jobs | `C:\ProgramData\CanonCAPTDriver\acceptance\native-queue-v2\*.journal` |
| Startup task | `C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log` |

Successful `host.log`:

```
SCM_CPP_PHYSICAL_CANDIDATE
SCM_RUNNING_CPP; listener=127.0.0.1:18631; pid=...
CPP_QUEUE_FINAL id=... state=9 blocked=0
```

`state=9 blocked=0` — completed. `state=8 blocked=1` — problem (paper, jam,
print error).

### 7.2. IPP check

A `Get-Printer-Attributes` request to `127.0.0.1:18631` (see
`docs/en/REFERENCE.md`) should return `printer-name`, `image/pwg-raster`,
`pwg-raster-document-type-supported = black_1, sgray_8`.

### 7.3. CAPT/USB check

```powershell
# direct status (do not run while printing)
.\build\Release\getstatus_usb.exe `
  '\\?\USB#VID_04A9&PID_262B#015A03qO#{28d78fad-5a12-11d1-ae5b-0000f803a8c2}'
```

Expected: `CAPT_EXT_STATUS received`, `ready=1`, `paper=0x80` with paper.
`engine=0x200` — `NO_PRINT_PAPER`.

---

## 8. Troubleshooting

| Error | Cause | Fix |
|---|---|---|
| `Windows Spooler not running` | Spooler disabled | `Set-Service Spooler -StartupType Automatic; Start-Service Spooler` |
| `FileNotFoundException` in `AssertNoLegacyTask` | Installer bug | Apply `patch-installer-0.0.59.ps1` |
| `Missing provider return code` | Windows 11 `AddByAdaptivePort` bug | Continue with `finish-clean-install.ps1` |
| `CAPT IPP route not verified` | Queue is not `Canon LBP-810` at service start | Do not rename manually; use startup task / restore 810 |
| `Offline IPP endpoint did not start` | Service was run as a plain process | Offline mode only via SCM (script does this) |
| `The specified port does not exist` | `Add-Printer` without a port | Use `Add-Printer -IppURL` or offline service first |
| Job `Error, Printing, Retained`, `PagesPrinted=1` | Spooler did not get TotalPages | Remove job; `Restart-Service Spooler` |
| `NO_PRINT_PAPER` / long wait | No paper | Load paper; worker resumes |
| `LBP810 not found` in old worker | TheLane worker looks for PID 260A | Replace with our `capt_pwg_worker.exe` |
| `unexpected LBP-810 info; no reserve` | TheLane worker does not support 1120 | Use our libcapt worker |
| Service does not start after reboot | Startup task did not run | Check task, `startup-swap.log`, run task manually |
| `Access denied` in `Add-Printer`/`Add-PrinterPort` | Administrator required | Elevate PowerShell |

### Installer did not create the service

If `capt_queue_service.exe`/service is missing, `finish-clean-install.ps1` cannot
finish. Check `setup.log`. Likely causes:

- trimmed Windows without IPP components;
- installer failed at `Register/reuse Microsoft IPP Class Driver`;
- previous partial installation.

Actions:

1. Reboot.
2. Ensure the spooler is running.
3. Run the patched installer again.
4. If it still fails before service creation, collect `setup.log`; you may need
   to register `Microsoft IPP Class Driver` manually
   (`Add-PrinterDriver -Name "Microsoft IPP Class Driver"`) or use full Windows.

### Service runs but jobs do not arrive

```powershell
Get-NetTCPConnection -LocalPort 18631 -State Listen
Get-Printer
Get-PrintJob
Get-Content (Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance\run-*\host.log' |
  Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
```

If there is no new `.journal` in `native-queue-v2`, the job did not reach the
service (port/queue/name). If the journal exists but is `uncertain`, the worker
or printer failed.

---

## 9. Update

1. Build/download a new `capt_pwg_worker.exe`.
2. Elevated:

   ```powershell
   .\scripts\install-worker.ps1 -WorkerPath .\capt_pwg_worker.exe
   ```

3. Print a test page.
4. Do not touch the queue/startup task.

---

## 10. Uninstall

```powershell
# elevated
Unregister-ScheduledTask -TaskName 'CanonCAPT-CombinedName' -Confirm:$false
Stop-Service CanonCAPTDriver -Force
Get-Printer | Where-Object { $_.Name -like '*LBP-810*' } |
  ForEach-Object { Remove-Printer -Name $_.Name -Confirm:$false }
sc.exe delete CanonCAPTDriver
Remove-Item 'C:\Program Files\CanonCAPTDriver' -Recurse -Force
Remove-Item 'C:\ProgramData\CanonCAPTDriver' -Recurse -Force
Restart-Service Spooler
```

`Microsoft IPP Class Driver` is inbox and is not removed.

---

## 11. Security

- TheLane installer and our worker are **unsigned**.
- SmartScreen may warn; verify SHA-256.
- No classic driver is installed, so driver signing is not needed.
- For distribution, sign `capt_pwg_worker.exe` and scripts with Authenticode.
- The IPP service listens on `127.0.0.1` only; do not expose port 18631.
- Do not disable UAC/driver signature checks to install.

---

## 12. Limitations

- CAPT v1 only: LBP-810/1120 (and likely 800/1210/3200).
- A4/Letter, 600 dpi, 1-bit, simplex.
- No scanning or rich toner UI (basic job states only).
- No automatic updates.
- Depends on the closed-source TheLane IPP layer.
- Combined name `Canon LBP-810-1120` requires the startup task; Windows printer
  names cannot contain `/`, so a hyphen is used.

---

## 13. Repository files

| File | Purpose |
|---|---|
| `src/capt_pwg_worker.cpp` | Main worker |
| `src/UsbPrintStreambuf.hpp` | USBPRINT transport |
| `src/printpbm_usb.cpp` | Direct PBM test |
| `src/getstatus_usb.cpp` | CAPT status |
| `src/pwgdecode.cpp` | PWG → PBM |
| `src/rawstatus.cpp`, `src/rawseq.cpp` | Low-level probes |
| `scripts/patch-installer-0.0.59.ps1` | Installer patch |
| `scripts/finish-clean-install.ps1` | Finish clean install |
| `scripts/finalize-combined-name.ps1` | Combined name + startup task |
| `scripts/recover-queue.ps1` | Queue recovery |
| `scripts/restore-and-test.ps1` | Restore 810 + test + rename |
| `scripts/patch-service-name.ps1` | Service queue-name patch |
| `docs/en/REFERENCE.md` | Protocol, PWG, CAPT internals |

---

## 14. Links

- Repository: `https://github.com/sergesmirnov001-spec/canon-810-1120`
- Worker release: `https://github.com/sergesmirnov001-spec/canon-810-1120/releases/tag/v0.1.0`
- TheLane installer: `https://github.com/TheLane/Canon-LBP-810-Windows-10-11-x64-Driver`
- libcapt: `https://github.com/darkvision77/libcapt`
- mounaiban/captdriver (CAPT v2): `https://github.com/mounaiban/captdriver`
