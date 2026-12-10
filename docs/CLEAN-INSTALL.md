# Чистая установка v0.5.0 — краткая шпаргалка

Актуально для собственной службы `CanonCAPTIPP`.
Полное руководство: [`ru/INSTALL.md`](ru/INSTALL.md).

## 1. Проверить базу

```powershell
Get-Service Spooler
Get-PrinterDriver -Name 'Microsoft IPP Class Driver'
Get-PnpDevice -Class USB | Where-Object { $_.InstanceId -like '*VID_04A9&PID_262B*' }
```

`Spooler` — Running, драйвер есть, устройство — OK.

## 2. Установить

Нужен один файл `capt_ipp_server.exe` (worker и установщик внутри).

```powershell
.\capt_ipp_server.exe --install
```

Скрипт создаст службу `CanonCAPTIPP` на порту 20631, проверит
`printer-uuid`, создаст очередь `Canon LBP-1120` и напечатает тест.

## 3. Проверить

```powershell
Get-Service CanonCAPTIPP
Get-NetTCPConnection -LocalPort 20631 -State Listen
Get-Printer -Name 'Canon LBP-1120'
"hello 1120" | Out-Printer -Name 'Canon LBP-1120'
```

Лог: `C:\ProgramData\CanonCAPTIPP\server.log`.

## 4. Если что-то не так

| Симптом | Действие |
|---|---|
| `Add-Printer` — ошибка WSD/IPP | Проверить службу, порт и `printer-uuid` |
| Задание висит в Printing | Проверить бумагу (`media-empty`) |
| `PrinterStatus=Error` | `Restart-Service Spooler`, удалить задание |

## 5. Удалить

```powershell
.\capt_ipp_server.exe --uninstall
```
