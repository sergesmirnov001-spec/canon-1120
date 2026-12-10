# Canon LBP-810/1120 — Windows 11 x64 print bridge

[Русский](#русский) · [English](#english)

Private repository: `https://github.com/sergesmirnov001-spec/canon-810-1120`

---

## Documentation

| Document | Language | Purpose |
|---|---|---|
| [`docs/ru/INSTALL.md`](docs/ru/INSTALL.md) | Русский | Полное руководство по установке, проверке, обновлению и удалению |
| [`docs/ru/REFERENCE.md`](docs/ru/REFERENCE.md) | Русский | CAPT v1, USBPRINT, PWG, libcapt, worker, патчи |
| [`docs/en/INSTALL.md`](docs/en/INSTALL.md) | English | Complete installation, verification, update, removal guide |
| [`docs/en/REFERENCE.md`](docs/en/REFERENCE.md) | English | CAPT v1, USBPRINT, PWG, libcapt, worker, patches |
| [`docs/NOTES.md`](docs/NOTES.md) | Русский | Инженерные заметки и логи проверок |
| [`docs/CLEAN-INSTALL.md`](docs/CLEAN-INSTALL.md) | Русский | Краткая версия чистой установки |

---

## Русский

### Что это

Unofficial userspace-мост для Canon CAPT v1 принтеров **LBP-810/1120** на
Windows 11 x64. Это не INF-драйвер и не kernel-mode код:

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP 127.0.0.1:18631 (служба TheLane)
  -> capt_pwg_worker.exe (наш worker)
  -> libcapt: SCoA + CAPT v1
  -> usbprint.sys
  -> Canon LBP-810/1120
```

TheLane 0.0.59 даёт готовый IPP-сервер/очередь, но его worker поддерживает
только LBP-810 (`VID_04A9&PID_260A`). Наш worker заменяет его и печатает на
LBP-1120 (`VID_04A9&PID_262B`), декодируя PWG Raster от Windows.

### Статус

- **LBP-1120, Windows 11 x64:** физическая печать подтверждена.
- Прямой `libcapt` тест напечатал страницу A4 600 dpi.
- Полный IPP-путь: job `state=9 blocked=0`, `PagesPrinted=1`, страница вышла.
- **LBP-810:** должен работать (CAPT v1), отдельно не проверялся.
- CAPT v2 (LBP-2900/3000/3010/3100/6000) не поддерживается.

### Быстрая установка

1. Включить спулер:
   ```powershell
   Set-Service Spooler -StartupType Automatic
   Start-Service Spooler
   ```
2. Скачать официальный `CanonCAPTDriver-Setup-x64.exe` (0.0.59-r4) и пропатчить:
   ```powershell
   .\scripts\patch-installer-0.0.59.ps1 `
     -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe
   ```
3. Запустить `CanonCAPTDriver-Setup-x64.patched.exe` от администратора.
   Ожидаемо упадёт на `Missing provider return code` после создания очереди.
4. В elevated PowerShell:
   ```powershell
   .\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe
   ```
5. Напечатать:
   ```powershell
   "hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
   ```

Подробно, со всеми ошибками и ручными командами — [`docs/ru/INSTALL.md`](docs/ru/INSTALL.md).

### Что в репозитории

- `src/capt_pwg_worker.cpp` — PWG → 1-bit → SCoA → CAPT;
- `src/UsbPrintStreambuf.hpp` — USBPRINT transport;
- `src/printpbm_usb.cpp`, `getstatus_usb.cpp`, `pwgdecode.cpp`, `rawstatus.cpp`,
  `rawseq.cpp`, `worker_logger.cpp` — тесты/диагностика;
- `third_party/libcapt` — libcapt (BSD-2);
- `scripts/` — установка, восстановление, патчи, startup-task;
- `docs/` — полная RU/EN документация.

### Ограничения

- CAPT v1: LBP-810/1120 (вероятно 800/1210/3200).
- A4/Letter, 600 dpi, 1-bit, simplex.
- Зависимость от закрытого TheLane IPP-слоя.
- TheLane installer/worker не входят в репозиторий.
- Всё не подписано; проверяйте SHA-256.

---

## English

### What this is

An unofficial user-mode bridge for Canon CAPT v1 printers **LBP-810/1120** on
Windows 11 x64. It is not an INF or kernel-mode driver:

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP 127.0.0.1:18631 (TheLane service)
  -> capt_pwg_worker.exe (our worker)
  -> libcapt: SCoA + CAPT v1
  -> usbprint.sys
  -> Canon LBP-810/1120
```

TheLane 0.0.59 provides the IPP server/queue, but its worker supports only the
LBP-810 (`VID_04A9&PID_260A`). Our worker replaces it and prints on the LBP-1120
(`VID_04A9&PID_262B`) by decoding PWG Raster from Windows.

### Status

- **LBP-1120, Windows 11 x64:** physical printing confirmed.
- Direct `libcapt` test printed an A4 600 dpi page.
- Full IPP path: job `state=9 blocked=0`, `PagesPrinted=1`, page printed.
- **LBP-810:** expected to work (CAPT v1), not separately hardware-tested.
- CAPT v2 (LBP-2900/3000/3010/3100/6000) is not supported.

### Quick install

1. Enable the spooler:
   ```powershell
   Set-Service Spooler -StartupType Automatic
   Start-Service Spooler
   ```
2. Download the official `CanonCAPTDriver-Setup-x64.exe` (0.0.59-r4) and patch it:
   ```powershell
   .\scripts\patch-installer-0.0.59.ps1 `
     -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe
   ```
3. Run `CanonCAPTDriver-Setup-x64.patched.exe` as administrator. It is expected
   to fail at `Missing provider return code` after creating the queue.
4. In elevated PowerShell:
   ```powershell
   .\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe
   ```
5. Print:
   ```powershell
   "hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
   ```

Full guide with troubleshooting and manual commands: [`docs/en/INSTALL.md`](docs/en/INSTALL.md).

### Repository contents

- `src/capt_pwg_worker.cpp` — PWG → 1-bit → SCoA → CAPT;
- `src/UsbPrintStreambuf.hpp` — USBPRINT transport;
- `src/printpbm_usb.cpp`, `getstatus_usb.cpp`, `pwgdecode.cpp`, `rawstatus.cpp`,
  `rawseq.cpp`, `worker_logger.cpp` — tests/diagnostics;
- `third_party/libcapt` — libcapt (BSD-2);
- `scripts/` — install, recovery, patches, startup task;
- `docs/` — full RU/EN documentation.

### Limitations

- CAPT v1: LBP-810/1120 (likely 800/1210/3200).
- A4/Letter, 600 dpi, 1-bit, simplex.
- Depends on the closed-source TheLane IPP layer.
- TheLane installer/worker are not included.
- Everything is unsigned; verify SHA-256.

---

## Build

Requirements: Windows x64, Visual Studio 2022/2026 Build Tools (MSVC C++23),
CMake ≥ 3.21.

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Outputs: `capt_pwg_worker.exe`, `printpbm_usb.exe`, `getstatus_usb.exe`,
`pwgdecode.exe`, `rawstatus.exe`, `rawseq.exe`, `worker_logger.exe`.

Prebuilt worker: GitHub Release `v0.1.0`.

## Licenses

- Our code: MIT (`LICENSE`).
- `libcapt`: BSD-2-Clause (`third_party/libcapt/LICENSE`).
- TheLane installer/service: third-party closed-source, not included.
