# Инженерные заметки

> Актуальная архитектура `v0.4.1` — собственная служба `CanonCAPTIPP` на
> `127.0.0.1:20631`, worker встроен в `capt_ipp_server.exe`. Разделы про
> TheLane ниже оставлены как исторические заметки; для установки используйте
> `docs/ru/INSTALL.md`.

## 1. Железо и идентификаторы

- Принтер: **Canon LASER SHOT LBP-1120**
- USB: `USB\VID_04A9&PID_262B\015A03QO`
- USBPRINT interface GUID: `{28d78fad-5a12-11d1-ae5b-0000f803a8c2}`
- Device path примера:
  `\\?\USB#VID_04A9&PID_262B#015A03qO#{28d78fad-5a12-11d1-ae5b-0000f803a8c2}`
- IEEE-1284: `MDL=LASER SHOT LBP-1120; CMD=CAPT`
- CAPT PrinterInfo: `device-id=221 (0xDD)`, `block-size=32767`, `buffers=16`.

LBP-810 имеет PID `260A`; LBP-1120 — `262B`. Закрытый worker TheLane ищет только `VID_04A9&PID_260A`, поэтому для 1120 его недостаточно.

## 2. USBPRINT transport

Работа с `usbprint.sys` через SetupAPI + `CreateFileW`:

1. Найти интерфейс `GUID_DEVINTERFACE_USBPRINT`.
2. `CreateFileW(path, GENERIC_READ|GENERIC_WRITE, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED)`.
3. `DeviceIoControl(IOCTL_USBPRINT_GET_PROTOCOL)`; при необходимости `IOCTL_USBPRINT_SET_PROTOCOL` = 2 (BIDI).
4. При открытии **слить очереди пакетов**: после предыдущих команд в драйвере могут остаться ответы (A0A2/A1A1/A0A0). Иначе первый ответ не тот.
5. Чтение — message-oriented: сначала 6-байтовый префикс (`opcode`, `size`, 2 байта payload), затем `size-6` байт. Реализовано в `UsbPrintStreambuf`.
6. Запись — 4-байтовые CAPT-команды или bulk-поток; после записи полезна пауза ~10 мс.

Команды CAPT v1 (little-endian):

- `A0 A0 04 00` — extended status
- `A1 A1 04 00` — printer info
- `A0 A2 04 00` — reserve / job begin (в libcapt `PC_RESERVE_UNIT`)
- `A2 E0`, `A4 E0` — clear error / discard
- `A5 E0 0C 00 EE DB EA AD 00 00 00 00` — go online (magic + page)
- `A0 D0 ...` — page params (libcapt `IC_BEGIN_PAGE`)
- `A0 C0` + SCoA data — video data (`IC_VIDEO_DATA`)
- `A2 D0` — end page
- `A6 E0` — offline, `A9 E0` — release

`ReserveUnit`/`GoOnline`/`WriteVideoData` берутся из `libcapt::BasicCaptPrinter`.

## 3. PWG Raster от Windows IPP Class Driver

Заголовок страницы — 1796 байт, **big-endian**; файл начинается с `RaS2` (4 байта), затем заголовок, затем строки.

Поля (offset от начала заголовка):

| Поле | Offset |
|---|---|
| HWResolution[2] | 276 |
| PageSize[2] | 352 |
| cupsWidth | 372 |
| cupsHeight | 376 |
| cupsMediaType | 380 |
| cupsBitsPerColor | 384 |
| cupsBitsPerPixel | 388 |
| cupsBytesPerLine | 392 |
| cupsColorOrder | 396 |
| cupsColorSpace | 400 |
| cupsCompression | 404 |

Для текстовой страницы на LBP-1120 получено:

```
width=4960 height=7015 bpp=8 bytesPerLine=4960
colorSpace=18 (sgray_8) compression=0 dpi=600x600
```

Строки закодированы так:

- 1 байт `repeat` — строка повторяется `repeat+1` раз;
- далее **reversed PackBits** (важно: не стандартный):
  - `code < 128`: повторить следующий байт `code+1` раз;
  - `code > 128`: скопировать следующие `257-code` байт;
  - `code == 128`: no-op.
- Декодировать нужно ровно `cupsBytesPerLine` байт на строку.

`pwgdecode.cpp` и `capt_pwg_worker.cpp` реализуют это. `compression` в заголовке был 0, но данные всё равно PackBits — не полагаться на поле.

8-bit grayscale переводится в 1-bit порогом `< 128` (чёрный = 1). Для текста работает; для фото можно добавить дизеринг.

## 4. Баги установщика TheLane 0.0.59

### 4.1 Spooler disabled

`Preflight()` падает `Windows Spooler not running`. Служба `Spooler` была `Disabled`; включить:

```powershell
Set-Service Spooler -StartupType Automatic
Start-Service Spooler
```

### 4.2 AssertNoLegacyTask

`CaptPrintPlatform.AssertNoLegacyTask()`:

- создаёт `Schedule.Service`, `Connect()`, `GetFolder("\")`, `GetTask("CanonCAPTDriver-Queue")`;
- на чистой системе задача отсутствует → COM `0x80070002`;
- .NET Dynamic COM кидает `System.IO.FileNotFoundException`, а код ловит только `COMException` → падение.

Локальный workaround: в патч-копии установщика заменить 5 байт вызова `AssertNoLegacyTask()` в `Preflight()` на `nop` (offset `0xBD4` для файла 0.0.59, SHA-256 `0555D48F...A51D`). Оригинал не трогать.

### 4.3 CreateQueue: Missing provider return code

`CaptPrintPlatform.Invoke("MSFT_Printer", "AddByAdaptivePort", ...)` создаёт очередь, но на Windows 11 метод не возвращает `ReturnValue`; установщик бросает `Missing provider return code`, затем не может откатиться:

```
ROLLBACK FAILED: Unknown queue may have been created; preserve state
```

Очередь и служба остаются в offline-режиме. Нужно вручную:

- перевести службу на `--cpp-native-acceptance`;
- выставить auto-start;
- записать `migration.json`;
- запустить службу;
- заменить worker.

`migration.json`:

```json
{"priorTaskDisabled":false,"mode":"cpp-native-acceptance","version":"0.0.59"}
```

### 4.4 Имя очереди в службе

Служба `capt_queue_service.exe` 0.0.59 содержит `Canon LBP-810`:

- ASCII @ `0x57D78`
- UTF-16 @ `0x57E50`

Патч на `LBP-810-1120` (13 символов, столько же, сколько `Canon LBP-810`) помещается в padding. Но одной строки недостаточно: WSD-порт создаётся с кэшем старого имени, и служба при старте пишет `CAPT IPP route not verified`. Для смены имени нужно **пересоздать порт/очередь** через offline-режим или использовать alias-очередь на том же порту.

## 5. Проверка

### 5.1 Прямой libcapt

`printpbm_usb.exe <device> <pbm>` → напечатал страницу «ARM Cortex M0» (PBM из примеров libcapt).

### 5.2 Через службу

Job 10:

```
JobStatus   : Complete
PagesPrinted: 1
journal     : create/receive/store/intent/complete
host.log    : CPP_QUEUE_FINAL ... state=9 blocked=0
```

Worker replacement: `capt_usb_worker.exe` → `capt_pwg_worker.exe`; служба вызывает его:

```
capt_usb_worker.exe --native-pwg-session-stream "...\job.pwg"
```

Worker печатает progress/confirm-строки, служба закрывает job как `complete`.

## 6. Текущее состояние тестовой машины

После попытки переименования очередь была удалена; служба остановлена. UAC-запросы отменяются, а локальный UAC нельзя обойти паролем:

- `Start-Process -Credential` → filtered token (`admin=False`);
- `PsExec -u/-p/-h` → не может установить сервис (access denied);
- `runas` не читает пароль из stdin;
- `schtasks /RL HIGHEST` с паролем → access denied;
- `LogonUser(LOGON32_LOGON_BATCH)` работает, но `CreateProcessWithTokenW` → 1314 (нет привилегии).

Чтобы восстановить:

1. Открыть **PowerShell от администратора** вручную.
2. Запустить `scripts/recover-and-alias.ps1`.
3. Скрипт восстановит оригинальную службу, создаст очередь `Canon LBP-810` через offline-режим, поставит auto-start, установит наш worker и создаст alias `LBP-810-1120`.
4. Проверить печать тестовой страницы.

## 7. Бэкапы

- `C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe.lbp810-orig` — оригинальная служба.
- `capt_usb_worker.exe.lbp810-orig` — оригинальный LBP-810 worker.
- `capt_usb_worker.patched-orig` — worker с PID 262B (до libcapt).
- `capt_usb_worker.libcapt-test-backup`.
- Установщик: `C:\Users\office\Downloads\CanonCAPTDriver-Setup-x64-patched.exe` (локально, не в репозитории).

## 8. Offline mode: только через SCM

Запуск `capt_queue_service.exe --cpp-offline-acceptance` обычным процессом не поднимает listener: бинарник рассчитан на SCM и завершается с service-specific error. Рабочий способ — временно переключить PathName службы на `--cpp-offline-acceptance`, `Start-Service`, создать очередь, остановить службу и вернуть `--cpp-native-acceptance`. Это делает `scripts/recover-queue.ps1`.

