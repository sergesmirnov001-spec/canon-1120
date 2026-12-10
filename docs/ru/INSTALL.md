# Canon LBP-810/1120 на Windows 11 x64 — полное руководство по установке

Ревизия документа: 2026-12-10. Репозиторий: `sergesmirnov001-spec/canon-810-1120` (private).
Проверено на: Canon LASER SHOT LBP-1120, Windows 11 x64 (10.0.22631), USB `VID_04A9&PID_262B`.

---

## 1. Что это такое

Это **userspace-мост**, а не обычный INF-драйвер:

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> IPP endpoint 127.0.0.1:18631 (служба TheLane)
  -> capt_pwg_worker.exe (наш код)
  -> libcapt: SCoA + CAPT v1
  -> usbprint.sys
  -> Canon LBP-810/1120
```

Компоненты:

- **TheLane Canon CAPT Driver 0.0.59** — сторонняя закрытая служба, создаёт IPP-порт,
  очередь и принимает задания от Windows. В репозиторий не входит.
- **Наш `capt_pwg_worker.exe`** — заменяет закрытый LBP-810-only worker:
  - декодирует PWG Raster от Microsoft IPP Class Driver;
  - переводит 8-bit `sgray_8` в 1-bit;
  - сжимает SCoA через `libcapt`;
  - отправляет CAPT v1 через USBPRINT.
- **Скрипты** — установка, восстановление, переименование очереди, startup-task.

Почему так: Microsoft с 2026 сворачивает классические v3/v4-драйверы, а
`Microsoft IPP Class Driver` — inbox-компонент, не требующий подписи драйвера.
TheLane уже реализует IPP-сервер и очередь; мы заменяем только проблемный
LBP-810 worker.

### Статус

- LBP-1120: физическая печать подтверждена.
- Прямой тест `libcapt` (PBM) напечатал страницу A4 600 dpi.
- Полный путь через IPP-службу: job завершился `state=9 blocked=0`,
  `PagesPrinted=1`, страница вышла.
- LBP-810: должен работать (CAPT v1), отдельно на железе не проверялся.
- LBP-2900/3000/3010/3100/6000 (CAPT v2) **не поддерживаются** — другой протокол
  и Hi-SCoA; смотрите `mounaiban/captdriver`.

---

## 2. Требования

### Обязательно

- Windows 11 x64, **полная** сборка (не урезанная: нужны Print Spooler,
  Microsoft IPP Class Driver, направленный IPP discovery provider).
- Права администратора.
- Canon LBP-810 или LBP-1120, подключённый по USB.
- Устройство `USB Printing Support` (`usbprint.sys`) в Диспетчере устройств.
- Служба `Spooler` работает.
- Установщик TheLane 0.0.59-r4:
  - файл `CanonCAPTDriver-Setup-x64.exe`;
  - SHA-256 `0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D`.
- Наш `capt_pwg_worker.exe`:
  - из GitHub Release `v0.1.0`, или
  - собранный из исходников (нужны Visual Studio Build Tools + CMake).

### Не требуется

- Подписанный драйвер Canon.
- Отключение проверки подписи драйверов.
- Node.js, PowerShell-модули из интернета, Visual C++ Redistributable.
- Интернет на целевой машине после скачивания файлов.

### Проверка железа

```powershell
Get-PnpDevice -PresentOnly |
  Where-Object { $_.InstanceId -like '*VID_04A9*' } |
  Select-Object Class, FriendlyName, Status, InstanceId
```

Ожидается строка с `USB\VID_04A9&PID_260A` (LBP-810) или
`USB\VID_04A9&PID_262B` (LBP-1120), `Status = OK`.

---

## 3. Перед установкой: чек-лист

1. Принтер включён, бумага загружена, крышка закрыта.
2. USB-кабель подключён напрямую, без VM/USB-over-IP.
3. В Диспетчере устройств — `USB Printing Support`, без жёлтых значков.
4. Служба `Spooler` — `Running`.
5. Скачаны:
   - официальный установщик TheLane;
   - наш worker (Release или сборка);
   - репозиторий/скрипты.
6. Проверена SHA-256 установщика.
7. Открыт **elevated PowerShell** (Запуск от имени администратора).

---

## 4. Быстрая шпаргалка

```powershell
# 1. Спулер
Set-Service Spooler -StartupType Automatic
Start-Service Spooler

# 2. Патч установщика (обычный PowerShell)
cd C:\path\to\canon-810-1120
.\scripts\patch-installer-0.0.59.ps1 `
  -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe

# 3. Запустить CanonCAPTDriver-Setup-x64.patched.exe ОТ АДМИНИСТРАТОРА.
#    Ожидаемо упадёт на "Missing provider return code" после создания очереди.

# 4. Elevated PowerShell:
.\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe

# 5. Проверка
"hello" | Out-Printer -Name 'Canon LBP-810-1120'
```

---

## 5. Подробная установка

### 5.1. Включить спулер

На чистой Windows 11 спулер обычно включён. Если он отключён оптимизатором/образом:

```powershell
Set-Service Spooler -StartupType Automatic
Start-Service Spooler
Get-Service Spooler
```

Должно быть `Running`. Без спулера установщик падает:

```
Windows Spooler not running
```

### 5.2. Проверить USBPRINT

```powershell
Get-PnpDevice -PresentOnly |
  Where-Object { $_.InstanceId -like '*VID_04A9*' } |
  Format-List Class, FriendlyName, Status, InstanceId
```

Если устройства нет:

- проверьте кабель/порт;
- `USB Printing Support` должен стоять автоматически (класс 07);
- не устанавливайте WinUSB/libusb на это устройство — нужен `usbprint.sys`.

### 5.3. Скачать установщик TheLane

```powershell
$url = 'https://github.com/TheLane/Canon-LBP-810-Windows-10-11-x64-Driver/releases/download/v0.0.59-r4/CanonCAPTDriver-Setup-x64.exe'
Invoke-WebRequest $url -OutFile "$env:USERPROFILE\Downloads\CanonCAPTDriver-Setup-x64.exe"
Get-FileHash "$env:USERPROFILE\Downloads\CanonCAPTDriver-Setup-x64.exe" -Algorithm SHA256
```

Ожидаемый хеш:

```
0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D
```

Если хеш другой — это другая версия; скрипт патча откажется работать.

### 5.4. Пропатчить установщик

Установщик 0.0.59 на чистой системе падает в `AssertNoLegacyTask()`:
`Schedule.Service.GetFolder("\")`/`GetTask("CanonCAPTDriver-Queue")` возвращает
`0x80070002`, .NET Dynamic COM кидает `FileNotFoundException`, а код ловит
только `COMException`. В результате — падение preflight.

Патч: заменить 5 байт вызова `AssertNoLegacyTask()` на `nop`.

```powershell
cd C:\path\to\canon-810-1120
.\scripts\patch-installer-0.0.59.ps1 `
  -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe
```

Скрипт:

- проверяет SHA-256;
- проверяет байты в offset `0xBD4` (`28 59 00 00 06`);
- заменяет их на `00 00 00 00 00`;
- пишет `CanonCAPTDriver-Setup-x64.patched.exe`.

Оригинал не изменяется.

### 5.5. Запустить патченный установщик

Запустить **от администратора**:

```
CanonCAPTDriver-Setup-x64.patched.exe
```

Подтвердить установку.

Ожидаемый сценарий на Windows 11:

1. `Verify embedded package` — OK.
2. `Windows inbox IPP provider preflight` — OK.
3. `Register/reuse Microsoft IPP Class Driver` — OK (обычно).
4. `Create protected code directories` — OK.
5. `Extract verified package` — OK.
6. `Create virtual-account SCM service` — OK.
7. `Start offline discovery service` — OK.
8. `Create directed IPP printer` — **FAIL**:

   ```
   Missing provider return code
   ```

   Это баг `MSFT_Printer.AddByAdaptivePort` на Windows 11: очередь создаётся,
   но WMI не возвращает `ReturnValue`, установщик считает это ошибкой.

9. `Guarded rollback` — может не сработать: `Unknown queue may have been created;
   preserve state`. Служба/очередь остаются.

**Не запускайте установщик повторно** поверх частичной установки.

Проверьте состояние:

```powershell
Get-Service CanonCAPTDriver
Get-Printer
Test-Path 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe'
Test-Path 'C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe'
```

Типичный результат: служба `Stopped` или `Running` с
`--cpp-offline-acceptance`, очередь `Canon LBP-810` существует.

Если установщик упал **раньше** и службы/бинарника нет — см. раздел
«Установщик не создал службу» в troubleshooting.

### 5.6. Получить worker

Вариант A — Release:

```
https://github.com/sergesmirnov001-spec/canon-810-1120/releases/tag/v0.1.0
```

Скачать `capt_pwg_worker.exe`.

Вариант B — сборка:

```powershell
cd C:\path\to\canon-810-1120
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target capt_pwg_worker
```

Результат: `build\Release\capt_pwg_worker.exe`.

### 5.7. Завершить установку

В elevated PowerShell:

```powershell
cd C:\path\to\canon-810-1120
.\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe
```

Если worker из Release лежит в текущей папке:

```powershell
.\scripts\finish-clean-install.ps1 -WorkerPath .\capt_pwg_worker.exe
```

Что делает скрипт:

1. Останавливает службу.
2. Делает backup `capt_queue_service.exe.lbp810-orig` (если его нет).
3. Если очередь `Canon LBP-810` отсутствует:
   - временно ставит службе `--cpp-offline-acceptance`;
   - запускает её через SCM;
   - ждёт listener на `127.0.0.1:18631`;
   - создаёт очередь через `Add-Printer -IppURL`;
   - останавливает службу.
4. Копирует наш worker в `capt_usb_worker.exe`.
5. Пишет `migration.json` (если нет).
6. Ставит `--cpp-native-acceptance`, `Automatic`, запускает службу.
7. Проверяет listener и `host.log` на `SCM_FAILED`.
8. Создаёт объединённую очередь `Canon LBP-810-1120` и startup-task
   `CanonCAPT-CombinedName` (если не указан `-SkipCombinedName`).

Если не нужна объединённая очередь:

```powershell
.\scripts\finish-clean-install.ps1 -WorkerPath .\build\Release\capt_pwg_worker.exe -SkipCombinedName
```

Тогда останется `Canon LBP-810`.

### 5.8. Объединённое имя и перезагрузка

Служба TheLane при старте проверяет имя очереди `Canon LBP-810`.
Поэтому очередь нельзя просто оставить `Canon LBP-810-1120`:
при следующем старте служба напишет `CAPT IPP route not verified`.

`finish-clean-install.ps1` (и `finalize-combined-name.ps1`) создают задачу
`CanonCAPT-CombinedName`, которая при boot:

1. ждёт спулер;
2. останавливает службу;
3. переименовывает `Canon LBP-810-1120` → `Canon LBP-810`;
4. запускает службу;
5. ждёт listener;
6. переименовывает `Canon LBP-810` → `Canon LBP-810-1120`;
7. ставит очередь по умолчанию.

Задача работает как SYSTEM, at startup, delay 20 секунд. Лог:

```
C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log
```

Проверить задачу:

```powershell
Get-ScheduledTask -TaskName 'CanonCAPT-CombinedName'
```

### 5.9. Тестовая печать

```powershell
"Canon LBP-810/1120 test $(Get-Date -Format o)" |
  Out-Printer -Name 'Canon LBP-810-1120'
```

Проверить:

```powershell
Get-PrintJob -PrinterName 'Canon LBP-810-1120'
Get-Printer -Name 'Canon LBP-810-1120'
```

Если бумаги нет, worker напишет в лог службы
`CAPT_WORKER_WAIT media-empty` и будет ждать до 5 минут. Загрузите лист.

Иногда спулер показывает:

```
JobStatus : Error, Printing, Retained
PagesPrinted : 1
TotalPages : 0
```

Страница при этом печатается. Это косметический баг IPP/спулера.
Снять задание:

```powershell
Get-PrintJob -PrinterName 'Canon LBP-810-1120' | Remove-PrintJob
```

Если job завис в `Deleting`:

```powershell
Restart-Service Spooler
```

### 5.10. Проверка после reboot

1. Перезагрузить Windows.
2. Проверить:

   ```powershell
   Get-Service CanonCAPTDriver
   Get-Printer
   Get-ScheduledTask -TaskName 'CanonCAPT-CombinedName'
   ```

3. Напечатать тестовую страницу.

Если служба не поднялась — смотреть `host.log` и `startup-swap.log`.

---

## 6. Ручная установка без `finish-clean-install.ps1`

Если скрипт недоступен, те же шаги вручную (elevated PowerShell):

```powershell
$service = 'CanonCAPTDriver'
$exe = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe'
$worker = 'C:\Program Files\CanonCAPTDriver\bin\capt_usb_worker.exe'

# 0. Backup
Copy-Item $exe "$exe.lbp810-orig" -ErrorAction SilentlyContinue

# 1. Если очереди нет — offline-режим
Stop-Service $service -Force
$cim = Get-CimInstance Win32_Service -Filter "Name='$service'"
Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{
  PathName = '"' + $exe + '" --cpp-offline-acceptance'
}
Start-Service $service
Start-Sleep 4
Add-Printer -IppURL 'http://127.0.0.1:18631/ipp/print'
Stop-Service $service -Force

# 2. Worker
Copy-Item 'C:\path\to\capt_pwg_worker.exe' $worker -Force

# 3. Native
$cim = Get-CimInstance Win32_Service -Filter "Name='$service'"
Invoke-CimMethod -InputObject $cim -MethodName Change -Arguments @{
  PathName = '"' + $exe + '" --cpp-native-acceptance'
}
Set-Service $service -StartupType Automatic
Start-Service $service
```

Проверка:

```powershell
Get-NetTCPConnection -LocalPort 18631 -State Listen
Get-Service CanonCAPTDriver
```

---

## 7. Диагностика

### 7.1. Где логи

| Что | Путь |
|---|---|
| Установщик | `C:\ProgramData\CanonCAPTSetup-<guid>\setup.log` |
| Служба, запуск | `C:\ProgramData\CanonCAPTDriver\acceptance\run-<pid>-<id>\host.log` |
| Очередь и задания | `C:\ProgramData\CanonCAPTDriver\acceptance\native-queue-v2\*.journal` |
| Startup-task | `C:\ProgramData\CanonCAPTDriver\acceptance\startup-swap.log` |

`host.log` успешного старта:

```
SCM_CPP_PHYSICAL_CANDIDATE
SCM_RUNNING_CPP; listener=127.0.0.1:18631; pid=...
CPP_QUEUE_FINAL id=... state=9 blocked=0
```

`state=9 blocked=0` — задание завершено. `state=8 blocked=1` — проблема
(нет бумаги, замятие, ошибка печати).

### 7.2. Проверка IPP

PowerShell-запрос `Get-Printer-Attributes` к `127.0.0.1:18631`
(см. `docs/ru/REFERENCE.md`) должен вернуть `printer-name`, `image/pwg-raster`,
`pwg-raster-document-type-supported = black_1, sgray_8`.

### 7.3. Проверка CAPT/USB

```powershell
# прямой статус (не запускать одновременно с печатью)
.\build\Release\getstatus_usb.exe `
  '\\?\USB#VID_04A9&PID_262B#015A03qO#{28d78fad-5a12-11d1-ae5b-0000f803a8c2}'
```

Ожидается `CAPT_EXT_STATUS received`, `ready=1`, `paper=0x80` при бумаге.
`engine=0x200` — `NO_PRINT_PAPER`.

---

## 8. Troubleshooting

| Ошибка | Причина | Решение |
|---|---|---|
| `Windows Spooler not running` | Спулер отключён | `Set-Service Spooler -StartupType Automatic; Start-Service Spooler` |
| `FileNotFoundException` в `AssertNoLegacyTask` | Баг установщика | Патч `patch-installer-0.0.59.ps1` |
| `Missing provider return code` | Баг Win11 `AddByAdaptivePort` | Продолжить `finish-clean-install.ps1` |
| `CAPT IPP route not verified` | Очередь называется не `Canon LBP-810` при старте службы | Не переименовывать вручную; использовать startup-task / восстановить 810 |
| `Offline IPP endpoint did not start` | Службу запускали обычным процессом | Offline-режим только через SCM (скрипт делает это) |
| `The specified port does not exist` | `Add-Printer` без порта | Сначала `Add-Printer -IppURL` или offline-служба |
| Job `Error, Printing, Retained`, `PagesPrinted=1` | Спулер не получил TotalPages | Снять job; `Restart-Service Spooler` |
| `NO_PRINT_PAPER` / долгое ожидание | Нет бумаги | Загрузить лист; worker продолжит |
| `LBP810 not found` в старом worker | TheLane worker ищет PID 260A | Заменить worker на наш `capt_pwg_worker.exe` |
| `unexpected LBP-810 info; no reserve` | TheLane worker не поддерживает 1120 | Наш libcapt worker |
| Служба не стартует после reboot | Startup-task не выполнился | `Get-ScheduledTask`, `startup-swap.log`, запустить задачу вручную |
| `Access denied` при `Add-Printer`/`Add-PrinterPort` | Нужны права администратора | Elevated PowerShell |

### Установщик не создал службу

Если нет `capt_queue_service.exe`/службы, `finish-clean-install.ps1` не сможет
завершить установку. Проверьте `setup.log`. Вероятные причины:

- урезанная Windows без IPP-компонентов;
- установщик упал на `Register/reuse Microsoft IPP Class Driver`;
- предыдущая частичная установка.

Что сделать:

1. Перезагрузиться (освободить порт/службу).
2. Убедиться, что `Spooler` работает.
3. Запустить патченный установщик ещё раз.
4. Если снова падает до создания службы — пришлите `setup.log`; возможно,
   потребуется вручную зарегистрировать `Microsoft IPP Class Driver`
   (`Add-PrinterDriver -Name "Microsoft IPP Class Driver"`) или использовать
   полную Windows.

### Служба стартует, но задания не доходят

Проверить:

```powershell
Get-NetTCPConnection -LocalPort 18631 -State Listen
Get-Printer
Get-PrintJob
Get-Content (Get-ChildItem 'C:\ProgramData\CanonCAPTDriver\acceptance\run-*\host.log' |
  Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
```

Если в `native-queue-v2` нет нового `.journal`, job не дошёл до службы:
порт/очередь/имя. Если journal есть, но `uncertain` — worker/принтер.

---

## 9. Обновление

1. Собрать/скачать новый `capt_pwg_worker.exe`.
2. Elevated:

   ```powershell
   .\scripts\install-worker.ps1 -WorkerPath .\capt_pwg_worker.exe
   ```

3. Проверить тестовую печать.
4. Startup-task/очередь не трогать.

---

## 10. Удаление

```powershell
# elevated
Unregister-ScheduledTask -TaskName 'CanonCAPT-CombinedName' -Confirm:$false
Stop-Service CanonCAPTDriver -Force
Get-Printer | Where-Object { $_.Name -like '*LBP-810*' } |
  ForEach-Object { Remove-Printer -Name $_.Name -Confirm:$false }
sc.exe delete CanonCAPTDriver
Remove-Item 'C:\Program Files\CanonCAPTDriver' -Recurse -Force
Remove-Item 'C:\ProgramData\CanonCAPTDriver' -Recurse -Force
Restart-Service Spooler
```

`Microsoft IPP Class Driver` — inbox, отдельно не удаляется.

---

## 11. Безопасность

- TheLane установщик и наш worker **не подписаны**.
- SmartScreen может предупреждать; проверяйте SHA-256.
- Классический драйвер не устанавливается, поэтому подпись драйвера не нужна.
- Для распространения рекомендуется подписать `capt_pwg_worker.exe` и скрипты
  Authenticode-сертификатом.
- IPP-служба слушает только `127.0.0.1`; не открывайте порт 18631 наружу.
- Не отключайте UAC/проверку драйверов ради установки.

---

## 12. Ограничения

- Только CAPT v1: LBP-810/1120 (и, вероятно, 800/1210/3200).
- Только A4/Letter, 600 dpi, 1 bit, односторонняя печать.
- Нет сканирования/статуса тонера в UI (только базовые job states).
- Нет автоматического обновления; обновление вручную.
- Зависимость от закрытого TheLane IPP-слоя.
- Комбинированное имя `Canon LBP-810-1120` требует startup-task; `/` в имени
  принтера Windows запрещён, поэтому используется дефис.

---

## 13. Файлы репозитория

| Файл | Назначение |
|---|---|
| `src/capt_pwg_worker.cpp` | Основной worker |
| `src/UsbPrintStreambuf.hpp` | USBPRINT-транспорт |
| `src/printpbm_usb.cpp` | Прямой тест PBM |
| `src/getstatus_usb.cpp` | CAPT-статус |
| `src/pwgdecode.cpp` | PWG → PBM |
| `src/rawstatus.cpp`, `src/rawseq.cpp` | Низкоуровневые пробы |
| `scripts/patch-installer-0.0.59.ps1` | Патч установщика |
| `scripts/finish-clean-install.ps1` | Финализация чистой установки |
| `scripts/finalize-combined-name.ps1` | Имя 810-1120 + startup-task |
| `scripts/recover-queue.ps1` | Восстановление очереди |
| `scripts/restore-and-test.ps1` | Восстановление 810 + тест + rename |
| `scripts/patch-service-name.ps1` | Патч имени в службе |
| `docs/ru/REFERENCE.md` | Протокол, PWG, CAPT, внутренности |

---

## 14. Ссылки

- Репозиторий: `https://github.com/sergesmirnov001-spec/canon-810-1120`
- Release worker: `https://github.com/sergesmirnov001-spec/canon-810-1120/releases/tag/v0.1.0`
- TheLane installer: `https://github.com/TheLane/Canon-LBP-810-Windows-10-11-x64-Driver`
- libcapt: `https://github.com/darkvision77/libcapt`
- mounaiban/captdriver (CAPT v2): `https://github.com/mounaiban/captdriver`
