# Canon LBP-810/1120 — technical reference

This document describes the bridge internals: CAPT v1, USBPRINT, PWG Raster,
libcapt, the worker, the TheLane service, and local patches. Installation guide:
`docs/en/INSTALL.md`.

---

## 1. Components

| Component | Role |
|---|---|
| Windows Spooler + Microsoft IPP Class Driver | Renders the page as PWG Raster and sends IPP |
| TheLane `capt_queue_service.exe` | IPP server on `127.0.0.1:18631`, queue, job journal |
| `capt_pwg_worker.exe` | PWG → 1-bit → SCoA → CAPT over USBPRINT |
| `libcapt` | CAPT v1 + SCoA |
| `usbprint.sys` | USB printer class driver |

Job flow:

```
spooler -> IPP Print-Job -> job.pwg -> worker --native-pwg-session-stream
        -> USBPRINT -> CAPT commands -> printer
```

The service invokes the worker as:

```
"C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe" ^
  --native-pwg-session-stream "C:\ProgramData\CanonCAPTDriver\acceptance\native-queue-v2\<guid>.pwg"
```

Working directory: `C:\Windows\system32`; stdin/stdout/stderr are pipes.

---

## 2. Hardware and USB

| Item | Value |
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

`UsbPrintStreambuf` enumerates the interface via SetupAPI, so the instance ID may
change after reconnecting.

---

## 3. CAPT v1

### 3.1. Command format

All integers are little-endian:

```c
struct capt_packet {
    uint16_t opcode;   // 0xA0A0, 0xA1A1, ...
    uint16_t size;     // total size including the 4-byte header
    uint8_t  payload[size - 4];
};
```

Example: `A0 A0 04 00` — status, no payload.

Printer replies use the same format. Replies longer than 6 bytes: USBPRINT
returns a 6-byte prefix first, then `size-6` bytes.

Some commands have no reply; do not wait for one. Some firmware replies encode
the size as BCD instead of binary.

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

Exact sequences live in `libcapt::BasicCaptPrinter` and the `printpbm` example.

### 3.3. Status

`ExtendedStatus` (libcapt): `Basic`, `Aux`, `Controller`, `Engine`,
`PaperAvailableBits`, counters `Start/Printing/Shipped/Printed`.

`Basic` bits:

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
3. `IOCTL_USBPRINT_GET_PROTOCOL`; if not 2, `IOCTL_USBPRINT_SET_PROTOCOL` = 2 (BIDI).
4. `drainPending()` — read and discard leftover packets (important after prior commands).
5. Read: 6-byte prefix, parse `size`, read `size-6`.
6. Write: whole command; `Sleep(10)` after write.
7. Overlapped I/O with 10 s timeouts; `CancelIoEx` on timeout.

`libcapt` uses `std::iostream`; `UsbPrintStreambuf` implements
`xsgetn`/`underflow`/`sync` over USBPRINT.

---

## 4. PWG Raster from Windows

The file starts with `RaS2` (4 bytes), then a 1796-byte **big-endian** header,
then rows.

Header fields (offset from header start):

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

Real LBP-1120 text job:

```
width=4960 height=7015 bpp=8 bytesPerLine=4960
colorSpace=18 (sgray_8) compression=0 dpi=600x600
```

### 4.1. Row encoding

- 1 byte `repeat` — the row is repeated `repeat+1` times.
- Then **reversed PackBits** (important: not standard):
  - `code < 128`: repeat the next byte `code+1` times;
  - `code > 128`: copy the next `257-code` bytes;
  - `code == 128`: no-op.
- Exactly `cupsBytesPerLine` bytes per row.

The `compression` field may be 0 while the data is still PackBits; do not rely
on it. Standard PackBits (literal for `<128`) does not work on these files.

### 4.2. Conversion to 1-bit

`capt_pwg_worker` for 8-bit grayscale:

```
bit = (pixel < 128) ? 1 : 0;  // 1 = black
```

MSB-first, `width/8` bytes per row. For 1-bit input, copy the row as-is.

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

`ImageLines` may be 7015 while `PaperHeight` is 7014; the printer clips to the
printable area. libcapt does not validate these fields; the closed TheLane
worker did.

---

## 5. libcapt

Used parts:

- `BasicCaptPrinter` — `GetStatus`, `GetPrinterInfo`, `ReserveUnit`,
  `ClearError`, `GoOnline`, `WriteVideoData`, `WaitPrintEnd`,
  `GoOffline`, `ReleaseUnit`.
- `Compression::ScoaStreambuf` — SCoA compressor (raw 1-bit → SCoA).
- `Utility::BufferedPage` — buffered compressed page (seek/retry).
- `Protocol::*` — CAPT commands.

`WriteVideoData`:

1. `IC_BEGIN_PAGE` (`A0 D0` + params).
2. `IC_BEGIN_DATA` (`A1 D0`).
3. `IC_VIDEO_DATA` blocks (`A0 C0` + SCoA).
4. `IC_END_PAGE` (`A2 D0`).

Before that, the worker calls `ReserveUnit`, `ClearError`, `GoOnline`.

`Core/Internal/Integer.hpp` is fixed to `T value{}` instead of an uninitialized
variable; otherwise a short read caused UB and random opcodes (`0xF670`,
`0xF950`).

---

## 6. Worker

CLI:

```
capt_pwg_worker.exe --native-pwg-session-stream <file.pwg>
```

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

The service parses progress/confirm lines and closes the job as `complete`.

---

## 7. TheLane service and queue

- Service name: `CanonCAPTDriver`.
- Binary: `C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe`.
- Account: `NT SERVICE\CanonCAPTDriver`.
- Modes:
  - `--cpp-offline-acceptance` — IPP listener, no USB;
  - `--cpp-native-acceptance` — real printing.
- Port: `http://127.0.0.1:18631/ipp/print`.
- Queue: `Microsoft IPP Class Driver`, WSD port (`IPP Port`,
  `WSD Port Monitor`).
- At startup the service verifies the `Canon LBP-810` queue and port; otherwise
  `CAPT IPP route not verified`.

Job state:

- `CPP_QUEUE_FINAL ... state=9 blocked=0` — complete;
- `state=8 blocked=1` — blocked/uncertain (paper, jam, print error).

---

## 8. TheLane 0.0.59 patches

### 8.1. Installer

SHA-256:

```
0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D
```

`Preflight()` IL: `call AssertNoLegacyTask()` at offset `0xBD4`:

```
28 59 00 00 06  ->  00 00 00 00 00
```

Script: `scripts/patch-installer-0.0.59.ps1`.

### 8.2. Service queue name

`capt_queue_service.exe` 0.0.59:

- ASCII `Canon LBP-810` @ `0x57D78`;
- UTF-16 `Canon LBP-810` @ `0x57E50`.

A 13-character replacement such as `LBP-810-1120` fits. However, the WSD port
caches the name; changing the string alone is not enough — the port/queue must
be recreated through offline mode. Script: `scripts/patch-service-name.ps1`.

### 8.3. Offline mode

Running `capt_queue_service.exe --cpp-offline-acceptance` as a plain process
exits with service-specific error 1063. Offline mode works only through SCM:
temporarily change the service `PathName`, `Start-Service`, create the queue,
stop, restore native. `recover-queue.ps1` and `finish-clean-install.ps1` do this.

### 8.4. Combined name

Windows printer names cannot contain `/`. The queue is named
`Canon LBP-810-1120` (hyphen). The service expects `Canon LBP-810` at startup,
so the `CanonCAPT-CombinedName` startup task swaps:

```
boot -> wait spooler -> stop service -> rename combined->810
     -> start service -> wait listener -> rename 810->combined -> default
```

Startup script: `C:\Program Files\CanonCAPTDriver\bin\startup-swap.ps1`.
Log: `C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log`.

---

## 9. Verified results

- Direct `printpbm_usb` on LBP-1120 printed the “ARM Cortex M0” page.
- Service job 10:
  - `JobStatus Complete`, `PagesPrinted 1`;
  - journal `create/receive/store/intent/complete`;
  - `host.log`: `CPP_QUEUE_FINAL ... state=9 blocked=0`.
- Real PWG job: `width=4960 height=7015 bpp=8 bpl=4960 cs=18 comp=0`.
- Reversed PackBits decode: 7015 rows, 88 unique, 20774-byte file fully consumed.

---

## 10. Build

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Requirements: MSVC C++23, CMake ≥ 3.21. `third_party/libcapt` is BSD-2.
Our code is MIT.

---

## 11. Limitations and security

- CAPT v1, 600 dpi, A4/Letter, 1-bit, simplex.
- No scanning or rich toner status.
- TheLane installer/service are closed-source and not included.
- Everything is unsigned; verify SHA-256; Authenticode signing recommended.
- IPP listens on loopback only.
