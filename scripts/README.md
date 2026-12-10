# Scripts

All scripts require **elevated PowerShell**.

## v0.6.0

| Script | Purpose |
|---|---|
| `install-ipp-server.ps1` | Installs `capt_ipp_server.exe` as the `CanonCAPTIPP` service, creates the `Canon-1120` queue, verifies `printer-uuid` and prints a test page. Options: `-Port`, `-FitPages`, `-NoTestPage`, `-WorkerPath`. |
| `uninstall-ipp-server.ps1` | Removes the service, Canon IPP queues, WSD ports and files. |
| `remove-legacy-service.ps1` | Removes the old `CanonCAPTDriver` service and its leftovers. |

Normal installation uses one exe:

```powershell
.\capt_ipp_server.exe --install
```

The scripts are for automation or standalone installation:

```powershell
# Build (the worker is embedded into the server):
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release

# Elevated PowerShell:
.\scripts\install-ipp-server.ps1 -ServerPath .\build\Release\capt_ipp_server.exe
```

`-WorkerPath` is not required: the worker is already inside
`capt_ipp_server.exe`. For development you can pass an external worker:

```powershell
.\scripts\install-ipp-server.ps1 `
  -ServerPath .\build\Release\capt_ipp_server.exe `
  -WorkerPath .\build\Release\capt_pwg_worker.exe
```

Install with printable-area fitting and without a test page:

```powershell
.\scripts\install-ipp-server.ps1 -FitPages -NoTestPage
```

Uninstall:

```powershell
.\scripts\uninstall-ipp-server.ps1
```
