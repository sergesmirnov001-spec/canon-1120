# Canon LBP-810/1120 — технический reference

Документ описывает внутреннее устройство моста: CAPT v1, USBPRINT, PWG Raster,
libcapt, worker, службу TheLane и все локальные патчи. Руководство по установке —
`docs/ru/INSTALL.md`.

---

## 1. Компоненты

| Компонент | Роль |
|---|---|
| Windows Spooler + Microsoft IPP Class Driver | Рендерит страницу в PWG Raster и отправляет IPP |
| TheLane `capt_queue_service.exe` | IPP-сервер на `127.0.0.1:18631`, очередь, журнал заданий |
| `capt_pwg_worker.exe` | PWG → 1-bit → SCoA → CAPT, USBPRINT |
| `libcapt` | CAPT v1 + SCoA |
| `usbprint.sys` | USB printer class driver |

Поток задания:

```
spooler -> IPP Print-Job -> job.pwg -> worker --native-pwg-session-stream
        -> USBPRINT -> CAPT commands -> printer
```

Служба вызывает worker так:

```
"C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe" ^
  --native-pwg-session-stream "C:\ProgramData\CanonCAPTDriver\acceptance\native-queue-v2\<guid>.pwg"
```

Рабочий каталог — `C:\Windows\system32`; stdin/stdout/stderr — pipes.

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

Точные последовательности — в `libcapt::BasicCaptPrinter` и `printpbm` примере.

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

## 6. Worker

CLI:

```
capt_pwg_worker.exe --native-pwg-session-stream <file.pwg>
```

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

Служба парсит progress/confirm-строки и закрывает job как `complete`.

---

## 7. Служба TheLane и очередь

- Имя службы: `CanonCAPTDriver`.
- Бинарник: `C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe`.
- Аккаунт: `NT SERVICE\CanonCAPTDriver`.
- Режимы:
  - `--cpp-offline-acceptance` — IPP listener, без USB;
  - `--cpp-native-acceptance` — реальная печать.
- Порт: `http://127.0.0.1:18631/ipp/print`.
- Очередь: `Microsoft IPP Class Driver`, WSD-порт (`IPP Port`,
  `WSD Port Monitor`).
- Служба при старте проверяет очередь `Canon LBP-810` и порт; иначе
  `CAPT IPP route not verified`.

Состояние задания:

- `CPP_QUEUE_FINAL ... state=9 blocked=0` — complete;
- `state=8 blocked=1` — blocked/uncertain (нет бумаги, замятие, ошибка).

---

## 8. Патчи TheLane 0.0.59

### 8.1. Установщик

SHA-256:

```
0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D
```

`Preflight()` IL: `call AssertNoLegacyTask()` по offset `0xBD4`:

```
28 59 00 00 06  ->  00 00 00 00 00
```

Скрипт: `scripts/patch-installer-0.0.59.ps1`.

### 8.2. Имя очереди в службе

`capt_queue_service.exe` 0.0.59:

- ASCII `Canon LBP-810` @ `0x57D78`;
- UTF-16 `Canon LBP-810` @ `0x57E50`.

Можно заменить на `LBP-810-1120` (13 символов, столько же). Но одной строки
недостаточно: WSD-порт кэширует имя; при смене имени нужно пересоздать порт
через offline-режим. Скрипт: `scripts/patch-service-name.ps1`.

### 8.3. Offline-режим

Запуск `capt_queue_service.exe --cpp-offline-acceptance` обычным процессом
завершается service-specific error (1063). Offline-режим работает только через
SCM: временно изменить `PathName` службы, `Start-Service`, создать очередь,
остановить, вернуть native. Это делают `recover-queue.ps1`,
`finish-clean-install.ps1`.

### 8.4. Комбинированное имя

Windows не разрешает `/` в имени принтера. Используется
`Canon LBP-810-1120` (дефис). Служба ожидает `Canon LBP-810` при старте,
поэтому startup-task `CanonCAPT-CombinedName` делает swap:

```
boot -> wait spooler -> stop service -> rename combined->810
     -> start service -> wait listener -> rename 810->combined -> default
```

Скрипт задачи: `C:\Program Files\CanonCAPTDriver\bin\startup-swap.ps1`.
Лог: `C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log`.

---

## 9. Проверенные результаты

- Прямой `printpbm_usb` на LBP-1120: страница «ARM Cortex M0» напечатана.
- Сервисное задание 10:
  - `JobStatus Complete`, `PagesPrinted 1`;
  - journal `create/receive/store/intent/complete`;
  - `host.log`: `CPP_QUEUE_FINAL ... state=9 blocked=0`.
- PWG реального задания: `width=4960 height=7015 bpp=8 bpl=4960 cs=18 comp=0`.
- Декодирование reversed PackBits: 7015 строк, 88 уникальных, файл 20774 байт
  полностью израсходован.

---

## 10. Сборка

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Требования: MSVC C++23, CMake ≥ 3.21. `third_party/libcapt` — BSD-2.
Наш код — MIT.

---

## 11. Ограничения и безопасность

- CAPT v1, 600 dpi, A4/Letter, 1-bit, simplex.
- Нет сканирования/расширенного статуса тонера.
- TheLane installer/service закрыты и не входят в репозиторий.
- Всё не подписано; проверяйте SHA-256; подпись Authenticode рекомендуется.
- IPP слушает только loopback.
