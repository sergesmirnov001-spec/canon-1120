# Canon LBP-810 / LBP-1120 — Windows 11 x64 print bridge

Неофициальный userspace-мост для старых Canon CAPT-принтеров **LBP-810 / LBP-1120** на Windows 11 x64.

Проект вырос из практического эксперимента на Canon LASER SHOT LBP-1120 (`USB\VID_04A9&PID_262B`). Он использует готовую IPP-инфраструктуру [TheLane/Canon-LBP-810-Windows-10-11-x64-Driver](https://github.com/TheLane/Canon-LBP-810-Windows-10-11-x64-Driver), но заменяет закрытый LBP-810-only worker на собственный, построенный на [`darkvision77/libcapt`](https://github.com/darkvision77/libcapt) (BSD-2).

## Статус

- **LBP-1120, Windows 11 x64:** физическая печать подтверждена.
- Прямой тест `libcapt` через USBPRINT напечатал страницу A4 600 dpi.
- Полный путь через очередь Windows и IPP-службу TheLane отработал:
  - `JobStatus = Complete`
  - `PagesPrinted = 1`
  - journal: `complete`
  - `CPP_QUEUE_FINAL ... state=9 blocked=0`
- Поддерживается PWG Raster от Microsoft IPP Class Driver: 8-bit `sgray_8`, big-endian заголовок, reversed PackBits + line repeat.
- При отсутствии бумаги worker сообщает `CAPT_WORKER_WAIT media-empty` и ждёт.
- Очередь/служба TheLane жёстко зашиты под имя `Canon LBP-810`; попытка переименовать её в `LBP-810-1120` требует пересоздания порта/очереди и прав администратора. На тестовой машине после rename-эксперимента очередь была удалена, а UAC-запросы отменялись, поэтому текущее состояние требует запуска `scripts/recover-and-alias.ps1` из elevated PowerShell.

## Архитектура

```
Windows app (Word / Notepad / browser)
        |
        v
Canon LBP-810 queue (Microsoft IPP Class Driver)
        |
        v  IPP + PWG Raster (600 dpi, 8-bit sgray / 1-bit black)
TheLane capt_queue_service.exe  (127.0.0.1:18631/ipp/print)
        |
        v  --native-pwg-session-stream <job>.pwg
capt_pwg_worker.exe  (этот репозиторий)
        |
        +-- PWG decoder: big-endian header, reversed PackBits, line repeats
        +-- grayscale -> 1-bit (threshold 128)
        +-- libcapt: SCoA compression + CAPT v1 protocol
        |
        v
usbprint.sys -> Canon LBP-1120
```

## Что делает worker

`src/capt_pwg_worker.cpp`:

1. Принимает путь к `.pwg` (аргумент `--native-pwg-session-stream <file>`).
2. Разбирает 1796-байтовый PWG-заголовок (поля big-endian).
3. Декодирует строки: один байт line-repeat + PackBits (reversed: `code < 128` — repeat, `code > 128` — literal).
4. Переводит 8-bit grayscale в 1-bit (порог 128).
5. Сжимает в SCoA через `libcapt::Compression::ScoaStreambuf`.
6. Отправляет CAPT v1 через USBPRINT:
   - `GetStatus`, `GetPrinterInfo`;
   - `ReserveUnit`, `ClearError`, `GoOnline`;
   - page parameters + video data;
   - `WaitPrintEnd`, `GoOffline`, `ReleaseUnit`.
7. Печатает сервису progress/confirm-строки:
   - `CAPT_WORKER_PROGRESS 1/2`
   - `NATIVE_STREAM_PAGE_BEGIN/…CONFIRMED`
   - `NATIVE_STREAM_COMPLETED pages=N`
8. При отсутствии бумаги/замятии/открытой крышке печатает `CAPT_WORKER_WAIT …` и ждёт.

## Сборка

Требования:

- Windows x64;
- Visual Studio 2022/2026 Build Tools с MSVC (C++23);
- CMake >= 3.21 (можно bundled из VS).

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Будут собраны:

- `build/Release/capt_pwg_worker.exe` — основной worker;
- `build/Release/printpbm_usb.exe` — прямой тест PBM → USBPRINT;
- `build/Release/getstatus_usb.exe` — чтение CAPT-статуса;
- `build/Release/pwgdecode.exe` — PWG → PBM;
- `build/Release/rawstatus.exe`, `rawseq.exe` — низкоуровневые USBPRINT-пробы;
- `build/Release/worker_logger.exe` — logger аргументов worker (для reverse engineering).

`libcapt` включён в `third_party/libcapt` (BSD-2-Clause, см. `third_party/libcapt/LICENSE`). В `Integer.hpp` исправлена инициализация значения (`T value{}`) против неопределённого поведения при коротком чтении.

## Установка / восстановление

Основной сценарий описан в `docs/NOTES.md`. Кратко:

1. Установить TheLane 0.0.59 (или уже установленную службу).
2. Заменить `C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe` на `capt_pwg_worker.exe`.
3. Служба `CanonCAPTDriver` должна работать как `--cpp-native-acceptance`.
4. Очередь — `Microsoft IPP Class Driver`, порт WSD-* на `http://127.0.0.1:18631/ipp/print`.

Скрипты:

- `scripts/recover-and-alias.ps1` — восстановить рабочую очередь `Canon LBP-810` через offline-режим службы и создать видимую очередь `LBP-810-1120` на том же порту (запускать **от администратора**).
- `scripts/install-libcapt-worker.ps1` — установить наш worker и отправить тестовое задание.

> **Важно:** создание порта/очереди и управление службой требуют elevation. На тестовой машине UAC-запросы отменялись; `Start-Process -Credential` даёт filtered token, `PsExec`/`runas`/`schtasks /RL HIGHEST` локальный UAC не обходят. Запустите скрипт вручную из elevated PowerShell.

## Известные проблемы

- TheLane-служба проверяет имя очереди при старте. Переименование `Canon LBP-810` → `LBP-810-1120` без пересоздания порта/очереди приводит к `CAPT IPP route not verified`.
- В бинарнике службы имя `Canon LBP-810` хранится в UTF-16/ASCII; патч на `LBP-810-1120` (13 символов, тот же размер) возможен, но одного патча имени недостаточно — порт создаётся с кэшем старого имени.
- Установщик 0.0.59 имеет баги:
  - `AssertNoLegacyTask` ловит `COMException`, а .NET кидает `FileNotFoundException` — установка падает на чистой системе;
  - `MSFT_Printer.AddByAdaptivePort` не возвращает `ReturnValue` на Windows 11, установщик считает создание очереди ошибкой и не завершает rollback;
  - служба остаётся в `--cpp-offline-acceptance`, её нужно перевести в `--cpp-native-acceptance`.
- Для Windows 11 2026+ классические v3/v4-драйверы deprecated; данный проект использует inbox `Microsoft IPP Class Driver`, поэтому этой проблемы не касается.

## Проверенные факты

- LBP-1120: `VID_04A9&PID_262B`, USBPRINT interface GUID `{28d78fad-5a12-11d1-ae5b-0000f803a8c2}`.
- CAPT printer info LBP-1120: `device-id=221`, `block-size=32767`, `buffers=16`, `MDL=LASER SHOT LBP-1120`, `CMD=CAPT`.
- PWG из Microsoft IPP Class Driver для текстовой страницы: `RaS2`, width 4960, height 7015, 600 dpi, 8 bpp, 4960 bytes/line, colorSpace 18 (`sgray_8`), compression 0, **reversed PackBits + line repeat**.
- Прямой `printpbm_usb` с `examples/data/example-1.pbm` напечатал страницу «ARM Cortex M0».
- Сервисный job 10: `Complete`, 1 page, journal `complete`, `state=9 blocked=0`.

## Лицензии

- Наш код — MIT (см. `LICENSE`).
- `libcapt` — BSD-2-Clause, `third_party/libcapt/LICENSE`.
- TheLane installer/service — сторонний закрытый бинарник; в репозиторий не включён. Патчи/скрипты лишь описывают локальные изменения.
