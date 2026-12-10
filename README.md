# Canon LBP-810/1120 — Windows 11 x64 print bridge

[Русский](#русский) · [English](#english)

Private repository: `https://github.com/sergesmirnov001-spec/canon-810-1120`

Unofficial user-mode print path for Canon CAPT v1 printers **LBP-810 / LBP-1120**.
No INF driver, no kernel-mode code, no TheLane service required.

```
Application (WordCraft, Word, Notepad, ...)
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP  http://127.0.0.1:20631/ipp/print
  -> capt_ipp_server.exe        (service CanonCAPTIPP)
  -> capt_pwg_worker.exe        (PWG Raster -> SCoA -> CAPT v1)
  -> usbprint.sys
  -> Canon LBP-810/1120 (USB)
```

> **Status:** experimental, but the full path is physically verified on a
> Canon LBP-1120 (`USB\VID_04A9&PID_262B`). Text jobs and PWG jobs print,
> `job-state` returns to `completed`, and the spooler does not show Error.
> The binaries are unsigned. Read [Limitations](#limitations) before deploying.

---

## Documentation

| Document | Language | Purpose |
|---|---|---|
| [`docs/ru/INSTALL.md`](docs/ru/INSTALL.md) | Русский | Полная установка, проверка, обновление, удаление |
| [`docs/ru/REFERENCE.md`](docs/ru/REFERENCE.md) | Русский | IPP-сервер, worker, CAPT v1, USBPRINT, PWG |
| [`docs/en/INSTALL.md`](docs/en/INSTALL.md) | English | Complete install, verification, update, removal |
| [`docs/en/REFERENCE.md`](docs/en/REFERENCE.md) | English | IPP server, worker, CAPT v1, USBPRINT, PWG |
| [`docs/NOTES.md`](docs/NOTES.md) | Русский | Инженерные заметки и журнал проверок |
| [`docs/CLEAN-INSTALL.md`](docs/CLEAN-INSTALL.md) | Русский | Краткая шпаргалка по чистой установке |

---

## Русский

### Что это

Собственный локальный IPP-сервер и worker для Canon CAPT v1. Windows видит
обычную IPP-очередь с драйвером **Microsoft IPP Class Driver**, а наш сервер
превращает PWG Raster в native CAPT v1 и отправляет его на принтер через
`usbprint.sys`.

Компоненты:

| Компонент | Файл | Роль |
|---|---|---|
| Служба | `capt_ipp_server.exe` | IPP 1.1/2.0 сервер на `127.0.0.1:20631`, очередь заданий, запуск worker |
| Worker | встроен в `capt_ipp_server.exe` | PWG Raster → 1-bit → SCoA → CAPT v1 → USBPRINT; извлекается при старте |
| Очередь | `Canon LBP-810-1120` | Создаётся Windows из IPP-атрибутов сервера |
| Служба Windows | `CanonCAPTIPP` | Автозапуск, LocalSystem, рабочий каталог `C:\ProgramData\CanonCAPTIPP` |

TheLane (`CanonCAPTDriver`) больше не нужен: установщик останавливает и
отключает его, но не удаляет. Это оставляет запасной путь, если понадобится
сравнить поведение.

### Почему своя служба

TheLane 0.0.59 даёт готовый IPP-слой, но его worker поддерживает только
LBP-810 (`VID_04A9&PID_260A`) и неверно обрабатывает частичные задания,
копии и диапазоны страниц. Из-за этого WordCraft и другие приложения
получали `Error` в спулере.

Наш сервер:

- принимает `Print-Job`, `Validate-Job`, `Create-Job` + `Send-Document`,
  `Get-Job-Attributes`, `Get-Jobs`, `Cancel-Job`;
- поддерживает `Expect: 100-continue` и `Transfer-Encoding: chunked`;
- сам считает страницы и копии, возвращает корректные `job-state`,
  `job-impressions`, `job-impressions-completed`;
- запускает worker на каждую копию и ждёт завершения;
- не зависит от TXT/RAW-эвристик и «журнала uncertain» TheLane.

### Один exe

Worker встроен в `capt_ipp_server.exe` как ресурс `RCDATA`. При старте
служба считает хеш ресурса, извлекает его в
`C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe` и запускает оттуда.
Для установки и обновления достаточно **одного файла** `capt_ipp_server.exe`.
Отдельный `capt_pwg_worker.exe` нужен только для разработки: его можно
передать через `-WorkerPath` или `--worker`.

Это убирает рассинхронизацию версий сервера и worker. Запись в
`C:\ProgramData\CanonCAPTIPP` разрешена SYSTEM и администраторам.

### Статус

| Проверка | Результат |
|---|---|
| Прямой `libcapt` тест, A4 600 dpi | Печать подтверждена |
| IPP-очередь `Canon LBP-810-1120` | Создаётся, `PrinterStatus=Normal` |
| Текстовая страница через IPP | Печать подтверждена |
| `job-state` после печати | `completed`, `PagesPrinted=1` |
| LBP-810 (`PID_260A`) | Должен работать (CAPT v1), физически не проверялся |
| CAPT v2 (LBP-2900/3000/3010/3100/6000) | Не поддерживается |

### Требования

- Windows 11 x64 (проверено на 23H2/22631).
- Включённая служба `Spooler`.
- Драйвер `Microsoft IPP Class Driver` (входит в Windows).
- Canon LBP-810 или LBP-1120, подключённый по USB.
- Права администратора для установки службы и очереди.

### Быстрая установка

1. Скачайте Release `v0.2.0` — достаточно **одного файла**
   `capt_ipp_server.exe`: worker уже встроен внутрь.
2. Откройте **PowerShell от администратора** и выполните:

   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   .\scripts\install-ipp-server.ps1 -ServerPath .\capt_ipp_server.exe
   ```

   Скрипт:
   - останавливает и отключает TheLane `CanonCAPTDriver`;
   - копирует файлы в `C:\Program Files\CanonCAPTIPP`;
   - создаёт службу `CanonCAPTIPP` с автозапуском;
   - проверяет, что сервер отдаёт валидный `printer-uuid`;
   - удаляет старые Canon-очереди и WSD-порты;
   - создаёт очередь `Canon LBP-810-1120`;
   - делает её принтером по умолчанию;
   - печатает тестовую страницу.

3. Проверьте:

   ```powershell
   Get-Service CanonCAPTIPP
   Get-Printer -Name 'Canon LBP-810-1120'
   "hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
   ```

Если тестовая страница не вышла, смотрите
[`docs/ru/INSTALL.md`](docs/ru/INSTALL.md) и `C:\ProgramData\CanonCAPTIPP\server.log`.

### Ручная установка

Если не хотите запускать скрипт:

```powershell
# 1. Файл
New-Item -ItemType Directory -Force 'C:\Program Files\CanonCAPTIPP'
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\'

# 2. Служба (worker встроен, --worker не нужен)
New-Service -Name CanonCAPTIPP `
  -BinaryPathName '"C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe" --service --port 20631 --workdir "C:\ProgramData\CanonCAPTIPP"' `
  -DisplayName 'Canon CAPT IPP Print Server (LBP-810/1120)' `
  -StartupType Automatic
Start-Service CanonCAPTIPP

# 3. Очередь
Add-Printer -IppURL 'http://127.0.0.1:20631/ipp/print'
```

Windows создаст очередь с именем `Canon LBP-810-1120` (имя берётся из
IPP-атрибута `printer-make-and-model`). Модель `LBP-810/1120` видна в
описании/комментарии очереди.

### Управление

```powershell
Get-Service CanonCAPTIPP
Restart-Service CanonCAPTIPP
Stop-Service CanonCAPTIPP
Get-NetTCPConnection -LocalPort 20631 -State Listen
Get-Printer -Name 'Canon LBP-810-1120'
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
```

Обновление:

```powershell
Stop-Service CanonCAPTIPP
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\' -Force
Start-Service CanonCAPTIPP
```

Новый worker извлекается из нового exe автоматически; старые
`capt_pwg_worker_*.exe` в `C:\ProgramData\CanonCAPTIPP` можно удалить.

Или просто повторно запустите `install-ipp-server.ps1`.

Удаление:

```powershell
.\scripts\uninstall-ipp-server.ps1
```

Скрипт удаляет службу, очередь и файлы; TheLane не трогает.

### Как это работает

1. Приложение печатает в очередь `Canon LBP-810-1120`.
2. Спулер и `Microsoft IPP Class Driver` формируют PWG Raster
   (`image/pwg-raster`, 8-bit sGray).
3. `capt_ipp_server.exe` принимает IPP-запрос, сохраняет документ в
   `C:\ProgramData\CanonCAPTIPP\job-N.pwg` и запускает worker.
4. Worker декодирует PWG, инвертирует полярность в 1-bit, собирает SCoA,
   кодирует CAPT v1 и отправляет через USBPRINT.
5. Сервер ждёт завершения worker, обновляет `job-state` и возвращает
   ответ спулеру.
6. При `media-empty` worker ждёт бумагу, а не падает; задание остаётся
   в состоянии printing.

### Диагностика

| Симптом | Что проверить |
|---|---|
| `Add-Printer` падает с «WSD/IPP printer is not available» | Служба запущена? `Get-NetTCPConnection -LocalPort 20631`; `printer-uuid` не пустой |
| Очередь есть, но задания не уходят | `Get-PrintJob`; `C:\ProgramData\CanonCAPTIPP\server.log` |
| Задание висит в `Printing` | Нет бумаги (`media-empty`) или CAPT `MIS_PRINT`; см. лог worker |
| `PrinterStatus=Error` | Перезапустите Spooler; проверьте событие PrintService/Admin |
| Порт 20631 занят | `Get-NetTCPConnection -LocalPort 20631`; смените `--port` и пересоздайте очередь |
| Нужно вернуть TheLane | `Set-Service CanonCAPTDriver -StartupType Automatic; Start-Service CanonCAPTDriver` (очередь TheLane придётся создать заново) |

Подробный разбор — [`docs/ru/INSTALL.md`](docs/ru/INSTALL.md).

### Ограничения

- CAPT v1: LBP-810/1120; вероятно 800/1210/3200, но не проверялись.
- A4/Letter, 600 dpi, 1-bit, simplex.
- Только `image/pwg-raster`; XPS/PDF напрямую не принимаются.
- Один принтер на один экземпляр сервера.
- Бинарники не подписаны; для раздачи нужна подпись Authenticode.
- Проект не связан с Canon; используйте на свой риск.

### Что в репозитории

```
src/
  capt_ipp_server.cpp      IPP-сервер и служба Windows
  capt_pwg_worker.cpp      PWG -> CAPT worker
  UsbPrintStreambuf.hpp    USBPRINT transport
  pwgdecode.cpp            PWG decoder/reference
  printpbm_usb.cpp         прямой тест печати PBM
  getstatus_usb.cpp        чтение статуса CAPT
  rawstatus.cpp, rawseq.cpp, worker_logger.cpp
third_party/libcapt/       libcapt (BSD-2)
scripts/
  install-ipp-server.ps1   установка службы и очереди
  uninstall-ipp-server.ps1 удаление
  patch-installer-0.0.59.ps1, finish-clean-install.ps1, ...
docs/ru, docs/en          полная документация
```

### Сборка

Нужны Windows x64, Visual Studio 2022/2026 Build Tools (MSVC, C++23) и
CMake ≥ 3.21.

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Основные выходы: `build\Release\capt_ipp_server.exe`,
`build\Release\capt_pwg_worker.exe`. Остальные exe — диагностика.

### Лицензии

- Наш код: MIT (`LICENSE`).
- `libcapt`: BSD-2-Clause (`third_party/libcapt/LICENSE`).
- TheLane installer/service: сторонний закрытый код, в репозиторий не входит.

---

## English

### What this is

A self-contained local IPP server and worker for Canon CAPT v1 printers.
Windows sees a normal IPP queue with the **Microsoft IPP Class Driver**; our
server converts PWG Raster into native CAPT v1 and sends it to the printer
through `usbprint.sys`.

| Component | File | Role |
|---|---|---|
| Service | `capt_ipp_server.exe` | IPP 1.1/2.0 server on `127.0.0.1:20631`, job queue, worker launcher |
| Worker | embedded in `capt_ipp_server.exe` | PWG Raster → 1-bit → SCoA → CAPT v1 → USBPRINT; extracted at startup |
| Queue | `Canon LBP-810-1120` | Created by Windows from the server's IPP attributes |
| Windows service | `CanonCAPTIPP` | Automatic start, LocalSystem, work dir `C:\ProgramData\CanonCAPTIPP` |

TheLane (`CanonCAPTDriver`) is no longer required. The installer stops and
disables it but keeps the files, so the old path remains available as a
fallback.

### Why our own service

TheLane 0.0.59 provides an IPP layer, but its worker supports only the
LBP-810 (`VID_04A9&PID_260A`) and mishandles partial jobs, copies and page
ranges. WordCraft and other applications ended up with an `Error` state in
the spooler.

Our server:

- implements `Print-Job`, `Validate-Job`, `Create-Job` + `Send-Document`,
  `Get-Job-Attributes`, `Get-Jobs` and `Cancel-Job`;
- supports `Expect: 100-continue` and `Transfer-Encoding: chunked`;
- counts pages and copies itself and reports proper `job-state`,
  `job-impressions`, `job-impressions-completed`;
- runs one worker pass per copy and waits for completion;
- has no TXT/RAW heuristics and no TheLane `uncertain` journal.

### Single exe

The worker is embedded in `capt_ipp_server.exe` as an `RCDATA` resource. On
startup the service hashes the resource, extracts it to
`C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe` and runs it from
there. Installing and updating needs **one file**, `capt_ipp_server.exe`.
A separate `capt_pwg_worker.exe` is only for development: pass it with
`-WorkerPath` or `--worker`.

This removes server/worker version drift. Only SYSTEM and Administrators can
write to `C:\ProgramData\CanonCAPTIPP`.

### Status

| Check | Result |
|---|---|
| Direct `libcapt` test, A4 600 dpi | Printing confirmed |
| IPP queue `Canon LBP-810-1120` | Created, `PrinterStatus=Normal` |
| Text page through IPP | Printing confirmed |
| `job-state` after printing | `completed`, `PagesPrinted=1` |
| LBP-810 (`PID_260A`) | Expected to work (CAPT v1), not hardware-tested |
| CAPT v2 (LBP-2900/3000/3010/3100/6000) | Not supported |

### Requirements

- Windows 11 x64 (tested on 23H2/22631).
- Running `Spooler` service.
- `Microsoft IPP Class Driver` (included with Windows).
- Canon LBP-810 or LBP-1120 connected over USB.
- Administrator rights to install the service and queue.

### Quick install

1. Download Release `v0.2.0`. A **single file** `capt_ipp_server.exe` is
   enough: the worker is embedded inside it.
2. Open **PowerShell as Administrator**:

   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   .\scripts\install-ipp-server.ps1 -ServerPath .\capt_ipp_server.exe
   ```

   The script stops and disables TheLane `CanonCAPTDriver`, copies the
   binary to `C:\Program Files\CanonCAPTIPP`, creates the automatic
   `CanonCAPTIPP` service, verifies the IPP `printer-uuid`, removes old Canon
   queues and WSD ports, creates the `Canon LBP-810-1120` queue, sets it as
   default and prints a test page.

3. Verify:

   ```powershell
   Get-Service CanonCAPTIPP
   Get-Printer -Name 'Canon LBP-810-1120'
   "hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
   ```

If nothing prints, see [`docs/en/INSTALL.md`](docs/en/INSTALL.md) and
`C:\ProgramData\CanonCAPTIPP\server.log`.

### Manual install

```powershell
# 1. File
New-Item -ItemType Directory -Force 'C:\Program Files\CanonCAPTIPP'
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\'

# 2. Service (worker is embedded; no --worker)
New-Service -Name CanonCAPTIPP `
  -BinaryPathName '"C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe" --service --port 20631 --workdir "C:\ProgramData\CanonCAPTIPP"' `
  -DisplayName 'Canon CAPT IPP Print Server (LBP-810/1120)' `
  -StartupType Automatic
Start-Service CanonCAPTIPP

# 3. Queue
Add-Printer -IppURL 'http://127.0.0.1:20631/ipp/print'
```

Windows creates the queue as `Canon LBP-810-1120` (from the IPP
`printer-make-and-model` attribute). The `LBP-810/1120` model string is shown
in the queue description/comment.

### Management

```powershell
Get-Service CanonCAPTIPP
Restart-Service CanonCAPTIPP
Stop-Service CanonCAPTIPP
Get-NetTCPConnection -LocalPort 20631 -State Listen
Get-Printer -Name 'Canon LBP-810-1120'
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
```

Update:

```powershell
Stop-Service CanonCAPTIPP
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\' -Force
Start-Service CanonCAPTIPP
```

The new worker is extracted from the new exe automatically; old
`capt_pwg_worker_*.exe` files in `C:\ProgramData\CanonCAPTIPP` can be deleted.

Or rerun `install-ipp-server.ps1`.

Uninstall:

```powershell
.\scripts\uninstall-ipp-server.ps1
```

The script removes the service, queue and files; TheLane is left untouched.

### How it works

1. An application prints to the `Canon LBP-810-1120` queue.
2. The spooler and `Microsoft IPP Class Driver` produce PWG Raster
   (`image/pwg-raster`, 8-bit sGray).
3. `capt_ipp_server.exe` accepts the IPP request, stores the document as
   `C:\ProgramData\CanonCAPTIPP\job-N.pwg` and runs the worker.
4. The worker decodes PWG, converts it to 1-bit, builds SCoA, encodes CAPT v1
   and sends it over USBPRINT.
5. The server waits for the worker, updates `job-state` and replies to the
   spooler.
6. On `media-empty` the worker waits for paper instead of failing; the job
   stays in printing state.

### Troubleshooting

| Symptom | Check |
|---|---|
| `Add-Printer` fails with “WSD/IPP printer is not available” | Is the service running? `Get-NetTCPConnection -LocalPort 20631`; `printer-uuid` must not be empty |
| Queue exists but jobs do not move | `Get-PrintJob`; `C:\ProgramData\CanonCAPTIPP\server.log` |
| Job stuck in `Printing` | No paper (`media-empty`) or CAPT `MIS_PRINT`; see the worker log |
| `PrinterStatus=Error` | Restart the spooler; check the PrintService/Admin event log |
| Port 20631 is busy | `Get-NetTCPConnection -LocalPort 20631`; use another `--port` and recreate the queue |
| Need TheLane back | `Set-Service CanonCAPTDriver -StartupType Automatic; Start-Service CanonCAPTDriver` (recreate its queue) |

Full guide: [`docs/en/INSTALL.md`](docs/en/INSTALL.md).

### Limitations

- CAPT v1: LBP-810/1120; likely 800/1210/3200, untested.
- A4/Letter, 600 dpi, 1-bit, simplex.
- `image/pwg-raster` only; XPS/PDF are not accepted directly.
- One printer per server instance.
- Binaries are unsigned; Authenticode signing is required for distribution.
- Not affiliated with Canon. Use at your own risk.

### Repository layout

```
src/
  capt_ipp_server.cpp      IPP server and Windows service
  capt_pwg_worker.cpp      PWG -> CAPT worker
  UsbPrintStreambuf.hpp    USBPRINT transport
  pwgdecode.cpp            PWG decoder/reference
  printpbm_usb.cpp         direct PBM print test
  getstatus_usb.cpp        CAPT status reader
  rawstatus.cpp, rawseq.cpp, worker_logger.cpp
third_party/libcapt/       libcapt (BSD-2)
scripts/
  install-ipp-server.ps1   installs the service and queue
  uninstall-ipp-server.ps1 removes them
  patch-installer-0.0.59.ps1, finish-clean-install.ps1, ...
docs/ru, docs/en          full documentation
```

### Build

Requires Windows x64, Visual Studio 2022/2026 Build Tools (MSVC, C++23) and
CMake ≥ 3.21.

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Main outputs: `build\Release\capt_ipp_server.exe`,
`build\Release\capt_pwg_worker.exe`. The other executables are diagnostics.

### Licenses

- Our code: MIT (`LICENSE`).
- `libcapt`: BSD-2-Clause (`third_party/libcapt/LICENSE`).
- TheLane installer/service: third-party closed source, not included.
