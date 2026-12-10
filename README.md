# Canon-1120 — Windows 11 x64

Local IPP bridge for **Canon-1120** (CAPT v1). No TheLane, no custom INF
driver, no kernel-mode code.

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> http://127.0.0.1:20631/ipp/print
  -> capt_ipp_server.exe (CanonCAPTIPP service)
  -> CAPT v1 -> usbprint.sys
  -> Canon-1120 (USB)
```

## How it works (in simple words)

**This program is not a driver.** The driver is already built into Windows:
`Microsoft IPP Class Driver`. Our program acts as the IPP printer that this
driver talks to over localhost.

### Analogy

- **`Microsoft IPP Class Driver`** — the translator inside Windows. It turns a
  document into PWG Raster ("page pictures") and thinks it is sending them to
  a network printer.
- **`capt_ipp_server.exe`** — the "printer" at the other end. It accepts PWG,
  queues jobs and answers the driver in IPP.
- **`capt_pwg_worker.exe`** — the second translator. It converts PWG into
  **CAPT v1**, the native language of Canon-1120.
- **`usbprint.sys`** — the USB courier. This is a Microsoft driver that sends
  the finished bytes to the printer.

### What happens when you print

1. An application sends a document to the `Canon-1120` queue.
2. The Windows spooler and `Microsoft IPP Class Driver` render pages as PWG Raster.
3. The WSD/IPP port sends an HTTP request to `127.0.0.1:20631`.
4. `capt_ipp_server.exe` accepts the job, stores the PWG and queues it.
5. `capt_pwg_worker.exe` decodes PWG → 1-bit → SCoA → CAPT v1.
6. `usbprint.sys` sends CAPT commands over USB to Canon-1120.
7. The server reports `job-state=completed` to Windows after the page is sent.

### Who does what

| Component | Is it a driver? | Made by |
|---|---|---|
| `Microsoft IPP Class Driver` | Yes, printer driver | Microsoft, built into Windows |
| WSD/IPP Port Monitor | Yes, port monitor | Microsoft, built into Windows |
| `usbprint.sys` | Yes, kernel driver | Microsoft, built into Windows |
| `capt_ipp_server.exe` | No, user-mode service | This project |
| `capt_pwg_worker.exe` | No, user-mode worker | This project |
| `libcapt` | No, library | libcapt |

### Why no driver signature is needed

We do not install a kernel driver and do not replace the Canon driver. The
queue uses the **Microsoft inbox driver**, while our program is a regular
user-mode application. WHQL/driver attestation is not required here. Only a
normal **Authenticode signature** is needed if you want to remove
"Unknown publisher" from UAC.

### Why the test page lists PDFRenderFilter.dll and MSIPP-manifest

These are files of the **Microsoft IPP Class Driver**, not files of this
project. Windows prints them on the standard test page as a list of driver
files. `PDFRenderFilter.dll`, `MSIPP-manifest.ini`,
`MSIPP-pipelineconfig.xml` and `MSIPP.xml` are signed by Microsoft and live in
`DriverStore`. Our exe is not in that list because it is not a driver.

## Features

- IPP 1.1/2.0: `Print-Job`, `Validate-Job`, `Create-Job` +
  `Send-Document`, `Get-Job-Attributes`, `Get-Jobs`, `Cancel-Job`.
- Job queue: one USB printer, one job at a time.
- Copies, page ranges (`page-ranges`) and multi-document jobs.
- Durable journal: job state survives a service restart; an interrupted job is
  not blindly reprinted.
- CAPT status in `printer-state` / `printer-state-reasons`:
  `media-empty`, `media-jam`, `door-open`, `offline`.
- `--fit` fits a page into the Canon-1120 printable area.
- Diagnostics: `--status`, `--version`, worker `--dry-run`,
  `--job-timeout`, `server.log` rotation and old job/worker cleanup.

## Install

One file, `capt_ipp_server.exe`: it contains the worker, installer and
uninstaller.

```powershell
.\capt_ipp_server.exe --install
```

The exe asks for UAC, creates the `CanonCAPTIPP` service, creates the
**`Canon-1120`** queue, sets it as the default printer and prints a test page.

Install options:

```powershell
.\capt_ipp_server.exe --install --fit          # fit into the printable area
.\capt_ipp_server.exe --install --no-test-page # no test page
```

## Verify

```powershell
Get-Service CanonCAPTIPP
Get-Printer -Name 'Canon-1120'
"hello 1120" | Out-Printer -Name 'Canon-1120'
```

Diagnostics:

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --version
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 50
```

Job states:

```powershell
Get-ChildItem 'C:\ProgramData\CanonCAPTIPP\jobs' -Filter '*.state' |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 5
```

`state=3` queued, `4` printing, `7` canceled, `8` failed, `9` completed.

## Update

```powershell
Stop-Service CanonCAPTIPP
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\' -Force
Start-Service CanonCAPTIPP
```

Or run the new `.\capt_ipp_server.exe --install`.

## Uninstall

```powershell
.\capt_ipp_server.exe --uninstall
```

## Documentation

| Document | Purpose |
|---|---|
| [`docs/en/INSTALL.md`](docs/en/INSTALL.md) | Installation, verification, update, troubleshooting |
| [`docs/en/REFERENCE.md`](docs/en/REFERENCE.md) | IPP server, worker, CAPT v1, PWG |

## Build

Requires Windows x64, Visual Studio 2022/2026 Build Tools (MSVC, C++23) and
CMake ≥ 3.21.

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Output: `build\Release\capt_ipp_server.exe` (worker embedded).

Source: `canon-1120-v0.6.0-source.zip` in the Release — all code, CMake,
libcapt and documentation.

## Limitations

- Canon-1120 only (`USB\VID_04A9&PID_262B`).
- CAPT v1, A4/Letter, 600 dpi, 1-bit, simplex.
- `image/pwg-raster` only; XPS/PDF are not accepted directly.
- One printer per server instance.
- Binaries are unsigned; verify SHA-256.
- Not affiliated with Canon. Use at your own risk.

## Acknowledgments

- **Andrey Antufyev ([@darkvision77](https://github.com/darkvision77))** —
  [libcapt](https://github.com/darkvision77/libcapt), CAPT v1 and SCoA
  (BSD-2-Clause).
- **ISTO Printer Working Group (PWG)** — [PWG Raster](https://www.pwg.org/)
  specification; GitHub: [github.com/istopwg](https://github.com/istopwg).
- **Microsoft** — `Microsoft IPP Class Driver`, `usbprint.sys`, Windows SDK.

This project is licensed under **GPL-3.0-or-later** (`LICENSE`);
`libcapt` is BSD-2-Clause (`third_party/libcapt/LICENSE`). See
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
