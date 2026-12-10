# Скрипты

Все скрипты рассчитаны на **elevated PowerShell** (кроме явно указанных).

| Скрипт | Назначение |
|---|---|
| `install-worker.ps1` | Заменить worker TheLane на `capt_pwg_worker.exe` и отправить тестовое задание. |
| `recover-queue.ps1` | Восстановить очередь через offline-режим службы, поставить worker, создать alias `LBP-810-1120`. |
| `patch-service-name.ps1` | Патч имени очереди в `capt_queue_service.exe` 0.0.59 (`Canon LBP-810` → `LBP-810-1120`). |
| `dev/capture-worker-args.ps1` | Подменить worker логгером, перехватить аргументы службы. Только для диагностики. |

Порядок восстановления:

```powershell
# Build first:
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release

# Elevated PowerShell:
.\scripts\recover-queue.ps1
```

Если служба после этого пишет `CAPT IPP route not verified`, значит порт/очередь
были созданы под старым именем. Перезапустите `recover-queue.ps1` на чистой
очереди или используйте alias-очередь `LBP-810-1120` на том же порту.
