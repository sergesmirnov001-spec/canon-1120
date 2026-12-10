# Canon LBP-810/1120 — технический reference

Документ описывает внутреннее устройство моста: собственный IPP-сервер,
worker, CAPT v1, USBPRINT, PWG Raster и libcapt. Руководство по установке —
`docs/ru/INSTALL.md`.

---

## 1. Компоненты

| Компонент | Роль |
|---|---|
| Windows Spooler + Microsoft IPP Class Driver | Рендерит страницу в PWG Raster и отправляет IPP |
| `capt_ipp_server.exe` | IPP 1.1/2.0 сервер на `127.0.0.1:20631`, очередь заданий, служба `CanonCAPTIPP` |
| встроенный worker | PWG → 1-bit → SCoA → CAPT v1, USBPRINT |
| `libcapt` | CAPT v1 + SCoA |
| `usbprint.sys` | USB printer class driver |

Поток задания:

```
spooler -> IPP Print-Job / Create-Job+Send-Document
        -> job-N.pwg -> embedded worker --native-pwg-session-stream
        -> USBPRINT -> CAPT commands -> printer
```

Служба `CanonCAPTIPP` запускает worker так:

```
C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe ^
  --native-pwg-session-stream "C:\ProgramData\CanonCAPTIPP\job-N.pwg"
```

Worker встроен в `capt_ipp_server.exe` как `RCDATA`-ресурс и извлекается при
старте. Отдельный `capt_pwg_worker.exe` можно передать через `--worker` для
разработки.

### 1.1. Служба и параметры

| Параметр | Значение |
|---|---|
| Имя службы | `CanonCAPTIPP` |
| Аккаунт | `LocalSystem` |
| Автозапуск | `Automatic` |
| Порт по умолчанию | `20631` |
| IPP URL | `http://127.0.0.1:20631/ipp/print` |
| Рабочий каталог | `C:\ProgramData\CanonCAPTIPP` |
| Бинарник | `C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe` |
| Очередь | `Canon LBP-810-1120` |

CLI:

```
capt_ipp_server.exe --service  --port 20631 --workdir C:\ProgramData\CanonCAPTIPP
capt_ipp_server.exe --console  --port 20631 --workdir <temp>
```

Флаги:

- `--service` — запуск через SCM (`StartServiceCtrlDispatcher`);
- `--console` — обычный процесс;
- `--install` — установить службу и очередь (сам поднимает UAC);
- `--install --fit` — установить с вписыванием в printable area;
- `--install --no-test-page` — без тестовой страницы;
- `--uninstall` — удалить службу, очередь и файлы;
- `--port <n>` — порт (по умолчанию 20631);
- `--worker <path>` — внешний worker вместо встроенного;
- `--workdir <path>` — каталог для `job-N.pwg`, логов и извлечённого worker;
- `--printer-name <name>` — IPP `printer-name`;
- `--fit` — вписывать страницы в printable area LBP-1120;
- `--job-timeout <sec>` — сколько ждать завершения задания перед ответом
  (по умолчанию 300);
- `--status` — прочитать CAPT/USB статус и выйти;
- `--version`, `--help` — версия/справка.

Внутренние флаги `--install-elevated` / `--uninstall-elevated` используются
для повторного запуска с правами администратора.

---

## 2. Железо и USB

| Параметр | Значение |
|---|---|
| LBP-810 USB | `VID_04A9&PID_260A` |
| LBP-1120 USB | `VID_04A9&PID_262B` |
| USBPRINT GUID | `{28d78fad-5a12-11d1-ae5b-0000f803a8c2}` |
| LBP-1120 IEEE-1284 | `MFG=; MDL=LASER SHOT LBP-1120; CMD=CAPT` |
| LBP-1120 CAPT info | `device-id=221 (0xDD)`, `block-size=32767`, `buffers=16` |

Путь устройства:

```
\\?\USB#VID_04A9&PID_262B#<instance>#{28d78fad-5a12-11d1-ae5b-0000f803a8c2}
```

`UsbPrintStreambuf` перечисляет интерфейс через SetupAPI, поэтому instance ID
может меняться после переподключения.

---

## 3. CAPT v1

### 3.1. Формат команд

Все числа little-endian. Команда:

```c
struct capt_packet {
    uint16_t opcode;   // 0xA0A0, 0xA1A1, ...
    uint16_t size;     // полный размер, включая 4-байтовый заголовок
    uint8_t  payload[size - 4];
};
```

Пример: `A0 A0 04 00` — status, без payload.

Ответ принтера — тот же формат. Ответы бывают длиннее 6 байт; USBPRINT отдаёт
сначала 6-байтовый префикс, затем остаток `size-6`.

Некоторые команды не имеют ответа; после них нельзя ждать reply.
Некоторые ответы могут приходить с BCD-размером (баг прошивки).

### 3.2. Основные команды

| Байты | Смысл |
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

Точные последовательности — в `libcapt::BasicCaptPrinter` и примере
`printpbm`.

### 3.3. Статус

`ExtendedStatus` (libcapt): `Basic`, `Aux`, `Controller`, `Engine`,
`PaperAvailableBits`, счётчики `Start/Printing/Shipped/Printed`.

Основные биты `Basic`:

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
3. `IOCTL_USBPRINT_GET_PROTOCOL`; если не 2 — `IOCTL_USBPRINT_SET_PROTOCOL` = 2 (BIDI).
4. `drainPending()` — прочитать и отбросить оставшиеся пакеты (важно после
   предыдущих команд).
5. Чтение: 6 байт префикса, разбор `size`, чтение `size-6`.
6. Запись: команда целиком; `Sleep(10)` после записи.
7. Overlapped I/O с таймаутами 10 с; `CancelIoEx` при таймауте.

`libcapt` использует `std::iostream`; `UsbPrintStreambuf` реализует
`xsgetn`/`underflow`/`sync` поверх USBPRINT.

---

## 4. PWG Raster от Windows

Файл начинается с `RaS2` (4 байта), затем 1796-байтовый заголовок
**big-endian**, затем строки.

Поля заголовка (offset от начала заголовка):

| Offset | Поле |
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

Пример из реального задания LBP-1120 (текст):

```
width=4960 height=7015 bpp=8 bytesPerLine=4960
colorSpace=18 (sgray_8) compression=0 dpi=600x600
```

### 4.1. Кодирование строк

- 1 байт `repeat` — строка повторяется `repeat+1` раз.
- Далее **reversed PackBits** (важно: не стандартный):
  - `code < 128`: повторить следующий байт `code+1` раз;
  - `code > 128`: скопировать следующие `257-code` байт;
  - `code == 128`: no-op.
- Всего на строку ровно `cupsBytesPerLine` байт.

Поле `compression` может быть 0, но данные всё равно PackBits; не полагаться
на него. Стандартный PackBits (literal для `<128`) на этих файлах не работает.

### 4.2. Преобразование в 1-bit

`capt_pwg_worker` для 8-bit grayscale:

```
bit = (pixel < 128) ? 1 : 0;  // 1 = black
```

Бит MSB-first, строка `width/8` байт. Для 1-bit входа строка копируется как есть.

### 4.3. PageParams

Для A4 600 dpi:

```
PaperSize      = 0x09
TonerDensity   = 0x3f
Mode           = 0
Resolution     = RES_600 (0x11)
SmoothEnable   = true
TonerSaving    = false
MarginLeft     = 1
MarginTop      = 1
ImageLineSize  = width / 8      (620 для 4960)
ImageLines     = height         (7015)
PaperWidth     = 4960
PaperHeight    = 7014
```

`ImageLines` может быть 7015, `PaperHeight` 7014; принтер обрезает по printable
area. libcapt не валидирует эти поля, в отличие от закрытого worker’а.

---

## 5. libcapt

Используемые части:

- `BasicCaptPrinter` — `GetStatus`, `GetPrinterInfo`, `ReserveUnit`,
  `ClearError`, `GoOnline`, `WriteVideoData`, `WaitPrintEnd`,
  `GoOffline`, `ReleaseUnit`.
- `Compression::ScoaStreambuf` — SCoA-компрессор (raw 1-bit → SCoA).
- `Utility::BufferedPage` — буфер сжатой страницы (позволяет retry/seek).
- `Protocol::*` — CAPT-команды.

`WriteVideoData`:

1. `IC_BEGIN_PAGE` (`A0 D0` + params).
2. `IC_BEGIN_DATA` (`A1 D0`).
3. Блоки `IC_VIDEO_DATA` (`A0 C0` + SCoA).
4. `IC_END_PAGE` (`A2 D0`).

Перед этим worker вызывает `ReserveUnit`, `ClearError`, `GoOnline`.

В `Core/Internal/Integer.hpp` исправлено `T value{}` вместо
неинициализированной переменной: при коротком чтении иначе был UB и
«случайные» opcode’ы (`0xF670`, `0xF950`).

---

## 6. IPP-сервер

`src/capt_ipp_server.cpp` — Winsock-сервер, один поток на соединение.

### 6.1. HTTP

- принимает только `POST`;
- читает `Content-Length` или `Transfer-Encoding: chunked`;
- отвечает на `Expect: 100-continue`;
- лимит тела — 200 MB;
- ответ: `HTTP/1.1 200 OK`, `Content-Type: application/ipp`,
  `Connection: close`.

### 6.2. IPP-операции

| Код | Операция | Поведение |
|---|---|---|
| `0x0002` | `Print-Job` | Сохраняет документ, запускает worker, ждёт завершения |
| `0x0004` | `Validate-Job` | Проверяет формат и параметры |
| `0x0005` | `Create-Job` | Создаёт задание, state=3 (pending) |
| `0x0006` | `Send-Document` | Сохраняет PWG, запускает worker, state=9/8 |
| `0x0008` | `Cancel-Job` | state=7, reason `job-canceled-by-user` |
| `0x0009` | `Get-Job-Attributes` | Возвращает state, pages, copies |
| `0x000A` | `Get-Jobs` | Список заданий |
| `0x000B` | `Get-Printer-Attributes` | Возможности и identity |

`Send-Document` использует `job.copies`, сохранённый в `Create-Job`.
`Print-Job` берёт `copies` из атрибута запроса (1..99).

Для каждой копии worker запускается отдельно; после каждой копии
обновляются `job-impressions` и `job-impressions-completed`.

### 6.3. Атрибуты принтера

Ключевые атрибуты `Get-Printer-Attributes`:

| Атрибут | Значение |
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

Windows создаёт очередь из `printer-make-and-model`; поэтому очередь
называется `Canon LBP-810-1120`. `LBP-810/1120` остаётся в
`printer-info`/описании.

`printer-uuid` вычисляется из FNV/`std::hash` строки
`"CanonLBP8101120" + port`. UUID стабилен для данного порта и сборки.
Пустой UUID — причина ошибки Windows «WSD/IPP printer is not available».

### 6.4. Состояния задания

| State | Значение |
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

### 6.5. Service-режим

`wmain` сначала инициализирует `g_workDir`, `g_workerPath` и `g_uuid`, затем
вызывает `StartServiceCtrlDispatcherW`. Это важно: если инициализация
находится после service-ветки, служба отдаёт пустой `printer-uuid`, и
`Add-Printer -IppURL` падает. Ошибка была найдена и исправлена в `v0.2.0`.

`serviceMain`:

1. `RegisterServiceCtrlHandlerExW`.
2. `SERVICE_START_PENDING` → `SERVICE_RUNNING`.
3. `runServer()`.
4. `SERVICE_STOPPED`.

Остановка: `SERVICE_CONTROL_STOP` → `g_stop=true` + `g_stopEvent`.

### 6.6. Worker внутри exe

При сборке worker копируется в `capt_pwg_worker_embed.exe` и подключается к
серверу как ресурс `RCDATA` (id 101). При старте сервер:

1. Находит ресурс.
2. Считает FNV-1a хеш.
3. Извлекает в `capt_pwg_worker_<hash>.exe` (если файла нет).
4. Запускает его напрямую через `CreateProcessW` с наследуемыми
   stdout/stderr, перенаправленными в `job-N.pwg.log`.
5. Удаляет старые `capt_pwg_worker_*.exe`.

Хеш в имени исключает конфликт с запущенным worker при обновлении.

Ресурсы 102 и 103 — встроенные скрипты установки и удаления. `--install`
извлекает скрипт в `%TEMP%\CanonCAPTIPP`, при необходимости перезапускает
exe с правами администратора и запускает скрипт с текущим exe в
`-ServerPath`. `--uninstall` делает то же для удаления.

### 6.7. Очередь, журнал и диапазоны страниц

- **Один print lane**: все задания проходят через один поток
  `printWorkerLoop`; одновременно USB использует только один worker.
  `g_usbMutex` защищает печать и статус внутри процесса, именованный
  мьютекс `Global\CanonCAPTUSB` — между экземплярами нашего worker.
- **Durable state**: каждый job пишет
  `jobs\job-<id>.state` (id, state, copies, pages, bytes, last, enqueued,
  ranges, doc). Запись атомарная (`.tmp` + rename).
- **Recovery**: при старте `state=4` помечается `aborted`
  (`job-stopped`), потому что исход печати неизвестен; повторной печати
  нет. `state=3` с `last=1` и документами ставится обратно в очередь.
- **Multi-document**: `Create-Job` + несколько `Send-Document`;
  `last-document=true` запускает задание. Пустой финальный
  `Send-Document` допустим, если документы уже есть.
- **Page ranges**: `rangeOfInteger` и текстовый `1-3,5`
  нормализуются в строку и передаются worker’у. Если PWG уже содержит
  только выбранные страницы (номер за пределами decoded count), worker
  печатает все страницы, а не ноль.
- **Job timeout**: `Print-Job` и финальный `Send-Document` ждут завершения
  до `--job-timeout` (по умолчанию 300 с), чтобы Windows получила
  корректный `job-state`; затем возвращается текущее состояние.
- **Статус**: фоновый поток раз в 10 с (когда нет печати) запускает
  `worker --status` и обновляет `printer-state`/`printer-state-reasons`.
- **Cleanup**: `jobs\*.state` старше 7 дней для завершённых заданий
  удаляются; `server.log` ротируется после 5 МБ.

---

## 7. Worker

CLI:

```
capt_pwg_worker.exe --native-pwg-session-stream <file.pwg>
                   [--page-ranges 1-3,5] [--fit] [--dry-run]
capt_pwg_worker.exe --status
```

- `--page-ranges` — печатать только выбранные страницы;
- `--fit` — вписать в printable area 4736×6778 (origin 112/120);
- `--dry-run` — декодировать/выбрать/вписать, но не открывать USB;
- `--status` — прочитать CAPT-статус и выйти.

USB-доступ сериализуется именованным мьютексом `Global\CanonCAPTUSB`
(с fallback на `Local\`), поэтому два наших worker’а не будут читать
статус одновременно.

Поток:

1. Прочитать PWG, разобрать страницы.
2. Декодировать строки, собрать 1-bit bitmap.
3. Найти USBPRINT-интерфейс LBP-1120.
4. Открыть `UsbPrintStreambuf` (drain, protocol 2).
5. `GetStatus`, `GetPrinterInfo`.
6. Ожидание готовности:
   - `NO_PRINT_PAPER` → `CAPT_WORKER_WAIT media-empty`;
   - `JAM` → `media-jam`;
   - `DOOR_OPEN` → `door-open`;
   - иное not ready → `none`.
7. `ReserveUnit`, `ClearError`, `GoOnline`.
8. Для каждой страницы:
   - `NATIVE_STREAM_PAGE_BEGIN <n>`;
   - `CAPT_WORKER_PROGRESS 1`;
   - `WriteVideoData` (SCoA);
   - `CAPT_WORKER_PROGRESS 2`;
   - `WaitPrintEnd`;
   - `NATIVE_STREAM_PAGE_CONFIRMED <n>`.
9. `GoOffline`, `ReleaseUnit`.
10. `NATIVE_STREAM_COMPLETED pages=N`.

Exit codes: 0 успех; 2 usage; 3 PWG open; 4 decode; 5 no USBPRINT; 6 print
failure.

Сервер читает stdout worker’а, пишет его в `server.log` и закрывает job как
`completed` только после `NATIVE_STREAM_COMPLETED`.

### 7.1. Ожидание бумаги

Если `GetStatus` возвращает `NO_PRINT_PAPER`, worker не падает и не
завершает задание: он спит и повторяет статус, пока бумага не появится.
Это позволяет дозаправить лоток и получить страницу без повторной отправки.

### 7.2. `MIS_PRINT`

Перед печатью worker вызывает `ClearError`/`ClearMisprint` и ждёт
`UNIT_FREE`. Если ошибка не сбрасывается, задание завершается с ошибкой;
проверьте принтер и питание.

---

## 8. Очередь Windows и WSD/IPP-порт

`Add-Printer -IppURL http://127.0.0.1:20631/ipp/print` создаёт:

- WSD-порт `WSD-<guid>` с монитором `WSD Port Monitor`;
- очередь с драйвером `Microsoft IPP Class Driver`;
- ключ порта:
  `HKLM\SYSTEM\CurrentControlSet\Control\Print\Monitors\WSD Port\Ports\WSD-<guid>`
  со значениями `Printer UUID`, `Install Protocol`, `IPP PortId`;
- ключ очереди:
  `HKLM\SYSTEM\CurrentControlSet\Control\Print\Printers\Canon LBP-810-1120`.

Особенности:

- имя очереди берётся из `printer-make-and-model`;
- `Add-Printer` не переиспользует старый WSD-порт с другим URL;
- при ошибке «WSD/IPP printer is not available» проверьте службу, порт и
  `printer-uuid`;
- после удаления очереди удаляйте и WSD-порт, иначе возможны конфликты;
- переименование очереди на том же WSD-порту может нарушить диспетчеризацию
  (проверено на TheLane); создавайте очередь заново.

---

## 9. Проверенные результаты

- Прямой `printpbm_usb` на LBP-1120: страница «ARM Cortex M0» напечатана.
- IPP-очередь `Canon LBP-810-1120`: создаётся, `PrinterStatus=Normal`.
- Текстовая страница через IPP: напечатана.
- `job-state=completed`, `PagesPrinted=1`, `TotalPages` обновляется.
- PWG реального задания: `width=4960 height=7015 bpp=8 bpl=4960 cs=18 comp=0`.
- Декодирование reversed PackBits: 7015 строк, файл полностью израсходован.
- Single-exe: служба без `--worker` извлекает
  `capt_pwg_worker_<hash>.exe`, хеш совпадает с `capt_pwg_worker.exe`.
- Служба на 20631: тестовая страница «CANON 20631 SERVICE TEST» напечатана.

---

## 10. Сборка

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Требования: MSVC C++23, CMake ≥ 3.21. `third_party/libcapt` — BSD-2.
Наш код — MIT.

Выходы:

- `capt_ipp_server.exe` — один самодостаточный exe (worker внутри);
- `capt_pwg_worker.exe` — внешний worker для разработки;
- `printpbm_usb.exe`, `getstatus_usb.exe`, `pwgdecode.exe`,
  `rawstatus.exe`, `rawseq.exe`, `worker_logger.exe` — диагностика.

Сборка сервера:

1. `capt_pwg_worker` собирается первым.
2. `capt_pwg_worker_embed.exe` копируется в build-каталог.
3. Генерируется `capt_ipp_server.rc` с ресурсами `101` (worker),
   `102` (install script) и `103` (uninstall script).
4. `capt_ipp_server` компилируется и линкуется с `ws2_32`.

---

## 11. Ограничения и безопасность

- CAPT v1, 600 dpi, A4/Letter, 1-bit, simplex.
- Нет сканирования/расширенного статуса тонера.
- Только `image/pwg-raster`; XPS/PDF напрямую не принимаются.
- Один принтер на экземпляр сервера.
- TheLane installer/service закрыты и не входят в репозиторий.
- Всё не подписано; проверяйте SHA-256; подпись Authenticode рекомендуется.
- IPP слушает только loopback (`127.0.0.1`).
- Служба работает как LocalSystem; не ослабляйте ACL на
  `C:\ProgramData\CanonCAPTIPP`.

---

## 12. TheLane: историческая справка

- Имя службы: `CanonCAPTDriver`.
- Бинарник: `C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe`.
- Порт: `http://127.0.0.1:18631/ipp/print`.
- Очередь: `Canon LBP-810`.
- Worker поддерживает только LBP-810 и неверно обрабатывает частичные
  задания/копии.
- Наши скрипты установки отключают службу, но не удаляют файлы.
- Патчи installer/service (`patch-installer-0.0.59.ps1`,
  `patch-service-name.ps1`) оставлены для истории.

Для штатной работы `v0.4.0` TheLane не нужен.
