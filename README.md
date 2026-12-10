# Canon LBP-1120 — Windows 11 x64

Локальный IPP-мост для Canon **LBP-1120** (CAPT v1). Без TheLane, без
INF-драйвера и без kernel-mode кода.

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> http://127.0.0.1:20631/ipp/print
  -> capt_ipp_server.exe (служба CanonCAPTIPP)
  -> CAPT v1 -> usbprint.sys
  -> Canon LBP-1120 (USB)
```

## Возможности

- IPP 1.1/2.0: `Print-Job`, `Validate-Job`, `Create-Job` +
  `Send-Document`, `Get-Job-Attributes`, `Get-Jobs`, `Cancel-Job`.
- Очередь заданий: один USB-принтер — одно задание.
- Копии, диапазоны страниц (`page-ranges`) и multi-document jobs.
- Durable-журнал: состояние задания переживает перезапуск службы;
  недопечатанное задание не перепечатывается вслепую.
- CAPT-статус в `printer-state` / `printer-state-reasons`:
  `media-empty`, `media-jam`, `door-open`, `offline`.
- `--fit` — вписывание страницы в printable area LBP-1120.
- Диагностика: `--status`, `--version`, worker `--dry-run`,
  `--job-timeout`, ротация `server.log`, очистка старых job/worker.

## Установка

Один файл `capt_ipp_server.exe`: внутри worker, установщик и удалятор.

```powershell
.\capt_ipp_server.exe --install
```

exe сам запросит UAC, создаст службу `CanonCAPTIPP`, очередь
**`Canon LBP-1120`**, назначит её принтером по умолчанию и напечатает тест.

Опции установки:

```powershell
.\capt_ipp_server.exe --install --fit          # вписать в printable area
.\capt_ipp_server.exe --install --no-test-page # без тестовой страницы
```

## Проверка

```powershell
Get-Service CanonCAPTIPP
Get-Printer -Name 'Canon LBP-1120'
"hello 1120" | Out-Printer -Name 'Canon LBP-1120'
```

Диагностика:

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --version
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 50
```

Состояния заданий:

```powershell
Get-ChildItem 'C:\ProgramData\CanonCAPTIPP\jobs' -Filter '*.state' |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 5
```

`state=3` — в очереди, `4` — печатается, `7` — отменено, `8` — ошибка,
`9` — завершено.

## Обновление

```powershell
Stop-Service CanonCAPTIPP
Copy-Item .\capt_ipp_server.exe 'C:\Program Files\CanonCAPTIPP\' -Force
Start-Service CanonCAPTIPP
```

Или просто запустите новый `.\capt_ipp_server.exe --install`.

## Удаление

```powershell
.\capt_ipp_server.exe --uninstall
```

## Документация

| Документ | Язык |
|---|---|
| [`docs/ru/INSTALL.md`](docs/ru/INSTALL.md) | Русский — установка, проверка, обновление, ошибки |
| [`docs/ru/REFERENCE.md`](docs/ru/REFERENCE.md) | Русский — IPP-сервер, worker, CAPT v1, PWG |
| [`docs/en/INSTALL.md`](docs/en/INSTALL.md) | English — installation and troubleshooting |
| [`docs/en/REFERENCE.md`](docs/en/REFERENCE.md) | English — IPP server, worker, CAPT v1, PWG |
| [`docs/CLEAN-INSTALL.md`](docs/CLEAN-INSTALL.md) | Русский — краткая шпаргалка |

## Сборка

Нужны Windows x64, Visual Studio 2022/2026 Build Tools (MSVC, C++23) и
CMake ≥ 3.21.

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Выход: `build\Release\capt_ipp_server.exe` (worker встроен).

Исходники: `canon-1120-v0.5.0-source.zip` в Release — весь код, CMake,
libcapt и документация.

## Ограничения

- Только Canon LBP-1120 (`USB\VID_04A9&PID_262B`).
- CAPT v1, A4/Letter, 600 dpi, 1-bit, simplex.
- Только `image/pwg-raster`; XPS/PDF напрямую не принимаются.
- Один принтер на экземпляр сервера.
- Бинарники не подписаны; проверяйте SHA-256.
- Проект не связан с Canon. Используйте на свой риск.

---

## English (short)

Local IPP bridge for Canon **LBP-1120** on Windows 11 x64. No TheLane, no
INF driver, no kernel-mode code.

```powershell
.\capt_ipp_server.exe --install
.\capt_ipp_server.exe --uninstall
Get-Printer -Name 'Canon LBP-1120'
```

Full documentation: [`docs/en/INSTALL.md`](docs/en/INSTALL.md),
[`docs/en/REFERENCE.md`](docs/en/REFERENCE.md).

Our code is MIT; libcapt is BSD-2-Clause. Not affiliated with Canon.

---

## Благодарности / Acknowledgments

- **Andrey Antufyev ([@darkvision77](https://github.com/darkvision77))** —
  [libcapt](https://github.com/darkvision77/libcapt), CAPT v1 и SCoA
  (BSD-2-Clause).
- **ISTO Printer Working Group (PWG)** — спецификация
  [PWG Raster](https://www.pwg.org/);
  GitHub: [github.com/istopwg](https://github.com/istopwg).
- **Microsoft** — `Microsoft IPP Class Driver`, `usbprint.sys`, Windows SDK.

Лицензии: наш код — MIT (`LICENSE`), `libcapt` — BSD-2-Clause
(`third_party/libcapt/LICENSE`).
