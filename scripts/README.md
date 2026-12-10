# Скрипты

Все скрипты рассчитаны на **elevated PowerShell**.

## v0.5.0

| Скрипт | Назначение |
|---|---|
| `install-ipp-server.ps1` | Установить `capt_ipp_server.exe` как службу `CanonCAPTIPP`, создать очередь `Canon LBP-1120`, проверить `printer-uuid`, напечатать тест. Опции: `-Port`, `-FitPages`, `-NoTestPage`, `-WorkerPath`. |
| `uninstall-ipp-server.ps1` | Удалить службу, очередь, WSD-порт и файлы. |

Обычная установка — одним exe:

```powershell
.\capt_ipp_server.exe --install
```

Скрипт нужен для автоматизации или отдельной установки:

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
