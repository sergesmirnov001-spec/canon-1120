# Canon LBP-810/1120 — technical reference

This document describes the internals of the bridge: our IPP server, worker,
CAPT v1, USBPRINT, PWG Raster and libcapt. The installation guide is
`docs/en/INSTALL.md`.

---

## 1. Components

| Component | Role |
|---|---|
| Windows Spooler + Microsoft IPP Class Driver | Renders the page to PWG Raster and sends IPP |
| `capt_ipp_server.exe` | IPP 1.1/2.0 server on `127.0.0.1:20631`, job queue, `CanonCAPTIPP` service |
| embedded worker | PWG → 1-bit → SCoA → CAPT v1, USBPRINT |
| `libcapt` | CAPT v1 + SCoA |
| `usbprint.sys` | USB printer class driver |

Job flow:

```
spooler -> IPP Print-Job / Create-Job+Send-Document
        -> job-N.pwg -> embedded worker --native-pwg-session-stream
        -> USBPRINT -> CAPT commands -> printer
```

The `CanonCAPTIPP` service runs the worker as:

```
C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe ^
  --native-pwg-session-stream "C:\ProgramData\CanonCAPTIPP\job-N.pwg"
```

The worker is embedded in `capt_ipp_server.exe` as an `RCDATA` resource and
extracted at startup. A separate `capt_pwg_worker.exe` can be supplied via
`--worker` for development.

### 1.1. Service and parameters

| Parameter | Value |
|---|---|
| Service name | `CanonCAPTIPP` |
| Account | `LocalSystem` |
| Start mode | `Automatic` |
| Default port | `20631` |
| IPP URL | `http://127.0.0.1:20631/ipp/print` |
| Work directory | `C:\ProgramData\CanonCAPTIPP` |
| Binary | `C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe` |
| Queue | `Canon LBP-810-1120` |

CLI:

```
capt_ipp_server.exe --service  --port 20631 --workdir C:\ProgramData\CanonCAPTIPP
capt_ipp_server.exe --console  --port 20631 --workdir <temp>
```

Flags:

- `--service` — run through SCM (`StartServiceCtrlDispatcher`);
- `--console` — run as a normal process;
- `--install` — install the service and queue (self-elevates through UAC);
- `--install --fit` — install with printable-area fitting;
- `--install --no-test-page` — install without a test page;
- `--uninstall` — remove the service, queue and files;
- `--port <n>` — port (default 20631);
- `--worker <path>` — external worker instead of the embedded one;
- `--workdir <path>` — directory for `job-N.pwg`, logs and the extracted worker;
- `--printer-name <name>` — IPP `printer-name`;
- `--fit` — fit pages into the LBP-1120 printable area;
- `--job-timeout <sec>` — how long to wait for a job before replying
  (default 300);
- `--status` — read CAPT/USB status and exit;
- `--version`, `--help` — version/help.

Internal `--install-elevated` / `--uninstall-elevated` flags are used for the
administrator relaunch.

---

## 2. Hardware and USB

| Parameter | Value |
|---|---|
| LBP-810 USB | `VID_04A9&PID_260A` |
| LBP-1120 USB | `VID_04A9&PID_262B` |
| USBPRINT GUID | `{28d78fad-5a12-11d1-ae5b-0000f803a8c2}` |
| LBP-1120 IEEE-1284 | `MFG=; MDL=LASER SHOT LBP-1120; CMD=CAPT` |
| LBP-1120 CAPT info | `device-id=221 (0xDD)`, `block-size=32767`, `buffers=16` |

Device path:

```
\\?\USB#VID_04A9&PID_262B#<instance>#{28d78fad-5a12-11d1-ae5b-0000f803a8c2}
```

`UsbPrintStreambuf` enumerates the interface through SetupAPI, so the
instance ID may change after a reconnect.

---

## 3. CAPT v1

### 3.1. Command format

All numbers are little-endian. A command:

```c
struct capt_packet {
    uint16_t opcode;   // 0xA0A0, 0xA1A1, ...
    uint16_t size;     // total size, including the 4-byte header
    uint8_t  payload[size - 4];
};
```

Example: `A0 A0 04 00` — status, no payload.

The printer reply uses the same format. Replies can be longer than 6 bytes;
USBPRINT returns a 6-byte prefix first, then the remaining `size-6` bytes.

Some commands have no reply; do not wait for one after them. Some replies may
use a BCD size (firmware bug).

### 3.2. Common commands

| Bytes | Meaning |
|---|---|
| `A0 A0 04 00` | extended status |
| `A1 A1 04 00` | printer info |
| `A0 A2 04 00` | reserve / job begin |
| `A2 E0 04 00` | clear error |
| `A4 E0 04 00` | discard data |
| `A3 E0 04 00` | clear misprint |
| `A1 E0 04 00` | reset engine |
| `A5 E0 0C 00 EE DB EA AD 00 00 00 00` | go online (magic `0xAD EADBEE` + page) |
| `A0 D0 26 00 ...34 bytes...` | page parameters |
| `A0 C0 ...` | video data (SCoA) |
| `A2 D0 04 00` | end page |
| `A6 E0 04 00` | go offline |
| `A9 E0 04 00` | release unit |

Exact sequences are in `libcapt::BasicCaptPrinter` and the `printpbm` example.

### 3.3. Status

`ExtendedStatus` (libcapt): `Basic`, `Aux`, `Controller`, `Engine`,
`PaperAvailableBits`, counters `Start/Printing/Shipped/Printed`.

Main `Basic` bits:

- `0x02 NOT_READY`
- `0x04 CMD_BUSY`
- `0x08 IM_DATA_BUSY`
- `0x10 OFFLINE`
- `0x40 UNIT_FREE`
- `0x80 ERROR_BIT`

`Engine`:

- `0x4000 DOOR_OPEN`
- `0x2000 NO_CARTRIDGE`
- `0x1000 WAITING`
- `0x0400 TEST_PRINTING`
- `0x0200 NO_PRINT_PAPER`
- `0x0100 JAM`
- `0x0004 CLEANING`
- `0x0002 SERVICE_CALL`

`Ready()` = `!(Basic & NOT_READY)`.
`Online()` = `!(Basic & OFFLINE)`.
`IsPrinting()` — aux paper delivery/safe timer, online + counters, cleaning.

### 3.4. USBPRINT

`UsbPrintStreambuf`:

1. `SetupDiGetClassDevsW(GUID_DEVINTERFACE_USBPRINT)`.
2. `CreateFileW(..., GENERIC_READ|GENERIC_WRITE, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED)`.
3. `IOCTL_USBPRINT_GET_PROTOCOL`; if not 2 — `IOCTL_USBPRINT_SET_PROTOCOL` = 2 (BIDI).
4. `drainPending()` — read and discard pending packets (important after
   previous commands).
5. Read: 6-byte prefix, parse `size`, read `size-6`.
6. Write: the whole command; `Sleep(10)` after writing.
7. Overlapped I/O with 10 s timeouts; `CancelIoEx` on timeout.

`libcapt` uses `std::iostream`; `UsbPrintStreambuf` implements
`xsgetn`/`underflow`/`sync` over USBPRINT.

---

## 4. PWG Raster from Windows

The file starts with `RaS2` (4 bytes), then a 1796-byte **big-endian** header,
then rows.

Header fields (offset from the start of the header):

| Offset | Field |
|---|---|
| 276 | HWResolution[0] |
| 280 | HWResolution[1] |
| 352 | PageSize[0] (points) |
| 356 | PageSize[1] |
| 372 | cupsWidth |
| 376 | cupsHeight |
| 380 | cupsMediaType |
| 384 | cupsBitsPerColor |
| 388 | cupsBitsPerPixel |
| 392 | cupsBytesPerLine |
| 396 | cupsColorOrder |
| 400 | cupsColorSpace |
| 404 | cupsCompression |

Example from a real LBP-1120 job (text):

```
width=4960 height=7015 bpp=8 bytesPerLine=4960
colorSpace=18 (sgray_8) compression=0 dpi=600x600
```

### 4.1. Row encoding

- 1 byte `repeat` — the row repeats `repeat+1` times.
- Then **reversed PackBits** (important: not standard):
  - `code < 128`: repeat the next byte `code+1` times;
  - `code > 128`: copy the next `257-code` bytes;
  - `code == 128`: no-op.
- Exactly `cupsBytesPerLine` bytes per row.

The `compression` field may be 0, but the data is still PackBits; do not rely
on it. Standard PackBits (literal for `<128`) does not work on these files.

### 4.2. Conversion to 1-bit

`capt_pwg_worker` for 8-bit grayscale:

```
bit = (pixel < 128) ? 1 : 0;  // 1 = black
```

MSB-first, `width/8` bytes per row. For 1-bit input the row is copied as-is.

### 4.3. PageParams

For A4 600 dpi:

```
PaperSize      = 0x09
TonerDensity   = 0x3f
Mode           = 0
Resolution     = RES_600 (0x11)
SmoothEnable   = true
TonerSaving    = false
MarginLeft     = 1
MarginTop      = 1
ImageLineSize  = width / 8      (620 for 4960)
ImageLines     = height         (7015)
PaperWidth     = 4960
PaperHeight    = 7014
```

`ImageLines` may be 7015 and `PaperHeight` 7014; the printer clips to the
printable area. libcapt does not validate these fields, unlike the closed
worker.

---

## 5. libcapt

Used parts:

- `BasicCaptPrinter` — `GetStatus`, `GetPrinterInfo`, `ReserveUnit`,
  `ClearError`, `GoOnline`, `WriteVideoData`, `WaitPrintEnd`,
  `GoOffline`, `ReleaseUnit`.
- `Compression::ScoaStreambuf` — SCoA compressor (raw 1-bit → SCoA).
- `Utility::BufferedPage` — compressed page buffer (allows retry/seek).
- `Protocol::*` — CAPT commands.

`WriteVideoData`:

1. `IC_BEGIN_PAGE` (`A0 D0` + params).
2. `IC_BEGIN_DATA` (`A1 D0`).
3. `IC_VIDEO_DATA` blocks (`A0 C0` + SCoA).
4. `IC_END_PAGE` (`A2 D0`).

Before this the worker calls `ReserveUnit`, `ClearError`, `GoOnline`.

In `Core/Internal/Integer.hpp`, `T value{}` replaced an uninitialized
variable: a short read otherwise caused UB and “random” opcodes (`0xF670`,
`0xF950`).

---

## 6. IPP server

`src/capt_ipp_server.cpp` — a Winsock server, one thread per connection.

### 6.1. HTTP

- accepts `POST` only;
- reads `Content-Length` or `Transfer-Encoding: chunked`;
- answers `Expect: 100-continue`;
- body limit — 200 MB;
- response: `HTTP/1.1 200 OK`, `Content-Type: application/ipp`,
  `Connection: close`.

### 6.2. IPP operations

| Code | Operation | Behaviour |
|---|---|---|
| `0x0002` | `Print-Job` | Stores the document, runs the worker, waits |
| `0x0004` | `Validate-Job` | Validates format and parameters |
| `0x0005` | `Create-Job` | Creates a job, state=3 (pending) |
| `0x0006` | `Send-Document` | Stores PWG, runs the worker, state=9/8 |
| `0x0008` | `Cancel-Job` | state=7, reason `job-canceled-by-user` |
| `0x0009` | `Get-Job-Attributes` | Returns state, pages, copies |
| `0x000A` | `Get-Jobs` | Job list |
| `0x000B` | `Get-Printer-Attributes` | Capabilities and identity |

`Send-Document` uses `job.copies` stored by `Create-Job`. `Print-Job` takes
`copies` from the request (1..99).

One worker pass runs per copy; `job-impressions` and
`job-impressions-completed` are updated after each copy.

### 6.3. Printer attributes

Key `Get-Printer-Attributes` attributes:

| Attribute | Value |
|---|---|
| `printer-name` | `Canon LBP-810-1120 IPP` |
| `printer-info` | `Canon LBP-810/1120 CAPT IPP` |
| `printer-make-and-model` | `Canon LBP-810-1120` |
| `printer-location` | `Local USB via CAPT IPP, port 20631` |
| `printer-device-id` | `MFG:Canon;MDL:LBP-1120;CMD:CAPT;SN:CAPTIPP-20631;` |
| `printer-uuid` | `urn:uuid:<hash>` |
| `document-format-supported` | `image/pwg-raster` |
| `pwg-raster-document-type-supported` | `sgray_8` |
| `pwg-raster-document-resolution-supported` | `600x600` |
| `color-supported` | `false` |
| `copies-default` | `1` |

Windows creates the queue from `printer-make-and-model`; hence the queue is
named `Canon LBP-810-1120`. `LBP-810/1120` stays in `printer-info`/the
description.

`printer-uuid` is derived from `std::hash` of
`"CanonLBP8101120" + port`. It is stable for a given port and build. An empty
UUID causes the Windows “WSD/IPP printer is not available” error.

### 6.4. Job states

| State | Meaning |
|---|---|
| 3 | pending |
| 4 | processing |
| 7 | canceled |
| 8 | aborted |
| 9 | completed |

`job-state-reasons`:

- `job-queued`;
- `job-printing`;
- `job-completed-successfully`;
- `job-stopped`;
- `job-canceled-by-user`.

### 6.5. Service mode

`wmain` initializes `g_workDir`, `g_workerPath` and `g_uuid` **before**
calling `StartServiceCtrlDispatcherW`. This matters: if initialization is
after the service branch, the service returns an empty `printer-uuid` and
`Add-Printer -IppURL` fails. The bug was found and fixed in `v0.2.0`.

`serviceMain`:

1. `RegisterServiceCtrlHandlerExW`.
2. `SERVICE_START_PENDING` → `SERVICE_RUNNING`.
3. `runServer()`.
4. `SERVICE_STOPPED`.

Stop: `SERVICE_CONTROL_STOP` → `g_stop=true` + `g_stopEvent`.

### 6.6. Worker inside the exe

At build time the worker is copied to `capt_pwg_worker_embed.exe` and linked
into the server as an `RCDATA` resource (id 101). At startup the server:

1. Finds the resource.
2. Computes an FNV-1a hash.
3. Extracts it to `capt_pwg_worker_<hash>.exe` (if absent).
4. Runs it directly via `CreateProcessW` with inheritable stdout/stderr
   redirected to `job-N.pwg.log`.
5. Removes old `capt_pwg_worker_*.exe` files.

The hash in the filename avoids a conflict with a running worker during an
update.

Resources 102 and 103 contain the install and uninstall PowerShell scripts.
`--install` extracts the script to `%TEMP%\CanonCAPTIPP`, relaunches itself
elevated if needed and runs the script with the current exe as `-ServerPath`.
`--uninstall` does the same with the uninstall script.

### 6.7. Queue, journal and page ranges

- **One print lane**: all jobs go through `printWorkerLoop`; only one worker
  uses USB at a time. `g_usbMutex` protects print/status inside the process;
  the named `Global\CanonCAPTUSB` mutex protects across our worker instances.
- **Durable state**: every job writes `jobs\job-<id>.state` (id, state,
  copies, pages, bytes, last, enqueued, ranges, doc) atomically via
  `.tmp` + rename.
- **Recovery**: on startup `state=4` is marked `aborted` (`job-stopped`)
  because the print outcome is unknown; it is not reprinted. `state=3` with
  `last=1` and documents is re-enqueued.
- **Multi-document**: `Create-Job` + multiple `Send-Document`;
  `last-document=true` starts the job. An empty final `Send-Document` is
  accepted when documents already exist.
- **Page ranges**: `rangeOfInteger` and textual `1-3,5` are normalized to a
  string and passed to the worker. If the PWG already contains only the
  selected pages (page number beyond the decoded count), the worker prints
  all pages instead of none.
- **Job timeout**: `Print-Job` and the final `Send-Document` wait for
  completion up to `--job-timeout` (default 300 s) so Windows receives the
  correct `job-state`; then the current state is returned.
- **Status**: a background thread every 10 s (when idle) runs
  `worker --status` and updates `printer-state`/`printer-state-reasons`.
- **Cleanup**: completed `jobs\*.state` older than 7 days are removed;
  `server.log` rotates after 5 MB.

---

## 7. Worker

CLI:

```
capt_pwg_worker.exe --native-pwg-session-stream <file.pwg>
                   [--page-ranges 1-3,5] [--fit] [--dry-run]
capt_pwg_worker.exe --status
```

- `--page-ranges` — print only the selected pages;
- `--fit` — fit into the printable area 4736×6778 (origin 112/120);
- `--dry-run` — decode/select/fit but do not open USB;
- `--status` — read CAPT status and exit.

USB access is serialized by the named `Global\CanonCAPTUSB` mutex (with a
`Local\` fallback), so two of our workers do not read status at the same time.

Flow:

1. Read PWG, parse pages.
2. Decode rows, build a 1-bit bitmap.
3. Find the LBP-1120 USBPRINT interface.
4. Open `UsbPrintStreambuf` (drain, protocol 2).
5. `GetStatus`, `GetPrinterInfo`.
6. Wait for readiness:
   - `NO_PRINT_PAPER` → `CAPT_WORKER_WAIT media-empty`;
   - `JAM` → `media-jam`;
   - `DOOR_OPEN` → `door-open`;
   - other not ready → `none`.
7. `ReserveUnit`, `ClearError`, `GoOnline`.
8. For each page:
   - `NATIVE_STREAM_PAGE_BEGIN <n>`;
   - `CAPT_WORKER_PROGRESS 1`;
   - `WriteVideoData` (SCoA);
   - `CAPT_WORKER_PROGRESS 2`;
   - `WaitPrintEnd`;
   - `NATIVE_STREAM_PAGE_CONFIRMED <n>`.
9. `GoOffline`, `ReleaseUnit`.
10. `NATIVE_STREAM_COMPLETED pages=N`.

Exit codes: 0 success; 2 usage; 3 PWG open; 4 decode; 5 no USBPRINT; 6 print
failure.

The server reads the worker stdout, writes it to `server.log` and completes
the job only after `NATIVE_STREAM_COMPLETED`.

### 7.1. Waiting for paper

If `GetStatus` returns `NO_PRINT_PAPER`, the worker does not fail or finish
the job: it sleeps and retries until paper appears. This allows refilling the
tray and getting the page without resending the job.

### 7.2. `MIS_PRINT`

Before printing the worker calls `ClearError`/`ClearMisprint` and waits for
`UNIT_FREE`. If the error does not clear, the job fails; check the printer
and power-cycle it.

---

## 8. Windows queue and WSD/IPP port

`Add-Printer -IppURL http://127.0.0.1:20631/ipp/print` creates:

- a `WSD-<guid>` port with the `WSD Port Monitor`;
- a queue with the `Microsoft IPP Class Driver`;
- a port key:
  `HKLM\SYSTEM\CurrentControlSet\Control\Print\Monitors\WSD Port\Ports\WSD-<guid>`
  with `Printer UUID`, `Install Protocol`, `IPP PortId`;
- a queue key:
  `HKLM\SYSTEM\CurrentControlSet\Control\Print\Printers\Canon LBP-810-1120`.

Pitfalls:

- the queue name comes from `printer-make-and-model`;
- `Add-Printer` does not reuse an old WSD port with a different URL;
- on “WSD/IPP printer is not available”, check the service, the port and
  `printer-uuid`;
- after removing a queue, remove its WSD port too, otherwise conflicts are
  possible;
- renaming a queue on the same WSD port can break dispatch (verified with
  TheLane); recreate the queue instead.

---

## 9. Verified results

- Direct `printpbm_usb` on LBP-1120: the “ARM Cortex M0” page printed.
- IPP queue `Canon LBP-810-1120`: created, `PrinterStatus=Normal`.
- Text page through IPP: printed.
- `job-state=completed`, `PagesPrinted=1`, `TotalPages` updated.
- Real PWG job: `width=4960 height=7015 bpp=8 bpl=4960 cs=18 comp=0`.
- Reversed PackBits decode: 7015 rows, file fully consumed.
- Single exe: the service without `--worker` extracts
  `capt_pwg_worker_<hash>.exe`, hash matches `capt_pwg_worker.exe`.
- Service on 20631: test page “CANON 20631 SERVICE TEST” printed.

---

## 10. Build

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Requirements: MSVC C++23, CMake ≥ 3.21. `third_party/libcapt` — BSD-2.
Our code — MIT.

Outputs:

- `capt_ipp_server.exe` — one self-contained exe (worker inside);
- `capt_pwg_worker.exe` — external worker for development;
- `printpbm_usb.exe`, `getstatus_usb.exe`, `pwgdecode.exe`,
  `rawstatus.exe`, `rawseq.exe`, `worker_logger.exe` — diagnostics.

Server build:

1. `capt_pwg_worker` is built first.
2. `capt_pwg_worker_embed.exe` is copied to the build directory.
3. `capt_ipp_server.rc` is generated with resources `101` (worker),
   `102` (install script) and `103` (uninstall script).
4. `capt_ipp_server` is compiled and linked with `ws2_32`.

---

## 11. Limitations and security

- CAPT v1, 600 dpi, A4/Letter, 1-bit, simplex.
- No scanning or advanced toner status.
- `image/pwg-raster` only; XPS/PDF are not accepted directly.
- One printer per server instance.
- TheLane installer/service are closed source and not included.
- Everything is unsigned; verify SHA-256; Authenticode signing is recommended.
- IPP listens on loopback only (`127.0.0.1`).
- The service runs as LocalSystem; do not weaken the ACL on
  `C:\ProgramData\CanonCAPTIPP`.

---

## 12. TheLane: historical notes

- Service name: `CanonCAPTDriver`.
- Binary: `C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe`.
- Port: `http://127.0.0.1:18631/ipp/print`.
- Queue: `Canon LBP-810`.
- Its worker supports only the LBP-810 and mishandles partial jobs/copies.
- Our install scripts disable the service but keep its files.
- Installer/service patches (`patch-installer-0.0.59.ps1`,
  `patch-service-name.ps1`) are kept for history.

TheLane is not needed for a normal `v0.4.0` install.
