# Canon LBP-810/1120 — Windows 11 x64

Локальный IPP-мост для Canon CAPT v1 принтеров **LBP-810 / LBP-1120**.
Без TheLane, без INF-драйвера и без kernel-mode кода.

```
Application -> Windows Spooler -> Microsoft IPP Class Driver
            -> http://127.0.0.1:20631/ipp/print
            -> capt_ipp_server.exe (служба CanonCAPTIPP)
            -> CAPT v1 -> usbprint.sys -> Canon LBP-810/1120
```

## Возможности

- IPP 1.1/2.0: `Print-Job`, `Validate-Job`, `Create-Job` +
  `Send-Document`, `Get-Job-Attributes`, `Get-Jobs`, `Cancel-Job`.
- Очередь заданий: один USB-принтер — одно задание, задания не
  перемешиваются.
- Копии, диапазоны страниц (`page-ranges`) и multi-document jobs.
- `job-state`, `job-impressions`, `job-impressions-completed`.
- Durable-журнал: состояние задания переживает перезапуск службы;
  недопечатанное задание не перепечатывается вслепую.
- Статус CAPT в `printer-state` / `printer-state-reasons`
  (`media-empty`, `media-jam`, `door-open`, `offline`).
- Опция `--fit`: вписывание страницы в printable area LBP-1120.
- Диагностика: `--status`, `--version`, `--dry-run` у worker,
  ротация `server.log`, `jobs\job-N.state`.

## Установка

Один файл — `capt_ipp_server.exe`. Внутри уже есть worker и установщик.

```powershell
.\capt_ipp_server.exe --install
```

exe сам запросит UAC, создаст службу `CanonCAPTIPP`, очередь
`Canon LBP-810-1120`, назначит её принтером по умолчанию и напечатает тест.

## Проверка

```powershell
Get-Service CanonCAPTIPP
Get-Printer -Name 'Canon LBP-810-1120'
"hello 810/1120" | Out-Printer -Name 'Canon LBP-810-1120'
```

Диагностика:

```powershell
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --status
& 'C:\Program Files\CanonCAPTIPP\capt_ipp_server.exe' --version
Get-Content 'C:\ProgramData\CanonCAPTIPP\server.log' -Tail 50
```

Лог: `C:\ProgramData\CanonCAPTIPP\server.log`.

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

## Сборка

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Выход: `build\Release\capt_ipp_server.exe` (worker встроен).

Исходники: `canon-810-1120-v0.4.0-source.zip` в Release — весь код, CMake,
libcapt и документация.

## Ограничения

- CAPT v1: LBP-810/1120; вероятно 800/1210/3200, не проверялись.
- A4/Letter, 600 dpi, 1-bit, simplex, только `image/pwg-raster`.
- Один принтер на экземпляр сервера.
- Бинарники не подписаны; проверяйте SHA-256.
- Проект не связан с Canon. Используйте на свой риск.

---

## English (short)

Local IPP bridge for Canon CAPT v1 printers **LBP-810 / LBP-1120** on
Windows 11 x64. No TheLane, no INF driver, no kernel-mode code.

```powershell
.\capt_ipp_server.exe --install     # service + queue + test page
.\capt_ipp_server.exe --uninstall   # remove everything
Get-Printer -Name 'Canon LBP-810-1120'
```

Full documentation: [`docs/en/INSTALL.md`](docs/en/INSTALL.md),
[`docs/en/REFERENCE.md`](docs/en/REFERENCE.md).

Our code is MIT; libcapt is BSD-2-Clause. Not affiliated with Canon.

---

## Благодарности / Acknowledgments

Огромное спасибо авторам и проектам, чьи программы и спецификации
использованы в этом репозитории:

- **Andrey Antufyev ([@darkvision77](https://github.com/darkvision77))** —
  автор [libcapt](https://github.com/darkvision77/libcapt), реализации
  CAPT v1 и SCoA (BSD-2-Clause). На нём держится вся печать.
- **ISTO Printer Working Group (PWG)** — спецификация
  [PWG Raster](https://www.pwg.org/), формат `image/pwg-raster`;
  GitHub: [github.com/istopwg](https://github.com/istopwg).
- **TheLane / Canon CAPT Driver 0.0.59** — закрытая сторонняя служба,
  использовалась как референс IPP-слоя; её код в репозиторий не входит,
  публичного Git-репозитория нет.
- **Microsoft** — `Microsoft IPP Class Driver`, `usbprint.sys`, Windows SDK;
  это платформенные компоненты Windows, а не код проекта; публичного
  Git-репозитория драйвера нет.

Лицензии: наш код — MIT (`LICENSE`), `libcapt` — BSD-2-Clause
(`third_party/libcapt/LICENSE`).

