# Canon LBP-1120 — Windows 11 x64

Локальный IPP-мост для Canon **LBP-1120** (CAPT v1). Без TheLane, без
собственного INF-драйвера и без kernel-mode кода.

```
Application
  -> Windows Print Spooler
  -> Microsoft IPP Class Driver
  -> http://127.0.0.1:20631/ipp/print
  -> capt_ipp_server.exe (служба CanonCAPTIPP)
  -> CAPT v1 -> usbprint.sys
  -> Canon LBP-1120 (USB)
```

## Как это работает (простыми словами)

**Наша программа — не драйвер.** Драйвер в этой схеме уже есть — встроенный в
Windows `Microsoft IPP Class Driver`. Наша программа изображает IPP-принтер,
с которым этот драйвер общается по localhost.

### Аналогия

- **`Microsoft IPP Class Driver`** — переводчик внутри Windows. Он превращает
  документ в PWG Raster («картинки» страниц) и думает, что отправляет их
  сетевому принтеру.
- **`capt_ipp_server.exe`** — «принтер» на другом конце провода. Принимает
  PWG, складывает задания в очередь и отвечает драйверу на языке IPP.
- **`capt_pwg_worker.exe`** — второй переводчик. Переводит PWG в **CAPT v1** —
  родной язык Canon LBP-1120.
- **`usbprint.sys`** — курьер USB. Это драйвер Microsoft, который передаёт
  готовые байты в принтер.

### Что происходит при печати

1. Приложение отправляет документ в очередь `Canon LBP-1120`.
2. Спулер Windows и `Microsoft IPP Class Driver` рисуют страницы в PWG Raster.
3. WSD/IPP-порт отправляет HTTP-запрос на `127.0.0.1:20631`.
4. `capt_ipp_server.exe` принимает задание, сохраняет PWG и ставит его в очередь.
5. `capt_pwg_worker.exe` декодирует PWG → 1-bit → SCoA → CAPT v1.
6. `usbprint.sys` передаёт CAPT-команды по USB в LBP-1120.
7. Сервер сообщает Windows `job-state=completed`, когда страница реально ушла.

### Кто за что отвечает

| Компонент | Это драйвер? | Кто делает |
|---|---|---|
| `Microsoft IPP Class Driver` | Да, printer driver | Microsoft, встроен в Windows |
| WSD/IPP Port Monitor | Да, port monitor | Microsoft, встроен в Windows |
| `usbprint.sys` | Да, kernel driver | Microsoft, встроен в Windows |
| `capt_ipp_server.exe` | Нет, user-mode служба | Мы |
| `capt_pwg_worker.exe` | Нет, user-mode worker | Мы |
| `libcapt` | Нет, библиотека | libcapt |

### Почему не нужна подпись драйвера

Мы не устанавливаем kernel-драйвер и не подменяем Canon-драйвер. Очередь
использует **встроенный драйвер Microsoft**, а наша программа — обычное
пользовательское приложение. Поэтому здесь не нужна WHQL/аттестация драйвера.
Нужна только обычная **Authenticode-подпись приложения**, если хочется убрать
«Неизвестный издатель» в UAC.

### Почему тестовая страница перечисляет PDFRenderFilter.dll и MSIPP-manifest

Это файлы **Microsoft IPP Class Driver**, а не нашей программы. Windows
показывает их в стандартной тестовой странице как список файлов драйвера.
`PDFRenderFilter.dll`, `MSIPP-manifest.ini`, `MSIPP-pipelineconfig.xml`,
`MSIPP.xml` подписаны Microsoft и лежат в `DriverStore`. Наш exe в этот список
не входит, потому что он не драйвер.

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
custom INF driver, no kernel-mode code.

Windows' inbox **Microsoft IPP Class Driver** is the actual printer driver. It
renders pages to PWG Raster and sends IPP to `127.0.0.1:20631`; our service acts
as the IPP printer, and the embedded worker translates PWG to CAPT v1 over
USBPRINT (`usbprint.sys`). The program is a user-mode print service, not a
driver.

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
