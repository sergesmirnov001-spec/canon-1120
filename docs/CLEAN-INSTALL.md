# Установка на чистую Windows 11 x64

Важно: это **не самостоятельный INF-драйвер**. Наш код — это worker + PWG/CAPT
транспорт, который работает поверх IPP-службы TheLane 0.0.59. На чистой системе
нужен базовый установщик TheLane, после чего мы заменяем его worker и
завершаем настройку очереди.

## Требования

- Windows 11 x64, полная сборка (не урезанная).
- Права администратора.
- Служба `Spooler` работает.
- Canon LBP-810/1120 подключён по USB, устройство `USB Printing Support`
  (`usbprint`) присутствует.
- Установщик TheLane 0.0.59-r4:
  `CanonCAPTDriver-Setup-x64.exe`
  SHA-256 `0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D`.
- Наш `capt_pwg_worker.exe`:
  - собрать из репозитория, или
  - скачать из GitHub Release.

## 1. Включить спулер

В elevated PowerShell:

```powershell
Set-Service Spooler -StartupType Automatic
Start-Service Spooler
Get-Service Spooler
```

Ожидается `Running`.

## 2. Собрать worker (если нет готового)

На машине с Visual Studio Build Tools:

```powershell
cd C:\path\to\canon-810-1120
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target capt_pwg_worker
```

Результат: `build\Release\capt_pwg_worker.exe`.

Либо скачать `capt_pwg_worker.exe` из Release этого репозитория.

## 3. Пропатчить установщик TheLane

Установщик 0.0.59 падает на чистой системе в `AssertNoLegacyTask()`:
.NET кидает `FileNotFoundException`, а код ловит `COMException`.

```powershell
cd C:\path\to\canon-810-1120
.\scripts\patch-installer-0.0.59.ps1 `
  -InputPath C:\Users\you\Downloads\CanonCAPTDriver-Setup-x64.exe
```

Скрипт проверяет SHA-256 и заменяет 5 байт вызова на `nop`; рядом появится
`CanonCAPTDriver-Setup-x64.patched.exe`.

## 4. Запустить патченный установщик

Запустить **от администратора**, подтвердить установку.

Ожидаемое поведение на Windows 11:

- установщик создаёт службу и очередь;
- затем падает на `Create directed IPP printer: Missing provider return code`
  (баг `MSFT_Printer.AddByAdaptivePort` на Windows 11);
- очередь `Canon LBP-810` при этом уже может существовать.

Это нормально. Не запускайте установщик повторно поверх частичной установки.

Если установщик упал **раньше** — на `Register/reuse Microsoft IPP Class Driver`
или `Create virtual-account SCM service` — службы/очереди может не быть.
Проверьте:

```powershell
Get-Service CanonCAPTDriver
Get-Printer
Test-Path 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe'
```

Если службы нет, установщик не дошёл до её создания; повторный запуск обычно
проходит дальше. Урезанная Windows без inbox IPP-компонентов не подойдёт.

## 5. Завершить установку нашим worker’ом

В elevated PowerShell:

```powershell
cd C:\path\to\canon-810-1120
.\scripts\finish-clean-install.ps1
```

Скрипт:

1. делает backup `capt_queue_service.exe.lbp810-orig`;
2. если очереди нет — поднимает службу в offline-режиме и создаёт
   `Canon LBP-810` через `Add-Printer -IppURL`;
3. ставит `capt_pwg_worker.exe` как `capt_usb_worker.exe`;
4. переводит службу на `--cpp-native-acceptance`, auto-start, запускает;
5. проверяет listener `127.0.0.1:18631`;
6. создаёт объединённую очередь `Canon LBP-810-1120` и startup-task
   `CanonCAPT-CombinedName` (если не указан `-SkipCombinedName`).

## 6. Проверка

```powershell
Get-Printer
"hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
```

При отсутствии бумаги worker печатает `CAPT_WORKER_WAIT media-empty` и ждёт;
загрузите лист, задание продолжится.

После перезагрузки startup-task переименует очередь в `Canon LBP-810-1120`
после старта службы. Проверьте печать ещё раз после reboot.

## 7. Удаление

```powershell
# elevated
Unregister-ScheduledTask -TaskName 'CanonCAPT-CombinedName' -Confirm:$false
Stop-Service CanonCAPTDriver -Force
Get-Printer | Where-Object Name -like '*LBP-810*' | Remove-Printer -Confirm:$false
sc.exe delete CanonCAPTDriver
Remove-Item 'C:\Program Files\CanonCAPTDriver' -Recurse -Force
Remove-Item 'C:\ProgramData\CanonCAPTDriver' -Recurse -Force
```

TheLane-установщик не записал `install.manifest` при неудачной установке,
поэтому штатный uninstall может быть недоступен; удаление ручное.

## Известные проблемы

| Симптом | Причина / решение |
|---|---|
| `Windows Spooler not running` | Включить `Spooler` (шаг 1). |
| `FileNotFoundException` в `AssertNoLegacyTask` | Патч установщика (шаг 3). |
| `Missing provider return code` | Баг Win11; установка продолжится вручную (шаг 5). |
| `CAPT IPP route not verified` | Служба ждёт очередь `Canon LBP-810`; не переименовывайте её вручную до старта. Startup-task делает swap. |
| Job `Error, Printing, Retained` с `PagesPrinted=1` | Спулер иногда не получает TotalPages; страница при этом печатается. Снять job: `Get-PrintJob ... | Remove-PrintJob`; при зависании — `Restart-Service Spooler`. |
| Нет печати после reboot | Проверить `CanonCAPT-CombinedName` и `host.log`; служба должна быть `Running`. |

## Безопасность

TheLane installer/service и наш worker не подписаны. SmartScreen может
предупреждать. Используйте только файлы, которые вы собрали/скачали из
доверенного источника, и проверяйте SHA-256.
