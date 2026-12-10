# Canon LBP-810/1120 на Windows 11 x64 — полное руководство по установке

Ревизия документа: 2026-12-10.
Репозиторий: `sergesmirnov001-spec/canon-810-1120` (private).
Проверено на: Canon LASER SHOT LBP-1120, Windows 11 x64 (10.0.22631),
USB `VID_04A9&PID_262B`.

---

## 1. Что это такое

Это **userspace-мост**, а не INF-драйвер и не kernel-mode код. Печать идёт
через собственную локальную IPP-службу:

```
Application (WordCraft, Word, Notepad, ...)
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP  http://127.0.0.1:20631/ipp/print
  -> capt_ipp_server.exe        (служба CanonCAPTIPP)
  -> встроенный worker          (PWG Raster -> 1-bit -> SCoA -> CAPT v1)
  -> usbprint.sys
  -> Canon LBP-810/1120 (USB)
```

Компоненты:

| Компонент | Где | Роль |
|---|---|---|
| `capt_ipp_server.exe` | `C:\Program Files\CanonCAPTIPP` | IPP-сервер, очередь заданий, служба Windows |
| worker | внутри `capt_ipp_server.exe` | Извлекается в `C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe` |
| `CanonCAPTIPP` | Служба Windows | Автозапуск, LocalSystem, порт 20631 |
| `Canon LBP-810-1120` | Очередь Windows | Драйвер `Microsoft IPP Class Driver` |

TheLane (`CanonCAPTDriver`) больше **не нужен**. Установщик останавливает и
отключает его, но не удаляет: старый путь можно вернуть как запасной.

### Почему своя служба

TheLane 0.0.59 даёт готовый IPP-слой, но его worker поддерживает только
LBP-810 и неверно обрабатывает частичные задания, копии и диапазоны страниц.
Из-за этого WordCraft и другие приложения получали `Error` в спулере.

Наш сервер реализует IPP-операции сам, считает страницы и копии, запускает
worker на каждую копию и возвращает корректный `job-state`.

### Один exe

Worker встроен в `capt_ipp_server.exe` как ресурс `RCDATA`. При старте
служба считает хеш ресурса, извлекает его в
`C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe` и запускает оттуда.

В exe также встроены скрипты установки и удаления. Поэтому один файл
`capt_ipp_server.exe` умеет:

```powershell
.\capt_ipp_server.exe --install
.\capt_ipp_server.exe --uninstall
```

`--install` поднимает UAC, запускает встроенный скрипт, создаёт службу и
очередь, печатает тест. Отдельный `capt_pwg_worker.exe` нужен только для
разработки (через `--worker`).

### Очередь и надёжность

- Задания выполняются **по одному**: один USB-принтер — одно задание,
  задания не перемешиваются.
- Поддерживаются копии, `page-ranges` и multi-document jobs
  (`Create-Job` + несколько `Send-Document`).
- Состояние задания пишется в
  `C:\ProgramData\CanonCAPTIPP\jobs\job-N.state`. После перезапуска службы
  недопечатанное задание помечается `aborted` и **не перепечатывается
  вслепую**.
- `printer-state`/`printer-state-reasons` отражают статус CAPT:
  `media-empty`, `media-jam`, `door-open`, `offline`.
- `--fit` вписывает страницу в printable area LBP-1120; без флага
  используется исходная геометрия.
- `--status` читает CAPT/USB статус, `--version` печатает версию,
  worker `--dry-run` проверяет PWG без печати.

### Статус

- LBP-1120: физическая печать подтверждена, включая полный IPP-путь.
- Прямой тест `libcapt` (PBM) напечатал страницу A4 600 dpi.
- IPP-очередь создаётся, `PrinterStatus=Normal`, `job-state=completed`,
  `PagesPrinted=1`.
- LBP-810 (`PID_260A`): должен работать (CAPT v1), на железе не проверялся.
- CAPT v2 (LBP-2900/3000/3010/3100/6000) **не поддерживается**.

---

## 2. Требования

### Обязательно

- Windows 11 x64, полная сборка (нужны Print Spooler и
  `Microsoft IPP Class Driver`).
- Права администратора.
- Canon LBP-810 или LBP-1120, подключённый по USB.
- Устройство `USB Printing Support` (`usbprint.sys`) в Диспетчере устройств.
- Служба `Spooler` работает.

### Проверка базы

```powershell
Get-Service Spooler
Get-PrinterDriver -Name 'Microsoft IPP Class Driver'
Get-PnpDevice -Class USB | Where-Object { $_.InstanceId -like '*VID_04A9&PID_262B*' }
```

Ожидаемо:

- `Spooler` — `Running`;
- драйвер `Microsoft IPP Class Driver` присутствует;
- устройство `Canon LASER SHOT LBP-1120` — `OK`.

Если `Spooler` отключён:

```powershell
Set-Service Spooler -StartupType Automatic
Start-Service Spooler
```

---

## 3. Быстрая установка

1. Скачайте Release `v0.4.0` или соберите проект. Для установки достаточно
   одного файла `capt_ipp_server.exe`: worker и скрипты установки/удаления
   уже внутри.
2. Запустите его от имени администратора:

   ```powershell
   .\capt_ipp_server.exe --install
   ```

3. exe сам запросит UAC (если нужно) и выполнит:

   1. Остановит и отключит TheLane `CanonCAPTDriver`.
   2. Удалит старую службу `CanonCAPTIPP`, если она есть.
   3. Скопирует себя в `C:\Program Files\CanonCAPTIPP`.
   4. Создаст службу `CanonCAPTIPP` с автозапуском.
   5. Дождётся открытия порта `127.0.0.1:20631`.
   6. Сделает IPP-запрос `Get-Printer-Attributes` и проверит, что
      `printer-uuid` — валидный UUID.
   7. Удалит старые Canon-очереди и их WSD-порты.
   8. Создаст очередь `Canon LBP-810-1120` через
      `Add-Printer -IppURL http://127.0.0.1:20631/ipp/print`.
   9. Назначит её принтером по умолчанию.
   10. Напечатает тестовую страницу.

Лог установки: `%TEMP%\CanonCAPTIPP-install.log`.

Удаление — тем же файлом:

```powershell
.\capt_ipp_server.exe --uninstall
```

Если документы обрезаются по краям, установите с вписыванием:

```powershell
.\capt_ipp_server.exe --install --fit
```

Скрипт `install-ipp-server.ps1` принимает те же опции: `-FitPages`,
`-NoTestPage`, `-Port`.

Скрипты `scripts/install-ipp-server.ps1` и
`scripts/uninstall-ipp-server.ps1` оставлены для автоматизации и
диагностики; для обычной установки они не нужны.

### Если exe-режим недоступен

Можно установить вручную — см. следующий раздел.

---

## 4. Ручная установка

### 4.1. Файлы и служба

```powershell
New-Item -ItemType Directory -Force 'C:\Program Files\CanonCAPTIPP'
New-Item -ItemType Directory -Force 'C:\ProgramData\CanonCAPTIPP'
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\'

New-Service -Name CanonCAPTIPP `
  -BinaryPathName '"C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe" --service --port 20631 --workdir "C:\ProgramData\CanonCAPTIPP"' `
  -DisplayName 'Canon CAPT IPP Print Server (LBP-810/1120)' `
  -Description 'Local IPP bridge for Canon LBP-810/1120 CAPT printers' `
  -StartupType Automatic

Start-Service CanonCAPTIPP
```

`--worker` не нужен: worker встроен. Если нужно подменить worker для
отладки, добавьте `--worker "C:\путь\capt_pwg_worker.exe"`.

### 4.2. Очередь

```powershell
Add-Printer -IppURL 'http://127.0.0.1:20631/ipp/print'
```

Windows создаст очередь с именем из IPP-атрибута
`printer-make-and-model` — `Canon LBP-810-1120`. Модель `LBP-810/1120`
видна в описании/комментарии очереди.

Если очередь с таким именем уже существует, Windows может создать
`Canon LBP-810-1120 (копия 1)`. Старые очереди лучше удалить:

```powershell
Get-Printer | Where-Object { $_.Name -like 'Canon LBP-810*' } |
  Remove-Printer -Confirm:$false
```

### 4.3. Принтер по умолчанию

```powershell
(New-Object -ComObject WScript.Network).SetDefaultPrinter('Canon LBP-810-1120')
```

---

## 5. Проверка

### 5.1. Служба и порт

```powershell
Get-Service CanonCAPTIPP
Get-CimInstance Win32_Service -Filter "Name='CanonCAPTIPP'" | Select-Object State,PathName
Get-NetTCPConnection -LocalPort 20631 -State Listen
```

Ожидаемо:

- служба `Running`, `StartType=Automatic`;
- в `PathName` есть `--service --port 20631 --workdir ...` и **нет**
  `--worker`;
- порт `20631` слушает `127.0.0.1`.

### 5.2. IPP identity

Быстрая проверка без PowerShell-скрипта:

```powershell
Add-Type -AssemblyName System.Net.Http
# проще всего повторно запустить install-ipp-server.ps1:
# он сам проверяет printer-uuid и печатает его.
```

Если `printer-uuid` пустой или не является UUID, Windows откажется
создавать очередь с ошибкой «WSD/IPP printer is not available». Это
признак того, что установлен старый/неправильный `capt_ipp_server.exe`.

### 5.3. Очередь и тестовая печать

```powershell
Get-Printer -Name 'Canon LBP-810-1120'
"hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
Start-Sleep 20
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
```

Успех:

- страница вышла;
- `Get-PrintJob` не показывает задание (оно завершилось);
- `Get-Printer` показывает `PrinterStatus=Normal`, `JobCount=0`.

### 5.4. Логи

```powershell
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 50
Get-ChildItem 'C:\ProgramData\CanonCAPTIPP' -Filter 'job-*.log' |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 3
```

`server.log` содержит IPP-запросы, путь к извлечённому worker, его вывод и
строки `CAPT_WORKER_*`.

### 5.5. CAPT-статус и версия

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --version
```

`--status` печатает `STATUS basic=... paper=... engine=... ready=...`.
`printer-state`/`printer-state-reasons` в IPP обновляются по этому же
статусу.

### 5.6. Состояния заданий

```powershell
Get-ChildItem 'C:\ProgramData\CanonCAPTIPP\jobs' -Filter '*.state' |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 5
```

`state=3` — в очереди, `4` — печатается, `7` — отменено, `8` — ошибка,
`9` — завершено.

---

## 6. Обновление

```powershell
Stop-Service CanonCAPTIPP
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\' -Force
Start-Service CanonCAPTIPP
```

Новый worker извлекается из нового exe автоматически. Старые
`capt_pwg_worker_*.exe` в `C:\ProgramData\CanonCAPTIPP` можно удалить, когда
служба остановлена.

Или просто запустите новый `.\capt_ipp_server.exe --install`: он обновит
службу и очередь.

---

## 7. Удаление

```powershell
.\capt_ipp_server.exe --uninstall
```

Встроенный скрипт:

- останавливает и удаляет службу `CanonCAPTIPP`;
- удаляет Canon-очереди и WSD-порты;
- удаляет `C:\Program Files\CanonCAPTIPP` и `C:\ProgramData\CanonCAPTIPP`.

TheLane не трогает. Чтобы сохранить файлы, используйте PowerShell-скрипт:

```powershell
.\scripts\uninstall-ipp-server.ps1 -KeepFiles
```

---

## 8. Устранение неполадок

### 8.1. `Add-Printer` падает с ошибкой WSD/IPP

Текст:

> Драйвер принтера не установлен, так как принтер недоступен по протоколу
> WSD или IPP. Проверьте, что URL-адрес или UUID принтера верны, а служба
> печати доступна на целевом устройстве.

Причины и действия:

1. **Служба не запущена** — `Get-Service CanonCAPTIPP`, `Start-Service`.
2. **Порт не слушается** — `Get-NetTCPConnection -LocalPort 20631`.
3. **Пустой `printer-uuid`** — установлен старый exe. Пересоберите/скачайте
   `v0.4.0`, где инициализация выполняется и в service-режиме.
4. **Занятый/битый URL** — удалите старую очередь и WSD-порт:
   ```powershell
   Get-Printer | Where-Object { $_.Name -like 'Canon LBP-810*' } | Remove-Printer -Confirm:$false
   Get-PrinterPort | Where-Object { $_.Name -like 'WSD-*' } | Remove-PrinterPort
   Restart-Service Spooler
   ```
5. **Порт 20631 занят другим процессом** — см. 8.4.

### 8.2. Очередь есть, но задания не уходят

```powershell
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 80
```

Что искать:

- `IPP op=2` или `op=6` — задание дошло до сервера;
- `worker copy 1/1` — worker запущен;
- `NATIVE_STREAM_COMPLETED pages=1` — страница отправлена;
- `CAPT_WORKER_WAIT media-empty` — нет бумаги;
- `MIS_PRINT` — замятие/ошибка принтера.

### 8.3. Задание висит в `Printing`

Это нормально, пока worker ждёт бумагу или принтер занят. Проверьте лоток и
индикаторы. После загрузки бумаги worker продолжит сам; заново отправлять
задание не нужно.

Если задание висит без `media-empty`:

```powershell
Restart-Service CanonCAPTIPP
Restart-Service Spooler
```

### 8.4. Порт 20631 занят

```powershell
Get-NetTCPConnection -LocalPort 20631 -State Listen |
  Select-Object LocalAddress,LocalPort,OwningProcess
Get-Process -Id <OwningProcess>
```

Если это не `capt_ipp_server`, освободите порт или установите сервер на
другой порт:

```powershell
sc.exe config CanonCAPTIPP binPath= '"C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe" --service --port 20632 --workdir "C:\ProgramData\CanonCAPTIPP"'
Restart-Service CanonCAPTIPP
```

После смены порта удалите старую очередь/порт и создайте очередь на новом
URL.

### 8.5. `PrinterStatus=Error`

1. `Get-PrintJob` — удалите застрявшее задание.
2. `Restart-Service Spooler`.
3. Проверьте событие:

   ```powershell
   Get-WinEvent -LogName 'Microsoft-Windows-PrintService/Admin' -MaxEvents 20
   ```

4. Проверьте принтер: нет бумаги, замятия, `MIS_PRINT`.
5. Перезагрузите принтер по питанию, затем `Restart-Service CanonCAPTIPP`.

### 8.6. Принтер печатает чёрный лист

Сервер запрашивает только `sgray_8` (8-bit). Если чёрный лист всё равно
выходит, проверьте, что установлен `v0.4.0`, и удалите старую очередь:
она могла быть создана, когда сервер рекламировал `black_1`.

### 8.7. Нужно вернуть TheLane

```powershell
Stop-Service CanonCAPTIPP
Set-Service CanonCAPTDriver -StartupType Automatic
Start-Service CanonCAPTDriver
```

Затем создайте очередь TheLane (`Canon LBP-810`) его установщиком. Две
службы могут работать одновременно, но печатать в один USB-принтер
одновременно нельзя: останавливайте нашу службу перед использованием
TheLane.

### 8.8. После перезапуска службы задание не напечаталось

Это ожидаемо, если задание было в состоянии `printing`: исход неизвестен
(страница могла выйти частично). Сервер помечает его `aborted` и не
перепечатывает, чтобы не получить дубль. Проверьте
`C:\ProgramData\CanonCAPTIPP\jobs\job-N.state` и `server.log`; при
необходимости отправьте задание заново.

### 8.9. `printer-state=5`, причина `media-empty`

Это не ошибка сервера: CAPT-статус сообщает, что нет бумаги. Загрузите
лоток; worker продолжит печать сам, если уложится в таймаут задания
(`--job-timeout`, по умолчанию 300 с). Иначе задание завершится `aborted`,
и его нужно отправить заново.

### 8.10. Нужно проверить PWG без печати

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
# worker можно запустить вручную:
& 'C:\ProgramData\CanonCAPTIPP\capt_pwg_worker_<hash>.exe' `
  --native-pwg-session-stream .\job.pwg --page-ranges 1-3 --dry-run
```

`--dry-run` декодирует PWG, применяет диапазон страниц и `--fit`, но не
открывает USB.

---

## 9. Ручная диагностика

### Статус CAPT

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --help
```

Диагностические утилиты из сборки:

```powershell
.\build\Release\getstatus_usb.exe
.\build\Release\rawstatus.exe
```

### Прямая печать PBM

```powershell
.\build\Release\printpbm_usb.exe .\test.pbm
```

### Console-режим сервера

Для отладки можно запустить сервер в консоли на отдельном порту:

```powershell
.\build\Release\capt_ipp_server.exe --console --port 18632 `
  --workdir "$env:TEMP\CanonCAPTIPP-test"
```

И создать тестовую очередь:

```powershell
Add-Printer -IppURL 'http://127.0.0.1:18632/ipp/print'
```

Не забудьте удалить тестовую очередь и остановить консольный сервер.

---

## 10. Как обрабатывается задание

1. Приложение печатает в очередь `Canon LBP-810-1120`.
2. Спулер и `Microsoft IPP Class Driver` формируют PWG Raster
   (`image/pwg-raster`, 8-bit sGray).
3. `capt_ipp_server.exe` принимает `Print-Job` или
   `Create-Job` + `Send-Document`, сохраняет `job-N.pwg` и запускает worker.
4. Worker декодирует PWG, переводит в 1-bit, собирает SCoA, кодирует CAPT v1
   и отправляет через USBPRINT.
5. Сервер ждёт завершения каждой копии, обновляет `job-state` и
   `job-impressions-completed`.
6. При нехватке бумаги worker ждёт (`media-empty`), задание остаётся
   `printing`; после загрузки бумаги печать продолжается.

Поддерживаемые IPP-операции:

- `Print-Job` (0x0002);
- `Validate-Job` (0x0004);
- `Create-Job` (0x0005);
- `Send-Document` (0x0006);
- `Cancel-Job` (0x0008);
- `Get-Job-Attributes` (0x0009);
- `Get-Jobs` (0x000A);
- `Get-Printer-Attributes` (0x000B).

---

## 11. Ограничения и безопасность

- CAPT v1: LBP-810/1120; вероятно 800/1210/3200, но не проверялись.
- A4/Letter, 600 dpi, 1-bit, simplex.
- Только `image/pwg-raster`; XPS/PDF напрямую не принимаются.
- Один принтер на экземпляр сервера.
- Бинарники не подписаны. Для распространения нужна подпись Authenticode
  и проверка SHA-256.
- Служба работает как LocalSystem и слушает только `127.0.0.1`; не
  открывайте порт в сеть.
- `C:\ProgramData\CanonCAPTIPP` доступен для записи SYSTEM и
  администраторам; не ослабляйте ACL.
- Проект не связан с Canon. Используйте на свой риск.

---

## 12. Приложение: старый путь TheLane

Старые скрипты (`patch-installer-0.0.59.ps1`,
`finish-clean-install.ps1`, `recover-queue.ps1`, `restore-and-test.ps1`)
оставлены в репозитории для истории и восстановления. Они не нужны для
штатной установки `v0.4.0`.

Если вы используете TheLane:

- его служба называется `CanonCAPTDriver`;
- очередь обычно `Canon LBP-810`;
- worker TheLane поддерживает только LBP-810 и неверно обрабатывает
  частичные задания;
- наши скрипты установки отключают его автоматически.

Для чистой установки нашего пути TheLane должен быть остановлен и
отключён; файлы можно оставить.
