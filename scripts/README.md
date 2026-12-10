# Скрипты

Все скрипты рассчитаны на **elevated PowerShell** (кроме явно указанных).

## Основные (v0.4.0)

| Скрипт | Назначение |
|---|---|
| `install-ipp-server.ps1` | Установить `capt_ipp_server.exe` как службу `CanonCAPTIPP`, создать очередь `Canon LBP-810-1120`, проверить `printer-uuid`, напечатать тест. Опции: `-Port`, `-FitPages`, `-NoTestPage`, `-WorkerPath`. |
| `uninstall-ipp-server.ps1` | Удалить службу, очередь, WSD-порт и файлы. TheLane не трогает. |

Установка:

```powershell
# Build (worker встраивается в сервер):
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release

# Elevated PowerShell:
.\scripts\install-ipp-server.ps1 -ServerPath .\build\Release\capt_ipp_server.exe
```

Скрипт не требует `-WorkerPath`: worker уже внутри `capt_ipp_server.exe`.
Для разработки можно передать внешний worker:

```powershell
.\scripts\install-ipp-server.ps1 `
  -ServerPath .\build\Release\capt_ipp_server.exe `
  -WorkerPath .\build\Release\capt_pwg_worker.exe
```

Вписывание в printable area и установка без теста:

```powershell
.\scripts\install-ipp-server.ps1 -FitPages -NoTestPage
```

Удаление:

```powershell
.\scripts\uninstall-ipp-server.ps1
```

## Legacy (TheLane 0.0.59)

Оставлены для истории и восстановления старого пути. Для штатной работы
`v0.4.0` не нужны.

| Скрипт | Назначение |
|---|---|
| `install-worker.ps1` | Заменить worker TheLane на `capt_pwg_worker.exe`. |
| `recover-queue.ps1` | Восстановить очередь через offline-режим службы TheLane. |
| `patch-installer-0.0.59.ps1` | Пропатчить установщик TheLane. |
| `patch-service-name.ps1` | Патч имени очереди в `capt_queue_service.exe`. |
| `finish-clean-install.ps1` | Завершить установку TheLane после `Missing provider return code`. |
| `restore-and-test.ps1` | Восстановить очередь `Canon LBP-810` и проверить печать. |
| `recreate-combined-queue.ps1` | Пересоздать очередь с комбинированным именем. |
| `finalize-combined-name.ps1` | Startup-task для swap имени (исторический). |
| `dev/capture-worker-args.ps1` | Подменить worker логгером (диагностика). |
