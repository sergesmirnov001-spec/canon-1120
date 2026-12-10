# Чистая установка v0.2.0 — краткая шпаргалка

Актуально для собственной службы `CanonCAPTIPP` (без TheLane).
Полное руководство: [`ru/INSTALL.md`](ru/INSTALL.md).

## 1. Проверить базу

```powershell
Get-Service Spooler
Get-PrinterDriver -Name 'Microsoft IPP Class Driver'
Get-PnpDevice -Class USB | Where-Object { $_.InstanceId -like '*VID_04A9&PID_262B*' }
```

`Spooler` — Running, драйвер есть, устройство — OK.

## 2. Установить

Нужен один файл `capt_ipp_server.exe` (worker внутри).

```powershell
Set-ExecutionPolicy -Scope Process Bypass -Force
.\scripts\install-ipp-server.ps1 -ServerPath .\capt_ipp_server.exe
```

Скрипт отключит TheLane, создаст службу `CanonCAPTIPP` на порту 20631,
проверит `printer-uuid`, создаст очередь `Canon LBP-810-1120` и напечатает
тест.

## 3. Проверить

```powershell
Get-Service CanonCAPTIPP
Get-NetTCPConnection -LocalPort 20631 -State Listen
Get-Printer -Name 'Canon LBP-810-1120'
"hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
```

Лог: `C:\ProgramData\CanonCAPTIPP\server.log`.

## 4. Если что-то не так

| Симптом | Действие |
|---|---|
| `Add-Printer` — ошибка WSD/IPP | Проверить службу, порт и `printer-uuid` |
| Задание висит в Printing | Проверить бумагу (`media-empty`) |
| `PrinterStatus=Error` | `Restart-Service Spooler`, удалить задание |
| Нужен старый путь | `Set-Service CanonCAPTDriver -StartupType Automatic; Start-Service CanonCAPTDriver` |

## 5. Удалить

```powershell
.\scripts\uninstall-ipp-server.ps1
```

---

Исторический путь через TheLane 0.0.59 описан в `docs/NOTES.md` и старых
скриптах `patch-installer-0.0.59.ps1`, `finish-clean-install.ps1`,
`recover-queue.ps1`, `restore-and-test.ps1`. Для v0.2.0 он не нужен.
